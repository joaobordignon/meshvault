#include "meshloader.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QVariantMap>
#include <QXmlStreamReader>
#include <QtEndian>
#if __has_include(<QtGui/private/qzipreader_p.h>)
#include <QtGui/private/qzipreader_p.h>
#else
#include <QtCore/private/qzipreader_p.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>

namespace {

constexpr qint64 MaxFileSize = 2LL * 1024 * 1024 * 1024;
constexpr qint64 MaxTriangles = 50'000'000;
// Big multi-part 3MF projects (three detailed dragons is ~300 MB of XML)
// need most of a gigabyte while parsing; the triangle cap still bounds abuse.
constexpr qint64 MaxWorkingBytes = 2LL * 1024 * 1024 * 1024;
constexpr qint64 MaxTextLine = 1024 * 1024;
constexpr int MaxComponentDepth = 128;

QString tr(const char *message)
{
    return QCoreApplication::translate("MeshLoader", message);
}

struct PointKey {
    double x, y, z;

    bool operator==(const PointKey &other) const
    {
        return x == other.x && y == other.y && z == other.z;
    }
};

size_t qHash(const PointKey &key, size_t seed = 0)
{
    return qHashMulti(seed, key.x, key.y, key.z);
}

using Triangle = std::array<int, 3>;

class MeshAccumulator {
public:
    explicit MeshAccumulator(bool keepGeometry, bool keepPositions = false, bool positionsOnly = false)
        : m_keepGeometry(keepGeometry), m_keepPositions(keepGeometry || keepPositions), m_positionsOnly(positionsOnly) {}

    bool append(const QVector3D &a, const QVector3D &b, const QVector3D &c)
    {
        if (m_data.stats.triangles >= MaxTriangles
            || m_vertices.size() * 64LL + m_edges.size() * 32LL
                + m_data.positions.size() * 8LL >= MaxWorkingBytes) {
            m_limitExceeded = true;
            return false;
        }

        if (m_positionsOnly) {
            for (const auto &point : {a, b, c}) {
                if (!std::isfinite(point.x()) || !std::isfinite(point.y()) || !std::isfinite(point.z()))
                    return false;
                m_data.positions.append({point.x(), point.y(), point.z()});
            }
            ++m_data.stats.triangles;
            return true;
        }

        quint32 ids[3];
        int index = 0;
        for (const auto &p : {a, b, c}) {
            for (int axis = 0; axis < 3; ++axis) {
                if (!std::isfinite(p[axis]))
                    return false;
                auto &minimum = m_data.stats.bboxMin[axis];
                auto &maximum = m_data.stats.bboxMax[axis];
                minimum = m_data.stats.triangles == 0 && index == 0 ? p[axis] : std::min(minimum, p[axis]);
                maximum = m_data.stats.triangles == 0 && index == 0 ? p[axis] : std::max(maximum, p[axis]);
            }

            // Welding to a 10 nm grid lets triangle soup share edges despite decimal rounding.
            const PointKey key{std::round(double(p.x()) * 100000),
                               std::round(double(p.y()) * 100000),
                               std::round(double(p.z()) * 100000)};
            const auto id = m_vertices.size();
            ids[index++] = m_vertices.tryEmplace(key, quint32(id)).iterator.value();
            if (m_keepPositions)
                m_data.positions.append({p.x(), p.y(), p.z()});
        }

        for (int i = 0; i < 3; ++i) {
            const auto [first, second] = std::minmax(ids[i], ids[(i + 1) % 3]);
            const quint64 key = (quint64(first) << 32) | second;
            auto &count = m_edges[key];
            if (count < 3)
                ++count;
        }

        const double ux = double(b.x()) - a.x(), uy = double(b.y()) - a.y(), uz = double(b.z()) - a.z();
        const double vx = double(c.x()) - a.x(), vy = double(c.y()) - a.y(), vz = double(c.z()) - a.z();
        const double nx = uy * vz - uz * vy;
        const double ny = uz * vx - ux * vz;
        const double nz = ux * vy - uy * vx;
        const double term = (a.x() * nx + a.y() * ny + a.z() * nz) / 6.0;
        // Compensated summation reduces cancellation when faces contribute opposite signs.
        const double corrected = term - m_volumeCorrection;
        const double next = m_data.stats.volumeMm3 + corrected;
        m_volumeCorrection = (next - m_data.stats.volumeMm3) - corrected;
        m_data.stats.volumeMm3 = next;

        if (m_keepGeometry) {
            const double length = std::hypot(nx, ny, nz);
            const QVector3D normal = length > 0 ? QVector3D(nx / length, ny / length, nz / length) : QVector3D();
            for (int i = 0; i < 3; ++i)
                m_data.normals.append({normal.x(), normal.y(), normal.z()});
        }

        ++m_data.stats.triangles;
        return true;
    }

    MeshData finish()
    {
        m_data.stats.volumeMm3 = std::abs(m_data.stats.volumeMm3);
        m_data.stats.manifold = std::all_of(m_edges.keyValueBegin(), m_edges.keyValueEnd(), [](auto entry) {
            return entry.second == 2 && (entry.first >> 32) != quint32(entry.first);
        });
        return std::move(m_data);
    }

