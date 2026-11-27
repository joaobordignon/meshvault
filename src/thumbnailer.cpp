#include "thumbnailer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QQuaternion>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <queue>

namespace {

constexpr int kRenderVersion = 2;
constexpr int kSampleScale = 2;
constexpr int kMaxSide = 1024;
constexpr qsizetype kTriangleBudget = 500'000;
const QSize kDefaultSize(256, 256);

struct Point {
    double x, y, z;
};

using Triangle = std::array<Point, 3>;

class Camera {
public:
    explicit Camera(const MeshStats &stats)
    {
        const auto rotation = QQuaternion::fromEulerAngles(-25, 35, 0);
        const auto meshOrientation = QQuaternion::fromEulerAngles(-90, 0, 0);
        const auto view = rotation.conjugated() * meshOrientation;
        axes[0] = view.conjugated().rotatedVector(QVector3D(1, 0, 0));
        axes[1] = view.conjugated().rotatedVector(QVector3D(0, 1, 0));
        axes[2] = view.conjugated().rotatedVector(QVector3D(0, 0, 1));
        for (int axis = 0; axis < 3; ++axis)
            center[axis] = (double(stats.bboxMin[axis]) + stats.bboxMax[axis]) / 2;
    }

    Point project(const float *vertex) const
    {
        const std::array<double, 3> relative{
            vertex[0] - center[0], vertex[1] - center[1], vertex[2] - center[2]
        };
        const auto dot = [&relative](const QVector3D &axis) {
            return relative[0] * axis.x() + relative[1] * axis.y() + relative[2] * axis.z();
        };
        return {dot(axes[0]), -dot(axes[1]), dot(axes[2])};
    }

private:
    QVector3D axes[3];
    double center[3];
};

double edge(const Point &a, const Point &b, double x, double y)
{
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

QRgb shade(const Triangle &triangle)
{
    const auto &[a, b, c] = triangle;
    const Point u{b.x - a.x, b.y - a.y, b.z - a.z};
    const Point v{c.x - a.x, c.y - a.y, c.z - a.z};
    Point normal{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    const double length = std::hypot(normal.x, normal.y, normal.z);
    const double side = normal.z < 0 ? -1 : 1;
    normal = {normal.x * side / length, normal.y * side / length, normal.z * side / length};
    const auto light = [&normal](double x, double y, double z) {
        return std::max(0.0, (normal.x * x + normal.y * y + normal.z * z) / std::hypot(x, y, z));
    };
    const int tone = qRound(90 + 85 * normal.z + 22 * light(-0.6, -0.7, 0.9)
                            + 8 * light(0.9, 0.5, 0.7) + 5 * light(0.4, -0.7, -0.4));
    return qRgb(tone, tone, tone + 8);
}

void rasterize(QImage &image, QVector<float> &depth, Triangle triangle,
               double scale, double centerX, double centerY, double depthScale)
{
    const double projectedArea = edge(triangle[0], triangle[1], triangle[2].x, triangle[2].y);
    if (projectedArea == 0)
        return;
    const QRgb color = shade(triangle);
    if (projectedArea < 0)
        std::swap(triangle[1], triangle[2]);
    for (auto &point : triangle) {
        point.x = (point.x - centerX) * scale + image.width() / 2.0;
        point.y = (point.y - centerY) * scale + image.height() / 2.0;
        point.z *= depthScale;
    }

    const auto &[a, b, c] = triangle;
    const double area = edge(a, b, c.x, c.y);
    if (area <= 0)
        return;
    const int left = std::max(0, int(std::ceil(std::min({a.x, b.x, c.x}) - 0.5)));
    const int right = std::min(image.width() - 1, int(std::floor(std::max({a.x, b.x, c.x}) - 0.5)));
    const int top = std::max(0, int(std::ceil(std::min({a.y, b.y, c.y}) - 0.5)));
    const int bottom = std::min(image.height() - 1, int(std::floor(std::max({a.y, b.y, c.y}) - 0.5)));
    for (int y = top; y <= bottom; ++y) {
        auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(y));
        auto *zBuffer = depth.data() + y * image.width();
        double w0 = edge(b, c, left + 0.5, y + 0.5);
        double w1 = edge(c, a, left + 0.5, y + 0.5);
        double w2 = edge(a, b, left + 0.5, y + 0.5);
        for (int x = left; x <= right; ++x) {
            if (w0 >= -1e-8 && w1 >= -1e-8 && w2 >= -1e-8) {
                const float z = float((w0 * a.z + w1 * b.z + w2 * c.z) / area);
                if (z > zBuffer[x]) {
                    zBuffer[x] = z;
                    pixels[x] = color;
                }
            }
            w0 -= c.y - b.y;
            w1 -= a.y - c.y;
            w2 -= b.y - a.y;
        }
    }
}

bool supportedSize(const QSize &size)
{
    return !size.isEmpty() && size.width() <= kMaxSide && size.height() <= kMaxSide;
}

QString tr(const char *message)
{
    return QCoreApplication::translate("Thumbnailer", message);
}

struct ThumbnailResult {
    QImage image;
    QString error;
};

class ThumbnailResponse : public QQuickImageResponse {
public:
    ThumbnailResponse(QThreadPool *pool, const QString &path, const QSize &size)
    {
        connect(&m_watcher, &QFutureWatcher<ThumbnailResult>::finished, this, [this] {
            if (!m_watcher.isCanceled())
                m_result = m_watcher.result();
            emit finished();
        });
        m_watcher.setFuture(QtConcurrent::run(pool, [path, size] {
            ThumbnailResult result;
            result.image = Thumbnailer::thumbnail(path, size, &result.error);
            return result;
        }));
    }

    QQuickTextureFactory *textureFactory() const override
    {
        return m_result.image.isNull() ? nullptr : QQuickTextureFactory::textureFactoryForImage(m_result.image);
    }

    QString errorString() const override { return m_result.error; }
    void cancel() override { m_watcher.cancel(); }

private:
    QFutureWatcher<ThumbnailResult> m_watcher;
    ThumbnailResult m_result;
};

} // namespace

QImage Thumbnailer::render(const MeshData &mesh, const QSize &size)
{
    if (!mesh.ok() || mesh.positions.isEmpty() || mesh.positions.size() % 9 != 0 || !supportedSize(size))
        return {};

    const Camera camera(mesh.stats);
    const auto triangleAt = [&camera, &mesh](qsizetype index) {
        const float *vertices = mesh.positions.constData() + index * 9;
        return Triangle{camera.project(vertices), camera.project(vertices + 3), camera.project(vertices + 6)};
    };
    const qsizetype count = mesh.positions.size() / 9;
    const double infinity = std::numeric_limits<double>::infinity();
    double left = infinity, top = infinity, right = -infinity, bottom = -infinity, maxDepth = 0;
    using Candidate = std::pair<double, qsizetype>;
    std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> largest;
    constexpr qsizetype distributedBudget = kTriangleBudget / 5;
    const bool decimate = count > kTriangleBudget;
    std::vector<qsizetype> distributed;
    for (qsizetype i = 0; i < count; ++i) {
        const auto triangle = triangleAt(i);
        for (const auto &point : triangle) {
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
                return {};
            left = std::min(left, point.x);
            right = std::max(right, point.x);
            top = std::min(top, point.y);
            bottom = std::max(bottom, point.y);
            maxDepth = std::max(maxDepth, std::abs(point.z));
        }
        if (!decimate)
            continue;
        // Keep broad visible faces and spread the remaining samples across the entire mesh.
        if (i == qsizetype(qint64(distributed.size()) * count / distributedBudget)) {
            distributed.push_back(i);
            continue;
        }
        const Candidate candidate{std::abs(edge(triangle[0], triangle[1], triangle[2].x, triangle[2].y)), i};
        if (largest.size() == kTriangleBudget - distributedBudget) {
            if (candidate <= largest.top())
                continue;
            largest.pop();
        }
        largest.push(candidate);
    }

    const QSize supersampled = size * kSampleScale;
    // Fit the projected vertices so the framing never includes empty sphere or box corners.
    const double pixelsPerUnit = 0.88 / std::max((right - left) / supersampled.width(),
                                                 (bottom - top) / supersampled.height());
    if (!std::isfinite(pixelsPerUnit))
        return {};
    QImage image(supersampled, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    image.fill(Qt::transparent);
    QVector<float> depth(qsizetype(image.width()) * image.height(), -std::numeric_limits<float>::infinity());
    const auto draw = [&](qsizetype index) {
        rasterize(image, depth, triangleAt(index), pixelsPerUnit, (left + right) / 2,
                  (top + bottom) / 2, maxDepth > 0 ? 1 / maxDepth : 1);
    };
    if (decimate) {
        std::vector<qsizetype> ranked;
        ranked.reserve(largest.size());
        while (!largest.empty()) {
            ranked.push_back(largest.top().second);
            largest.pop();
        }
        for (auto it = ranked.rbegin(); it != ranked.rend(); ++it)
            draw(*it);
        for (const auto index : distributed)
            draw(index);
    } else {
        for (qsizetype i = 0; i < count; ++i)
            draw(i);
    }
    return image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QString Thumbnailer::cachePath(const QString &file, const QString &cacheDir)
{
    const QFileInfo info(file);
    const QByteArray key = QDir::cleanPath(info.absoluteFilePath()).toUtf8() + '|'
        + QByteArray::number(info.size()) + '|'
        + QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + '|'
        + QByteArray::number(kRenderVersion);
    const QString name = QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex())
        + QStringLiteral(".png");
    const QString directory = cacheDir.isEmpty()
        ? QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)).filePath("meshvault/thumbs")
        : cacheDir;
    return QDir(directory).filePath(name);
}

