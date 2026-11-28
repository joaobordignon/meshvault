#include "exporter.h"
#include "fileops.h"
#include "journal.h"
#include "library.h"
#include "meshloader.h"
#include "testregistry.h"
#include "trash.h"
#include "vault.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuaternion>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>
#if __has_include(<QtGui/private/qzipwriter_p.h>)
#include <QtGui/private/qzipwriter_p.h>
#else
#include <QtCore/private/qzipwriter_p.h>
#endif

namespace {

constexpr auto kObj = "v 0 0 0\nv 2 0 0\nv 0 2 0\nf 1 2 3\n";

bool writeFixture(const QString &path, const QByteArray &data)
{
    return QDir().mkpath(QFileInfo(path).absolutePath()) && FileOps::writeAtomic(path, data);
}

bool makeThreeMf(const QString &path, bool corrupt = false, const QByteArray &extra = {},
                 const QByteArray &buildPrefix = {})
{
    const QByteArray model =
        "<model><resources><object id=\"1\" name=\"First/part\"><mesh><vertices>"
        "<vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"2\" y=\"0\" z=\"0\"/>"
        "<vertex x=\"0\" y=\"2\" z=\"0\"/><vertex x=\"0\" y=\"0\" z=\"2\"/>"
        "</vertices><triangles><triangle v1=\"0\" v2=\"2\" v3=\"1\"/>"
        "<triangle v1=\"0\" v2=\"1\" v3=\"3\"/><triangle v1=\"0\" v2=\"3\" v3=\"2\"/>"
        "<triangle v1=\"1\" v2=\"2\" v3=\"3\"/></triangles></mesh></object>"
        "<object id=\"2\" name=\"Second &quot;part&quot;\"><components><component objectid=\"1\" "
        "transform=\"1 0 0 0 1 0 0 0 2 1 0 0\"/></components></object>"
        "</resources><build>" + buildPrefix + "<item objectid=\"1\"/><item objectid=\""
        + QByteArray(corrupt ? "99" : "2") +
        "\" transform=\"0 1 0 -1 0 0 0 0 1 10 20 30\"/></build></model>";
    QZipWriter zip(path);
    zip.addFile("3D/3dmodel.model", model);
    if (!extra.isEmpty())
        zip.addFile("Metadata/fixture.txt", extra);
    zip.close();
    return zip.status() == QZipWriter::NoError;
}

LibraryEntry fromDisk(const QString &path)
{
    LibraryEntry entry;
    const QFileInfo info(path);
    entry.path = path;
    entry.name = info.fileName();
    entry.ext = info.suffix();
    entry.size = info.size();
    entry.category = "Mechanical";
    return entry;
}

MeshData chiralPart()
{
    const QVector3D vertices[]{{0,0,0}, {9,0,0}, {2,5,0}, {1,1,4}};
    MeshData mesh;
    for (const int i : {0,2,1, 0,1,3, 0,3,2, 1,2,3}) {
        const auto p = vertices[i];
        mesh.positions.append({p.x(), p.y(), p.z()});
    }
    return mesh;
}

MeshData transformPart(MeshData mesh, const QQuaternion &rotation, const QVector3D &translation,
                       bool mirror = false)
{
    for (qsizetype i = 0; i < mesh.positions.size(); i += 3) {
        auto p = QVector3D(mesh.positions[i], mesh.positions[i+1], mesh.positions[i+2]);
        if (mirror)
            p.setX(-p.x());
        p = rotation.rotatedVector(p) + translation;
        mesh.positions[i] = p.x();
        mesh.positions[i+1] = p.y();
        mesh.positions[i+2] = p.z();
    }
    return mesh;
}

} // namespace

class PhaseTwoTests : public QObject {
    Q_OBJECT

private slots:
    void shapeMatchingHandlesRigidTransformsAndHandedness()
    {
        const auto mesh = chiralPart();
        const auto translated = transformPart(mesh, {}, {35, -5, 10});
        const auto turn = QQuaternion::fromAxisAndAngle(1, 0, 0, 90)
            * QQuaternion::fromAxisAndAngle(0, 1, 0, 37);
        const auto rotated = transformPart(mesh, turn, {20, 10, -2});
        QVERIFY(MeshLoader::sameShape(mesh, mesh));
        QVERIFY(MeshLoader::sameShape(mesh, translated));
        QVERIFY(MeshLoader::sameShape(mesh, rotated));
        QCOMPARE(MeshLoader::shapeSignature(rotated), MeshLoader::shapeSignature(mesh));
        QVERIFY(!MeshLoader::sameShape(mesh, transformPart(mesh, turn, {20, 10, -2}, true)));
        auto changed = mesh;
        changed.positions[0] += 0.25f;
        QVERIFY(!MeshLoader::sameShape(mesh, changed));

        MeshData symmetric;
        symmetric.positions = {-3,0,0, 3,0,0, 0,4,0};
        QVERIFY(MeshLoader::sameShape(symmetric, transformPart(symmetric, turn, {20, 10, -2}, true)));
        MeshData isotropic;
        isotropic.positions = {1,1,1, 1,-1,-1, -1,1,-1, 1,1,1, -1,1,-1, -1,-1,1,
            1,1,1, -1,-1,1, 1,-1,-1, -1,-1,1, -1,1,-1, 1,-1,-1};
        QVERIFY(MeshLoader::sameShape(isotropic, transformPart(isotropic, turn, {20, 10, -2}, true)));
    }

