#include "trash.h"
#include "fileops.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

#include <algorithm>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Trash", text);
}

bool validId(const QString &id)
{
    return !id.isEmpty() && id != "." && id != ".."
        && !id.contains('/') && !id.contains('\\') && !id.contains(QChar::Null);
}

bool storedSafely(const QString &store, const TrashItem &item)
{
    if (!validId(item.id) || !QDir::isAbsolutePath(item.originalPath))
        return false;
    const QFileInfo file(item.storedPath);
    return file.absoluteFilePath() == QDir(store).filePath(item.id + '/' + QFileInfo(item.originalPath).fileName())
        && file.isFile() && file.canonicalFilePath() == file.absoluteFilePath();
}

} // namespace

Trash::Trash(const QString &dataDir, const QStringList &roots)
    : m_dataDir(QDir(dataDir.isEmpty() ? QDir::homePath() + "/.local/share/meshvault" : dataDir).absolutePath()),
      m_roots(roots)
{
    load();
}

TrashItem Trash::trash(const QString &path, const QString &reason, const QString &batchId, QString *error)
{
    if (error)
        error->clear();
    const QFileInfo source(path);
    const auto original = QDir::cleanPath(source.absoluteFilePath());
    if (!source.isFile() || !FileOps::isInside(original, m_roots) || FileOps::isInside(original, {storeDir()})) {
        if (error)
            *error = tr("Cannot trash this path: %1").arg(path);
        return {};
    }
    const auto now = QDateTime::currentDateTimeUtc();
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto stored = QDir(storeDir()).filePath(id + '/' + source.fileName());
    const TrashItem item{id, original, stored, now, source.size(), reason, batchId};

    // Persist the destination before relocating the file so it stays discoverable after an interruption.
    m_items.prepend(item);
    if (!save(error)) {
        m_items.removeFirst();
        return {};
    }
    if (!FileOps::move(original, stored, m_roots + QStringList{storeDir()}, error)) {
        m_items.removeFirst();
        save();
        QDir().rmdir(QFileInfo(stored).absolutePath());
        return {};
    }
    return item;
}

QString Trash::restore(const QString &id, QString *error)
{
    if (error)
        error->clear();
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        const auto current = m_items.at(i);
        if (current.id != id)
            continue;
        if (!storedSafely(storeDir(), current) || !FileOps::isInside(current.originalPath, m_roots)
            || FileOps::isInside(current.originalPath, {storeDir()}))
            break;

        const QFileInfo original(current.originalPath);
        const auto target = FileOps::uniquePath(original.absolutePath(), original.fileName());
        if (!FileOps::move(current.storedPath, target, m_roots + QStringList{storeDir()}, error))
            return {};
        m_items.removeAt(i);
        if (!save(error)) {
            // Put the file back under the recorded name if the updated index cannot be persisted.
            if (FileOps::move(target, current.storedPath, m_roots + QStringList{storeDir()})) {
                m_items.insert(i, current);
                return {};
            }
            // The restored copy survives even if rolling back also failed.
            return target;
        }
        QDir().rmdir(QFileInfo(current.storedPath).absolutePath());
        return target;
    }
    if (error)
        *error = tr("Cannot restore trash item: %1").arg(id);
    return {};
}

QVector<TrashItem> Trash::purge(int days, const QDateTime &now, bool dryRun)
{
    QVector<TrashItem> removed;
    if (days < 0 || !now.isValid())
        return removed;
    const auto cutoff = now.toUTC().addDays(-days);
    for (qsizetype i = 0; i < m_items.size();) {
        const auto current = m_items.at(i);
        if (!current.trashedAt.isValid() || current.trashedAt >= cutoff || !storedSafely(storeDir(), current)) {
            ++i;
            continue;
        }
        if (dryRun) {
            removed.append(current);
            ++i;
        } else if (QFile::remove(current.storedPath)) {
            removed.append(current);
            m_items.removeAt(i);
            QDir().rmdir(QFileInfo(current.storedPath).absolutePath());
        } else {
            ++i;
        }
    }
    if (!dryRun && !removed.isEmpty())
        save();
    return removed;
}

TrashItem Trash::item(const QString &id) const
{
    for (const auto &item : m_items) {
        if (item.id == id)
            return item;
    }
    return {};
}

QString Trash::storeDir() const
{
    return QDir(m_dataDir).filePath("trash");
}

qint64 Trash::totalSize() const
{
    qint64 total = 0;
    for (const auto &item : m_items)
        total += item.size;
    return total;
}

void Trash::load()
{
    QFile file(QDir(m_dataDir).filePath("trash.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        const auto obj = value.toObject();
        const TrashItem item{obj.value("id").toString(), obj.value("originalPath").toString(),
                             obj.value("storedPath").toString(),
                             QDateTime::fromString(obj.value("trashedAt").toString(), Qt::ISODateWithMs).toUTC(),
                             obj.value("size").toInteger(), obj.value("reason").toString(),
                             obj.value("batchId").toString()};
        if (storedSafely(storeDir(), item))
            m_items.append(item);
    }
    std::stable_sort(m_items.begin(), m_items.end(), [](const auto &a, const auto &b) {
        return a.trashedAt > b.trashedAt;
    });
}

bool Trash::save(QString *error) const
{
    QJsonArray rows;
    for (const auto &item : m_items) {
        rows.append(QJsonObject{{"id", item.id}, {"originalPath", item.originalPath},
                                {"storedPath", item.storedPath}, {"trashedAt", item.trashedAt.toString(Qt::ISODateWithMs)},
                                {"size", item.size}, {"reason", item.reason}, {"batchId", item.batchId}});
    }
    return FileOps::writeAtomic(QDir(m_dataDir).filePath("trash.json"), QJsonDocument(rows).toJson(), error);
}
