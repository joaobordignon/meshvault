#include "meshgeometry.h"
#include "meshloader.h"
#include "testregistry.h"

#include <QDataStream>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>
#include <QtEndian>
#include <QtTest>
#if __has_include(<QtGui/private/qzipwriter_p.h>)
#include <QtGui/private/qzipwriter_p.h>
#else
#include <QtCore/private/qzipwriter_p.h>
#endif

#include <array>

namespace {

const std::array<QVector3D, 8> cubeVertices{{
    {0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0},
    {0, 0, 10}, {10, 0, 10}, {10, 10, 10}, {0, 10, 10}
}};

const int cubeTriangles[][3] = {
    {0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7},
    {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5},
    {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}
};

QByteArray binaryCube(const QByteArray &name)
{
    QByteArray data = name.leftJustified(80, '\0', true);
    QDataStream stream(&data, QIODevice::Append);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
    stream << quint32(std::size(cubeTriangles));
    for (const auto &triangle : cubeTriangles) {
        stream << 1.0f << 0.0f << 0.0f;
        for (int index : triangle) {
            const auto &point = cubeVertices[index];
            stream << point.x() << point.y() << point.z();
        }
        stream << quint16(0);
    }
    return data;
}

QByteArray asciiCube(int count)
{
    QByteArray data("solid cube\r\n");
    for (int i = 0; i < count; ++i) {
        data += "  facet normal 1 0 0\n    outer loop\n";
        for (int index : cubeTriangles[i]) {
            const auto &point = cubeVertices[index];
            data += QByteArray("      vertex %1 %2 %3\n")
                .replace("%1", QByteArray::number(point.x()))
                .replace("%2", QByteArray::number(point.y()))
                .replace("%3", QByteArray::number(point.z()));
        }
        data += "    endloop\n  endfacet\n";
    }
    data += "endsolid cube\n";
    return data;
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush();
}

} // namespace

class MeshLoaderTests : public QObject {
    Q_OBJECT

private slots:
    void stlCube_data()
    {
        QTest::addColumn<QByteArray>("contents");
        QTest::newRow("binary") << binaryCube("cube");
        QTest::newRow("binary-solid-header") << binaryCube("solid cube");
        QTest::newRow("ascii") << asciiCube(12);
    }

    void stlCube()
    {
        QFETCH(QByteArray, contents);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("cube.STL");
        QVERIFY(writeFile(path, contents));
        QVERIFY(MeshLoader::isSupported(path));

        const auto mesh = MeshLoader::load(path);
        QVERIFY2(mesh.ok(), qPrintable(mesh.stats.error));
        QCOMPARE(mesh.stats.triangles, 12);
        QCOMPARE(mesh.stats.bboxMin, QVector3D());
        QCOMPARE(mesh.stats.bboxMax, QVector3D(10, 10, 10));
        QCOMPARE(mesh.stats.volumeMm3, 1000);
        QVERIFY(mesh.stats.manifold);
        QCOMPARE(mesh.positions.size(), 108);
        QCOMPARE(mesh.normals.size(), mesh.positions.size());
        QCOMPARE(mesh.normals.mid(0, 9), QVector<float>({0, 0, -1, 0, 0, -1, 0, 0, -1}));
        const auto stats = MeshLoader::stats(path);
        QVERIFY2(stats.ok(), qPrintable(stats.error));
        QCOMPARE(stats.triangles, mesh.stats.triangles);
        QCOMPARE(stats.volumeMm3, mesh.stats.volumeMm3);
        QCOMPARE(stats.manifold, mesh.stats.manifold);
    }

    void invalidStl()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("invalid.stl");
        QVERIFY(writeFile(path, binaryCube("solid cube").chopped(1)));
        QVERIFY(!MeshLoader::stats(path).ok());
        QVERIFY(!MeshLoader::load(path).ok());