    bool hasTriangles() const { return m_data.stats.triangles > 0; }
    bool limitExceeded() const { return m_limitExceeded; }

private:
    bool m_keepGeometry;
    bool m_keepPositions;
    bool m_positionsOnly;
    bool m_limitExceeded = false;
    MeshData m_data;
    QHash<PointKey, quint32> m_vertices;
    QHash<quint64, quint8> m_edges;
    double m_volumeCorrection = 0;
};

bool readPoint(const QList<QByteArray> &fields, int offset, QVector3D &point)
{
    if (fields.size() < offset + 3)
        return false;
    for (int i = 0; i < 3; ++i) {
        bool ok;
        point[i] = fields[offset + i].toFloat(&ok);
        if (!ok || !std::isfinite(point[i]))
            return false;
    }
    return true;
}

float littleEndianFloat(const char *bytes)
{
    const quint32 bits = qFromLittleEndian<quint32>(bytes);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool readStl(QFile &file, MeshAccumulator &mesh)
{
    const QByteArray header = file.read(84);
    if (header.size() == 84) {
        const quint32 count = qFromLittleEndian<quint32>(header.constData() + 80);
        if (84 + 50LL * count == file.size()) {
            char record[50];
            for (quint32 i = 0; i < count; ++i) {
                if (file.read(record, sizeof(record)) != sizeof(record))
                    return false;
                QVector3D vertices[3];
                for (int v = 0; v < 3; ++v) {
                    for (int axis = 0; axis < 3; ++axis)
                        vertices[v][axis] = littleEndianFloat(record + 12 + 12 * v + 4 * axis);
                }
                if (!mesh.append(vertices[0], vertices[1], vertices[2]))
                    return false;
            }
            return true;
        }
    }

    if (!file.seek(0))
        return false;

    enum State { Solid, FacetOrEnd, OuterLoop, Vertex, EndLoop, EndFacet };
    State state = Solid;
    QVector3D vertices[3];
    int vertex = 0;
    bool completedSolid = false;
    while (!file.atEnd()) {
        QByteArray line = file.readLine(MaxTextLine + 1);
        if (line.size() >= MaxTextLine || line.contains('\0'))
            return false;
        if (state == Solid && line.startsWith("\xef\xbb\xbf"))
            line.remove(0, 3);
        line = line.simplified();
        if (line.isEmpty())
            continue;
        const auto fields = line.split(' ');
        const auto keyword = fields.first().toLower();

        switch (state) {
        case Solid:
            if (keyword != "solid")
                return false;
            state = FacetOrEnd;
            break;
        case FacetOrEnd:
            if (keyword == "endsolid") {
                completedSolid = true;
                state = Solid;
                break;
            }
            if (keyword != "facet" || fields.size() != 5 || fields[1].toLower() != "normal")
                return false;
            state = OuterLoop;
            break;
        case OuterLoop:
            if (line.toLower() != "outer loop")
                return false;
            vertex = 0;
            state = Vertex;
            break;
        case Vertex:
            if (keyword != "vertex" || fields.size() != 4 || !readPoint(fields, 1, vertices[vertex]))
                return false;
            if (++vertex == 3)
                state = EndLoop;
            break;
        case EndLoop:
            if (line.toLower() != "endloop")
                return false;
            state = EndFacet;
            break;
        case EndFacet:
            if (line.toLower() != "endfacet" || !mesh.append(vertices[0], vertices[1], vertices[2]))
                return false;
            state = FacetOrEnd;
            break;
        }
    }
    return state == Solid && completedSolid;
}

bool readObj(QFile &file, MeshAccumulator &mesh)
{
    QVector<QVector3D> vertices;
    while (!file.atEnd()) {
        QByteArray line = file.readLine(MaxTextLine + 1);
        if (line.size() >= MaxTextLine || line.contains('\0'))
            return false;
        const auto comment = line.indexOf('#');
        if (comment >= 0)
            line.truncate(comment);
        line = line.simplified();
        if (!line.startsWith("v ") && !line.startsWith("f ") && line != "v" && line != "f")
            continue;

        const auto fields = line.split(' ');
        if (fields.first() == "v") {
            QVector3D point;
            if (vertices.size() >= MaxWorkingBytes / (2 * qint64(sizeof(point))) || !readPoint(fields, 1, point))
                return false;
            vertices.append(point);
            continue;
        }

        if (fields.size() < 4)
            return false;
        qsizetype first = 0, previous = 0;
        for (qsizetype i = 1; i < fields.size(); ++i) {
            bool ok;
            const auto reference = QByteArrayView(fields[i]);
            const auto slash = reference.indexOf('/');
            const auto index = reference.first(slash < 0 ? reference.size() : slash).toLongLong(&ok);
            if (!ok || index == 0 || index > vertices.size() || index < -vertices.size())
                return false;
            const qsizetype current = index > 0 ? index - 1 : vertices.size() + index;
            if (i == 1)
                first = current;
            if (i >= 3 && !mesh.append(vertices[first], vertices[previous], vertices[current]))
                return false;
            previous = current;
        }
    }
    return true;
}

struct Transform {
    std::array<double, 12> values{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};

    bool read(const QXmlStreamAttributes &attributes)
    {
        if (!attributes.hasAttribute("transform"))
            return true;
        const auto fields = attributes.value("transform").toString().simplified().split(' ');
        if (fields.size() != qsizetype(values.size()))
            return false;
        for (size_t i = 0; i < values.size(); ++i) {
            bool ok;
            values[i] = fields[i].toDouble(&ok);
            if (!ok || !std::isfinite(values[i]))
                return false;
        }
        return true;
    }

    Transform composedWith(const Transform &child, double parentUnit) const
    {
        Transform result;
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 3; ++column) {
                result.values[3 * row + column] = child.values[3 * row] * values[column]
                    + child.values[3 * row + 1] * values[3 + column]
                    + child.values[3 * row + 2] * values[6 + column];
                if (row == 3)
                    result.values[9 + column] = result.values[9 + column] * parentUnit + values[9 + column];
            }
        }
        return result;
    }

    QVector3D apply(const QVector3D &point, double unit) const
    {
        QVector3D result;
        for (int column = 0; column < 3; ++column) {
            result[column] = float(unit * (point.x() * values[column] + point.y() * values[3 + column]
                                         + point.z() * values[6 + column]) + values[9 + column]);
        }
        return result;
    }
};

struct Reference {
    QString path;
    int objectId = 0;
    Transform transform;
};

struct Object {
    QString name;
    QVector<QVector3D> vertices;
    QVector<Triangle> triangles;
    QVector<Reference> components;
};

struct ModelPart {
    double unit = 1;
    QHash<int, Object> objects;
    QVector<Reference> build;
};

QString partPath(const QString &parent, const QString &target)
{
    const QString path = QUrl::fromPercentEncoding(target.toUtf8());
    if (path.isEmpty() || path.contains('\\') || path.contains(':') || path.contains(QChar::Null))
        return {};
    const auto full = QDir::cleanPath(path.startsWith('/') ? path.mid(1) : parent + path);
    if (full == "." || full == ".." || full.startsWith("../") || full.startsWith('/'))
        return {};
    return full;
}

// QZipReader can grow its inflate buffer past a forged central-directory size.
class DeflateBits {
public:
    explicit DeflateBits(QByteArrayView data) : m_data(data) {}

    int read(int count)
    {
        if (m_bit + count > m_data.size() * 8)
            return -1;
        unsigned value = 0;
        for (int i = 0; i < count; ++i, ++m_bit)
            value |= ((quint8(m_data[m_bit / 8]) >> (m_bit % 8)) & 1U) << i;
        return int(value);
    }

    bool skipStored(int &length)
    {
        m_bit = (m_bit + 7) & ~qint64(7);
        length = read(16);
        const int inverse = read(16);
        if (length < 0 || inverse != (length ^ 0xffff) || m_bit + 8LL * length > m_data.size() * 8)
            return false;
        m_bit += 8LL * length;
        return true;
    }

    bool atEnd() const { return (m_bit + 7) / 8 == m_data.size(); }

private:
    QByteArrayView m_data;
    qint64 m_bit = 0;
};

