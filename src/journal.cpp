// Stub — codex implements (phase 2).
#include "journal.h"
Journal::Journal(const QString &dataDir) : m_dataDir(dataDir) {}
QString Journal::begin(const QString &) { return {}; }
void Journal::record(const QString &, const JournalOp &) {}
void Journal::commit(const QString &) {}
QStringList Journal::undo(const QString &, Trash &, const QStringList &, QString *error) { if (error) *error = "not implemented"; return {}; }
JournalBatch Journal::lastUndoable() const { return {}; }
void Journal::load() {}
void Journal::save() const {}