        const auto ascii = asciiCube(12);
        QVERIFY(writeFile(path, ascii.left(ascii.indexOf("endsolid"))));
        QVERIFY(!MeshLoader::stats(path).ok());
    }

    void openBox()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("open.stl");
        QVERIFY(writeFile(path, asciiCube(10)));
        const auto stats = MeshLoader::stats(path);
        QVERIFY2(stats.ok(), qPrintable(stats.error));
        QCOMPARE(stats.triangles, 10);
        QVERIFY(!stats.manifold);
    }

    void objQuadsAndNegativeIndices()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("box.obj");
        QVERIFY(writeFile(path,
            "# A unit cube with six quad faces.\n"
            "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
            "v 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\n"
            "vt 0 0\nvn 0 0 1\n"
            "f -8/1/1 -5/1/1 -6/1/1 -7/1/1 # Bottom\n"
            "f 5//1 6//1 7//1 8//1\n"
            "f 1 2 6 5\n"
            "f 2/1 3/1 7/1 6/1\n"
            "f 3 4 8 7\nf 4 1 5 8\n"));
        auto stats = MeshLoader::stats(path);
        QVERIFY2(stats.ok(), qPrintable(stats.error));
        QCOMPARE(stats.triangles, 12);
        QCOMPARE(stats.size(), QVector3D(1, 1, 1));
        QCOMPARE(stats.volumeMm3, 1);
        QVERIFY(stats.manifold);

        QVERIFY(writeFile(path, "v 0 0 0\nf -2 1 1\n"));
        QVERIFY(!MeshLoader::stats(path).ok());
    }

    void threeMfTransformsAndUnits()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("parts.3mf");
        {
            QZipWriter zip(path);
            zip.addFile("_rels/.rels", QByteArray(
                "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n"
                " <Relationship Id=\"rel1\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\" Target=\"/3D/root.model\"/>\n"
                "</Relationships>"));
            zip.addFile("3D/root.model", QByteArray(
                "<model unit=\"inch\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\"\n"
                " xmlns:p=\"http://schemas.microsoft.com/3dmanufacturing/production/2015/06\">\n"
                " <resources>\n"
                "  <object id=\"1\"><components>\n"
                "   <component objectid=\"2\" p:path=\"/3D/Objects/corner.model\" transform=\"1 0 0 0 1 0 0 0 1 2 0 0\"/>\n"
                "  </components></object>\n"
                " </resources>\n"
                " <build><item objectid=\"1\" transform=\"0 1 0 -1 0 0 0 0 1 5 3 1\"/></build>\n"
                "</model>"));
            zip.addFile("3D/Objects/corner.model", QByteArray(
                "<model unit=\"inch\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
                " <resources><object id=\"2\"><mesh>\n"
                "  <vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/></vertices>\n"
                "  <triangles><triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles>\n"
                " </mesh></object></resources>\n"
                "</model>"));
            zip.close();
            QCOMPARE(zip.status(), QZipWriter::NoError);
        }

        const auto mesh = MeshLoader::load(path);
        QVERIFY2(mesh.ok(), qPrintable(mesh.stats.error));
        QCOMPARE(mesh.stats.triangles, 1);
        QCOMPARE(mesh.stats.bboxMin, QVector3D(101.6f, 127.0f, 25.4f));
        QCOMPARE(mesh.stats.bboxMax, QVector3D(127.0f, 152.4f, 25.4f));
        QCOMPARE(mesh.normals.mid(0, 3), QVector<float>({0, 0, 1}));
        QVERIFY(!mesh.stats.manifold);
    }

    void threeMfMisreportedExpansion()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("compressed.3mf");
        {
            QZipWriter zip(path);
            zip.setCompressionPolicy(QZipWriter::AlwaysCompress);
            const QByteArray model =
                "<model><resources><object id=\"1\"><mesh><vertices>"
                "<vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/>"
                "<vertex x=\"0\" y=\"1\" z=\"0\"/></vertices><triangles>"
                "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles></mesh></object></resources>"
                "<build><item objectid=\"1\"/></build></model>";
            zip.addFile("3D/3dmodel.model", model + QByteArray(64 * 1024, ' '));
            zip.close();
            QCOMPARE(zip.status(), QZipWriter::NoError);
        }
        const auto stats = MeshLoader::stats(path);
        QVERIFY2(stats.ok(), qPrintable(stats.error));
        QCOMPARE(stats.triangles, 1);

        QFile archive(path);
        QVERIFY(archive.open(QIODevice::ReadOnly));
        auto contents = archive.readAll();
        archive.close();
        const auto central = contents.lastIndexOf(QByteArray::fromHex("504b0102"));
        QVERIFY(central > 0);
        qToLittleEndian(quint32(24), contents.data() + central + 24);
        QVERIFY(writeFile(path, contents));
        QVERIFY(!MeshLoader::stats(path).ok());
    }

    void threeMfCyclicComponent()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("cycle.3mf");
        {
            QZipWriter zip(path);
            zip.addFile("3D/3dmodel.model", QByteArray(
                "<model xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
                " <resources>\n"
                "  <object id=\"1\"><components><component objectid=\"2\"/></components></object>\n"
                "  <object id=\"2\"><components><component objectid=\"1\"/></components></object>\n"
                " </resources>\n"
                " <build><item objectid=\"1\"/></build>\n"
                "</model>"));
            zip.close();
            QCOMPARE(zip.status(), QZipWriter::NoError);
        }
        QVERIFY(!MeshLoader::load(path).ok());
    }

    void viewerGeometry()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("cube with space.stl");
        QVERIFY(writeFile(path, binaryCube("cube")));

        MeshGeometry geometry;
        geometry.setSource(dir.filePath("missing.stl"));
        QCOMPARE(geometry.status(), MeshGeometry::Loading);
        geometry.setSource(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
        QTRY_COMPARE(geometry.status(), MeshGeometry::Ready);
        QCOMPARE(geometry.center(), QVector3D(5, 5, 5));
        QCOMPARE(geometry.primitiveType(), QQuick3DGeometry::PrimitiveType::Triangles);
        QCOMPARE(geometry.attributeCount(), 2);
        QCOMPARE(geometry.stride(), 24);
        QCOMPARE(geometry.vertexData().size(), 36 * 24);

        geometry.setWireframe(true);
        QCOMPARE(geometry.primitiveType(), QQuick3DGeometry::PrimitiveType::Lines);
        QCOMPARE(geometry.attributeCount(), 1);
        QCOMPARE(geometry.stride(), 12);
        QCOMPARE(geometry.vertexData().size(), 18 * 2 * 12);

        geometry.setSource(dir.filePath("missing.stl"));
        QTRY_COMPARE(geometry.status(), MeshGeometry::Error);
        QVERIFY(!geometry.error().isEmpty());
        QVERIFY(geometry.vertexData().isEmpty());

        geometry.setSource(path);
        geometry.setSource({});
        QCOMPARE(geometry.status(), MeshGeometry::Null);
        QVERIFY(geometry.vertexData().isEmpty());
        // Let any completion from the dropped load or the empty future arrive:
        // it must neither crash nor bring the old mesh back.
        QTest::qWait(200);
        QCOMPARE(geometry.status(), MeshGeometry::Null);
        QVERIFY(geometry.vertexData().isEmpty());
    }

    // Cleanup moves files away while their previews are loading, so a source
    // can vanish, change or clear many times before any load finishes.
    void viewerGeometrySourceChurn()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto a = dir.filePath("a.stl");
        const auto b = dir.filePath("b.stl");
        QVERIFY(writeFile(a, binaryCube("a")));
        QVERIFY(writeFile(b, binaryCube("b")));

        MeshGeometry geometry;
        for (int i = 0; i < 50; ++i) {
            geometry.setSource(i % 2 ? a : b);
            if (i % 3 == 0)
                geometry.setSource({});
            if (i % 5 == 0)
                QCoreApplication::processEvents();
        }
        geometry.setSource({});
        QTest::qWait(200);
        QCOMPARE(geometry.status(), MeshGeometry::Null);

        geometry.setSource(a);
        QTRY_COMPARE(geometry.status(), MeshGeometry::Ready);
        QFile::remove(a);
        geometry.setSource(dir.filePath("gone.stl"));
        QTRY_COMPARE(geometry.status(), MeshGeometry::Error);
        geometry.setSource({});
        QTest::qWait(100);
        QCOMPARE(geometry.status(), MeshGeometry::Null);
    }
};

REGISTER_TEST(MeshLoaderTests)
#include "test_meshloader.moc"