    void repeatedBuildItemsExportTheFirstPlacement()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto source = dir.filePath("plate.3mf");
        QVERIFY(makeThreeMf(source, false, {},
            "<item objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 40 0 0\"/>"
            "<item objectid=\"1\" transform=\"0 1 0 -1 0 0 0 0 1 20 30 0\"/>"));
        const auto result = Exporter::exportStl(source, dir.filePath("out"));
        QVERIFY2(result.verified, qPrintable(result.error));
        QCOMPARE(result.sourceTriangles, 16);
        QCOMPARE(result.exportedTriangles, 8);
        QCOMPARE(result.files.size(), 2);
        QVERIFY(result.files.first().endsWith("First-part x3.stl"));
        QCOMPARE(MeshLoader::stats(result.files.first()).bboxMin, QVector3D(40, 0, 0));
    }

    void plateCopiesSupportPartialSelectionAndUndo()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto data = dir.filePath("index");
        const auto folder = QDir(root).filePath("project");
        QVERIFY(QDir().mkpath(folder));
        const auto kept = QDir(folder).filePath("obj_1_katana.obj x2.stl");
        const auto moved = QDir(folder).filePath("obj_3_katana 2.stl");
        const auto remaining = QDir(folder).filePath("obj_4_katana.stl");
        const auto mirror = QDir(folder).filePath("obj_5_katana.stl");
        const auto mesh = chiralPart();
        const auto rotation = QQuaternion::fromEulerAngles(37, 90, 0);
        QVERIFY(Exporter::writeBinaryStl(kept, mesh.positions, "Fixture"));
        QVERIFY(Exporter::writeBinaryStl(moved, transformPart(mesh, rotation, {20, 5, 0}).positions, "Moved"));
        QVERIFY(Exporter::writeBinaryStl(remaining, transformPart(mesh, {}, {0, 30, 0}).positions, "Translated"));
        QVERIFY(Exporter::writeBinaryStl(mirror, transformPart(mesh, {}, {0, 10, 0}, true).positions, "Mirror"));
        QVERIFY(writeFixture(QDir(data).filePath("config.json"), QJsonDocument(QJsonObject{
            {"managedRoot", root}, {"importDirs", QJsonArray{}}
        }).toJson()));
        Library library(data);
        library.addPaths({kept, moved, remaining, mirror});
        QCOMPARE(library.viewCount(":duplicates"), 2);
        QVERIFY(library.entry(mirror).value("duplicateOf").toString().isEmpty());
        {
            Library reopened(data);
            QCOMPARE(reopened.viewCount(":duplicates"), 2);
            QVERIFY(!reopened.entries().first().shapeSignature.isEmpty());
        }
        Vault vault(&library, data);
        QSignalSpy done(&vault, &Vault::finished);
        vault.buildPlan();
        QTRY_VERIFY(!vault.planning());
        const auto rows = vault.plan();
        QCOMPARE(rows.size(), 2);
        for (const auto &item : rows) {
            const auto row = item.toMap();
            QCOMPARE(row.value("kind").toString(), QString("platecopy"));
            QCOMPARE(row.value("target").toString(), kept);
            QCOMPARE(row.value("keepAs").toString(), QString("katana x4.stl"));
            QVERIFY(!row.value("selected").toBool());
            QVERIFY(!row.value("group").toString().isEmpty());
        }
        vault.setPlanSelected(0, true);
        vault.applyPlan();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(done.first().first().toBool(), qPrintable(done.first().last().toString()));
        const auto renamed = QDir(folder).filePath("katana x3.stl");
        QVERIFY(QFileInfo::exists(renamed));
        QVERIFY(!QFileInfo::exists(kept));
        QVERIFY(!QFileInfo::exists(moved));
        QVERIFY(QFileInfo::exists(remaining));
        QVERIFY(QFileInfo::exists(mirror));
        vault.undo();
        QTRY_COMPARE(done.size(), 2);
        QVERIFY2(done.last().first().toBool(), qPrintable(done.last().last().toString()));
        QVERIFY(QFileInfo::exists(kept));
        QVERIFY(QFileInfo::exists(moved));
        QVERIFY(!QFileInfo::exists(renamed));
    }

    void cleanupDistinguishesPlateNamesBrowserCopiesAndFormats()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto plate = QDir(root).filePath("dragon stls");
        QVERIFY(QDir().mkpath(plate));
        const auto mesh = chiralPart();
        const auto save = [&](const QString &path, const MeshData &shape, int offset) {
            return Exporter::writeBinaryStl(path, transformPart(shape, {}, {float(offset), 0, 0}).positions, "Test");
        };
        const auto first = QDir(plate).filePath("obj_5.stl");
        const auto second = QDir(plate).filePath("obj_6.stl");
        QVERIFY(save(first, mesh, 0));
        QVERIFY(save(second, mesh, 25));

        auto other = mesh;
        for (auto &coordinate : other.positions)
            coordinate *= 2;
        const auto clean = QDir(root).filePath("Guide.stl");
        const auto browser = QDir(root).filePath("Guide(1).stl");
        const auto browserTwo = QDir(root).filePath("Guide - Copy.stl");
        const auto renamed = QDir(root).filePath("Longer guide name.stl");
        const auto obj = QDir(root).filePath("Guide.obj");
        QVERIFY(save(clean, other, 0));
        QVERIFY(save(browser, other, 20));
        QVERIFY(save(browserTwo, other, 40));
        QVERIFY(save(renamed, other, 60));
        QVERIFY(writeFixture(obj, "v 0 0 0\nv 18 0 0\nv 4 10 0\nv 2 2 8\n"
                                  "f 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n"));
        const auto plan = Vault::makePlan(Library::scanDirectories({root}), root, {});
        QCOMPARE(plan.size(), 4);
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(plan.at(i).kind, QString("duplicate"));
            QCOMPARE(plan.at(i).target, clean);
            QVERIFY(plan.at(i).selected);
            QVERIFY(plan.at(i).keepAs.isEmpty());
        }
        QCOMPARE(plan.last().kind, QString("platecopy"));
        QCOMPARE(plan.last().target, first);
        QCOMPARE(plan.last().path, second);
        QCOMPARE(plan.last().keepAs, QString("dragon x2.stl"));
        QVERIFY(!plan.last().selected);
    }

    void exportReusesRotatedExistingStl()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto source = dir.filePath("plate.3mf");
        QVERIFY(makeThreeMf(source));
        const auto parts = MeshLoader::loadParts(source);
        QCOMPARE(parts.size(), 2);
        const auto kept = dir.filePath("Original.stl");
        const auto rotated = transformPart(parts.first().mesh, QQuaternion::fromEulerAngles(37, 90, 0), {25, 12, -3});
        QVERIFY(Exporter::writeBinaryStl(kept, rotated.positions, "Different placement"));
        const auto result = Exporter::exportStl(source, dir.path());
        QVERIFY2(result.verified, qPrintable(result.error));
        QCOMPARE(result.reusedFiles, QStringList{kept});
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.exportedTriangles, result.sourceTriangles);
        QVERIFY(!QFileInfo::exists(dir.filePath("plate - First-part.stl")));
    }

    void importPlateCopiesCanBeOrganizedInTheSameBatch()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto imports = dir.filePath("Downloads");
        const auto data = dir.filePath("index");
        const auto first = QDir(imports).filePath("project/obj_1_paw1.obj.stl");
        const auto second = QDir(imports).filePath("project/obj_2_paw1.obj.stl");
        QVERIFY(QDir().mkpath(QFileInfo(first).absolutePath()));
        const auto mesh = chiralPart();
        QVERIFY(Exporter::writeBinaryStl(first, mesh.positions, "Fixture"));
        QVERIFY(Exporter::writeBinaryStl(second, transformPart(mesh, {}, {100, 0, 0}).positions, "Translated"));
        QVERIFY(writeFixture(QDir(data).filePath("config.json"), QJsonDocument(QJsonObject{
            {"managedRoot", root}, {"importDirs", QJsonArray{imports}}
        }).toJson()));
        Library library(data);
        library.addPaths({first, second});
        Vault vault(&library, data);
        QSignalSpy done(&vault, &Vault::finished);
        vault.buildPlan();
        QTRY_VERIFY(!vault.planning());
        QCOMPARE(vault.plan().size(), 3);
        QCOMPARE(vault.plan().first().toMap().value("keepAs").toString(), QString("paw1 x2.stl"));
        vault.setPlanKindSelected("platecopy", true);
        vault.applyPlan();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(done.first().first().toBool(), qPrintable(done.first().last().toString()));
        const auto organized = QDir(root).filePath("Unsorted/project/paw1 x2.stl");
        QVERIFY(QFileInfo::exists(organized));
        QVERIFY(!QFileInfo::exists(first));
        QVERIFY(!QFileInfo::exists(second));
        vault.undo();
        QTRY_COMPARE(done.size(), 2);
        QVERIFY2(done.last().first().toBool(), qPrintable(done.last().last().toString()));
        QVERIFY(QFileInfo::exists(first));
        QVERIFY(QFileInfo::exists(second));
        QVERIFY(!QFileInfo::exists(organized));
    }

    void moveUsesRootsAndNeverReplaces()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("root");
        const auto source = dir.filePath("root/mesh.stl");
        const auto occupied = dir.filePath("root/result.stl");
        const auto outside = dir.filePath("root-sibling/result.stl");
        QVERIFY(writeFixture(source, "mesh"));
        QVERIFY(writeFixture(occupied, "existing"));
        const auto unique = FileOps::uniquePath(root, "result.stl");
        QCOMPARE(unique, dir.filePath("root/result (2).stl"));
        QVERIFY(writeFixture(unique, "occupied too"));
        QCOMPARE(FileOps::uniquePath(root, "result.stl"), dir.filePath("root/result (3).stl"));
        QVERIFY(!FileOps::isInside(outside, {root}));
        QVERIFY(!FileOps::isInside(root + "/../root-sibling/result.stl", {root}));
        QString error;
        QVERIFY(!FileOps::move(source, outside, {root}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!FileOps::move(source, occupied, {root}, &error));
        QVERIFY(QFileInfo::exists(source));
        QVERIFY(QDir().mkpath(QFileInfo(outside).absolutePath()));
        const auto link = dir.filePath("root/alias");
        QVERIFY(QFile::link(QFileInfo(outside).absolutePath(), link));
        QVERIFY(!FileOps::move(source, link + "/result.stl", {root}, &error));
        QVERIFY(!QFileInfo::exists(outside));

        const auto nested = dir.filePath("root/deep/path/mesh.stl");
        QVERIFY2(FileOps::move(source, nested, {root}, &error), qPrintable(error));
        QVERIFY(!QFileInfo::exists(source));
        QFile moved(nested);
        QVERIFY(moved.open(QIODevice::ReadOnly));
        QCOMPARE(moved.readAll(), QByteArray("mesh"));
    }

    void trashRestoreAndPurge()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("root");
        const auto data = dir.filePath("index");
        const auto path = dir.filePath("root/sub/part.obj");
        QVERIFY(writeFixture(path, kObj));
        Trash trash(data, {root});
        QString error;
        const auto item = trash.trash(path, "manual", {}, &error);
        QVERIFY2(!item.id.isEmpty(), qPrintable(error));
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(QFileInfo::exists(item.storedPath));
        QVERIFY(QDir().rmdir(QFileInfo(path).absolutePath()));

        Trash reopened(data, {root});
        QCOMPARE(reopened.restore(item.id, &error), path);
        QVERIFY(QFileInfo::exists(path));

        const auto next = reopened.trash(path);
        QVERIFY(!next.id.isEmpty());
        QVERIFY(writeFixture(path, "occupied"));
        const auto restored = reopened.restore(next.id);
        QCOMPARE(restored, dir.filePath("root/sub/part (2).obj"));
        QVERIFY(QFileInfo::exists(path));

        const auto old = reopened.trash(restored);
        QVERIFY(!old.id.isEmpty());
        QCOMPARE(reopened.purge(10, old.trashedAt.addDays(9)).size(), 0);
        QCOMPARE(reopened.purge(10, old.trashedAt.addDays(10)).size(), 0);
        QCOMPARE(reopened.purge(10, old.trashedAt.addDays(11), true).size(), 1);
        QVERIFY(QFileInfo::exists(old.storedPath));
        QCOMPARE(reopened.purge(10, old.trashedAt.addDays(11)).size(), 1);
        QVERIFY(!QFileInfo::exists(QFileInfo(old.storedPath).absolutePath()));
        QVERIFY(Trash(data, {root}).items().isEmpty());
    }

    void journalRestoresAcrossRestarts()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("root");
        const auto data = dir.filePath("data");
        const auto from = dir.filePath("root/a.obj");
        const auto to = dir.filePath("root/b.obj");
        const auto removed = dir.filePath("root/c.obj");
        const auto created = dir.filePath("root/d.obj");
        QVERIFY(writeFixture(from, kObj));
        QVERIFY(writeFixture(removed, kObj));

        Trash trash(data, {root});
        Journal journal(data);
        const auto batch = journal.begin("Test operations");
        QVERIFY(!batch.isEmpty());
        QVERIFY(FileOps::move(from, to, {root}));
        QVERIFY(journal.record(batch, {JournalOp::Move, from, to, {}}, nullptr));
        const auto item = trash.trash(removed, "manual", batch);
        QVERIFY(!item.id.isEmpty());
        QVERIFY(journal.record(batch, {JournalOp::Trash, removed, {}, item.id}, nullptr));
        QVERIFY(writeFixture(created, kObj));
        QVERIFY(journal.record(batch, {JournalOp::Create, {}, created, {}}, nullptr));
        journal.commit(batch);

        // Occupying the last destination forces a partial undo that can be resumed.
        QVERIFY(writeFixture(from, "collision"));
        Journal reopened(data);
        QCOMPARE(reopened.lastUndoable().id, batch);
        QString error;
        QCOMPARE(reopened.undo(batch, trash, {root}, &error), QStringList({created, {}, {}, removed}));
        QVERIFY(!error.isEmpty());
        QVERIFY(QFileInfo::exists(removed));
        QVERIFY(!QFileInfo::exists(created));
        QCOMPARE(trash.items().first().reason, QString("undo"));
        QVERIFY(FileOps::move(from, dir.filePath("root/collision.obj"), {root}));
        Journal resumed(data);
        QCOMPARE(resumed.undo(batch, trash, {root}, &error), QStringList({to, from}));
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(QFileInfo::exists(from));
        QVERIFY(resumed.lastUndoable().id.isEmpty());
    }

    void exportObjectsPreservesTransformsAndCleansFailure()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("plate.3mf");
        QVERIFY(makeThreeMf(path));
        const auto output = dir.filePath("output");
        const auto result = Exporter::exportStl(path, output);
        QVERIFY2(result.verified, qPrintable(result.error));
        QCOMPARE(result.files.size(), 2);
        QCOMPARE(result.sourceTriangles, 8);
        QCOMPARE(result.exportedTriangles, result.sourceTriangles);
        QVERIFY(qAbs(result.sourceVolumeMm3 - 4.0) < 1e-9);
        QCOMPARE(result.exportedVolumeMm3, result.sourceVolumeMm3);
        QCOMPARE(QFileInfo(result.files[0]).fileName(), QString("plate - First-part.stl"));
        QCOMPARE(QFileInfo(result.files[1]).fileName(), QString("plate - Second -part-.stl"));
        const auto transformed = MeshLoader::stats(result.files[1]);
        QCOMPARE(transformed.bboxMin, QVector3D(8, 21, 30));
        QCOMPARE(transformed.bboxMax, QVector3D(10, 23, 34));

        const auto invalid = dir.filePath("invalid.3mf");
        QVERIFY(makeThreeMf(invalid, true));
        const auto failed = Exporter::exportStl(invalid, output);
        QVERIFY(!failed.verified);
        QVERIFY(!failed.error.isEmpty());
        QVERIFY(failed.files.isEmpty());
        QCOMPARE(QDir(output).entryList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).size(), 2);
    }

    void cleanupPlanSelectsSafeTargets()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto imports = dir.filePath("imports");
        const auto keeper = dir.filePath("managed/keeper.obj");
        const auto dupe = dir.filePath("imports/duplicate.obj");
        const auto falseDupe = dir.filePath("imports/not-identical.obj");
        const auto placeholder = dir.filePath("imports/stub.stl");
        const auto broken = dir.filePath("imports/broken.stl");
        const auto project = dir.filePath("imports/Foo+Bar_stls/Controller+Wheel.obj");
        const auto sibling = dir.filePath("imports/Foo+Bar_stls/Controller%20Wheel.obj");
        const auto plate = dir.filePath("imports/Foo+Bar_stls/layout.3mf");
        const auto external = dir.filePath("elsewhere/file.3mf");
        QVERIFY(QDir().mkpath(dir.filePath("managed/Mechanical")));
        QVERIFY(writeFixture(dir.filePath("managed/Mechanical/Foo Bar/Controller Wheel.obj"), kObj));
        QVERIFY(writeFixture(keeper, kObj));
        QVERIFY(writeFixture(dupe, kObj));
        QVERIFY(writeFixture(falseDupe, QByteArray(kObj).replace('2', '3')));
        QVERIFY(writeFixture(placeholder, "MW 1.0\ncontents"));
        QVERIFY(writeFixture(broken, "broken"));
        QVERIFY(writeFixture(project, kObj));
        QVERIFY(writeFixture(sibling, kObj));
        QVERIFY(makeThreeMf(plate));
        QVERIFY(writeFixture(external, "external"));

        auto a = fromDisk(keeper), b = fromDisk(dupe), c = fromDisk(falseDupe);
        a.duplicateOf = dupe;
        c.duplicateOf = dupe;
        auto failed = fromDisk(broken);
        failed.health = {"invalid/truncated"};
        auto mixed = fromDisk(sibling);
        mixed.category = "Art";
        const QVector<LibraryEntry> entries{a, b, c, fromDisk(placeholder), failed, fromDisk(project),
            mixed, fromDisk(plate), fromDisk(external)};
        const auto plan = Vault::makePlan(entries, root, {imports});
        QCOMPARE(plan.size(), 7);
        QCOMPARE(plan.at(0).kind, QString("export"));
        QCOMPARE(plan.at(1).kind, QString("duplicate"));
        QCOMPARE(plan.at(1).path, dupe);
        QCOMPARE(plan.at(1).target, keeper);
        QCOMPARE(plan.at(2).kind, QString("placeholder"));
        QCOMPARE(plan.at(3).kind, QString("placeholder"));
        QHash<QString, QString> targets;
        for (const auto &row : plan) {
            QVERIFY(row.path != external);
            QVERIFY(row.path != keeper);
            targets.insert(row.path, row.target);
        }
        QCOMPARE(targets.value(project), dir.filePath("managed/Mechanical/Foo Bar/Controller Wheel (3).obj"));
        QCOMPARE(targets.value(sibling), dir.filePath("managed/Mechanical/Foo Bar/Controller Wheel (2).obj"));
        QCOMPARE(targets.value(plate), dir.filePath("managed/Mechanical/Foo Bar"));
        QCOMPARE(targets.value(falseDupe), dir.filePath("managed/Mechanical/not-identical/not-identical.obj"));
    }

    void cleanupCategories()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("root");
        const auto imports = dir.filePath("Downloads");
        for (const auto &name : {"CAD sources", "Printer Upgrades", "_Private", "G-code archive", "Uncategorized"})
            QVERIFY(QDir(root).mkpath(name));
        LibraryEntry entry;
        entry.path = imports + "/Folder%20Name_stls/Ender3.obj";
        entry.category = "cad SOURCES";
        QCOMPARE(Vault::targetDirFor(entry, root, {imports}), root + "/CAD sources/Folder Name");
        entry.category = "Mechanical";
        for (const auto &name : {"Ender3", "Creality+rails", "Z-axis", "linear%20rail", "fan_duct", "filament%20guide",
                                 "camera+mount+for+the+printer", "Bambu", "Prusa", "Voron", "Sovol", "Anycubic",
                                 "Elegoo", "extruder", "hotend", "nozzle", "spool", "bed", "belt", "cooling"}) {
            entry.path = imports + "/Folder%20Name_stls/" + QString::fromLatin1(name) + ".obj";
            QCOMPARE(Vault::targetDirFor(entry, root, {imports}), root + "/Printer Upgrades/Folder Name");
        }
        entry.path = imports + "/Embedded%20controller.obj";
        for (const auto &category : {"Uncategorized", "_Private", "G-code archive", "Mechanical"}) {
            entry.category = category;
            QCOMPARE(Vault::targetDirFor(entry, root, {imports}), root + "/Unsorted/Embedded controller");
        }
    }

    void exportUsesSlicerNamesAndPrintableParts()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto modelPath = dir.filePath("Controller+Wheel.3mf");
        const auto output = dir.filePath("out");
        const QByteArray tetra =
            "<mesh><vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"2\" y=\"0\" z=\"0\"/>"
            "<vertex x=\"0\" y=\"2\" z=\"0\"/><vertex x=\"0\" y=\"0\" z=\"2\"/></vertices><triangles>"
            "<triangle v1=\"0\" v2=\"2\" v3=\"1\"/><triangle v1=\"0\" v2=\"1\" v3=\"3\"/>"
            "<triangle v1=\"0\" v2=\"3\" v3=\"2\"/><triangle v1=\"1\" v2=\"2\" v3=\"3\"/>"
            "</triangles></mesh>";
        QByteArray model = "<model><resources>";
        for (int id = 1; id <= 6; ++id)
            model += "<object id=\"" + QByteArray::number(id) + "\">"
                + (id == 2 ? QByteArray(tetra).replace("z=\"2\"", "z=\"4\"") : tetra) + "</object>";
        model += "<object id=\"7\"><components>";
        for (int id = 1; id <= 6; ++id) {
            const int offset = id < 3 ? (id - 1) * 5 : id * 100;
            model += "<component objectid=\"" + QByteArray::number(id)
                + "\" transform=\"1 0 0 0 1 0 0 0 1 " + QByteArray::number(offset) + " 0 0\"/>";
        }
        model += "</components></object></resources><build>"
            "<item objectid=\"7\" transform=\"1 0 0 0 1 0 0 0 1 10 0 0\"/>"
            "<item objectid=\"1\"/><item objectid=\"2\"/></build></model>";
        QZipWriter zip(modelPath);
        zip.addFile("3D/3dmodel.model", model);
        zip.addFile("Metadata/model_settings.config", QByteArray(
            "<config><object id=\"7\"><metadata key=\"name\" value=\"Controller Wheel.stl\"/>"
            "<part id=\"1\" subtype=\"normal_part\"><metadata key=\"name\" value=\"Ignore this part name\"/></part>"
            "<part id=\"2\" subtype=\"normal_part\"/><part id=\"3\" subtype=\"modifier_part\"/>"
            "<part id=\"4\" subtype=\"negative_part\"/><part id=\"5\" subtype=\"support_blocker\"/>"
            "<part id=\"6\" subtype=\"support_enforcer\"/></object>"
            "<object id=\"1\"><metadata key=\"name\" value=\"Side%20Bracket.OBJ\"/></object>"
            "<object id=\"2\"><metadata key=\"name\" value=\"Side+Bracket.step\"/></object></config>"));
        zip.close();
        QCOMPARE(zip.status(), QZipWriter::NoError);

        QCOMPARE(MeshLoader::stats(modelPath).triangles, 32);
        const auto result = Exporter::exportStl(modelPath, output);
        QVERIFY2(result.verified, qPrintable(result.error));
        QCOMPARE(result.sourceTriangles, 16);
        QCOMPARE(result.exportedTriangles, 16);
        QVERIFY(qAbs(result.sourceVolumeMm3 - 8.0) < 1e-9);
        QCOMPARE(result.sourceVolumeMm3, result.exportedVolumeMm3);
        QCOMPARE(result.files, QStringList({QDir(output).filePath("Controller Wheel.stl"),
            QDir(output).filePath("Controller Wheel - Side Bracket.stl"),
            QDir(output).filePath("Controller Wheel - Side Bracket 2.stl")}));
        const auto merged = MeshLoader::stats(result.files.first());
        QCOMPARE(merged.bboxMin, QVector3D(10, 0, 0));
        QCOMPARE(merged.bboxMax, QVector3D(17, 2, 4));
    }

    void cleanupExportDecodesImportedNames()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto imports = dir.filePath("Downloads");
        const auto data = dir.filePath("index");
        const auto path = dir.filePath("Downloads/Controller+Wheel%20v2.3mf");
        QVERIFY(QDir().mkpath(imports));
        QVERIFY(makeThreeMf(path));
        QVERIFY(writeFixture(QDir(data).filePath("config.json"), QJsonDocument(QJsonObject{
            {"managedRoot", root}, {"importDirs", QJsonArray{imports}}
        }).toJson()));
        Library library(data);
        library.addPaths({path});
        Vault vault(&library, data);
        QSignalSpy done(&vault, &Vault::finished);
        vault.buildPlan();
        QTRY_VERIFY(!vault.planning());
        QCOMPARE(vault.plan().size(), 1);
        const auto target = dir.filePath("managed/Unsorted/Controller Wheel v2");
        QCOMPARE(vault.plan().first().toMap().value("target").toString(), target);
        vault.applyPlan();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(done.first().first().toBool(), qPrintable(done.first().last().toString()));
        QVERIFY(QFileInfo(QDir(target).filePath("Controller Wheel v2 - First-part.stl")).isFile());
        QVERIFY(!QFileInfo::exists(path));
    }

    void cleanupReusesExistingAndBatchStls()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto imports = dir.filePath("Downloads");
        const auto data = dir.filePath("index");
        const auto first = dir.filePath("Downloads/A+Plate.3mf");
        const auto second = dir.filePath("Downloads/B%20Plate.3mf");
        QVERIFY(QDir().mkpath(imports));
        QVERIFY(makeThreeMf(first));
        QVERIFY(makeThreeMf(second, false, "Different project metadata",
            "<item objectid=\"1\"/>"));
        const auto target = dir.filePath("managed/Unsorted/A Plate");
        const auto unusedTarget = dir.filePath("managed/Unsorted/B Plate");
        QVERIFY(QDir().mkpath(target));
        const auto parts = MeshLoader::loadParts(first);
        QCOMPARE(parts.size(), 2);
        const auto originalFolder = dir.filePath("managed/Existing/source");
        QVERIFY(QDir().mkpath(originalFolder));
        const auto known = QDir(originalFolder).filePath("Already here.stl");
        const auto rotated = transformPart(parts.first().mesh, QQuaternion::fromEulerAngles(37, 90, 0), {25, 12, -3});
        QVERIFY(Exporter::writeBinaryStl(known, rotated.positions, "Independent source header"));
        QVERIFY(writeFixture(QDir(data).filePath("config.json"), QJsonDocument(QJsonObject{
            {"managedRoot", root}, {"importDirs", QJsonArray{imports}}
        }).toJson()));

        Library library(data);
        library.addPaths({first, second, known});
        Vault vault(&library, data);
        QSignalSpy done(&vault, &Vault::finished);
        vault.buildPlan();
        QTRY_VERIFY(!vault.planning());
        QCOMPARE(vault.plan().size(), 2);
        vault.applyPlan();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(done.first().first().toBool(), qPrintable(done.first().last().toString()));
        QVERIFY(done.first().last().toString().contains("Reused 3"));
        const auto files = QDir(target).entryList({"*.stl"}, QDir::Files);
        QCOMPARE(files, QStringList{"A Plate - Second -part-.stl"});
        QVERIFY(!QFileInfo::exists(unusedTarget));
        QVERIFY(!QFileInfo::exists(first));
        QVERIFY(!QFileInfo::exists(second));
        vault.buildPlan();
        QTRY_VERIFY(!vault.planning());
        QVERIFY(vault.plan().isEmpty());

        vault.undo();
        QTRY_COMPARE(done.size(), 2);
        QVERIFY2(done.last().first().toBool(), qPrintable(done.last().last().toString()));
        QVERIFY(QFileInfo::exists(first));
        QVERIFY(QFileInfo::exists(second));
        QVERIFY(!QFileInfo::exists(target));
        QVERIFY(QFileInfo::exists(known));
    }

    void generatedFilesRespectUmask()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QVector<float> triangle{0, 0, 0, 1, 0, 0, 0, 1, 0};
        const auto modeOf = [](const QString &path) {
            struct stat details{};
            return ::stat(QFile::encodeName(path).constData(), &details) == 0 ? int(details.st_mode & 0777) : -1;
        };
        for (const mode_t mask : {0022, 0027, 0077, 0000}) {
            const auto previous = ::umask(mask);
            const auto info = dir.filePath(QStringLiteral("state-%1.json").arg(mask));
            const auto stl = dir.filePath(QStringLiteral("object-%1.stl").arg(mask));
            const bool stale = FileOps::writeAtomic(info + ".part", "earlier write");
            const bool atomic = FileOps::writeAtomic(info, "{}");
            const bool exported = Exporter::writeBinaryStl(stl, triangle, "Test");
            ::umask(previous);
            QVERIFY(stale);
            QVERIFY(atomic);
            QVERIFY(exported);
            QVERIFY(QFileInfo::exists(info + ".part"));
            QCOMPARE(modeOf(info), int(0644 & ~mask));
            QCOMPARE(modeOf(stl), int(0644 & ~mask));
        }
    }

    void cleanupAppliesSelectedRowsAndUndoesTheBatch()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto imports = dir.filePath("imports");
        const auto data = dir.filePath("data");
        const auto source = dir.filePath("managed/plate.3mf");
        const auto copy = dir.filePath("imports/copy.3mf");
        const auto placeholder = dir.filePath("imports/stub.stl");
        const auto moving = dir.filePath("imports/loose.obj");
        QVERIFY(QDir().mkpath(root));
        QVERIFY(QDir().mkpath(imports));
        QVERIFY(makeThreeMf(source));
        QVERIFY(QFile::copy(source, copy));
        QVERIFY(writeFixture(placeholder, "MW 1.0\ncontents"));
        QVERIFY(writeFixture(moving, kObj));
        const QJsonObject config{{"managedRoot", root}, {"importDirs", QJsonArray{imports}}};
        QVERIFY(writeFixture(dir.filePath("data/config.json"), QJsonDocument(config).toJson()));

        Library library(data);
        library.addPaths({source, copy, placeholder, moving});
        Vault vault(&library, data);
        QSignalSpy done(&vault, &Vault::finished);
        vault.buildPlan();
        QTRY_VERIFY(!vault.planning());
        QCOMPARE(vault.plan().size(), 4);
        vault.setPlanKindSelected("placeholder", false);
        vault.applyPlan();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(done.at(0).at(0).toBool(), qPrintable(done.at(0).at(1).toString()));
        QCOMPARE(vault.progress(), 3);
        QCOMPARE(vault.trashItems().size(), 2);
        QVERIFY(QFileInfo::exists(placeholder));
        QVERIFY(!QFileInfo::exists(source));
        QVERIFY(!QFileInfo::exists(copy));
        QVERIFY(!QFileInfo::exists(moving));
        const auto moveDirectory = dir.filePath("managed/Unsorted/loose");
        QVERIFY(QFileInfo(moveDirectory).isDir());
        QCOMPARE(library.entries().size(), 4);

        vault.undo();
        QTRY_COMPARE(done.size(), 2);
        QVERIFY2(done.at(1).at(0).toBool(), qPrintable(done.at(1).at(1).toString()));
        QVERIFY(QFileInfo::exists(source));
        QVERIFY(QFileInfo::exists(copy));
        QVERIFY(QFileInfo::exists(moving));
        QVERIFY(QFileInfo::exists(placeholder));
        QVERIFY(!QFileInfo::exists(moveDirectory));
        QVERIFY(QFileInfo(root).isDir());
        QVERIFY(QFileInfo(imports).isDir());
        QCOMPARE(vault.trashItems().size(), 2);
        QCOMPARE(vault.trashItems().first().toMap().value("reason").toString(), QString("undo"));
        QCOMPARE(library.entries().size(), 4);
    }

    void vaultKeepsMetadataAndUndoesRename()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath("managed");
        const auto data = dir.filePath("data");
        const auto config = dir.filePath("data/config.json");
        const auto source = dir.filePath("managed/old.obj");
        const auto target = dir.filePath("managed/new.obj");
        QVERIFY(writeFixture(source, kObj));
        QVERIFY(writeFixture(config, QJsonDocument(QJsonObject{{"managedRoot", root},
            {"importDirs", QJsonArray{}}, {"otherSetting", 42}}).toJson()));
        Library library(data);
        library.addPaths({source});
        library.toggleFavorite(source);
        library.setCategory(source, "Custom");
        library.markOpened(source);
        Vault vault(&library, data);
        QCOMPARE(vault.managedRoot(), root);
        QVERIFY(vault.importDirs().isEmpty());

        QSignalSpy done(&vault, &Vault::finished);
        vault.rename(source, "new");
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(done.at(0).at(0).toBool(), qPrintable(done.at(0).at(1).toString()));
        QVERIFY(!QFileInfo::exists(source));
        QVERIFY(QFileInfo::exists(target));
        QVERIFY(library.entry(target).value("favorite").toBool());
        QCOMPARE(library.entry(target).value("category").toString(), QString("Custom"));
        library.setView(":recent");
        QCOMPARE(library.get(0).value("path").toString(), target);
        QVERIFY(!vault.undoLabel().isEmpty());
        vault.undo();
        QTRY_COMPARE(done.size(), 2);
        QVERIFY(done.at(1).at(0).toBool());
        QVERIFY(library.entry(source).value("favorite").toBool());
        QVERIFY(QFileInfo::exists(source));
        QVERIFY(vault.undoLabel().isEmpty());

        QFile settings(config);
        QVERIFY(settings.open(QIODevice::ReadOnly));
        const auto value = QJsonDocument::fromJson(settings.readAll()).object();
        QCOMPARE(value.value("managedRoot").toString(), root);
        QCOMPARE(value.value("otherSetting").toInt(), 42);
    }
};

REGISTER_TEST(PhaseTwoTests)
#include "test_phase2.moc"
