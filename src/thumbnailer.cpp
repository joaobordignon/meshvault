#include "thumbnailer.h"
// STUB — codex implements.
QImage Thumbnailer::render(const MeshData &, const QSize &size) { QImage i(size, QImage::Format_ARGB32_Premultiplied); i.fill(Qt::transparent); return i; }
QString Thumbnailer::cachePath(const QString &, const QString &) { return {}; }
QImage Thumbnailer::thumbnail(const QString &, const QSize &size, QString *, const QString &) { return render({}, size); }
ThumbnailProvider::ThumbnailProvider() {}
QQuickImageResponse *ThumbnailProvider::requestImageResponse(const QString &, const QSize &) { return nullptr; }
