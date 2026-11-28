// Stub — codex implements (phase 2).
#include "fileops.h"
namespace FileOps {
bool isInside(const QString &, const QStringList &) { return false; }
QString uniquePath(const QString &dir, const QString &fileName) { return dir + "/" + fileName; }
bool move(const QString &, const QString &, const QStringList &, QString *error) { if (error) *error = "not implemented"; return false; }
bool writeAtomic(const QString &, const QByteArray &, QString *error) { if (error) *error = "not implemented"; return false; }
void pruneEmptyDirs(const QString &, const QStringList &) {}
}