class DeflateTree {
public:
    bool build(const int *lengths, int size)
    {
        for (int i = 0; i < size; ++i) {
            if (lengths[i] != 0)
                ++m_counts[lengths[i]];
        }
        int offset = 0;
        int code = 0;
        for (int length = 1; length <= 15; ++length) {
            code = (code + m_counts[length - 1]) << 1;
            if (code + m_counts[length] > (1 << length))
                return false;
            m_codes[length] = code;
            m_offsets[length] = offset;
            offset += m_counts[length];
        }
        auto next = m_offsets;
        for (int i = 0; i < size; ++i) {
            if (lengths[i] != 0)
                m_symbols[next[lengths[i]]++] = i;
        }
        return true;
    }

    int decode(DeflateBits &bits) const
    {
        int code = 0;
        for (int length = 1; length <= 15; ++length) {
            const int bit = bits.read(1);
            if (bit < 0)
                break;
            code = (code << 1) | bit;
            const int offset = code - m_codes[length];
            if (offset >= 0 && offset < m_counts[length])
                return m_symbols[m_offsets[length] + offset];
        }
        return -1;
    }

private:
    std::array<int, 16> m_counts{}, m_codes{}, m_offsets{};
    std::array<int, 288> m_symbols{};
};

bool dynamicTrees(DeflateBits &bits, DeflateTree &literals, DeflateTree &distances)
{
    const int literalCount = bits.read(5) + 257;
    const int distanceCount = bits.read(5) + 1;
    const int codeCount = bits.read(4) + 4;
    if (literalCount < 257 || literalCount > 286 || distanceCount < 1 || codeCount < 4)
        return false;

    constexpr int order[]{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int codeLengths[19]{};
    for (int i = 0; i < codeCount; ++i) {
        codeLengths[order[i]] = bits.read(3);
        if (codeLengths[order[i]] < 0)
            return false;
    }
    DeflateTree codes;
    if (!codes.build(codeLengths, 19))
        return false;

    int lengths[318]{};
    for (int i = 0; i < literalCount + distanceCount;) {
        const int symbol = codes.decode(bits);
        if (symbol < 0)
            return false;
        if (symbol < 16) {
            lengths[i++] = symbol;
            continue;
        }
        if (symbol == 16 && i == 0)
            return false;
        const int extra = bits.read(symbol == 16 ? 2 : symbol == 17 ? 3 : 7);
        const int count = extra + (symbol == 18 ? 11 : 3);
        if (extra < 0 || i + count > literalCount + distanceCount)
            return false;
        std::fill_n(lengths + i, count, symbol == 16 ? lengths[i - 1] : 0);
        i += count;
    }
    return lengths[256] != 0 && literals.build(lengths, literalCount)
        && distances.build(lengths + literalCount, distanceCount);
}

bool verifyDeflate(QByteArrayView compressed, qint64 expected)
{
    DeflateBits bits(compressed);
    qint64 size = 0;
    int last;
    do {
        last = bits.read(1);
        const int type = bits.read(2);
        if (last < 0 || type < 0 || type == 3)
            return false;
        if (type == 0) {
            int length;
            if (!bits.skipStored(length) || (size += length) > expected)
                return false;
            continue;
        }

        DeflateTree literals, distances;
        if (type == 1) {
            int fixedLiterals[288], fixedDistances[32];
            std::fill_n(fixedLiterals, 144, 8);
            std::fill_n(fixedLiterals + 144, 112, 9);
            std::fill_n(fixedLiterals + 256, 24, 7);
            std::fill_n(fixedLiterals + 280, 8, 8);
            std::fill_n(fixedDistances, 32, 5);
            literals.build(fixedLiterals, 288);
            distances.build(fixedDistances, 32);
        } else if (!dynamicTrees(bits, literals, distances)) {
            return false;
        }

        // The length and distance codes can be checked without materializing any output bytes.
        constexpr int bases[]{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                              31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        for (int symbol = literals.decode(bits); symbol != 256; symbol = literals.decode(bits)) {
            if (symbol < 0 || symbol > 285)
                return false;
            int length = 1;
            if (symbol > 256) {
                const int code = symbol - 257;
                const int extra = bits.read(code < 8 || code == 28 ? 0 : code / 4 - 1);
                const int distCode = distances.decode(bits);
                if (extra < 0 || distCode < 0 || distCode > 29)
                    return false;
                length = bases[code] + extra;
                const int shift = distCode < 4 ? 0 : distCode / 2 - 1;
                const int distanceExtra = bits.read(shift);
                const int distance = distCode < 4 ? distCode + 1 : ((2 + (distCode & 1)) << shift) + 1;
                if (distanceExtra < 0 || distance + distanceExtra > size)
                    return false;
            }
            if ((size += length) > expected)
                return false;
        }
    } while (!last);
    return size == expected && bits.atEnd();
}

struct ZipEntry {
    qint64 localOffset;
    qint64 compressedSize;
    qint64 size;
    quint16 method;
};

quint16 zip16(QByteArrayView header, qsizetype at)
{
    return qFromLittleEndian<quint16>(header.data() + at);
}

quint32 zip32(QByteArrayView header, qsizetype at)
{
    return qFromLittleEndian<quint32>(header.data() + at);
}

class ZipDirectory {
public:
    explicit ZipDirectory(QFile &file) : m_file(file) {}

    bool read()
    {
        const auto tailSize = std::min(m_file.size(), 65535LL + 22);
        if (!m_file.seek(m_file.size() - tailSize))
            return false;
        const auto tail = m_file.read(tailSize);
        for (qsizetype i = tail.size() - 22; i >= 0; --i) {
            if (zip32(tail, i) != 0x06054b50)
                continue;
            if (i + 22 + zip16(tail, i + 20) != tail.size())
                return false;
            const auto count = zip16(tail, i + 10);
            m_directoryOffset = zip32(tail, i + 16);
            const auto directorySize = zip32(tail, i + 12);
            if (zip16(tail, i + 4) != 0 || zip16(tail, i + 6) != 0 || zip16(tail, i + 8) != count
                || m_directoryOffset + directorySize != m_file.size() - tailSize + i
                || directorySize > 16 * 1024 * 1024 || !m_file.seek(m_directoryOffset))
                return false;
            return readEntries(count, m_directoryOffset + directorySize);
        }
        return false;
    }

    const ZipEntry *find(const QString &path) const
    {
        const auto entry = m_entries.constFind(path);
        return entry == m_entries.cend() ? nullptr : &entry.value();
    }

    bool verify(const ZipEntry &entry, const QString &path)
    {
        if (!m_file.seek(entry.localOffset))
            return false;
        const auto header = m_file.read(30);
        if (header.size() != 30 || zip32(header, 0) != 0x04034b50 || zip16(header, 8) != entry.method
            || (zip16(header, 6) & 1))
            return false;
        const auto name = m_file.read(zip16(header, 26));
        const qint64 dataOffset = m_file.pos() + zip16(header, 28);
        if (QString::fromLocal8Bit(name) != path || dataOffset + entry.compressedSize > m_directoryOffset)
            return false;

        if (entry.method == 0)
            return entry.compressedSize == entry.size;
        if (entry.method != 8 || entry.compressedSize > MaxWorkingBytes || !m_file.seek(dataOffset))
            return false;
        const auto compressed = m_file.read(entry.compressedSize);
        return compressed.size() == entry.compressedSize && verifyDeflate(compressed, entry.size);
    }

private:
    bool readEntries(int count, qint64 end)
    {
        for (int i = 0; i < count; ++i) {
            const auto header = m_file.read(46);
            if (header.size() != 46 || zip32(header, 0) != 0x02014b50)
                return false;
            const auto name = m_file.read(zip16(header, 28));
            const auto next = m_file.pos() + zip16(header, 30) + zip16(header, 32);
            if (name.size() != zip16(header, 28) || next > end || !m_file.seek(next))
                return false;
            const auto path = QString::fromLocal8Bit(name);
            const ZipEntry entry{zip32(header, 42), zip32(header, 20), zip32(header, 24), zip16(header, 10)};
            if (entry.localOffset > m_directoryOffset - 30 || m_entries.contains(path))
                return false;
            m_entries.insert(path, entry);
        }
        return m_file.pos() == end;
    }

    QFile &m_file;
    QHash<QString, ZipEntry> m_entries;
    qint64 m_directoryOffset = 0;
};

struct SlicerObject {
    QString name;
    QSet<int> excludedParts;
    QVector<QPair<int, int>> excludedFaces;
};

class ThreeMfReader {
public:
    explicit ThreeMfReader(QFile &file) : m_directory(file), m_zip(&file) {}

    bool read(MeshAccumulator &mesh, QVector<MeshLoader::NamedMesh> *parts)
    {
        if (!m_directory.read())
            return false;

        const auto rootPath = mainModelPath();
        if (rootPath.isEmpty())
            return false;
        const auto root = model(rootPath);
        if (!root)
            return false;
        QHash<int, SlicerObject> settings;
        if (parts && m_directory.find(QStringLiteral("Metadata/model_settings.config")) && !readSettings(settings))
            return false;

        qint64 retained = 0;
        for (const auto &item : root->build) {
            if (!parts) {
                if (!append(item, Transform(), root->unit, mesh))
                    return false;
                continue;
            }

            MeshAccumulator part(true);
            const auto *owner = model(item.path);
            if (!owner)
                return false;
            const auto object = owner->objects.constFind(item.objectId);
            if (object == owner->objects.cend())
                return false;
            const auto metadata = settings.constFind(item.objectId);
            const auto *filter = metadata == settings.cend() ? nullptr : &metadata.value();
            if (filter && object->components.isEmpty() && filter->excludedParts.contains(item.objectId))
                continue;
            if (!append(item, Transform(), root->unit, part, filter)) {
                m_limitExceeded = m_limitExceeded || part.limitExceeded();
                return false;
            }
            if (!part.hasTriangles()) {
                if (filter && (!filter->excludedParts.isEmpty() || !filter->excludedFaces.isEmpty()))
                    continue;
                return false;
            }
            auto data = part.finish();
            auto name = filter && !filter->name.trimmed().isEmpty() ? filter->name : object->name;
            static const QRegularExpression suffix(QStringLiteral(R"(\.(?:stl|obj|step)$)"),
                                                   QRegularExpression::CaseInsensitiveOption);
            name = name.trimmed().remove(suffix).trimmed();
            retained += data.positions.size() * 2 * sizeof(float) + sizeof(MeshLoader::NamedMesh)
                + name.size() * sizeof(QChar);
            if (retained > MaxWorkingBytes) {
                m_limitExceeded = true;
                return false;
            }
            if (name.trimmed().isEmpty())
                name = tr("Object %1").arg(item.objectId);
            parts->append({std::move(name), std::move(data)});
        }
        return true;
    }

    QVariantMap metadata()
    {
        if (!m_directory.read())
            return {};
        const auto path = mainModelPath();
        const auto *entry = m_directory.find(path);
        if (path.isEmpty() || !entry || entry->size > 256LL * 1024 * 1024)
            return {};
        const auto data = extract(path);
        QXmlStreamReader xml(data);
        QVariantMap values;
        if (!xml.readNextStartElement() || xml.name() != u"model")
            return values;
        while (xml.readNextStartElement() && xml.name() == u"metadata") {
            const auto field = xml.attributes().value("name").toString().section(':', -1).toLower();
            const auto text = xml.readElementText().trimmed().left(256);
            if ((field == "title" || field == "designer") && !text.isEmpty())
                values.insert(field, text);
        }
        return values;
    }

    bool limitExceeded() const { return m_limitExceeded; }

private:
    QString mainModelPath()
    {
        QString rootPath = QStringLiteral("3D/3dmodel.model");
        if (m_directory.find(QStringLiteral("_rels/.rels"))) {
            const auto data = extract(QStringLiteral("_rels/.rels"));
            QXmlStreamReader xml(data);
            if (!xml.readNextStartElement() || xml.name() != u"Relationships")
                return {};
            while (xml.readNextStartElement()) {
                const auto attributes = xml.attributes();
                if (xml.name() == u"Relationship" && attributes.value("Type") ==
                    u"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel") {
                    rootPath = partPath({}, attributes.value("Target").toString());
                }
                xml.skipCurrentElement();
            }
            while (!xml.atEnd())
                xml.readNext();
            if (xml.hasError())
                return {};
        }
        return rootPath;
    }

    bool readSettings(QHash<int, SlicerObject> &settings)
    {
        const auto data = extract(QStringLiteral("Metadata/model_settings.config"));
        QXmlStreamReader xml(data);
        if (!xml.readNextStartElement() || xml.name() != u"config")
            return false;
        while (xml.readNextStartElement()) {
            if (xml.name() != u"object") {
                xml.skipCurrentElement();
                continue;
            }
            bool idOk;
            const int id = xml.attributes().value("id").toInt(&idOk);
            if (!idOk || id <= 0 || !account(sizeof(SlicerObject)))
                return false;
            auto &object = settings[id];
            while (xml.readNextStartElement()) {
                const auto attrs = xml.attributes();
                if (xml.name() == u"metadata" && attrs.value("key") == u"name") {
                    object.name = attrs.value("value").toString();
                } else if (xml.name() == u"part") {
                    const auto type = attrs.value("subtype");
                    if (type == u"modifier_part" || type == u"negative_part"
                        || type == u"support_blocker" || type == u"support_enforcer") {
                        if (!account(32))
                            return false;
                        if (attrs.hasAttribute("firstid") || attrs.hasAttribute("lastid")) {
                            bool firstOk, lastOk;
                            const int first = attrs.value("firstid").toInt(&firstOk);
                            const int last = attrs.value("lastid").toInt(&lastOk);
                            if (!firstOk || !lastOk || first < 0 || first > last)
                                return false;
                            object.excludedFaces.append({first, last});
                        } else {
                            bool partOk;
                            const int part = attrs.value("id").toInt(&partOk);
                            if (!partOk || part <= 0)
                                return false;
                            object.excludedParts.insert(part);
                        }
                    }
                }
                xml.skipCurrentElement();
            }
            std::sort(object.excludedFaces.begin(), object.excludedFaces.end());
        }
        while (!xml.atEnd())
            xml.readNext();
        return !xml.hasError();
    }

    QByteArray extract(const QString &path)
    {
        const auto *entry = m_directory.find(path);
        if (!entry || entry->size <= 0)
            return {};
        if (entry->size > MaxWorkingBytes - m_bytes) {
            m_limitExceeded = true;
            return {};
        }
        if (!m_directory.verify(*entry, path) || !m_zip.device()->seek(0))
            return {};
        m_bytes += entry->size;
        auto data = m_zip.fileData(path);
        return data.size() == entry->size ? data : QByteArray();
    }

    bool account(qint64 bytes)
    {
        if (bytes <= MaxWorkingBytes - m_bytes) {
            m_bytes += bytes;
            return true;
        }
        m_limitExceeded = true;
        return false;
    }

    bool readReference(const QXmlStreamAttributes &attributes, const QString &path, Reference &ref)
    {
        bool ok;
        ref.objectId = attributes.value("objectid").toInt(&ok);
        if (!ok || ref.objectId <= 0 || !ref.transform.read(attributes))
            return false;
        ref.path = path;
        for (const auto &attribute : attributes) {
            if (attribute.name() == u"path" && !attribute.namespaceUri().isEmpty()) {
                ref.path = partPath(path.left(path.lastIndexOf('/') + 1), attribute.value().toString());
                break;
            }
        }
        return !ref.path.isEmpty() && account(2 * sizeof(Reference) + ref.path.size() * sizeof(QChar));
    }

    bool readMesh(QXmlStreamReader &xml, Object &object)
    {
        while (xml.readNextStartElement()) {
            if (xml.name() == u"vertices") {
                while (xml.readNextStartElement()) {
                    if (xml.name() == u"vertex") {
                        const auto attrs = xml.attributes();
                        bool xOk, yOk, zOk;
                        const float x = attrs.value("x").toFloat(&xOk);
                        const float y = attrs.value("y").toFloat(&yOk);
                        const float z = attrs.value("z").toFloat(&zOk);
                        if (!xOk || !yOk || !zOk || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)
                            || !account(2 * sizeof(QVector3D)))
                            return false;
                        object.vertices.append(QVector3D(x, y, z));
                    }
                    xml.skipCurrentElement();
                }
            } else if (xml.name() == u"triangles") {
                while (xml.readNextStartElement()) {
                    if (xml.name() == u"triangle") {
                        const auto attrs = xml.attributes();
                        bool aOk, bOk, cOk;
                        const int a = attrs.value("v1").toInt(&aOk);
                        const int b = attrs.value("v2").toInt(&bOk);
                        const int c = attrs.value("v3").toInt(&cOk);
                        if (!aOk || !bOk || !cOk || a < 0 || b < 0 || c < 0 || !account(2 * sizeof(Triangle)))
                            return false;
                        object.triangles.append(Triangle{a, b, c});
                    }
                    xml.skipCurrentElement();
                }
            } else {
                xml.skipCurrentElement();
            }
        }
        return !xml.hasError();
    }

    bool readReferences(QXmlStreamReader &xml, const QString &path, QStringView element,
                        QVector<Reference> &references)
    {
        while (xml.readNextStartElement()) {
            if (xml.name() == element) {
                Reference ref;
                if (!readReference(xml.attributes(), path, ref))
                    return false;
                references.append(ref);
            }
            xml.skipCurrentElement();
        }
        return !xml.hasError();
    }

    bool readResources(QXmlStreamReader &xml, const QString &path, ModelPart &part)
    {
        while (xml.readNextStartElement()) {
            if (xml.name() != u"object") {
                xml.skipCurrentElement();
                continue;
            }
            bool ok;
            const int id = xml.attributes().value("id").toInt(&ok);
            if (!ok || id <= 0 || part.objects.contains(id) || !account(2 * sizeof(Object)))
                return false;
            auto &object = part.objects[id];
            object.name = xml.attributes().value("name").toString();
            while (xml.readNextStartElement()) {
                if (xml.name() == u"mesh") {
                    if (!readMesh(xml, object))
                        return false;
                } else if (xml.name() == u"components") {
                    if (!readReferences(xml, path, u"component", object.components))
                        return false;
                } else {
                    xml.skipCurrentElement();
                }
            }
            for (const auto &triangle : object.triangles) {
                if (*std::max_element(triangle.cbegin(), triangle.cend()) >= object.vertices.size())
                    return false;
            }
        }
        return !xml.hasError();
    }

    const ModelPart *model(const QString &path)
    {
        const auto existing = m_parts.constFind(path);
        if (existing != m_parts.cend())
            return existing.value().get();

        const auto data = extract(path);
        QXmlStreamReader xml(data);
        if (!xml.readNextStartElement() || xml.name() != u"model")
            return nullptr;

        auto part = std::make_shared<ModelPart>();
        const auto unit = xml.attributes().value("unit").toString();
        static const QHash<QString, double> scales{
            {QStringLiteral("micron"), 0.001}, {QStringLiteral("millimeter"), 1},
            {QStringLiteral("centimeter"), 10}, {QStringLiteral("inch"), 25.4},
            {QStringLiteral("foot"), 304.8}, {QStringLiteral("meter"), 1000}
        };
        part->unit = unit.isEmpty() ? 1 : scales.value(unit);
        if (part->unit == 0)
            return nullptr;

        while (xml.readNextStartElement()) {
            if (xml.name() == u"resources") {
                if (!readResources(xml, path, *part))
                    return nullptr;
            } else if (xml.name() == u"build") {
                if (!readReferences(xml, path, u"item", part->build))
                    return nullptr;
            } else {
                xml.skipCurrentElement();
            }
        }
        while (!xml.atEnd())
            xml.readNext();
        if (xml.hasError())
            return nullptr;
        const auto *result = part.get();
        m_parts.insert(path, std::move(part));
        return result;
    }

    bool append(const Reference &ref, const Transform &parent, double parentUnit, MeshAccumulator &mesh,
                const SlicerObject *filter = nullptr)
    {
        if (++m_instances > MaxTriangles || m_active.size() >= MaxComponentDepth) {
            m_limitExceeded = true;
            return false;
        }
        const auto key = qMakePair(ref.path, ref.objectId);
        if (m_active.contains(key))
            return false;
        const auto *part = model(ref.path);
        if (!part)
            return false;
        const auto object = part->objects.constFind(ref.objectId);
        if (object == part->objects.cend())
            return false;

        // References map the child into its parent's coordinate system before the parent transform.
        const auto transform = parent.composedWith(ref.transform, parentUnit);
        qsizetype range = 0;
        for (qsizetype i = 0; i < object->triangles.size(); ++i) {
            if (filter) {
                while (range < filter->excludedFaces.size() && filter->excludedFaces.at(range).second < i)
                    ++range;
                if (range < filter->excludedFaces.size() && filter->excludedFaces.at(range).first <= i)
                    continue;
            }
            const auto &triangle = object->triangles.at(i);
            if (!mesh.append(transform.apply(object->vertices[triangle[0]], part->unit),
                               transform.apply(object->vertices[triangle[1]], part->unit),
                               transform.apply(object->vertices[triangle[2]], part->unit)))
                return false;
        }
        m_active.insert(key);
        for (const auto &component : object->components) {
            if (filter && filter->excludedParts.contains(component.objectId))
                continue;
            if (!append(component, transform, part->unit, mesh))
                return false;
        }
        m_active.remove(key);
        return true;
    }

    ZipDirectory m_directory;
    QZipReader m_zip;
    QHash<QString, std::shared_ptr<ModelPart>> m_parts;
    QSet<QPair<QString, int>> m_active;
    qint64 m_bytes = 0;
    qint64 m_instances = 0;
    bool m_limitExceeded = false;
};

MeshData failure(const QString &message)
{
    MeshData data;
    data.stats.error = message;
    return data;
}

MeshData read(const QString &path, bool keepGeometry, QVector<MeshLoader::NamedMesh> *parts = nullptr, bool keepPositions = false, bool positionsOnly = false)
{
    const QFileInfo info(path);
    const auto extension = info.suffix().toLower();
    if (!MeshLoader::isSupported(path))
        return failure(tr("Unsupported mesh format."));
    if (!info.isFile())
        return failure(tr("The mesh file could not be opened."));

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return failure(tr("The mesh file could not be opened: %1").arg(file.errorString()));
    if (file.size() > MaxFileSize)
        return failure(tr("The mesh file exceeds the 2 GiB size limit."));

    MeshAccumulator mesh(keepGeometry, keepPositions, positionsOnly);
    bool valid;
    bool limit = false;
    if (extension == "stl") {
        valid = readStl(file, mesh);
    } else if (extension == "obj") {
        valid = readObj(file, mesh);
    } else {
        ThreeMfReader reader(file);
        valid = reader.read(mesh, parts);
        limit = reader.limitExceeded();
    }

    if (limit || mesh.limitExceeded())
        return failure(tr("The mesh exceeds the processing limits."));
    if (!valid || file.error() != QFileDevice::NoError)
        return failure(tr("The mesh file is invalid or truncated."));
    if (parts && !parts->isEmpty())
        return {};
    if (!mesh.hasTriangles())
        return failure(tr("The mesh contains no triangles."));
    return mesh.finish();
}

MeshData readSafely(const QString &path, bool keepGeometry, bool keepPositions = false, bool positionsOnly = false)
{
    try {
        return read(path, keepGeometry, nullptr, keepPositions, positionsOnly);
    } catch (const std::bad_alloc &) {
        return failure(tr("There is not enough memory to load the mesh."));
    }
}

} // namespace