QImage Thumbnailer::thumbnail(const QString &file, const QSize &size, QString *error, const QString &cacheDir)
{
    if (error)
        error->clear();
    if (!supportedSize(size)) {
        if (error)
            *error = tr("Thumbnail dimensions must be between 1 and %1 pixels.").arg(kMaxSide);
        return {};
    }
    if (!QFileInfo(file).isFile()) {
        if (error)
            *error = tr("Mesh file not found: %1").arg(file);
        return {};
    }

    const auto basePath = cachePath(file, cacheDir);
    const auto path = size == kDefaultSize ? basePath : QFileInfo(basePath).dir().filePath(
        QStringLiteral("%1x%2/%3").arg(size.width()).arg(size.height()).arg(QFileInfo(basePath).fileName()));
    const QImage cached(path, "PNG");
    if (cached.size() == size)
        return cached.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    const auto mesh = MeshLoader::load(file);
    if (!mesh.ok()) {
        if (error)
            *error = mesh.stats.error;
        return {};
    }
    QImage image;
    try {
        image = render(mesh, size);
    } catch (const std::bad_alloc &) {
        // Leave the image empty so the provider can report the render failure.
    }
    if (image.isNull()) {
        if (error)
            *error = tr("A thumbnail could not be rendered.");
        return {};
    }

    // The file may have changed while rendering, so only publish a cache entry for the same version.
    if (cachePath(file, cacheDir) == basePath && QDir().mkpath(QFileInfo(path).absolutePath())) {
        QSaveFile output(path);
        if (output.open(QIODevice::WriteOnly) && image.save(&output, "PNG"))
            output.commit();
    }
    return image;
}

ThumbnailProvider::ThumbnailProvider()
{
    m_pool.setMaxThreadCount(3);
}

QQuickImageResponse *ThumbnailProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    const auto suffix = id.indexOf("?v=");
    const QString path = QUrl::fromPercentEncoding(id.left(suffix < 0 ? id.size() : suffix).toUtf8());
    const QSize size(requestedSize.width() > 0 ? requestedSize.width() : kDefaultSize.width(),
                     requestedSize.height() > 0 ? requestedSize.height() : kDefaultSize.height());
    return new ThumbnailResponse(&m_pool, path, size);
}
