#include "meshgeometry.h"

#include <QHash>
#include <QUrl>
#include <QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cstring>

namespace {

using Position = std::array<float, 3>;

struct Edge {
    Position first;
    Position second;

    bool operator==(const Edge &other) const
    {
        return first == other.first && second == other.second;
    }
};

size_t qHash(const Edge &edge, size_t seed = 0)
{
    return qHashRange(edge.second.begin(), edge.second.end(),
                      qHashRange(edge.first.begin(), edge.first.end(), seed));
}

QByteArray lineVertices(const QVector<float> &positions)
{
    QHash<Edge, bool> edges;
    QByteArray vertices;
    for (qsizetype i = 0; i < positions.size(); i += 9) {
        Position points[3];
        for (int p = 0; p < 3; ++p)
            std::copy_n(positions.constData() + i + 3 * p, 3, points[p].begin());

        for (int p = 0; p < 3; ++p) {
            const auto [first, second] = std::minmax(points[p], points[(p + 1) % 3]);
            if (first == second)
                continue;
            if (edges.tryEmplace(Edge{first, second}, true).inserted) {
                vertices.append(reinterpret_cast<const char *>(first.data()), 3 * sizeof(float));
                vertices.append(reinterpret_cast<const char *>(second.data()), 3 * sizeof(float));
            }
        }
    }
    return vertices;
}

} // namespace

MeshGeometry::MeshGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent)
{
    connect(&m_watcher, &QFutureWatcher<MeshData>::finished, this, [this] {
        // A default QFuture counts as finished, so clearing the source makes
        // the watcher report a "finished" load with no result; result() on it
        // dereferences nothing. Only take a result from the load still wanted.
        const QFuture<MeshData> future = m_watcher.future();
        if (m_status != Loading || !future.isFinished() || future.isCanceled()
            || future.resultCount() == 0)
            return;
        m_data = future.result();
        m_status = m_data.ok() ? Ready : Error;
        rebuild();
        emit statusChanged();
    });
}

void MeshGeometry::setSource(const QString &source)
{
    if (source == m_source)
        return;

    // Detaching the watcher drops pending notifications from the previous load;
    // the empty future it is left on is ignored by the finished handler.
    m_watcher.setFuture(QFuture<MeshData>());
    m_source = source;
    m_data = {};
    m_status = source.isEmpty() ? Null : Loading;
    rebuild();

    if (m_status == Loading) {
        const QUrl url(source);
        const auto path = url.isLocalFile() ? url.toLocalFile() : source;
        m_watcher.setFuture(QtConcurrent::run([path] { return MeshLoader::load(path); }));
    }

    emit sourceChanged();
    emit statusChanged();
}

void MeshGeometry::setWireframe(bool on)
{
    if (on == m_wireframe)
        return;
    m_wireframe = on;
    rebuild();
    emit wireframeChanged();
}

void MeshGeometry::rebuild()
{
    clear();
    if (m_status == Ready) {
        using Attribute = QQuick3DGeometry::Attribute;
        constexpr int positionBytes = 3 * sizeof(float);
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        if (m_wireframe) {
            setPrimitiveType(PrimitiveType::Lines);
            setStride(positionBytes);
            setVertexData(lineVertices(m_data.positions));
        } else {
            setPrimitiveType(PrimitiveType::Triangles);
            setStride(2 * positionBytes);
            addAttribute(Attribute::NormalSemantic, positionBytes, Attribute::F32Type);
            QByteArray vertices(m_data.positions.size() * 2 * sizeof(float), Qt::Uninitialized);
            auto *destination = vertices.data();
            for (qsizetype i = 0; i < m_data.positions.size(); i += 3) {
                std::memcpy(destination, m_data.positions.constData() + i, positionBytes);
                std::memcpy(destination + positionBytes, m_data.normals.constData() + i, positionBytes);
                destination += 2 * positionBytes;
            }
            setVertexData(vertices);
        }
        setBounds(m_data.stats.bboxMin, m_data.stats.bboxMax);
    }
    update();
}
