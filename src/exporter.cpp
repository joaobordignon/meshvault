#include "exporter.h"
#include "fileops.h"
#include "meshloader.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <unistd.h>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Exporter", text);
}

QString safeName(QString name)
{
    static const QRegularExpression invalid(QStringLiteral(R"([/\\:*?"<>|\x00-\x1f])"));
    name.replace(invalid, QStringLiteral("-"));
    name = name.trimmed().left(120);
    // Limit UTF-8 bytes too, since Linux filenames are limited in bytes.
    while (name.toUtf8().size() > 120)
        name.chop(name.back().isLowSurrogate() ? 2 : 1);
    return name.isEmpty() || name == "." || name == ".." ? tr("Object") : name;
}

bool safeDirectory(const QString &path)
{
    QString directory = path;
    for (;;) {
        const QFileInfo item(directory);
        if (item.isSymLink() || (item.exists() && !item.isDir()))
            return false;
        const auto parent = item.absolutePath();
        if (parent == directory)
            return true;
        directory = parent;
    }
}

QByteArray stlPayloadHash(const QString &path)
{
    // The binary header contains the source name. The count and all triangle records must match.
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 84 || !file.seek(80) || !hash.addData(&file))
        return {};
    return hash.result();
}

qint64 binaryTriangleCount(const QFileInfo &info)
{
    QFile file(info.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly) || !file.seek(80))
        return -1;
    const auto countBytes = file.read(4);
    if (countBytes.size() != 4)
        return -1;
    const qint64 count = qFromLittleEndian<quint32>(countBytes.constData());
    return 84 + 50 * count == info.size() ? count : -1;
}

void addReuseCandidate(QMultiHash<qint64, QString> &candidates, const QString &path)
{
    const QFileInfo file(path);
    if (file.isFile() && !file.isSymLink() && safeDirectory(file.absolutePath())
        && file.suffix().compare("stl", Qt::CaseInsensitive) == 0)
        candidates.insert(file.size(), file.absoluteFilePath());
}

} // namespace

bool Exporter::writeBinaryStl(const QString &path, const QVector<float> &positions,
                              const QString &header, QString *error)
{
    if (error)
        error->clear();
    const qint64 count = positions.size() / 9;
    if (positions.isEmpty() || positions.size() % 9 || count > std::numeric_limits<quint32>::max()) {
        if (error)
            *error = tr("Invalid triangle data for %1").arg(path);
        return false;
    }
    const QFileInfo existing(path);
    if (existing.exists() || existing.isSymLink()) {
        if (error)
            *error = tr("Destination already exists: %1").arg(path);
        return false;
    }
    const auto parent = QFileInfo(path).absolutePath();
    if (!safeDirectory(parent)) {
        if (error)
            *error = tr("Could not write STL: %1").arg(path);
        return false;
    }
    const QTemporaryDir staging(QDir(parent).filePath(".meshvault-stl-XXXXXX"));
    const auto staged = QDir(staging.path()).filePath("mesh.part");
    QFile file(staged);
    if (!staging.isValid() || !FileOps::openNewFile(file)) {
        if (error)
            *error = tr("Could not write STL: %1").arg(path);
        return false;
    }

    QDataStream bytes(&file);
    bytes.setByteOrder(QDataStream::LittleEndian);
    bytes.setFloatingPointPrecision(QDataStream::SinglePrecision);
    const auto title = header.toUtf8().leftJustified(80, '\0', true);
    bytes.writeRawData(title.constData(), title.size());
    bytes << quint32(count);
    for (qsizetype i = 0; i < positions.size(); i += 9) {
        const float *p = positions.constData() + i;
        for (int axis = 0; axis < 9; ++axis) {
            if (!std::isfinite(p[axis])) {
                if (error)
                    *error = tr("Invalid triangle data for %1").arg(path);
                return false;
            }
        }
        const double ux = double(p[3]) - p[0], uy = double(p[4]) - p[1], uz = double(p[5]) - p[2];
        const double vx = double(p[6]) - p[0], vy = double(p[7]) - p[1], vz = double(p[8]) - p[2];
        const double x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx;
        const double length = std::hypot(x, y, z);
        const double divisor = length > 0 ? length : 1;
        bytes << float(x / divisor) << float(y / divisor) << float(z / divisor);
        for (int axis = 0; axis < 9; ++axis)
            bytes << p[axis];
        bytes << quint16(0);
    }
    if (bytes.status() != QDataStream::Ok || !file.flush() || ::fsync(file.handle()) != 0) {
        if (error)
            *error = tr("Could not write STL: %1").arg(path);
        return false;
    }
    file.close();
    return FileOps::move(staged, path, {parent}, error);
}

