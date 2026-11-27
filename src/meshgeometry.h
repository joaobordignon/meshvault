#pragma once

// The loaded mesh as Qt Quick 3D geometry, registered to QML as
// `MeshGeometry` (import MeshVault). Owned by the mesh worker (codex).
// Loads off the GUI thread (QtConcurrent) so big files never freeze the UI.

#include <QFutureWatcher>
#include <QQuick3DGeometry>
#include <QVector3D>

#include "meshloader.h"

class MeshGeometry : public QQuick3DGeometry {
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    // When true the geometry is rebuilt as a Lines primitive of triangle edges.
    Q_PROPERTY(bool wireframe READ wireframe WRITE setWireframe NOTIFY wireframeChanged)
    Q_PROPERTY(qint64 triangles READ triangles NOTIFY statusChanged)
    Q_PROPERTY(double volume READ volume NOTIFY statusChanged)
    Q_PROPERTY(bool manifold READ manifold NOTIFY statusChanged)
    Q_PROPERTY(QVector3D size READ size NOTIFY statusChanged)
    Q_PROPERTY(QVector3D center READ center NOTIFY statusChanged)
    // Half the bbox diagonal, for framing the camera.
    Q_PROPERTY(float radius READ radius NOTIFY statusChanged)

public:
    enum Status { Null, Loading, Ready, Error };
    Q_ENUM(Status)

    explicit MeshGeometry(QQuick3DObject *parent = nullptr);

    QString source() const { return m_source; }
    void setSource(const QString &source);   // accepts a path or file:// URL
    Status status() const { return m_status; }
    QString error() const { return m_data.stats.error; }
    bool wireframe() const { return m_wireframe; }
    void setWireframe(bool on);
    qint64 triangles() const { return m_data.stats.triangles; }
    double volume() const { return m_data.stats.volumeMm3; }
    bool manifold() const { return m_data.stats.manifold; }
    QVector3D size() const { return m_data.stats.size(); }
    QVector3D center() const { return (m_data.stats.bboxMin + m_data.stats.bboxMax) / 2; }
    float radius() const { return m_data.stats.size().length() / 2; }

signals:
    void sourceChanged();
    void statusChanged();
    void wireframeChanged();

private:
    void rebuild();

    QString m_source;
    Status m_status = Null;
    bool m_wireframe = false;
    MeshData m_data;
    QFutureWatcher<MeshData> m_watcher;
};
