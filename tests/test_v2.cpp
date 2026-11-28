#include "launcher.h"
#include "library.h"
#include "searchquery.h"
#include "testregistry.h"
#include "thumbnailer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <memory>

namespace {

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.flush();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class ScopedEnvironment {
public:
    ScopedEnvironment(const char *name, const QByteArray &value)
        : m_name(name), m_previous(qgetenv(name))
    {
        qputenv(name, value);
    }

    ~ScopedEnvironment()
    {
        if (m_previous.isNull())
            qunsetenv(m_name);
        else
            qputenv(m_name, m_previous);
    }

private:
    const char *m_name;
    QByteArray m_previous;
};

constexpr auto kCubeObj =
    "v 0 0 0\nv 10 0 0\nv 10 10 0\nv 0 10 0\n"
    "v 0 0 10\nv 10 0 10\nv 10 10 10\nv 0 10 10\n"
    "f 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 2 3 7 6\nf 3 4 8 7\nf 4 1 5 8\n";

} // namespace

class ExplorerTests : public QObject {
    Q_OBJECT

private slots:
    void query_data()
    {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<bool>("match");
        QTest::newRow("free-words") << QString("prototype MODELS mechanical webcam") << true;
        QTest::newRow("unknown-field") << QString("version:two") << true;
        QTest::newRow("unknown-field-missing") << QString("version:one") << false;
        QTest::newRow("all-terms") << QString("prototype absent") << false;
        QTest::newRow("quoted") << QString("\"camera mount\"") << true;
        QTest::newRow("phrase-order") << QString("\"mount camera\"") << false;
        QTest::newRow("negation") << QString("camera -spacer -\"mount camera\"") << true;
        QTest::newRow("negated-phrase") << QString("-\"camera mount\"") << false;
        QTest::newRow("tag-exact") << QString("#Webcam") << true;
        QTest::newRow("tag-partial") << QString("#web") << false;
        QTest::newRow("tag-plural") << QString("#DRAGON") << true;
        QTest::newRow("tag-singular") << QString("#mounts") << true;
        QTest::newRow("tag-phrase") << QString("#\"flexi dragon\"") << true;
        QTest::newRow("tag-fragment") << QString("#ragon") << false;
        QTest::newRow("ext-cat") << QString("ext:3MF cat:\"Mechanical parts\"") << true;
        QTest::newRow("wrong-ext") << QString("ext:3mf ext:obj") << false;
        QTest::newRow("wrong-cat") << QString("cat:art") << false;
        QTest::newRow("size") << QString("size>10 size>200 size<260 size<400") << true;
        QTest::newRow("size-exclusive") << QString("size>250") << false;
        QTest::newRow("size-exclusive-upper") << QString("size<250") << false;
        QTest::newRow("tri-k-m") << QString("tri>100K tri<0.2m") << true;
        QTest::newRow("tri-exclusive") << QString("tri>150k") << false;
        QTest::newRow("tri-exclusive-upper") << QString("tri<150000") << false;
        QTest::newRow("flags") << QString("is:fav is:dup is:broken") << true;
        QTest::newRow("unknown-is") << QString("is:future") << false;
    }

    void query()
    {
        QFETCH(QString, expression);
        QFETCH(bool, match);
        LibraryEntry entry;
        entry.name = "Camera Mount prototype version:two.3mf";
        entry.ext = "3mf";
        entry.path = "/tmp/models/" + entry.name;
        entry.category = "Mechanical parts";
        entry.tags = {"Webcam", "Mount", "mini flexi dragons"};
        entry.dims = QVector3D(25, 250, 150);
        entry.triangles = 150000;
        entry.favorite = true;
        entry.duplicateOf = "/tmp/other.3mf";
        entry.health = {"open mesh"};
        const auto parsed = SearchQuery::parse(expression);
        QVERIFY(!parsed.isEmpty());
        QCOMPARE(parsed.matches(entry), match);
    }

