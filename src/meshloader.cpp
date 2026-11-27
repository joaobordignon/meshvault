#include "meshloader.h"
#include <QFileInfo>
// STUB — codex implements.
QStringList MeshLoader::extensions() { return {"stl", "3mf", "obj"}; }
bool MeshLoader::isSupported(const QString &path) { return extensions().contains(QFileInfo(path).suffix().toLower()); }
MeshData MeshLoader::load(const QString &) { MeshData d; d.stats.error = "not implemented"; return d; }
MeshStats MeshLoader::stats(const QString &) { MeshStats s; s.error = "not implemented"; return s; }
