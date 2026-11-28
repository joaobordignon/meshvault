#pragma once

// 3MF → STL: one binary STL per build item/object, with the 3MF's build
// and component transforms applied (so parts keep their plate position and
// orientation, which is what Blender and Layerling expect). Owned by codex
// (phase 2).

#include <QString>
#include <QStringList>

struct ExportResult {
    QStringList files;        // written STL paths
    qint64 sourceTriangles = 0, exportedTriangles = 0;
    double sourceVolumeMm3 = 0, exportedVolumeMm3 = 0;
    bool verified = false;    // re-read from disk and totals match
    QString error;            // empty on success
    QStringList reusedFiles;  // existing STL paths verified against the staged payloads
};

namespace Exporter {

// Writes "<outDir>/<3mf base name> - <object name>.stl" for each object
// (just "<base>.stl" when there's one), names made filesystem-safe and
// unique with FileOps::uniquePath. Writes atomically. Then re-reads every
// written STL with MeshLoader::stats and sets verified when the triangle
// counts are equal and total volume is within 0.5% of the source. On
// failure, removes the files it wrote in this call.
ExportResult exportStl(const QString &threeMfPath, const QString &outDir);
// Cleanup can reuse an STL already in outDir or published earlier in the batch.
ExportResult exportStlReusing(const QString &threeMfPath, const QString &outDir, const QStringList &batchFiles);

// Writes one binary STL from unindexed positions (9 floats/triangle).
bool writeBinaryStl(const QString &path, const QVector<float> &positions,
                    const QString &header, QString *error = nullptr);

}