    void absentMetadata()
    {
        QVERIFY(SearchQuery::parse(" \t \"\"").isEmpty());
        const LibraryEntry unknown;
        QVERIFY(!SearchQuery::parse("size<50").matches(unknown));
        QVERIFY(!SearchQuery::parse("tri<50").matches(unknown));
        QVERIFY(!SearchQuery::parse("is:fav").matches(unknown));
        QVERIFY(!SearchQuery::parse("is:dup").matches(unknown));
        QVERIFY(!SearchQuery::parse("is:broken").matches(unknown));
    }

    void explorerModel()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath("gear_2.stl");
        const auto b = dir.filePath("gear_10.stl");
        const auto c = dir.filePath("block.obj");
        const QJsonArray fixture{
            QJsonObject{{"path", a}, {"size", 300}, {"triangles", 824},
                        {"dims", QJsonArray{69, 165.2, 28.8}}, {"volumeMm3", 12300},
                        {"category", "Mechanical"}, {"modified", "2026-11-20T13:00:00Z"},
                        {"tags", QJsonArray{"mount", "webcam"}}, {"favorite", true}},
            QJsonObject{{"path", b}, {"size", 200}, {"triangles", 500}, {"category", "Mechanical"},
                        {"tags", QJsonArray{"MOUNT", "MOUNT"}}, {"duplicateOf", a},
                        {"health", QJsonArray{"open mesh"}}, {"modified", "2026-11-21T13:00:00Z"}},
            QJsonObject{{"path", c}, {"size", 100}, {"triangles", 400},
                        {"health", QJsonArray{"open mesh"}}, {"modified", "2026-11-19T13:00:00Z"}}
        };
        QVERIFY(writeFile(dir.filePath("library.json"), QJsonDocument(QJsonObject{{"version", 2}, {"entries", fixture}}).toJson()));
        Library library(dir.path());
        QCOMPARE(library.get(1).value("path").toString(), a);
        library.setSort("-name");
        QCOMPARE(library.get(0).value("path").toString(), b);
        library.setSort("-modified");
        QCOMPARE(library.get(0).value("path").toString(), b);
        library.setSort("size");
        QCOMPARE(library.get(0).value("path").toString(), c);
        library.setSort("-triangles");
        QCOMPARE(library.get(0).value("path").toString(), a);
        library.setSort("other");
        QCOMPARE(library.sort(), QString("-triangles"));

        library.setFilter("ext:obj");
        QCOMPARE(library.rowCount(), 1);
        QCOMPARE(library.viewCount(""), 3);
        QCOMPARE(library.viewCount(":favorites"), 1);
        QCOMPARE(library.viewCount(":cleanup"), 2);
        QCOMPARE(library.viewCount(":duplicates"), 1);
        QCOMPARE(library.viewCount(":unhealthy"), 2);
        QCOMPARE(library.viewCount("mechanical"), 2);
        QCOMPARE(library.viewCount("#mount"), 2);
        QCOMPARE(library.viewCount(":trash"), 0);
        const auto tags = library.topTags(1);
        QCOMPARE(tags.size(), 1);
        QCOMPARE(tags.first().toMap().value("tag").toString().toLower(), QString("mount"));
        QCOMPARE(tags.first().toMap().value("count").toInt(), 2);

        QCOMPARE(library.entry(QUrl::fromLocalFile(a).toString()).value("path").toString(), a);
        QVERIFY(library.entry(dir.filePath("missing")).isEmpty());
        const auto summary = library.agentSummary(a);
        QVERIFY(summary.startsWith(QStringLiteral("**gear\\_2.stl** — `%1`\n- STL · ").arg(a)));
        QVERIFY(summary.contains("824 triangles"));
        QVERIFY(summary.contains("cm³"));
        QVERIFY(summary.contains("tags: #mount #webcam"));
        QVERIFY(summary.contains("category: Mechanical · health: ok"));

