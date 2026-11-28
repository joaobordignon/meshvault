#pragma once

// Undo log for every change MeshVault makes on disk. Each user action
// (rename, trash, a whole cleanup plan, a 3MF export) is one batch of ops,
// persisted to <dataDir>/journal.json before and after it runs, so undo
// works across restarts. Owned by codex (phase 2).

#include <QDateTime>
#include <QString>
#include <QVector>
#include <QVariantList>

struct JournalOp {
    enum Kind { Move, Trash, Create };
    Kind kind = Move;
    QString from;        // Move: old path. Trash: original path.
    QString to;          // Move: new path. Create: the created file.
    QString trashId;     // Trash: the TrashItem id.
};

struct JournalBatch {
    QString id;          // unique
    QString label;       // shown in the UI: "Renamed foo.stl", "Cleanup: 42 changes"
    QDateTime at;        // UTC
    QVector<JournalOp> ops;
    bool undone = false;
    QVariantList aiBefore;
};

class Trash;

class Journal {
public:
    explicit Journal(const QString &dataDir = {});

    // Starts a batch and returns its id; ops are appended with record()
    // as they succeed, so a crash mid-batch leaves an accurate record.
    QString begin(const QString &label, const QVariantList &aiBefore = {});
    bool finishAiUndo(const QString &batchId, QString *error);
    void record(const QString &batchId, const JournalOp &op);
    bool record(const QString &batchId, const JournalOp &op, QString *error);
    void commit(const QString &batchId);   // drops it if it has no ops

    // Reverses a batch in reverse op order: Move → move back, Trash →
    // Trash::restore, Create → move the created file to the trash (never
    // deleted). Stops at the first op that can't be reversed and reports
    // it in *error; reversed ops are kept reversed. Returns paths whose
    // location changed ({old, new} pairs flattened) so the library can
    // follow them.
    QStringList undo(const QString &batchId, Trash &trash, const QStringList &allowedRoots,
                     QString *error = nullptr);

    QVector<JournalBatch> batches() const { return m_batches; }   // newest first
    JournalBatch lastUndoable() const;   // id empty if none

private:
    void load();
    bool save(QString *error = nullptr) const;
    QString m_dataDir;
    QVector<JournalBatch> m_batches;     // capped at 200, oldest dropped
};
