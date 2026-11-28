#include "journal.h"
#include "fileops.h"
#include "trash.h"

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
    return QCoreApplication::translate("Journal", text);
}

} // namespace

Journal::Journal(const QString &dataDir)
    : m_dataDir(dataDir.isEmpty() ? QDir::homePath() + "/.local/share/meshvault" : dataDir)
{
    load();
}

QString Journal::begin(const QString &label, const QVariantList &aiBefore)
{
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto previous = m_batches;
    m_batches.prepend({id, label, QDateTime::currentDateTimeUtc(), {}, false, aiBefore});
    if (m_batches.size() > 200)
        m_batches.removeLast();
    if (!save()) {
        m_batches = previous;
        return {};
    }
    return id;
}

void Journal::record(const QString &batchId, const JournalOp &op)
{
    record(batchId, op, nullptr);
}

bool Journal::record(const QString &batchId, const JournalOp &op, QString *error)
{
    for (auto &batch : m_batches) {
        if (batch.id == batchId && !batch.undone) {
            batch.ops.append(op);
            if (save(error))
                return true;
            batch.ops.removeLast();
            return false;
        }
    }
    if (error)
        *error = tr("Undo batch was not found.");
    return false;
}

void Journal::commit(const QString &batchId)
{
    const auto batch = std::find_if(m_batches.begin(), m_batches.end(), [&](const auto &item) {
        return item.id == batchId && item.ops.isEmpty() && item.aiBefore.isEmpty() && !item.undone;
    });
    if (batch != m_batches.end()) {
        m_batches.erase(batch);
        save();
    }
}

QStringList Journal::undo(const QString &batchId, Trash &trash, const QStringList &allowedRoots, QString *error)
{
    if (error)
        error->clear();
    QStringList moves;
    const auto batch = std::find_if(m_batches.begin(), m_batches.end(), [&](const auto &item) {
        return item.id == batchId && !item.undone && (!item.ops.isEmpty() || !item.aiBefore.isEmpty());
    });
    if (batch == m_batches.end()) {
        if (error)
            *error = tr("Undo batch was not found.");
        return moves;
    }

    while (!batch->ops.isEmpty()) {
        const auto op = batch->ops.constLast();
        if (op.kind == JournalOp::Move) {
            if (!FileOps::isInside(op.to, allowedRoots) || !FileOps::isInside(op.from, allowedRoots)) {
                if (error)
                    *error = tr("Cannot undo a move outside writable folders.");
                break;
            }
            if (!FileOps::move(op.to, op.from, allowedRoots, error))
                break;
            moves.append({op.to, op.from});
            FileOps::pruneEmptyDirs(QFileInfo(op.to).absolutePath(), allowedRoots);
        } else if (op.kind == JournalOp::Trash) {
            const auto path = trash.restore(op.trashId, error);
            if (path.isEmpty())
                break;
            moves.append({QString(), path});
        } else {
            const auto item = trash.trash(op.to, QStringLiteral("undo"), batchId, error);
            if (item.id.isEmpty())
                break;
            if (!op.trashId.isEmpty()) {
                // A prior trash batch can now undo against the replacement trash item.
                for (auto &older : m_batches) {
                    for (auto &prior : older.ops) {
                        if (prior.kind == JournalOp::Trash && prior.trashId == op.trashId)
                            prior.trashId = item.id;
                    }
                }
            }
            moves.append({op.to, QString()});
            FileOps::pruneEmptyDirs(QFileInfo(op.to).absolutePath(), allowedRoots);
        }

        // Saving after each reversal makes partial undo resumable without repeating a rename or restore.
        batch->ops.removeLast();
        batch->undone = batch->ops.isEmpty() && batch->aiBefore.isEmpty();
        if (!save(error))
            break;
    }
    return moves;
}

bool Journal::finishAiUndo(const QString &batchId, QString *error)
{
    for (auto &batch : m_batches) {
        if (batch.id != batchId || !batch.ops.isEmpty() || batch.aiBefore.isEmpty())
            continue;
        const auto before = batch.aiBefore;
        batch.aiBefore.clear();
        batch.undone = true;
        if (save(error))
            return true;
        batch.aiBefore = before;
        batch.undone = false;
        return false;
    }
    if (error)
        *error = tr("Undo batch was not found.");
    return false;
}

JournalBatch Journal::lastUndoable() const
{
    for (const auto &batch : m_batches) {
        if (!batch.undone && (!batch.ops.isEmpty() || !batch.aiBefore.isEmpty()))
            return batch;
    }
    return {};
}

void Journal::load()
{
    QFile file(QDir(m_dataDir).filePath("journal.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        if (m_batches.size() >= 200)
            break;
        const auto row = value.toObject();
        JournalBatch batch{row.value("id").toString(), row.value("label").toString(),
                           QDateTime::fromString(row.value("at").toString(), Qt::ISODateWithMs),
                           {}, row.value("undone").toBool(), row.value("aiBefore").toArray().toVariantList()};
        if (batch.id.isEmpty())
            continue;
        for (const auto &opValue : row.value("ops").toArray()) {
            const auto op = opValue.toObject();
            const int kind = op.value("kind").toInt(-1);
            if (kind >= JournalOp::Move && kind <= JournalOp::Create)
                batch.ops.append({JournalOp::Kind(kind), op.value("from").toString(),
                                  op.value("to").toString(), op.value("trashId").toString()});
        }
        if (!batch.ops.isEmpty() || !batch.aiBefore.isEmpty() || batch.undone)
            m_batches.append(batch);
    }
}

bool Journal::save(QString *error) const
{
    QJsonArray rows;
    for (const auto &batch : m_batches) {
        QJsonArray ops;
        for (const auto &op : batch.ops) {
            ops.append(QJsonObject{{"kind", op.kind}, {"from", op.from}, {"to", op.to}, {"trashId", op.trashId}});
        }
        rows.append(QJsonObject{{"id", batch.id}, {"label", batch.label}, {"at", batch.at.toString(Qt::ISODateWithMs)},
                                {"ops", ops}, {"undone", batch.undone}, {"aiBefore", QJsonArray::fromVariantList(batch.aiBefore)}});
    }
    return FileOps::writeAtomic(QDir(m_dataDir).filePath("journal.json"), QJsonDocument(rows).toJson(), error);
}
