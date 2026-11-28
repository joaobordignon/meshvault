#include "vault.h"
#include "exporter.h"
#include "fileops.h"
#include "library.h"
#include "meshloader.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <limits>

namespace {

QString cleanPath(QString path)
{
    if (path.startsWith("file://"))
        path = QUrl(path).toLocalFile();
    if (path.startsWith("~/"))
        path = QDir::home().filePath(path.mid(2));
    return path.isEmpty() ? path : QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QStringList writableRoots(const QString &root, const QStringList &imports)
{
    return QStringList{root} + imports;
}

bool safePath(const QString &path)
{
    if (path.isEmpty())
        return false;
    for (QString current = cleanPath(path);;) {
        const QFileInfo info(current);
        const auto parent = info.absolutePath();
        if (info.isSymLink())
            return false;
        if (parent == current)
            return true;
        current = parent;
    }
}

bool writable(const QString &path, const QStringList &roots)
{
    return FileOps::isInside(path, roots) && safePath(path);
}

QJsonObject readConfig(const QString &dataDir)
{
    QFile file(QDir(dataDir).filePath("config.json"));
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QString lockPath(const QString &dataDir)
{
    return QDir(dataDir).filePath("file-work.lock");
}

QVariantMap trashRow(const TrashItem &item)
{
    const auto seconds = QDateTime::currentDateTimeUtc().secsTo(item.trashedAt.addDays(Trash::RetentionDays));
    const auto daysLeft = std::max(qint64(0), (seconds + 86399) / 86400);
    return {{"id", item.id}, {"name", QFileInfo(item.originalPath).fileName()},
            {"originalPath", item.originalPath}, {"storedPath", item.storedPath},
            {"trashedAt", item.trashedAt.toString(Qt::ISODate)}, {"daysLeft", daysLeft},
            {"size", item.size}, {"reason", item.reason}, {"batchId", item.batchId}};
}

QVariantList trashRows(const QVector<TrashItem> &items)
{
    QVariantList rows;
    for (const auto &item : items)
        rows.append(trashRow(item));
    return rows;
}

QString importRoot(const QString &path, const QStringList &imports)
{
    QString best;
    for (const auto &root : imports) {
        const auto clean = cleanPath(root);
        if (clean.size() > best.size() && FileOps::isInside(path, {clean}))
            best = clean;
    }
    return best;
}

QString folderName(QString name)
{
    static const QRegularExpression unsafe(QStringLiteral(R"([/\\:*?"<>|\x00-\x1f])"));
    name.replace(unsafe, QStringLiteral("-"));
    name = name.simplified().left(120);
    while (name.toUtf8().size() > 180)
        name.chop(name.back().isLowSurrogate() ? 2 : 1);
    return name == "." || name == ".." ? QString() : name;
}

QString existingFolder(const QString &root, const QString &category)
{
    if (category.isEmpty())
        return {};
    const auto folders = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto &folder : folders) {
        const auto name = folder.fileName();
        if (!name.startsWith('_') && name.compare("G-code archive", Qt::CaseInsensitive) != 0
            && name.compare(category, Qt::CaseInsensitive) == 0)
            return name;
    }
    return {};
}

QString targetCategory(const LibraryEntry &entry, const QString &root, const QStringList &imports, int *priority)
{
    const auto category = entry.category.isEmpty() ? Library::categorize(entry.path) : entry.category;
    const auto existing = category.compare("Uncategorized", Qt::CaseInsensitive) == 0
        ? QString() : existingFolder(root, category);
    if (!existing.isEmpty()) {
        *priority = 2;
        return existing;
    }

    const auto import = importRoot(entry.path, imports);
    const auto relative = import.isEmpty() ? QFileInfo(entry.path).fileName() : QDir(import).relativeFilePath(entry.path);
    auto name = FileOps::decodeDownloadName(relative).toCaseFolded();
    static const QRegularExpression separators(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    name.replace(separators, QStringLiteral(" "));
    name = u' ' + name.trimmed() + u' ';
    static const QRegularExpression printer(QStringLiteral(
        R"( (?:ender[0-9]*|creality|bambu|prusa|voron|sovol|anycubic|elegoo|extruder|hotend|hot end|nozzle|spool|filament guide|bed|z axis|linear rail|belt|cooling|fan duct|printer) )"));
    if (printer.match(name).hasMatch()) {
        *priority = 1;
        const auto upgrades = existingFolder(root, QStringLiteral("Printer Upgrades"));
        return upgrades.isEmpty() ? QStringLiteral("Printer Upgrades") : upgrades;
    }
    *priority = 0;
    return QStringLiteral("Unsorted");
}

QString moveName(const QFileInfo &file)
{
    const auto cleaned = folderName(FileOps::decodeDownloadName(file.completeBaseName()));
    if (cleaned.isEmpty())
        return file.fileName();
    return file.suffix().isEmpty() ? cleaned : cleaned + u'.' + file.suffix();
}

const QRegularExpression &platePrefix()
{
    static const QRegularExpression prefix(QStringLiteral(R"(^obj_([0-9]+)(?:_|$))"),
                                          QRegularExpression::CaseInsensitiveOption);
    return prefix;
}

const QRegularExpression &plateCount()
{
    static const QRegularExpression suffix(QStringLiteral(R"( x([1-9][0-9]*)$)"),
                                          QRegularExpression::CaseInsensitiveOption);
    return suffix;
}

qint64 representedCopies(const QString &path)
{
    return std::max<qint64>(1, plateCount().match(FileOps::decodeDownloadName(QFileInfo(path).completeBaseName())).captured(1).toLongLong());
}

bool browserCopy(const QString &path)
{
    static const QRegularExpression suffix(QStringLiteral(R"((?:\s*\([0-9]+\)|\s*-\s*copy(?:\s*\([0-9]+\))?)$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    return suffix.match(FileOps::decodeDownloadName(QFileInfo(path).completeBaseName())).hasMatch();
}

QString plateBase(const QString &path)
{
    const QFileInfo file(path);
    auto name = FileOps::decodeDownloadName(file.completeBaseName());
    const bool numbered = platePrefix().match(name).hasMatch();
    name.remove(platePrefix()).remove(plateCount());
    static const QRegularExpression suffix(QStringLiteral(R"((?:\.obj|\s+[0-9]+)$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    while (suffix.match(name).hasMatch())
        name.remove(suffix);
    if (name.trimmed().isEmpty() && numbered) {
        name = FileOps::decodeDownloadName(file.dir().dirName());
        static const QRegularExpression folderSuffix(QStringLiteral(R"((?:_|\s)+stls$)"),
                                                     QRegularExpression::CaseInsensitiveOption);
        name.remove(folderSuffix);
    }
    name = folderName(name);
    return name.isEmpty() ? file.completeBaseName() : name;
}

bool samePlateName(const QString &a, const QString &b)
{
    return QFileInfo(a).absolutePath() == QFileInfo(b).absolutePath() && !browserCopy(a) && !browserCopy(b)
        && plateBase(a).compare(plateBase(b), Qt::CaseInsensitive) == 0;
}

bool sameExtension(const QString &a, const QString &b)
{
    return QFileInfo(a).suffix().compare(QFileInfo(b).suffix(), Qt::CaseInsensitive) == 0;
}

QString plateName(const QString &path, qint64 copies)
{
    const auto extension = QFileInfo(path).suffix();
    return QStringLiteral("%1 x%2.%3").arg(plateBase(path)).arg(copies).arg(extension);
}

bool preferPlateKeeper(const QString &left, const QString &right)
{
    const auto a = QFileInfo(left).fileName(), b = QFileInfo(right).fileName();
    const auto number = [](const QString &name) {
        bool ok;
        const auto index = platePrefix().match(name).captured(1).toLongLong(&ok);
        return ok ? index : std::numeric_limits<qint64>::max();
    };
    if (number(a) != number(b))
        return number(a) < number(b);
    return a.size() != b.size() ? a.size() < b.size() : left < right;
}

void addCopies(qint64 &total, qint64 count)
{
    total += std::min(count, std::numeric_limits<qint64>::max() - total);
}

QString importProjectKey(const QString &path, const QStringList &imports)
{
    const auto root = importRoot(path, imports);
    const auto parent = QFileInfo(path).absolutePath();
    return !root.isEmpty() && parent != root ? parent : path;
}

QByteArray digest(const QString &path)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return {};
    return hash.result();
}

bool identical(const QString &a, const QString &b)
{
    const QFileInfo first(a), second(b);
    if (a == b || !first.isFile() || !second.isFile() || first.size() != second.size())
        return false;
    const auto hash = digest(a);
    return !hash.isEmpty() && hash == digest(b);
}

QString reserveDestination(const QString &directory, const QString &name, QSet<QString> &reserved)
{
    auto candidate = FileOps::uniquePath(directory, name);
    if (reserved.contains(candidate)) {
        const QFileInfo file(name);
        const auto suffix = file.suffix();
        const auto extension = suffix.isEmpty() ? QString() : u'.' + suffix;
        for (int index = 2;; ++index) {
            candidate = QDir(directory).filePath(QStringLiteral("%1 (%2)%3")
                .arg(file.completeBaseName()).arg(index).arg(extension));
            const QFileInfo existing(candidate);
            if (!reserved.contains(candidate) && !existing.exists() && !existing.isSymLink())
                break;
        }
    }
    reserved.insert(candidate);
    return candidate;
}

bool placeholder(const QString &path, const LibraryEntry *entry = nullptr)
{
    QFile file(path);
    static const QRegularExpression makerWorld(QStringLiteral(R"(^MW\s+[0-9]+\.[0-9]+(?:\b|$))"));
    if (file.open(QIODevice::ReadOnly) && makerWorld.match(QString::fromLatin1(file.peek(64).trimmed())).hasMatch())
        return entry ? entry->triangles <= 0 : !MeshLoader::stats(path).ok();

    if (QFileInfo(path).size() >= 16 * 1024)
        return false;
    if (!entry) {
        // Recheck a reviewed row so replacing a stub with a real mesh is safe.
        const auto stats = MeshLoader::stats(path);
        return QFileInfo(path).isFile() && !stats.ok();
    }
    const auto invalid = QCoreApplication::translate("MeshLoader", "The mesh file is invalid or truncated.");
    const auto unreadable = QCoreApplication::translate("Library", "empty or unreadable");
    return std::any_of(entry->health.cbegin(), entry->health.cend(), [&](const auto &flag) {
        return flag == invalid || flag == unreadable || flag.contains("invalid", Qt::CaseInsensitive)
            || flag.contains("truncated", Qt::CaseInsensitive) || flag.contains("unreadable", Qt::CaseInsensitive);
    });
}

} // namespace

struct Vault::Work {
    std::unique_ptr<QLockFile> lock;
    QStringList roots, changes, errors;
    QVariantList items, applyMetadata, undoMetadata;
    QString batch, success, aiUndoBatch;
    int reusedExports = 0;
    std::unique_ptr<Trash> trash;
    std::unique_ptr<Journal> journal;
    std::function<void(const QString &, bool)> progress;
    const std::atomic_bool *canceled = nullptr;

    bool begin(const QString &label, const QVariantList &aiBefore = {}) {
        batch = journal->begin(label, aiBefore);
        if (!batch.isEmpty())
            return true;
        errors.append(Vault::tr("Could not start an undo batch."));
        return false;
    }

    bool record(const JournalOp &op) {
        QString error;
        if (journal->record(batch, op, &error))
            return true;
        errors.append(error);
        return false;
    }

    bool move(const QString &from, const QString &to, bool prune = false) {
        QString error;
        if (!writable(from, roots) || !writable(to, roots)) {
            errors.append(Vault::tr("Path is outside writable folders: %1").arg(from));
            return false;
        }
        if (!FileOps::move(from, to, roots, &error)) {
            errors.append(error);
            return false;
        }
        if (!record({JournalOp::Move, from, to, {}})) {
            if (FileOps::move(to, from, roots, &error))
                return false;
            errors.append(error);
            changes.append({from, to});
            return false;
        }
        changes.append({from, to});
        if (prune)
            FileOps::pruneEmptyDirs(QFileInfo(from).absolutePath(), roots);
        return true;
    }

    TrashItem discard(const QString &path, const QString &reason) {
        QString error;
        auto item = trash->trash(path, reason, batch, &error);
        if (item.id.isEmpty()) {
            errors.append(error);
            return {};
        }
        if (!record({JournalOp::Trash, path, {}, item.id})) {
            const auto restored = trash->restore(item.id, &error);
            if (restored != path) {
                changes.append({path, restored});
                if (!error.isEmpty())
                    errors.append(error);
            }
            return {};
        }
        changes.append({path, QString()});
        items.append(trashRow(item));
        return item;
    }

    bool exportFile(const QString &path, const QString &directory, bool trashSource,
                    TrashItem *archived = nullptr, QStringList *verifiedPaths = nullptr,
                    const QStringList *batchFiles = nullptr) {
        if (!writable(path, roots) || !writable(directory, roots)) {
            errors.append(Vault::tr("Path is outside writable folders: %1").arg(!writable(path, roots) ? path : directory));
            return false;
        }

        const auto before = trashSource ? digest(path) : QByteArray();
        const auto result = batchFiles ? Exporter::exportStlReusing(path, directory, *batchFiles)
                                       : Exporter::exportStl(path, directory);
        bool recorded = true;
        for (const auto &created : result.files) {
            if (!record({JournalOp::Create, {}, created, {}})) {
                QString error;
                if (trash->trash(created, "undo", batch, &error).id.isEmpty()) {
                    errors.append(error);
                    changes.append({QString(), created});
                }
                recorded = false;
            } else {
                changes.append({QString(), created});
                items.append(QVariantMap{{"path", created}});
            }
        }
        if (!result.verified) {
            errors.append(result.error);
            return false;
        }
        if (!recorded)
            return false;
        const auto outputs = result.files + result.reusedFiles;
        if (trashSource) {
            if (before.isEmpty() || before != digest(path)) {
                errors.append(Vault::tr("The source changed during export: %1").arg(path));
                return false;
            }
            if (std::any_of(outputs.cbegin(), outputs.cend(), [](const auto &output) {
                    return !safePath(output) || !QFileInfo(output).isFile();
                })) {
                errors.append(Vault::tr("A verified STL is missing for %1").arg(path));
                return false;
            }
            const auto item = discard(path, "converted");
            if (item.id.isEmpty())
                return false;
            if (archived)
                *archived = item;
        }
        if (verifiedPaths)
            *verifiedPaths = outputs;
        if (batchFiles) {
            FileOps::pruneEmptyDirs(directory, roots);
            if (trashSource)
                FileOps::pruneEmptyDirs(QFileInfo(path).absolutePath(), roots);
        }
        for (const auto &reused : result.reusedFiles) {
            changes.append({QString(), reused});
            items.append(QVariantMap{{"path", reused}, {"reused", true}});
            ++reusedExports;
        }
        return true;
    }
};

Vault::Vault(Library *library, const QString &dataDir, QObject *parent)
    : QObject(parent), m_library(library),
      m_dataDir(cleanPath(dataDir.isEmpty() ? QDir::homePath() + "/.local/share/meshvault" : dataDir)),
      m_root(QDir::home().filePath("Work/3d-prints")), m_importDirs{QDir::home().filePath("Downloads")}
{
    const auto config = readConfig(m_dataDir);
    const auto root = cleanPath(config.value("managedRoot").toString());
    if (!root.isEmpty())
        m_root = root;
    if (config.value("importDirs").isArray()) {
        m_importDirs.clear();
        for (const auto &value : config.value("importDirs").toArray()) {
            const auto path = cleanPath(value.toString());
            if (!path.isEmpty() && !m_importDirs.contains(path))
                m_importDirs.append(path);
        }
    }
    const auto roots = writableRoots(m_root, m_importDirs);
    m_trash = std::make_unique<Trash>(m_dataDir, roots);
    m_journal = std::make_unique<Journal>(m_dataDir);

    // Headless read-only commands must not purge data just by constructing a Vault.
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance()) && QFileInfo::exists(m_dataDir)) {
        QLockFile lock(lockPath(m_dataDir));
        lock.setStaleLockTime(0);
        if (lock.tryLock()) {
            m_trash = std::make_unique<Trash>(m_dataDir, roots);
            m_trash->purge();
        }
    }
    connect(&m_planWork, &QFutureWatcher<QVector<PlanItem>>::finished, this, [this] {
        QString error;
        try {
            m_plan = m_planWork.result();
        } catch (const std::exception &failure) {
            error = tr("Could not build the cleanup plan: %1").arg(QString::fromLocal8Bit(failure.what()));
        }
        m_planning = false;
        emit planChanged();
        if (!error.isEmpty())
            emit finished(false, error);
    });
}

Vault::~Vault()
{
    cancel();
    m_work.waitForFinished();
    m_planWork.waitForFinished();
    if (m_library)
        m_library->m_fileWorkActive = false;
}

bool Vault::busy() const { return m_running; }
bool Vault::planning() const { return m_planning; }
QString Vault::undoLabel() const { return m_journal->lastUndoable().label; }
QVariantList Vault::trashItems() const { return trashRows(m_trash->items()); }
qint64 Vault::trashSize() const { return m_trash->totalSize(); }

void Vault::setManagedRoot(const QString &dir)
{
    const auto root = cleanPath(dir);
    if (busy() || planning() || root == m_root)
        return;
    if (root.isEmpty() || !safePath(root) || (QFileInfo::exists(root) && !QFileInfo(root).isDir())) {
        emit finished(false, tr("Invalid managed folder: %1").arg(dir));
        return;
    }
    if (!QDir().mkpath(m_dataDir)) {
        emit finished(false, tr("Could not open the MeshVault data directory."));
        return;
    }
    QLockFile lock(lockPath(m_dataDir));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        emit finished(false, tr("Another MeshVault file operation is running."));
        return;
    }
    auto config = readConfig(m_dataDir);
    config.insert("managedRoot", root);
    config.insert("importDirs", QJsonArray::fromStringList(m_importDirs));
    QString error;
    if (!FileOps::writeAtomic(QDir(m_dataDir).filePath("config.json"), QJsonDocument(config).toJson(), &error)) {
        emit finished(false, error);
        return;
    }
    m_root = root;
    m_trash->setAllowedRoots(writableRoots(m_root, m_importDirs));
    m_plan.clear();
    emit planChanged();
    emit configChanged();
}

QVariantList Vault::plan() const
{
    QVariantList rows;
    for (const auto &row : m_plan)
        rows.append(QVariantMap{{"kind", row.kind}, {"path", row.path}, {"target", row.target},
                                {"reason", row.reason}, {"size", row.size}, {"selected", row.selected},
                                {"keepAs", row.keepAs}, {"group", row.group}});
    return rows;
}

bool Vault::canModify(const QString &path) const
{
    const auto clean = cleanPath(path);
    return writable(clean, writableRoots(m_root, m_importDirs)) && !FileOps::isInside(clean, {m_dataDir});
}

void Vault::startWork(int total, std::function<void(Work &)> action)
{
    if (busy() || planning() || (m_library && m_library->scanning())) {
        emit finished(false, tr("Wait for the current MeshVault operation to finish."));
        return;
    }
    m_canceled.store(false);
    m_running = true;
    m_operationItems.clear();
    m_progress = 0;
    m_progressTotal = total;
    m_status.clear();
    if (m_library)
        m_library->m_fileWorkActive = true;

    auto result = std::make_shared<Work>();
    result->roots = writableRoots(m_root, m_importDirs);
    result->canceled = &m_canceled;
    result->progress = [this](const QString &status, bool done) {
        QMetaObject::invokeMethod(this, [this, status, done] {
            if (done)
                ++m_progress;
            m_status = status;
            emit progressChanged();
        }, Qt::QueuedConnection);
    };

    disconnect(&m_work, nullptr, this, nullptr);
    connect(&m_work, &QFutureWatcher<void>::finished, this, [this, result] {
        if (result->lock) {
            m_trash = std::make_unique<Trash>(m_dataDir, result->roots);
        }
        if (m_library) {
            QStringList moves, removed, added;
            for (qsizetype i = 0; i + 1 < result->changes.size(); i += 2) {
                const auto &from = result->changes.at(i);
                const auto &to = result->changes.at(i + 1);
                if (from.isEmpty())
                    added.append(to);
                else if (to.isEmpty())
                    removed.append(from);
                else
                    moves.append({from, to});
            }
            m_library->removePaths(removed);
            m_library->followMoves(moves);
            m_library->addPaths(added);
            if (!result->applyMetadata.isEmpty()) {
                QHash<QString, QString> movedPaths;
                for (qsizetype i = 0; i < moves.size(); i += 2)
                    movedPaths.insert(moves.at(i), moves.at(i + 1));
                for (auto &value : result->applyMetadata) {
                    auto row = value.toMap();
                    const auto original = row.value("path").toString();
                    row.insert("path", movedPaths.value(original, original));
                    value = row;
                }
                if (!m_library->applyAiMetadata(result->applyMetadata))
                    result->errors.append(tr("Could not save AI tags and categories."));
            }
            if (!result->undoMetadata.isEmpty()) {
                if (m_library->restoreAiMetadata(result->undoMetadata)) {
                    QString error;
                    if (!result->journal->finishAiUndo(result->aiUndoBatch, &error))
                        result->errors.append(error);
                } else {
                    result->errors.append(tr("Could not restore the previous AI tags and categories."));
                }
            }
            m_library->m_fileWorkActive = false;
        }
        if (result->lock)
            m_journal = std::make_unique<Journal>(m_dataDir);
        result->lock.reset();
        m_operationItems = result->items;
        m_running = false;
        m_status.clear();
        emit progressChanged();
        emit trashChanged();
        emit journalChanged();
        emit busyChanged();
        emit finished(result->errors.isEmpty(), result->errors.isEmpty() ? result->success : result->errors.join('\n'));
    });

    m_work.setFuture(QtConcurrent::run([result, dataDir = m_dataDir, action = std::move(action)] {
        if (!QDir().mkpath(dataDir)) {
            result->errors.append(tr("Could not open the MeshVault data directory."));
            return;
        }
        result->lock = std::make_unique<QLockFile>(lockPath(dataDir));
        // A large conversion can legitimately hold the lock for more than 30 seconds.
        result->lock->setStaleLockTime(0);
        if (!result->lock->tryLock()) {
            result->lock.reset();
            result->errors.append(tr("Another MeshVault file operation is running."));
            return;
        }
        result->trash = std::make_unique<Trash>(dataDir, result->roots);
        result->journal = std::make_unique<Journal>(dataDir);
        try {
            action(*result);
        } catch (const std::exception &failure) {
            result->errors.append(tr("File operation failed: %1").arg(QString::fromLocal8Bit(failure.what())));
        }
        if (!result->batch.isEmpty())
            result->journal->commit(result->batch);
    }));
    emit busyChanged();
    emit progressChanged();
}

void Vault::rename(const QString &path, const QString &newFileName)
{
    const auto from = cleanPath(path);
    auto name = newFileName.trimmed();
    const QFileInfo source(from);
    if (!canModify(from) || name.isEmpty() || name == "." || name == ".." || name.contains('/')
        || name.contains('\\') || name.contains(QChar::Null)) {
        emit finished(false, tr("Cannot rename this file: %1").arg(path));
        return;
    }
    if (QFileInfo(name).suffix().isEmpty() && !source.suffix().isEmpty())
        name += u'.' + source.suffix();
    const auto to = source.dir().filePath(name);
    startWork(1, [from, to, name](Work &work) {
        if (!work.begin(tr("Renamed %1").arg(QFileInfo(from).fileName())))
            return;
        work.progress(name, false);
        if (work.move(from, to)) {
            work.progress(name, true);
            work.success = tr("Renamed to %1").arg(name);
        }
    });
}

void Vault::trashFiles(const QStringList &paths)
{
    QStringList files;
    for (const auto &path : paths) {
        const auto clean = cleanPath(path);
        if (!canModify(clean)) {
            emit finished(false, tr("Path is outside writable folders: %1").arg(path));
            return;
        }
        if (!files.contains(clean))
            files.append(clean);
    }
    if (files.isEmpty()) {
        emit finished(false, tr("Choose at least one file."));
        return;
    }
    startWork(files.size(), [files](Work &work) {
        if (!work.begin(tr("Trash %n file(s)", nullptr, files.size())))
            return;
        int done = 0;
        for (const auto &path : files) {
            if (work.canceled->load()) {
                work.errors.append(tr("Operation canceled."));
                break;
            }
            const auto name = QFileInfo(path).fileName();
            work.progress(name, false);
            if (!work.discard(path, "manual").id.isEmpty())
                ++done;
            work.progress(name, true);
        }
        work.success = tr("Moved %n file(s) to trash", nullptr, done);
    });
}

void Vault::restore(const QStringList &trashIds)
{
    auto ids = trashIds;
    ids.removeDuplicates();
    if (ids.isEmpty()) {
        emit finished(false, tr("Choose at least one trash item."));
        return;
    }
    startWork(ids.size(), [ids](Work &work) {
        if (!work.begin(tr("Restore %n item(s)", nullptr, ids.size())))
            return;
        int done = 0;
        for (const auto &id : ids) {
            if (work.canceled->load()) {
                work.errors.append(tr("Operation canceled."));
                break;
            }
            const auto item = work.trash->item(id);
            const auto name = QFileInfo(item.originalPath).fileName();
            work.progress(name, false);
            QString error;
            const auto path = work.trash->restore(id, &error);
            if (path.isEmpty()) {
                work.errors.append(error);
            } else {
                work.changes.append({QString(), path});
                work.items.append(QVariantMap{{"id", id}, {"path", path}});
                work.record({JournalOp::Create, {}, path, id});
                ++done;
            }
            work.progress(name, true);
        }
        work.success = tr("Restored %n item(s)", nullptr, done);
    });
}

void Vault::exportStl(const QString &threeMfPath, bool trashSource)
{
    exportStlTo(threeMfPath, {}, trashSource);
}

void Vault::exportStlTo(const QString &threeMfPath, const QString &directory, bool trashSource)
{
    const auto path = cleanPath(threeMfPath);
    const QFileInfo source(path);
    const auto out = directory.isEmpty() ? source.absolutePath() : cleanPath(directory);
    if (!canModify(path) || !canModify(out)) {
        emit finished(false, tr("Path is outside writable folders: %1").arg(!canModify(path) ? path : out));
        return;
    }
    startWork(1, [path, out, trashSource, name = source.fileName()](Work &work) {
        if (!work.begin(tr("Exported %1").arg(name)))
            return;
        work.progress(name, false);
        if (work.exportFile(path, out, trashSource)) {
            work.success = tr("Exported %1").arg(name);
            if (work.reusedExports > 0)
                work.success += QStringLiteral(" · ") + tr("Reused %n verified STL(s)", nullptr, work.reusedExports);
        }
        work.progress(name, true);
    });
}

bool Vault::hasPendingPlateCopy(const QString &path)
{
    const QFileInfo file(path);
    if (file.suffix().compare("3mf", Qt::CaseInsensitive) == 0
        || plateCount().match(file.completeBaseName()).hasMatch())
        return false;
    MeshData source;
    bool loaded = false;
    for (const auto &sibling : file.dir().entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Name)) {
        const auto other = sibling.absoluteFilePath();
        if (path == other || !sameExtension(path, other) || !samePlateName(path, other))
            continue;
        if (!loaded) {
            source = MeshLoader::loadForShape(path);
            loaded = true;
            if (!source.ok())
                return false;
        }
        if (MeshLoader::sameShape(source, MeshLoader::loadForShape(other)))
            return true;
    }
    return false;
}

void Vault::applyRenames(const QVariantList &rows)
{
    QVector<QPair<QString, QString>> moves;
    QStringList sources;
    if (!m_library) {
        emit finished(false, tr("Could not start an undo batch."));
        return;
    }
    for (const auto &row : rows) {
        const auto item = row.toMap();
        const auto source = cleanPath(item.value("path").toString());
        const auto target = cleanPath(item.value("targetPath").toString());
        if (sources.contains(source))
            continue;
        sources.append(source);
        if (source == target || target.isEmpty())
            continue;
        if (!canModify(source) || !canModify(target) || !sameExtension(source, target)) {
            emit finished(false, tr("Cannot apply this rename: %1").arg(source));
            return;
        }
        moves.append({source, target});
    }
    const auto before = m_library->snapshotAiMetadata(sources);
    if (before.isEmpty() || before.size() != sources.size()) {
        emit finished(false, tr("Could not start an undo batch."));
        return;
    }
    startWork(moves.size(), [moves, rows, before](Work &work) {
        const auto label = moves.isEmpty() ? tr("AI: %n files tagged", nullptr, before.size())
                                          : tr("AI: %n files", nullptr, before.size());
        if (!work.begin(label, before))
            return;
        work.applyMetadata = rows;
        if (moves.isEmpty()) {
            work.success = tr("AI tags applied.");
            return;
        }
        int renamed = 0;
        for (const auto &[source, target] : moves) {
            if (work.canceled->load()) {
                work.errors.append(tr("Operation canceled."));
                break;
            }
            const auto name = QFileInfo(target).fileName();
            work.progress(name, false);
            if (Vault::hasPendingPlateCopy(source)) {
                work.errors.append(tr("Plate copy — collapse it in Cleanup first"));
                work.progress(name, true);
                continue;
            }
            // The review reserved this exact path. A newly occupied target must not change the approved name.
            if (work.move(source, target, true))
                ++renamed;
            work.progress(name, true);
        }
        work.success = tr("AI: %n files renamed or moved", nullptr, renamed);
    });
}

void Vault::undo()
{
    startWork(1, [](Work &work) {
        const auto batch = work.journal->lastUndoable();
        if (batch.id.isEmpty()) {
            work.errors.append(tr("Nothing to undo."));
            return;
        }
        QString error;
        work.progress(batch.label, false);
        work.changes = work.journal->undo(batch.id, *work.trash, work.roots, &error);
        if (!error.isEmpty()) {
            work.errors.append(error);
        } else if (!batch.aiBefore.isEmpty()) {
            work.undoMetadata = batch.aiBefore;
            work.aiUndoBatch = batch.id;
        }
        work.success = tr("Undid %1").arg(batch.label);
        for (qsizetype i = 0; i + 1 < work.changes.size(); i += 2)
            work.items.append(QVariantMap{{"from", work.changes.at(i)}, {"to", work.changes.at(i + 1)}});
        work.progress(batch.label, true);
    });
}

void Vault::purgeNow()
{
    purgeOlderThan(Trash::RetentionDays);
}

void Vault::purgeOlderThan(int days)
{
    if (days < 0) {
        emit finished(false, tr("Retention days must be nonnegative."));
        return;
    }
    startWork(1, [days](Work &work) {
        work.progress(tr("Purging expired trash"), false);
        const auto now = QDateTime::currentDateTimeUtc();
        const auto expected = work.trash->purge(days, now, true);
        const auto removed = work.trash->purge(days, now);
        work.items = trashRows(removed);
        if (removed.size() != expected.size())
            work.errors.append(tr("Some expired trash items could not be purged."));
        work.success = tr("Purged %n item(s)", nullptr, removed.size());
        work.progress(tr("Purging expired trash"), true);
    });
}

QVariantList Vault::purgeCandidates(int days) const
{
    Trash trash(m_dataDir, writableRoots(m_root, m_importDirs));
    return trashRows(trash.purge(days, QDateTime::currentDateTimeUtc(), true));
}

void Vault::buildPlan()
{
    if (busy() || planning() || (m_library && m_library->scanning()))
        return;
    m_planning = true;
    m_plan.clear();
    const auto entries = m_library ? m_library->entries() : QVector<LibraryEntry>();
    m_planWork.setFuture(QtConcurrent::run([entries, root = m_root, imports = m_importDirs, data = m_dataDir] {
        auto plan = makePlan(entries, root, imports);
        plan.removeIf([&](const auto &row) {
            return FileOps::isInside(row.path, {data})
                || (row.kind != "duplicate" && !row.target.isEmpty() && FileOps::isInside(row.target, {data}));
        });
        return plan;
    }));
    emit planChanged();
}

void Vault::setPlanSelected(int row, bool selected)
{
    if (!busy() && !planning() && row >= 0 && row < m_plan.size() && m_plan[row].selected != selected) {
        m_plan[row].selected = selected;
        emit planChanged();
    }
}

void Vault::setPlanKindSelected(const QString &kind, bool selected)
{
    if (busy() || planning())
        return;
    for (auto &item : m_plan) {
        if (item.kind == kind)
            item.selected = selected;
    }
    emit planChanged();
}

void Vault::applyPlan()
{
    QVector<PlanItem> selected;
    for (const auto &item : std::as_const(m_plan)) {
        if (item.selected)
            selected.append(item);
    }
    if (selected.isEmpty()) {
        emit finished(false, tr("Choose at least one cleanup change."));
        return;
    }
    QSet<QString> beingTrashed;
    for (const auto &row : std::as_const(selected)) {
        if (row.kind == "duplicate" || row.kind == "placeholder" || row.kind == "platecopy")
            beingTrashed.insert(row.path);
    }
    // The cleanup duplicate rule spans folders. Reuse existing indexed STLs that
    // the reviewed plan retains, including files it will organize later.
    QStringList retainedStls;
    if (m_library) {
        for (const auto &entry : m_library->entries()) {
            if (entry.ext.compare("stl", Qt::CaseInsensitive) == 0 && !beingTrashed.contains(entry.path)
                && canModify(entry.path))
                retainedStls.append(entry.path);
        }
    }
    std::sort(retainedStls.begin(), retainedStls.end());
    startWork(selected.size(), [selected, retainedStls](Work &work) {
        if (!work.begin(tr("Cleanup: %n change(s)", nullptr, selected.size())))
            return;

        struct Conversion {
            TrashItem source;
            QStringList outputs;
        };
        QHash<QString, Conversion> converted;
        QStringList batchFiles = retainedStls;
        QMap<QString, qint64> trashedPlateCopies;
        QSet<QString> discardedPlatePaths;
        QHash<QString, QString> renamedPlatePaths;
        const auto renamePlateKeepers = [&] {
            // Completed trashes remain undoable even if the user canceled the remaining rows.
            for (auto it = trashedPlateCopies.cbegin(); it != trashedPlateCopies.cend(); ++it) {
                const auto &keeper = it.key();
                auto count = representedCopies(keeper);
                addCopies(count, it.value());
                const auto target = FileOps::uniquePath(QFileInfo(keeper).absolutePath(), plateName(keeper, count));
                if (work.move(keeper, target))
                    renamedPlatePaths.insert(keeper, target);
            }
            trashedPlateCopies.clear();
        };
        int applied = 0;
        for (const auto &row : selected) {
            if (work.canceled->load()) {
                work.errors.append(tr("Operation canceled."));
                break;
            }
            const auto name = QFileInfo(row.path).fileName();
            work.progress(name, false);
            bool ok = false;
            if (row.kind == "export") {
                Conversion archived;
                ok = work.exportFile(row.path, row.target, true, &archived.source, &archived.outputs, &batchFiles);
                if (ok) {
                    batchFiles += archived.outputs;
                    batchFiles.removeDuplicates();
                    converted.insert(row.path, std::move(archived));
                }
            } else if (row.kind == "duplicate") {
                // The planned keeper can have been converted earlier in this same batch.
                const auto archived = converted.constFind(row.target);
                const bool wasConverted = archived != converted.cend();
                const auto keeper = wasConverted ? archived->source.storedPath : row.target;
                const bool outputPresent = !wasConverted || std::all_of(archived->outputs.cbegin(),
                    archived->outputs.cend(), [](const auto &output) { return safePath(output) && QFileInfo(output).isFile(); });
                if (outputPresent && safePath(keeper) && sameExtension(row.path, row.target)
                    && (identical(row.path, keeper)
                        || MeshLoader::sameShape(MeshLoader::loadForShape(row.path), MeshLoader::loadForShape(keeper))))
                    ok = !work.discard(row.path, "duplicate").id.isEmpty();
                else
                    work.errors.append(tr("Duplicate changed or its kept copy is missing: %1").arg(row.path));
            } else if (row.kind == "platecopy") {
                if (writable(row.path, work.roots) && writable(row.target, work.roots)
                    && sameExtension(row.path, row.target) && samePlateName(row.path, row.target)
                    && MeshLoader::sameShape(MeshLoader::loadForShape(row.target), MeshLoader::loadForShape(row.path))) {
                    ok = !work.discard(row.path, "platecopy").id.isEmpty();
                    if (ok) {
                        addCopies(trashedPlateCopies[row.target], representedCopies(row.path));
                        discardedPlatePaths.insert(row.path);
                    }
                } else {
                    work.errors.append(tr("Plate copy changed or its kept file is missing: %1").arg(row.path));
                }
            } else if (row.kind == "placeholder") {
                if (writable(row.path, work.roots) && placeholder(row.path))
                    ok = !work.discard(row.path, "placeholder").id.isEmpty();
                else
                    work.errors.append(tr("File is no longer a placeholder: %1").arg(row.path));
            } else if (row.kind == "move") {
                renamePlateKeepers();
                if (!discardedPlatePaths.contains(row.path)) {
                    const auto from = renamedPlatePaths.value(row.path, row.path);
                    const QFileInfo target(row.target);
                    const auto name = from == row.path ? target.fileName() : QFileInfo(from).fileName();
                    const auto destination = FileOps::uniquePath(target.absolutePath(), name);
                    ok = work.move(from, destination, true);
                }
            }
            if (ok)
                ++applied;
            work.progress(name, true);
        }
        renamePlateKeepers();
        work.success = tr("Applied %n cleanup change(s)", nullptr, applied);
        if (work.reusedExports > 0)
            work.success += QStringLiteral(" · ") + tr("Reused %n verified STL(s)", nullptr, work.reusedExports);
    });
}

void Vault::cancel()
{
    m_canceled.store(true);
}

static QString plannedDirectory(const LibraryEntry &entry, const QString &root, const QStringList &importDirs, int *priority)
{
    const QFileInfo file(entry.path);
    const auto import = importRoot(entry.path, importDirs);
    auto project = (import.isEmpty() || file.absolutePath() == import)
        ? file.completeBaseName() : file.dir().dirName();
    static const QRegularExpression suffix(QStringLiteral(R"((?:[_ -](?:stls|files)|-main)$)"),
                                          QRegularExpression::CaseInsensitiveOption);
    project = FileOps::decodeDownloadName(project);
    while (suffix.match(project).hasMatch())
        project.remove(suffix);
    project = folderName(project);
    if (project.isEmpty())
        project = folderName(FileOps::decodeDownloadName(file.completeBaseName()));
    if (project.isEmpty())
        project = QStringLiteral("Project");

    return QDir(root).filePath(targetCategory(entry, root, importDirs, priority) + u'/' + project);
}

QString Vault::targetDirFor(const LibraryEntry &entry, const QString &root, const QStringList &importDirs)
{
    int priority = 0;
    return plannedDirectory(entry, root, importDirs, &priority);
}

QVector<PlanItem> Vault::makePlan(const QVector<LibraryEntry> &entries, const QString &root,
                                  const QStringList &importDirs)
{
    const auto roots = writableRoots(root, importDirs);
    QHash<QString, const LibraryEntry *> byPath;
    QSet<QString> candidates;
    for (const auto &entry : entries) {
        byPath.insert(entry.path, &entry);
        if (!entry.duplicateOf.isEmpty()) {
            candidates.insert(entry.path);
            candidates.insert(entry.duplicateOf);
        }
    }
    const auto preferDuplicate = [&](const QString &a, const QString &b) {
        const bool aManaged = FileOps::isInside(a, {root}), bManaged = FileOps::isInside(b, {root});
        if (aManaged != bManaged)
            return aManaged;
        if (browserCopy(a) != browserCopy(b))
            return !browserCopy(a);
        const auto an = QFileInfo(a).fileName(), bn = QFileInfo(b).fileName();
        return an.size() != bn.size() ? an.size() < bn.size() : a < b;
    };

    QMap<QPair<QString, QByteArray>, QStringList> exactGroups;
    for (const auto &path : candidates) {
        const QFileInfo file(path);
        if (!byPath.contains(path) || !file.isFile() || !safePath(path))
            continue;
        const auto hash = digest(path);
        if (!hash.isEmpty())
            exactGroups[{file.suffix().toLower(), hash}].append(path);
    }
    QHash<QString, QString> duplicates;
    for (auto paths : std::as_const(exactGroups)) {
        std::sort(paths.begin(), paths.end(), preferDuplicate);
        for (qsizetype i = 1; i < paths.size(); ++i)
            duplicates.insert(paths.at(i), paths.first());
    }

    QVector<const LibraryEntry *> ordered;
    QMap<QPair<QString, QByteArray>, QStringList> shapeGroups;
    for (const auto &entry : entries) {
        ordered.append(&entry);
        const QFileInfo file(entry.path);
        if (!entry.shapeSignature.isEmpty() && !duplicates.contains(entry.path)
            && file.isFile() && safePath(entry.path))
            shapeGroups[{file.suffix().toLower(), entry.shapeSignature}].append(entry.path);
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto *a, const auto *b) { return a->path < b->path; });
    QVector<PlanItem> plateRows;
    for (auto paths : std::as_const(shapeGroups)) {
        std::sort(paths.begin(), paths.end(), preferDuplicate);
        while (paths.size() > 1) {
            auto keeper = paths.takeFirst();
            const auto mesh = MeshLoader::loadForShape(keeper);
            QStringList matching;
            for (auto it = paths.begin(); it != paths.end();) {
                if (MeshLoader::sameShape(mesh, MeshLoader::loadForShape(*it))) {
                    matching.append(*it);
                    it = paths.erase(it);
                } else {
                    ++it;
                }
            }
            if (matching.isEmpty())
                continue;
            const bool canGroupPlate = QFileInfo(keeper).suffix().compare("3mf", Qt::CaseInsensitive) != 0
                && writable(keeper, roots);
            const auto plateMember = [&](const QString &path) {
                return canGroupPlate && writable(path, roots) && samePlateName(keeper, path);
            };
            // Within a plate keep the lowest object number, independently of the duplicate ordering.
            if (canGroupPlate) {
                auto preferred = keeper;
                for (const auto &path : matching) {
                    if (plateMember(path) && preferPlateKeeper(path, preferred))
                        preferred = path;
                }
                if (preferred != keeper) {
                    matching[matching.indexOf(preferred)] = keeper;
                    keeper = preferred;
                }
            }
            QStringList platePaths;
            auto count = representedCopies(keeper);
            for (const auto &path : matching) {
                if (plateMember(path)) {
                    platePaths.append(path);
                    addCopies(count, representedCopies(path));
                } else {
                    duplicates.insert(path, keeper);
                }
            }
            std::sort(platePaths.begin(), platePaths.end(), preferPlateKeeper);
            for (const auto &path : platePaths) {
                plateRows.append({"platecopy", path, keeper, tr("Same part as %1 (plate copy)").arg(plateBase(keeper)),
                                  QFileInfo(path).size(), false, plateName(keeper, count), keeper});
            }
        }
    }
    // An exact copy may originally have pointed at a file now superseded by a shape match.
    for (auto &target : duplicates) {
        while (duplicates.contains(target))
            target = duplicates.value(target);
    }