QStringList MeshLoader::extensions()
{
    return {QStringLiteral("stl"), QStringLiteral("3mf"), QStringLiteral("obj")};
}

bool MeshLoader::isSupported(const QString &path)
{
    return extensions().contains(QFileInfo(path).suffix().toLower());
}

MeshData MeshLoader::load(const QString &path)
{
    return readSafely(path, true);
}

MeshStats MeshLoader::stats(const QString &path)
{
    return readSafely(path, false).stats;
}

MeshStats MeshLoader::statsWithShape(const QString &path, QByteArray &signature, MeshData *geometry)
{
    auto mesh = readSafely(path, false, true);
    signature = shapeSignature(mesh);
    const auto stats = mesh.stats;
    if (geometry)
        *geometry = std::move(mesh);
    return stats;
}

MeshData MeshLoader::loadForShape(const QString &path)
{
    return readSafely(path, false, true, true);
}

QVariantMap MeshLoader::threeMfMetadata(const QString &path)
{
    try {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly) && file.size() <= MaxFileSize)
            return ThreeMfReader(file).metadata();
    } catch (const std::bad_alloc &) {
        // Descriptive metadata is optional when memory is constrained.
    }
    return {};
}

QVector<MeshLoader::NamedMesh> MeshLoader::loadParts(const QString &path, QString *error)
{
    QVector<NamedMesh> parts;
    MeshData data;
    try {
        const QFileInfo info(path);
        if (info.suffix().compare("3mf", Qt::CaseInsensitive) == 0) {
            data = read(path, true, &parts);
        } else {
            auto mesh = load(path);
            if (mesh.ok())
                parts.append({info.completeBaseName(), std::move(mesh)});
            else
                data = std::move(mesh);
        }
    } catch (const std::bad_alloc &) {
        data = failure(tr("There is not enough memory to load the mesh."));
    }
    if (error)
        *error = data.stats.error;
    return data.ok() ? parts : QVector<NamedMesh>();
}

