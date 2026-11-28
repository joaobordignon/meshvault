#pragma once

// Reads mesh files from disk into flat triangle soup. Owned by the mesh
// worker (codex). Pure C++/QtCore+QtGui, no QML, so it is unit-tested directly
// and usable from the CLI and the library scanner on worker threads.

#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <QVector3D>

struct MeshStats {
    qint64 triangles = 0;
    QVector3D bboxMin, bboxMax;   // millimetres, as stored in the file
    double volumeMm3 = 0;         // signed-tetrahedron sum, absolute value
    bool manifold = false;        // every edge shared by exactly two triangles
    QString error;                // empty on success, human readable otherwise

    bool ok() const { return error.isEmpty(); }
    QVector3D size() const { return bboxMax - bboxMin; }
};

struct MeshData {
    // Unindexed: 9 floats (3 vertices) per triangle, with one flat face
    // normal repeated for each of its 3 vertices.
    QVector<float> positions;
    QVector<float> normals;
    MeshStats stats;

    bool ok() const { return stats.ok(); }
};

namespace MeshLoader {

// Lowercase extensions without the dot: "stl", "3mf", "obj".
QStringList extensions();
bool isSupported(const QString &path);

// Full load for viewing. Applies 3MF build-item and component transforms.
MeshData load(const QString &path);

// Stats only, for the scanner; may skip building normals. Must never crash
// on truncated or hostile files, and must cap memory (reject > 2 GiB files
// or > 50M triangles with an error).
MeshStats stats(const QString &path);
MeshStats statsWithShape(const QString &path, QByteArray &signature, MeshData *geometry = nullptr);
MeshData loadForShape(const QString &path);

// v2 phase 2 (codex): a 3MF's build items as separate meshes, transforms
// applied, for the STL exporter. `name` is the object's name attribute or
// "Object <id>". Other formats return one part named after the file.
struct NamedMesh { QString name; MeshData mesh; };

// v2 phase 2.1 (codex): "is this the same part?" for plate copies.
// shapeSignature: cheap, rotation- and translation-invariant, but
// handedness-aware key (triangle count + PCA extents + volume, coarsely
// rounded) used to find candidates; empty for unreadable meshes.
// sameShape: the real check. Aligns both meshes to their right-handed
// PCA frames (trying the 4 proper sign flips, never a reflection), then
// requires every vertex of each to be within tolMm of the other's surface
// vertices (nearest-vertex, grid-bucketed). Mirror pairs (left/right
// eyes, horns) must return false unless the part itself is symmetric.
QByteArray shapeSignature(const MeshData &mesh);
bool sameShape(const MeshData &a, const MeshData &b, double tolMm = 0.05);
QVariantMap threeMfMetadata(const QString &path);
QVector<NamedMesh> loadParts(const QString &path, QString *error = nullptr);

}