        library.setFilter("is:fav");
        QCOMPARE(library.rowCount(), 1);
        library.toggleFavorite(a);
        QCOMPARE(library.rowCount(), 0);
        library.toggleFavorite(c);
        QCOMPARE(library.get(0).value("path").toString(), c);
        library.markOpened(a);
        library.markOpened(c);
        QCOMPARE(library.viewCount(":recent"), 2);
        library.setFilter({});
        library.setSort("name");
        library.setView(":recent");
        QCOMPARE(library.get(0).value("path").toString(), c);
    }

    void rescanRefreshesTagsAndWarmsThumbnails()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const ScopedEnvironment cache("XDG_CACHE_HOME", dir.filePath("cache").toUtf8());
        const auto root = dir.filePath("Work");
        const auto project = dir.filePath("Work/print storage/skeleton dragon_stls/models/export");
        QVERIFY(QDir().mkpath(project));
        const auto path = QDir(project).filePath("wheel.obj");
        QVERIFY(writeFile(path, kCubeObj));
        const auto data = dir.filePath("index");
        QVERIFY(QDir().mkpath(data));
        const QJsonObject config{{"directories", QJsonArray{root}}};
        const QJsonArray oldEntries{QJsonObject{{"path", path}, {"tags", QJsonArray{"obsolete"}}}};
        QVERIFY(writeFile(QDir(data).filePath("config.json"), QJsonDocument(config).toJson()));
        QVERIFY(writeFile(QDir(data).filePath("library.json"), QJsonDocument(oldEntries).toJson()));
        Library library(data);
        QCOMPARE(library.entry(path).value("tags").toStringList(), QStringList{"obsolete"});

        QSignalSpy scanningChanged(&library, &Library::scanningChanged);
        library.scan();
        QTRY_COMPARE(scanningChanged.size(), 2);
        QCOMPARE(library.entry(path).value("tags").toStringList(), QStringList{"skeleton dragon"});
        const auto thumbnail = Thumbnailer::cachePath(path);
        QTRY_VERIFY(QFileInfo::exists(thumbnail));
        QVERIFY(!QImage(thumbnail, "PNG").isNull());
    }

    void thumbnailAndCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("cube.obj");
        QVERIFY(writeFile(path, kCubeObj));
        QString error;
        const auto image = Thumbnailer::thumbnail(path, QSize(256, 256), &error, dir.path());
        QVERIFY2(!image.isNull(), qPrintable(error));
        QCOMPARE(image.format(), QImage::Format_ARGB32_Premultiplied);
        for (const auto point : {QPoint(0, 0), QPoint(255, 0), QPoint(0, 255), QPoint(255, 255)})
            QCOMPARE(image.pixelColor(point).alpha(), 0);
        QCOMPARE(image.pixelColor(128, 128).alpha(), 255);

        QRect bounds;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (qAlpha(image.pixel(x, y)) != 0)
                    bounds |= QRect(x, y, 1, 1);
            }
        }
        QVERIFY(qAbs(std::max(bounds.width(), bounds.height()) - qRound(0.88 * image.width())) <= 2);
        QVERIFY(qAbs(bounds.center().x() - image.rect().center().x()) <= 1);
        QVERIFY(qAbs(bounds.center().y() - image.rect().center().y()) <= 1);

        QSet<QRgb> shades;
        for (int y = 20; y < 236; y += 4) {
            for (int x = 20; x < 236; x += 4) {
                const auto pixel = image.pixel(x, y);
                if (qAlpha(pixel) == 255)
                    shades.insert(pixel);
            }
        }
        QVERIFY(shades.size() >= 3);
        const auto cache = Thumbnailer::cachePath(path, dir.path());
        QVERIFY(QFileInfo::exists(cache));
        QCOMPARE(Thumbnailer::thumbnail(path, QSize(256, 256), &error, dir.path()), image);
        QCOMPARE(Thumbnailer::thumbnail(path, QSize(64, 96), &error, dir.path()).size(), QSize(64, 96));
        QVERIFY(writeFile(path, QByteArray(kCubeObj) + "# changed\n"));
        QVERIFY(Thumbnailer::cachePath(path, dir.path()) != cache);
    }

    void thumbnailProvider()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const ScopedEnvironment cache("XDG_CACHE_HOME", dir.path().toUtf8());
        const auto path = dir.filePath("cube ?v=1.obj");
        QVERIFY(writeFile(path, kCubeObj));
        ThumbnailProvider provider;
        const auto id = QString::fromLatin1(QUrl::toPercentEncoding(path)) + "?v=42";
        const std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(id, {}));
        QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
        QTRY_COMPARE(finished.size(), 1);
        const std::unique_ptr<QQuickTextureFactory> texture(response->textureFactory());
        QVERIFY2(texture != nullptr, qPrintable(response->errorString()));
        QCOMPARE(texture->textureSize(), QSize(256, 256));

        const auto missingPath = dir.filePath("missing.obj");
        const std::unique_ptr<QQuickImageResponse> failure(
            provider.requestImageResponse(QString::fromLatin1(QUrl::toPercentEncoding(missingPath)), QSize(40, 40)));
        QSignalSpy failed(failure.get(), &QQuickImageResponse::finished);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failure->textureFactory() == nullptr);
        QVERIFY(!failure->errorString().isEmpty());
    }

    void desktopExec()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto dataHome = dir.filePath("share");
        const auto dataSystem = dir.filePath("system-share");
        const ScopedEnvironment data("XDG_DATA_HOME", dataHome.toUtf8());
        const ScopedEnvironment system("XDG_DATA_DIRS", dataSystem.toUtf8());
        const auto apps = QDir(dataHome).filePath("applications");
        QVERIFY(QDir().mkpath(apps));

        const auto script = dir.filePath("capture arguments");
        const auto recording = dir.filePath("argv");
        QVERIFY(writeFile(script, "#!/bin/sh\nrecord=$1\nshift\nprintf '%s\\n' \"$@\" > \"$record\"\n"));
        QVERIFY(QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const auto path = dir.filePath("mesh space #1.stl");
        QVERIFY(writeFile(path, "test"));
        const auto desktop = QByteArray("[Desktop Entry]\nType=Application\nName=Mesh Test\nIcon=mesh-test\n")
            + "MimeType=application/sla;\nExec=\"" + script.toUtf8() + "\" \"" + recording.toUtf8()
            + "\" \"two words\" %F %u %% %i %c %k \"\"\n";
        QVERIFY(writeFile(QDir(apps).filePath("mesh-v2-test.desktop"), desktop));
        QVERIFY(writeFile(QDir(apps).filePath("meshvault.desktop"), desktop));
        QVERIFY(writeFile(QDir(apps).filePath("hidden-v2-test.desktop"), desktop + "Hidden=true\n"));
        QVERIFY(writeFile(QDir(apps).filePath("nodisplay-v2-test.desktop"), desktop + "NoDisplay=true\n"));
        QVERIFY(writeFile(QDir(apps).filePath("f3d-plugin-v2-test.desktop"), desktop));
        QVERIFY(writeFile(QDir(apps).filePath("tryexec-v2-test.desktop"), desktop + "TryExec=/nonexistent/v2-test\n"));
        QVERIFY(QDir().mkpath(QDir(dataSystem).filePath("applications")));
        QVERIFY(writeFile(QDir(dataSystem).filePath("applications/hidden-v2-test.desktop"), desktop));

        Launcher launcher;
        const auto listed = launcher.openWithApps(path);
        QStringList ids;
        for (const auto &item : listed)
            ids.append(item.toMap().value("id").toString());
        QVERIFY(ids.contains("mesh-v2-test.desktop"));
        QVERIFY(!ids.contains("meshvault.desktop"));
        QVERIFY(!ids.contains("hidden-v2-test.desktop"));
        QVERIFY(!ids.contains("nodisplay-v2-test.desktop"));
        QVERIFY(!ids.contains("f3d-plugin-v2-test.desktop"));
        QVERIFY(!ids.contains("tryexec-v2-test.desktop"));

        QSignalSpy sent(&launcher, &Launcher::sent);
        QVERIFY(launcher.openWith("mesh-v2-test.desktop", path));
        QCOMPARE(sent.size(), 1);
        QTRY_COMPARE(readFile(recording), QByteArray("two words\n") + path.toUtf8() + '\n'
            + QUrl::fromLocalFile(path).toEncoded() + "\n%\n\n");

        QSignalSpy failed(&launcher, &Launcher::failed);
        QVERIFY(!launcher.openWith("unregistered.desktop", path));
        QCOMPARE(failed.size(), 1);
    }
};

REGISTER_TEST(ExplorerTests)
#include "test_v2.moc"