namespace {

using ShapePoint = std::array<double, 3>;
using ShapeAxes = std::array<ShapePoint, 3>;

double dot(const ShapePoint &a, const ShapePoint &b)
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

ShapePoint subtract(const ShapePoint &a, const ShapePoint &b)
{
    return {a[0]-b[0], a[1]-b[1], a[2]-b[2]};
}

ShapePoint scaled(const ShapePoint &a, double s)
{
    return {a[0]*s, a[1]*s, a[2]*s};
}

ShapePoint cross(const ShapePoint &a, const ShapePoint &b)
{
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}

struct ShapeFrame {
    ShapePoint center{}, variance{};
    ShapeAxes axes{};
    bool valid = false;

    bool ambiguous() const {
        return variance[0] - variance[1] < variance[0] * 1e-4
            || variance[1] - variance[2] < variance[0] * 1e-4;
    }
};

ShapePoint pointAt(const MeshData &mesh, qsizetype i)
{
    const auto *p = mesh.positions.constData() + i;
    return {p[0], p[1], p[2]};
}

ShapeFrame frameFor(const MeshData &mesh)
{
    ShapeFrame frame;
    if (!mesh.ok() || mesh.positions.isEmpty() || mesh.positions.size() % 9)
        return frame;
    const auto origin = pointAt(mesh, 0);
    const double n = mesh.positions.size() / 3;
    ShapeAxes cov{};
    ShapePoint mean{};
    for (qsizetype i = 0; i < mesh.positions.size(); i += 3) {
        const auto p = subtract(pointAt(mesh, i), origin);
        for (int j = 0; j < 3; ++j) {
            mean[j] += p[j];
            for (int k = j; k < 3; ++k)
                cov[j][k] += p[j] * p[k];
        }
    }
    for (int j = 0; j < 3; ++j) {
        frame.center[j] = origin[j] + mean[j] / n;
        for (int k = j; k < 3; ++k)
            cov[k][j] = cov[j][k] = (cov[j][k] - mean[j] * mean[k] / n) / n;
    }
    if (!std::isfinite(cov[0][0] + cov[1][1] + cov[2][2]))
        return frame;

    ShapeAxes vectors{{{1,0,0}, {0,1,0}, {0,0,1}}};
    // Jacobi rotations diagonalize a symmetric 3x3 covariance matrix.
    for (int sweep = 0; sweep < 24; ++sweep) {
        int p = 0, q = 1;
        if (std::abs(cov[0][2]) > std::abs(cov[p][q])) { p = 0; q = 2; }
        if (std::abs(cov[1][2]) > std::abs(cov[p][q])) { p = 1; q = 2; }
        const double pq = cov[p][q];
        if (std::abs(pq) <= (std::abs(cov[0][0]) + std::abs(cov[1][1]) + std::abs(cov[2][2])) * 1e-15)
            break;
        const double angle = 0.5 * std::atan2(2 * pq, cov[q][q] - cov[p][p]);
        const double c = std::cos(angle), s = std::sin(angle);
        const double pp = cov[p][p], qq = cov[q][q];
        cov[p][p] = c*c*pp - 2*c*s*pq + s*s*qq;
        cov[q][q] = s*s*pp + 2*c*s*pq + c*c*qq;
        for (int k = 0; k < 3; ++k) {
            if (k != p && k != q) {
                const double kp = cov[k][p], kq = cov[k][q];
                cov[k][p] = cov[p][k] = c * kp - s * kq;
                cov[k][q] = cov[q][k] = s * kp + c * kq;
            }
            const double vp = vectors[k][p], vq = vectors[k][q];
            vectors[k][p] = c * vp - s * vq;
            vectors[k][q] = s * vp + c * vq;
        }
        cov[p][q] = cov[q][p] = 0;
    }
    std::array<int, 3> order{0,1,2};
    std::sort(order.begin(), order.end(), [&](int a, int b) { return cov[a][a] > cov[b][b]; });
    for (int j = 0; j < 3; ++j) {
        const int col = order[j];
        frame.variance[j] = std::max(0.0, cov[col][col]);
        frame.axes[j] = {vectors[0][col], vectors[1][col], vectors[2][col]};
    }
    frame.axes[2] = cross(frame.axes[0], frame.axes[1]);
    frame.valid = true;
    return frame;
}

QVector<ShapePoint> aligned(const MeshData &mesh, const ShapeFrame &frame, const ShapeAxes &axes)
{
    QVector<ShapePoint> points;
    points.reserve(mesh.positions.size() / 3);
    for (qsizetype i = 0; i < mesh.positions.size(); i += 3) {
        const auto p = subtract(pointAt(mesh, i), frame.center);
        points.append({dot(p, axes[0]), dot(p, axes[1]), dot(p, axes[2])});
    }
    return points;
}

PointKey bucket(const ShapePoint &point, double tol)
{
    return {std::floor(point[0]/tol), std::floor(point[1]/tol), std::floor(point[2]/tol)};
}

using ShapeGrid = QMultiHash<PointKey, qsizetype>;

ShapeGrid shapeGrid(const QVector<ShapePoint> &points, double tol)
{
    ShapeGrid grid;
    for (qsizetype i = 0; i < points.size(); ++i)
        grid.insert(bucket(points.at(i), tol), i);
    return grid;
}

bool pointNear(const ShapePoint &point, const QVector<ShapePoint> &other, const ShapeGrid &grid, double tol)
{
    const auto nearCell = [&](const PointKey &key) {
        for (auto it = grid.constFind(key); it != grid.cend() && it.key() == key; ++it) {
            const auto delta = subtract(point, other.at(it.value()));
            if (dot(delta, delta) <= tol * tol)
                return true;
        }
        return false;
    };
    const auto key = bucket(point, tol);
    if (nearCell(key))
        return true;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            for (int z = -1; z <= 1; ++z)
                if (nearCell({key.x + x, key.y + y, key.z + z}))
                    return true;
    return false;
}

bool allNear(const QVector<ShapePoint> &points, const QVector<ShapePoint> &other,
             const ShapeGrid &grid, double tol)
{
    return std::all_of(points.cbegin(), points.cend(), [&](const auto &point) {
        return pointNear(point, other, grid, tol);
    });
}

ShapeAxes anchorAxes(const ShapePoint &first, const ShapePoint &second)
{
    const auto x = scaled(first, 1 / std::sqrt(dot(first, first)));
    const auto perpendicular = subtract(second, scaled(x, dot(second, x)));
    const auto y = scaled(perpendicular, 1 / std::sqrt(dot(perpendicular, perpendicular)));
    return {x, y, cross(x, y)};
}

bool matchingVertexOrder(const MeshData &a, const MeshData &b, double tolerance)
{
    if (!a.ok() || !b.ok() || a.positions.isEmpty() || a.positions.size() % 9)
        return false;
    if (a.positions == b.positions)
        return true;
    const auto ao = pointAt(a, 0), bo = pointAt(b, 0);
    qsizetype farthest = 0, side = 0;
    double length = 0, area = 0;
    for (qsizetype i = 3; i < a.positions.size(); i += 3) {
        const auto p = subtract(pointAt(a, i), ao);
        const double current = dot(p, p);
        if (current > length) {
            length = current;
            farthest = i;
        }
    }
    const auto ax = subtract(pointAt(a, farthest), ao);
    for (qsizetype i = 3; i < a.positions.size(); i += 3) {
        const auto p = cross(ax, subtract(pointAt(a, i), ao));
        const double current = dot(p, p);
        if (current > area) {
            area = current;
            side = i;
        }
    }
    const auto ay = subtract(pointAt(a, side), ao);
    const auto bx = subtract(pointAt(b, farthest), bo), by = subtract(pointAt(b, side), bo);
    const auto otherArea = cross(bx, by);
    if (area <= 0 || dot(otherArea, otherArea) <= 0)
        return false;
    const auto aa = anchorAxes(ax, ay), ba = anchorAxes(bx, by);
    const double squaredTolerance = tolerance * tolerance;
    for (qsizetype i = 0; i < a.positions.size(); i += 3) {
        const auto p = subtract(pointAt(a, i), ao), q = subtract(pointAt(b, i), bo);
        double difference = 0;
        for (int axis = 0; axis < 3; ++axis) {
            const double delta = dot(p, aa[axis]) - dot(q, ba[axis]);
            difference += delta * delta;
        }
        if (!(difference <= squaredTolerance))
            return false;
    }
    return true;
}

} // namespace