    QHash<QString, QString> projectDirs;
    QHash<QString, int> projectPriorities;
    for (const auto *entry : std::as_const(ordered)) {
        const auto &path = entry->path;
        if (!writable(path, roots) || FileOps::isInside(path, {root}) || !QFileInfo(path).isFile())
            continue;
        const auto key = importProjectKey(path, importDirs);
        int priority = 0;
        const auto directory = plannedDirectory(*entry, root, importDirs, &priority);
        if (priority > projectPriorities.value(key, -1)) {
            projectDirs.insert(key, directory);
            projectPriorities.insert(key, priority);
        }
    }
    QSet<QString> reservedDestinations;
    QVector<PlanItem> exports, duplicateRows, placeholders, moves;
    for (const auto *entry : std::as_const(ordered)) {
        const auto &path = entry->path;
        const QFileInfo file(path);
        if (!writable(path, roots) || !file.isFile())
            continue;
        const auto duplicate = duplicates.value(path);
        if (!duplicate.isEmpty()) {
            duplicateRows.append({"duplicate", path, duplicate, tr("Same part as %1").arg(QFileInfo(duplicate).fileName()), file.size()});
            continue;
        }
        if (placeholder(path, entry)) {
            placeholders.append({"placeholder", path, {}, tr("Unreadable or MakerWorld placeholder"), file.size()});
            continue;
        }

        const bool managed = FileOps::isInside(path, {root});
        QString directory = file.absolutePath();
        if (!managed)
            directory = projectDirs.value(importProjectKey(path, importDirs));
        if (!writable(directory, roots))
            continue;
        if (file.suffix().compare("3mf", Qt::CaseInsensitive) == 0) {
            exports.append({"export", path, directory, tr("Convert to verified STL"), file.size()});
        } else if (!managed) {
            const auto target = reserveDestination(directory, moveName(file), reservedDestinations);
            moves.append({"move", path, target, tr("Organize into the managed library"), file.size()});
        }
    }
    exports += duplicateRows;
    exports += plateRows;
    exports += placeholders;
    exports += moves;
    return exports;
}
