// Stub — codex implements (phase 2).
#include "trash.h"
Trash::Trash(const QString &dataDir, const QStringList &roots) : m_dataDir(dataDir), m_roots(roots) {}
TrashItem Trash::trash(const QString &, const QString &, const QString &, QString *error) { if (error) *error = "not implemented"; return {}; }
QString Trash::restore(const QString &, QString *error) { if (error) *error = "not implemented"; return {}; }
QVector<TrashItem> Trash::purge(int, const QDateTime &, bool) { return {}; }
TrashItem Trash::item(const QString &) const { return {}; }
QString Trash::storeDir() const { return m_dataDir + "/trash"; }
qint64 Trash::totalSize() const { return 0; }
void Trash::load() {}
bool Trash::save(QString *) const { return true; }