QByteArray MeshLoader::shapeSignature(const MeshData &mesh)
{
    const auto frame = frameFor(mesh);
    if (!frame.valid)
        return {};
    QByteArray key = QByteArray::number(mesh.positions.size() / 9);
    // RMS extents remain invariant even when equal eigenvalues leave the PCA axes undetermined.
    for (const auto variance : frame.variance)
        key += ':' + QByteArray::number(variance < frame.variance[0] * 1e-12 ? 0 : std::sqrt(variance), 'g', 3);
    key += ':' + QByteArray::number(mesh.stats.manifold ? mesh.stats.volumeMm3 : 0, 'g', 3);
    if (!frame.ambiguous() && frame.variance[2] > frame.variance[0] * 1e-8) {
        ShapePoint skew{};
        for (qsizetype i = 0; i < mesh.positions.size(); i += 3) {
            const auto p = subtract(pointAt(mesh, i), frame.center);
            for (int axis = 0; axis < 3; ++axis) {
                const double value = dot(p, frame.axes[axis]);
                skew[axis] += value * value * value;
            }
        }
        bool meaningful = true;
        for (int axis = 0; axis < 3; ++axis)
            meaningful &= std::abs(skew[axis]) > 0.02 * (mesh.positions.size() / 3)
                * frame.variance[axis] * std::sqrt(frame.variance[axis]);
        if (meaningful)
            key += ((skew[0] < 0) ^ (skew[1] < 0) ^ (skew[2] < 0)) ? '-' : '+';
    }
    return key;
}

