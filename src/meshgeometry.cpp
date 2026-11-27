#include "meshgeometry.h"
// STUB — codex implements.
MeshGeometry::MeshGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}
void MeshGeometry::setSource(const QString &s) { if (s == m_source) return; m_source = s; emit sourceChanged(); }
void MeshGeometry::setWireframe(bool on) { if (on == m_wireframe) return; m_wireframe = on; emit wireframeChanged(); }
void MeshGeometry::rebuild() {}
