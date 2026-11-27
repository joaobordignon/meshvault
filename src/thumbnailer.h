#pragma once

// Thumbnails for the grid, rendered on the CPU so they work on worker
// threads, in the CLI, and without a GPU context. Cached as PNG in
// ~/.cache/meshvault/thumbs/<sha1 of path|size|mtime|renderVersion>.png.
// QML asks for "image://thumbs/<percent-encoded absolute path>".
// Owned by codex.

#include <QImage>
#include <QQuickAsyncImageProvider>
#include <QSize>
#include <QThreadPool>

#include "meshloader.h"

namespace Thumbnailer {

// Flat-shaded, z-buffered, same camera angle as the viewer's home view
// (pitch -25°, yaw 35°, Z-up), mesh framed to fill ~85% of the image,
// neutral grey (#a3a3ab) on transparent background, simple key + fill light.
QImage render(const MeshData &mesh, const QSize &size);

// Cache path for a file (does not check existence). cacheDir empty = default.
QString cachePath(const QString &file, const QString &cacheDir = {});

// Cached thumbnail, rendering and storing it when missing or stale.
// Returns a null image (and sets *error) when the mesh can't be read.
QImage thumbnail(const QString &file, const QSize &size, QString *error = nullptr,
                 const QString &cacheDir = {});

}

class ThumbnailProvider : public QQuickAsyncImageProvider {
public:
    ThumbnailProvider();
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    // Separate small pool so thumbnail work never starves mesh loading.
    QThreadPool m_pool;
};