bool MeshLoader::sameShape(const MeshData &a, const MeshData &b, double tolMm)
try
{
    if (a.positions.size() != b.positions.size() || !std::isfinite(tolMm) || tolMm <= 0)
        return false;
    // Plate exports usually preserve triangle order. Verify all corresponding
    // vertices first, then use unordered PCA matching if the order changed.
    if (matchingVertexOrder(a, b, tolMm))
        return true;
    const auto af = frameFor(a), bf = frameFor(b);
    if (!af.valid || !bf.valid)
        return false;
    for (int axis = 0; axis < 3; ++axis)
        if (std::abs(std::sqrt(af.variance[axis]) - std::sqrt(bf.variance[axis])) > 2 * tolMm)
            return false;
    const auto matches = [&](const auto &ap, const auto &grid, const ShapeAxes &axes) {
        // Reject wrong frames with a small sample before projecting and hashing the full mesh.
        const auto step = 3 * std::max(qsizetype(1), b.positions.size() / (3 * 32));
        for (qsizetype i = 0; i < b.positions.size(); i += step) {
            const auto p = subtract(pointAt(b, i), bf.center);
            if (!pointNear({dot(p, axes[0]), dot(p, axes[1]), dot(p, axes[2])}, ap, grid, tolMm))
                return false;
        }
        const auto bp = aligned(b, bf, axes);
        return allNear(bp, ap, grid, tolMm) && allNear(ap, bp, shapeGrid(bp, tolMm), tolMm);
    };
    const auto ap = aligned(a, af, af.axes);
    const auto grid = shapeGrid(ap, tolMm);
    for (const int x : {1, -1}) {
        for (const int y : {1, -1}) {
            if (matches(ap, grid, {scaled(bf.axes[0], x), scaled(bf.axes[1], y), scaled(bf.axes[2], x*y)}))
                return true;
        }
    }
    if (!af.ambiguous() && !bf.ambiguous())
        return false;

    // Equal eigenvalues have no preferred orientation. Use intrinsic vertex pairs in that subspace.
    const auto centered = [](const MeshData &mesh, const ShapeFrame &frame, qsizetype i) {
        return subtract(pointAt(mesh, i), frame.center);
    };
    ShapePoint first{}, second{};
    for (qsizetype i = 0; i < a.positions.size(); i += 3) {
        const auto p = centered(a, af, i);
        if (dot(p, p) > dot(first, first))
            first = p;
    }
    for (qsizetype i = 0; i < a.positions.size(); i += 3) {
        const auto p = centered(a, af, i);
        const auto u = cross(first, p), v = cross(first, second);
        if (dot(u, u) > dot(v, v))
            second = p;
    }
    const auto area = cross(first, second);
    if (dot(area, area) <= std::pow(tolMm, 4))
        return false;
    const double r1 = std::sqrt(dot(first, first)), r2 = std::sqrt(dot(second, second));
    const double angle = dot(first, second);
    const auto anchored = aligned(a, af, anchorAxes(first, second));
    const auto anchorGrid = shapeGrid(anchored, tolMm);
    QVector<ShapePoint> starts, ends;
    QSet<PointKey> seenStarts, seenEnds;
    for (qsizetype i = 0; i < b.positions.size(); i += 3) {
        const auto p = centered(b, bf, i);
        const double radius = std::sqrt(dot(p, p));
        const auto key = bucket(p, tolMm / 32);
        if (std::abs(radius - r1) <= tolMm && !seenStarts.contains(key)) {
            starts.append(p);
            seenStarts.insert(key);
        }
        if (std::abs(radius - r2) <= tolMm && !seenEnds.contains(key)) {
            ends.append(p);
            seenEnds.insert(key);
        }
    }
    // Bound the fallback on highly tessellated near-symmetric models. An inconclusive
    // comparison leaves the files separate.
    constexpr int maxAnchorChecks = 512;
    constexpr int maxPairChecks = 500000;
    int anchorChecks = 0, pairChecks = 0;
    const double minAreaSquared = std::pow(tolMm, 4);
    for (const auto &start : starts) {
        for (const auto &end : ends) {
            if (++pairChecks > maxPairChecks)
                return false;
            const auto perpendicular = cross(start, end);
            if (std::abs(dot(start, end) - angle) > tolMm * (r1 + r2)
                || dot(perpendicular, perpendicular) <= minAreaSquared)
                continue;
            if (++anchorChecks > maxAnchorChecks)
                return false;
            if (matches(anchored, anchorGrid, anchorAxes(start, end)))
                return true;
        }
    }
    return false;
} catch (const std::bad_alloc &) {
    return false;
}
