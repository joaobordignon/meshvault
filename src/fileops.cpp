#include "fileops.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <QUrl>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

QString absolute(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool occupied(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

bool fail(QString *error, const char *message, const QString &detail)
{
    if (error)
        *error = QCoreApplication::translate("FileOps", message).arg(detail);
    return false;
}

// A lexical root check alone would let a symlinked parent redirect a write outside the vault.
bool withoutSymlinks(QString path)
{
    for (;;) {
        const QFileInfo info(path);
        if (info.isSymLink())
            return false;
        const QString parent = info.absolutePath();
        if (path == parent)
            return true;
        path = parent;
    }
}

int renameExclusive(const QString &from, const QString &to)
{
    return syscall(SYS_renameat2, AT_FDCWD, QFile::encodeName(from).constData(),
                   AT_FDCWD, QFile::encodeName(to).constData(), RENAME_NOREPLACE);
}

bool sameFile(int handle, const QString &path, const struct stat &original)
{
    struct stat openFile{}, namedFile{};
    if (::fstat(handle, &openFile) != 0 || ::lstat(QFile::encodeName(path).constData(), &namedFile) != 0)
        return false;
    return S_ISREG(namedFile.st_mode) && openFile.st_dev == namedFile.st_dev && openFile.st_ino == namedFile.st_ino
        && openFile.st_size == original.st_size && openFile.st_mtim.tv_sec == original.st_mtim.tv_sec
        && openFile.st_mtim.tv_nsec == original.st_mtim.tv_nsec && openFile.st_ctim.tv_sec == original.st_ctim.tv_sec
        && openFile.st_ctim.tv_nsec == original.st_ctim.tv_nsec;
}

bool syncFile(QFileDevice &file)
{
    if (!file.flush())
        return false;
    int result;
    do {
        result = ::fsync(file.handle());
    } while (result < 0 && errno == EINTR);
    return result == 0;
}

} // namespace

bool FileOps::isInside(const QString &path, const QStringList &roots)
{
    if (path.isEmpty() || path.contains(QChar::Null))
        return false;
    const auto candidate = absolute(path);
    for (const auto &pathRoot : roots) {
        if (pathRoot.isEmpty())
            continue;
        const auto root = absolute(pathRoot);
        if (candidate == root || candidate.startsWith(root.endsWith('/') ? root : root + u'/'))
            return true;
    }
    return false;
}

QString FileOps::decodeDownloadName(QString name)
{
    name.replace('+', ' ');
    return QUrl::fromPercentEncoding(name.toUtf8()).simplified();
}

QString FileOps::uniquePath(const QString &dir, const QString &fileName)
{
    return uniquePath(dir, fileName, false);
}

QString FileOps::uniquePath(const QString &dir, const QString &fileName, bool plainNumber)
{
    const QDir directory(dir);
    QString candidate = directory.filePath(fileName);
    const auto dot = fileName.lastIndexOf('.');
    const auto base = dot > 0 ? fileName.left(dot) : fileName;
    const auto extension = dot > 0 ? fileName.mid(dot) : QString();
    for (qint64 index = 2; occupied(candidate); ++index)
        candidate = directory.filePath((plainNumber ? QStringLiteral("%1 %2%3") : QStringLiteral("%1 (%2)%3"))
                                           .arg(base).arg(index).arg(extension));
    return candidate;
}

bool FileOps::openNewFile(QFile &file)
{
    const auto path = file.fileName();
    const int fd = ::open(QFile::encodeName(path).constData(),
                          O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0)
        return false;
    if (file.open(fd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle))
        return true;
    ::close(fd);
    QFile::remove(path);
    return false;
}

bool FileOps::move(const QString &src, const QString &dst, const QStringList &allowedRoots, QString *error)
{
    if (error)
        error->clear();
    if (src.isEmpty() || src.contains(QChar::Null))
        return fail(error, "File not found: %1", src);
    if (dst.isEmpty() || dst.contains(QChar::Null))
        return fail(error, "Could not move file: %1", dst);
    const auto from = absolute(src), to = absolute(dst);
    for (const auto &path : {from, to}) {
        if ((!allowedRoots.isEmpty() && !isInside(path, allowedRoots)) || !withoutSymlinks(path))
            return fail(error, "Path is outside writable folders or uses a symbolic link: %1", path);
    }
    if (!QFileInfo(from).isFile())
        return fail(error, "File not found: %1", src);
    if (occupied(to))
        return fail(error, "Destination already exists: %1", dst);

    const auto parent = QFileInfo(to).absolutePath();
    if (!QDir().mkpath(parent))
        return fail(error, "Could not create directory: %1", parent);

    if (renameExclusive(from, to) == 0)
        return true;
    const int renameError = errno;
    if (renameError != EXDEV)
        return fail(error, "Could not move file: %1", QString::fromLocal8Bit(std::strerror(renameError)));

    const auto part = to + QStringLiteral(".part");
    QFile input(from), output(part);
    struct stat original{};
    if (!input.open(QIODevice::ReadOnly) || ::fstat(input.handle(), &original) != 0 || !S_ISREG(original.st_mode))
        return fail(error, "Could not read file: %1", from);
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(error, "Could not write temporary file: %1", part);

    const auto discardPart = [&] {
        output.close();
        QFile::remove(part);
    };
    const auto bytes = input.size();
    qint64 copied = 0;
    while (!input.atEnd()) {
        const auto block = input.read(1024 * 1024);
        if (block.isEmpty() || output.write(block) != block.size()) {
            discardPart();
            return fail(error, "Could not copy file: %1", from);
        }
        copied += block.size();
    }
    const bool synced = output.setPermissions(input.permissions()) && syncFile(output);
    output.close();

    QCryptographicHash sourceHash(QCryptographicHash::Sha256), copyHash(QCryptographicHash::Sha256);
    QFile copy(part);
    if (!synced || copied != bytes || input.size() != bytes || !input.seek(0)
        || !copy.open(QIODevice::ReadOnly) || copy.size() != bytes
        || !sourceHash.addData(&input) || !copyHash.addData(&copy) || sourceHash.result() != copyHash.result()) {
        copy.close();
        discardPart();
        return fail(error, "Could not verify copied file: %1", from);
    }
    copy.close();
    if (!sameFile(input.handle(), from, original)) {
        discardPart();
        return fail(error, "Could not verify copied file: %1", from);
    }
    if (renameExclusive(part, to) != 0) {
        discardPart();
        return fail(error, "Could not publish copied file: %1", to);
    }
    if (!sameFile(input.handle(), from, original) || !QFile::remove(from)) {
        QFile::remove(to);
        return fail(error, "Could not remove the original after copying: %1", from);
    }
    return true;
}

bool FileOps::writeAtomic(const QString &path, const QByteArray &bytes, QString *error)
{
    if (error)
        error->clear();
    const auto parent = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(parent))
        return fail(error, "Could not create directory: %1", parent);

    auto staged = path + QStringLiteral(".part");
    QFile part(staged);
    if (!openNewFile(part)) {
        // An interrupted write may have left the standard .part behind.
        if (!occupied(staged))
            return fail(error, "Could not write temporary file: %1", staged);
        staged = path + u'.' + QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".part");
        part.setFileName(staged);
        if (!openNewFile(part))
            return fail(error, "Could not write temporary file: %1", staged);
    }
    const bool written = part.write(bytes) == bytes.size() && syncFile(part);
    part.close();
    if (written && ::rename(QFile::encodeName(staged).constData(), QFile::encodeName(path).constData()) == 0)
        return true;

    QFile::remove(staged);
    return fail(error, "Could not save file: %1", path);
}

void FileOps::pruneEmptyDirs(const QString &dir, const QStringList &stopAt)
{
    if (dir.isEmpty() || stopAt.isEmpty())
        return;
    QString path = absolute(dir);
    QStringList limits;
    for (const auto &root : stopAt) {
        if (!root.isEmpty())
            limits.append(absolute(root));
    }
    while (isInside(path, limits) && !limits.contains(path) && withoutSymlinks(path)) {
        const auto parent = QFileInfo(path).absolutePath();
        if (!QDir().rmdir(path) || parent == path)
            break;
        path = parent;
    }
}