static ExportResult exportParts(const QString &threeMfPath, const QString &outDir, const QStringList *batchFiles)
{
    ExportResult result;
    const QFileInfo source(threeMfPath);
    if (source.suffix().compare("3mf", Qt::CaseInsensitive) != 0) {
        result.error = tr("Choose a 3MF file to export.");
        return result;
    }
    const auto parts = MeshLoader::loadParts(threeMfPath, &result.error);
    if (parts.isEmpty())
        return result;

    struct PartGroup { qsizetype first; int count; };
    QVector<PartGroup> groups;
    QHash<QByteArray, QVector<qsizetype>> bySignature;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const auto &mesh = parts.at(i).mesh;
        result.sourceTriangles += mesh.stats.triangles;
        result.sourceVolumeMm3 += mesh.stats.volumeMm3;
        auto &candidates = bySignature[MeshLoader::shapeSignature(mesh)];
        const auto same = std::find_if(candidates.cbegin(), candidates.cend(), [&](qsizetype group) {
            return MeshLoader::sameShape(parts.at(groups.at(group).first).mesh, mesh);
        });
        if (same != candidates.cend()) {
            ++groups[*same].count;
        } else {
            candidates.append(groups.size());
            groups.append({i, 1});
        }
    }

    const auto directory = QDir(outDir).absolutePath();
    if (!safeDirectory(directory) || !QDir().mkpath(directory)) {
        result.error = tr("Cannot use the export directory: %1").arg(directory);
        return result;
    }
    // Verify every staged STL before publishing any of them.
    QTemporaryDir staging(QDir(directory).filePath(".meshvault-export-XXXXXX"));
    if (!staging.isValid()) {
        result.error = tr("Cannot use the export directory: %1").arg(directory);
        return result;
    }

    auto localFiles = QDir(directory).entryInfoList(QStringList{"*.stl"}, QDir::Files | QDir::NoSymLinks,
                                                    QDir::Name | QDir::IgnoreCase);
    if (batchFiles) {
        for (const auto &file : *batchFiles)
            if (!localFiles.contains(QFileInfo(file)) && safeDirectory(QFileInfo(file).absolutePath()))
                localFiles.append(QFileInfo(file));
    }
    QHash<QString, QPair<QByteArray, MeshStats>> localShapes;
    QHash<QString, qint64> binaryCounts;
    QList<QPair<QString, QString>> staged;
    const auto outputName = [](const QString &name) {
        return safeName(FileOps::decodeDownloadName(name));
    };
    const auto base = outputName(source.completeBaseName());
    qint64 weightedTriangles = 0;
    for (const auto &group : std::as_const(groups)) {
        const auto &part = parts.at(group.first);
        const auto name = outputName(part.name);
        auto stem = groups.size() == 1 || name.compare(base, Qt::CaseInsensitive) == 0
            ? base : base + QStringLiteral(" - ") + name;
        if (group.count > 1)
            stem += QStringLiteral(" x%1").arg(group.count);
        const auto fileName = stem + QStringLiteral(".stl");
        const auto signature = MeshLoader::shapeSignature(part.mesh);
        bool reused = false;
        for (const auto &file : localFiles) {
            if (!file.isFile() || file.isSymLink())
                continue;
            const auto absolute = file.absoluteFilePath();
            if (!binaryCounts.contains(absolute))
                binaryCounts.insert(absolute, binaryTriangleCount(file));
            const auto count = binaryCounts.value(absolute);
            if (count >= 0 && count != part.mesh.stats.triangles)
                continue;
            auto known = localShapes.constFind(absolute);
            MeshData geometry;
            if (known == localShapes.cend()) {
                QByteArray key;
                const auto stats = MeshLoader::statsWithShape(absolute, key, &geometry);
                known = localShapes.insert(absolute, {key, stats});
            }
            if (signature.isEmpty() || known->first != signature)
                continue;
            if (geometry.positions.isEmpty())
                geometry = MeshLoader::loadForShape(absolute);
            if (MeshLoader::sameShape(part.mesh, geometry)) {
                weightedTriangles += known->second.triangles * group.count;
                result.exportedTriangles += known->second.triangles;
                result.exportedVolumeMm3 += known->second.volumeMm3;
                result.reusedFiles.append(absolute);
                reused = true;
                break;
            }
        }
        if (reused)
            continue;
        const auto path = FileOps::uniquePath(staging.path(), fileName, true);
        if (!Exporter::writeBinaryStl(path, part.mesh.positions, QStringLiteral("MeshVault export of %1").arg(part.name),
                            &result.error))
            return result;
        const auto stats = MeshLoader::stats(path);
        const auto &original = part.mesh.stats;
        weightedTriangles += stats.triangles * group.count;
        result.exportedTriangles += stats.triangles;
        result.exportedVolumeMm3 += stats.volumeMm3;
        if (!stats.ok() || stats.triangles != original.triangles
            || std::abs(stats.volumeMm3 - original.volumeMm3) > original.volumeMm3 * 0.005) {
            result.error = tr("STL verification failed: %1").arg(QFileInfo(path).fileName());
            return result;
        }
        staged.append({path, fileName});
    }

    if (weightedTriangles != result.sourceTriangles) {
        result.error = tr("STL verification failed: %1").arg(source.fileName());
        return result;
    }

    QMultiHash<qint64, QString> candidates;
    if (batchFiles) {
        for (const auto &file : QDir(directory).entryInfoList(QDir::Files | QDir::NoSymLinks))
            addReuseCandidate(candidates, file.absoluteFilePath());
        for (const auto &path : *batchFiles)
            addReuseCandidate(candidates, path);
    }

    for (const auto &[path, fileName] : staged) {
        if (batchFiles) {
            QStringList sameSize = candidates.values(QFileInfo(path).size());
            sameSize.removeDuplicates();
            std::sort(sameSize.begin(), sameSize.end());
            if (!sameSize.isEmpty()) {
                const auto expected = stlPayloadHash(path);
                const auto match = std::find_if(sameSize.cbegin(), sameSize.cend(), [&](const auto &file) {
                    const QFileInfo info(file);
                    return !expected.isEmpty() && info.isFile() && !info.isSymLink()
                        && safeDirectory(info.absolutePath()) && stlPayloadHash(file) == expected;
                });
                if (match != sameSize.cend()) {
                    result.reusedFiles.append(*match);
                    continue;
                }
            }
        }
        const auto target = FileOps::uniquePath(directory, fileName, true);
        if (!FileOps::move(path, target, {directory}, &result.error)) {
            // Roll back only files created by this export, leaving any pre-existing files intact.
            QStringList unrecovered;
            for (const auto &published : std::as_const(result.files)) {
                const auto rollback = FileOps::uniquePath(staging.path(), QFileInfo(published).fileName());
                if (!FileOps::move(published, rollback, {directory}))
                    unrecovered.append(published);
            }
            result.files = unrecovered;
            return result;
        }
        result.files.append(target);
        if (batchFiles)
            addReuseCandidate(candidates, target);
    }
    result.verified = true;
    return result;
}


ExportResult Exporter::exportStl(const QString &threeMfPath, const QString &outDir)
{
    return exportParts(threeMfPath, outDir, nullptr);
}

ExportResult Exporter::exportStlReusing(const QString &threeMfPath, const QString &outDir, const QStringList &batchFiles)
{
    return exportParts(threeMfPath, outDir, &batchFiles);
}
