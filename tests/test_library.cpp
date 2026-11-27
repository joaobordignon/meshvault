#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "testregistry.h"

#include "cli.h"
#include "launcher.h"
#include "library.h"

class LibraryTests : public QObject {
    Q_OBJECT

private slots:
    void categorizeMatchesWholeWords()
    {
        QStringList tags;
        // "department" contains "art" and "part" as substrings, but neither as a whole word.
        QCOMPARE(Library::categorize("/home/user/department/apartment_wall.stl", &tags),
                 QString("Uncategorized"));
        QVERIFY(!tags.contains("art"));
        QVERIFY(!tags.contains("part"));

        // Whole word matches work on underscores, dashes, and parent directories.
        QCOMPARE(Library::categorize("/home/user/cosplay_props/helldiver-helmet_v2.stl", &tags),
                 QString("Props"));
        QVERIFY(tags.contains("helmet") || tags.contains("cosplay"));
        QVERIFY(tags.size() <= 6);

        QCOMPARE(Library::categorize("/home/user/printing/benchy_test.3mf", &tags),
                 QString("Test Prints"));
        QCOMPARE(Library::categorize("/home/user/ tabletop /dnd_goblin_mini.stl", &tags),
                 QString("Miniatures"));
        QCOMPARE(Library::categorize("/home/user/shop/spur_gear_12t.obj", &tags),
                 QString("Mechanical"));
    }

    void markDuplicatesFindsEarliestPath()
    {
        LibraryEntry a;
        a.path = "/lib/z_folder/part_copy.stl";
        a.name = "part_copy.stl";
        a.size = 1084;
        a.triangles = 20;

        LibraryEntry b;
        b.path = "/lib/a_folder/part_orig.stl";
        b.name = "part_orig.stl";
        b.size = 1084;
        b.triangles = 20;

        LibraryEntry c;
        c.path = "/lib/m_folder/unique.stl";
        c.name = "unique.stl";
        c.size = 1084;
        c.triangles = 24;

        // Unknown triangle count falls back to matching size + lowercase filename stem.
        LibraryEntry d1;
        d1.path = "/lib/b/ dragon.3mf";
        d1.name = "Dragon.3mf";
        d1.size = 4096;
        d1.triangles = -1;

        LibraryEntry d2;
        d2.path = "/lib/a/dragon.obj";
        d2.name = "dragon.obj";
        d2.size = 4096;
        d2.triangles = -1;

        QVector<LibraryEntry> entries{a, b, c, d1, d2};
        Library::markDuplicates(entries);

        QCOMPARE(entries[0].duplicateOf, QString("/lib/a_folder/part_orig.stl"));
        QVERIFY(entries[1].duplicateOf.isEmpty());
        QVERIFY(entries[2].duplicateOf.isEmpty());
        QCOMPARE(entries[3].duplicateOf, QString("/lib/a/dragon.obj"));
        QVERIFY(entries[4].duplicateOf.isEmpty());
    }

    void healthFlagsDetectsAnomalies()
    {
        LibraryEntry empty;
        empty.size = 0;
        empty.triangles = 0;
        QVERIFY(Library::healthFlags(empty).contains("empty or unreadable"));

        LibraryEntry healthy;
        healthy.size = 5000;
        healthy.triangles = 1200;
        healthy.volumeMm3 = 4500.0;
        healthy.manifold = 1;
        healthy.dims = QVector3D(30.0f, 20.0f, 15.0f);
        QVERIFY(Library::healthFlags(healthy).isEmpty());

        LibraryEntry heavy = healthy;
        heavy.triangles = 250000;
        heavy.volumeMm3 = 0.4;
        heavy.manifold = 0;
        heavy.dims = QVector3D(1.5f, 2.0f, 1.0f);
        const QStringList flags = Library::healthFlags(heavy);
        QVERIFY(flags.contains("high triangle count"));
        QVERIFY(flags.contains("tiny volume"));
        QVERIFY(flags.contains("non-manifold edges"));
        QVERIFY(flags.contains("maybe inches"));

        LibraryEntry hugeDims = healthy;
        hugeDims.dims = QVector3D(25.0f, 2500.0f, 10.0f);
        QVERIFY(Library::healthFlags(hugeDims).contains("maybe metres"));

        LibraryEntry oversize = healthy;
        oversize.size = 250LL * 1024 * 1024;
        QCOMPARE(Library::healthFlags(oversize), QStringList{"too large to inspect"});
    }

    void scanDirectoriesSkipsHiddenAndNonMeshFiles()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir root(temp.path());

        QVERIFY(root.mkpath("visible/nested"));
        QVERIFY(root.mkpath(".hidden_dir"));
        QVERIFY(root.mkpath("node_modules/pkg"));
        QVERIFY(root.mkpath("build/artifacts"));

        writeDummyFile(root.filePath("visible/gear_2.stl"), 134);
        writeDummyFile(root.filePath("visible/nested/benchy.obj"), 134);
        writeDummyFile(root.filePath("visible/statue.STL"), 134);
        writeDummyFile(root.filePath("visible/notes.txt"), 64);
        writeDummyFile(root.filePath(".hidden_dir/secret.stl"), 134);
        writeDummyFile(root.filePath("node_modules/pkg/dep.stl"), 134);
        writeDummyFile(root.filePath("build/artifacts/out.stl"), 134);

        const QVector<LibraryEntry> scanned = Library::scanDirectories({temp.path()});
        QCOMPARE(scanned.size(), 3);

        QStringList names;
        for (const LibraryEntry &e : scanned)
            names.append(e.name);
        QVERIFY(names.contains("gear_2.stl"));
        QVERIFY(names.contains("benchy.obj"));
        QVERIFY(names.contains("statue.STL"));
    }

    void filterViewsAndPersistenceRoundTrip()
    {
        QTemporaryDir dataDir;
        QTemporaryDir meshDir;
        QVERIFY(dataDir.isValid() && meshDir.isValid());

        const QDir root(meshDir.path());
        const QString p1 = root.filePath("gear_2.stl");
        const QString p2 = root.filePath("gear_10.stl");
        const QString p3 = root.filePath("benchy_dup.stl");

        // p1 and p3 share the exact same binary STL payload (134 bytes, 1 triangle) so they are flagged as duplicates.
        writeDummyFile(p1, 134);
        writeDummyFile(p2, 184);
        writeDummyFile(p3, 134);

        {
            Library lib(dataDir.path());
            // Replace default directories with our isolated fixture directory.
            for (const QString &d : lib.directories())
                lib.removeDirectory(d);
            lib.addDirectory(QUrl::fromLocalFile(meshDir.path()).toString());
            QCOMPARE(lib.directories(), QStringList{QDir::cleanPath(meshDir.path())});

            lib.scan();
            QTRY_VERIFY(!lib.scanning());
            QCOMPARE(lib.total(), 3);
            QCOMPARE(lib.rowCount(), 3);

            // Natural sort puts gear_2.stl before gear_10.stl.
            QCOMPARE(lib.get(0).value("name").toString(), QString("benchy_dup.stl"));
            QCOMPARE(lib.get(1).value("name").toString(), QString("gear_2.stl"));
            QCOMPARE(lib.get(2).value("name").toString(), QString("gear_10.stl"));

            // Filter by multi-term query.
            lib.setFilter("gear 10");
            QCOMPARE(lib.rowCount(), 1);
            QCOMPARE(lib.get(0).value("path").toString(), p2);
            lib.setFilter("");

            // Favorites view and manual category override.
            lib.toggleFavorite(p2);
            lib.setCategory(p1, "Custom Parts");
            lib.setView(":favorites");
            QCOMPARE(lib.rowCount(), 1);
            QCOMPARE(lib.get(0).value("path").toString(), p2);

            // Recent view orders most recently opened first.
            lib.markOpened(p1);
            lib.markOpened(p2);
            lib.setView(":recent");
            QCOMPARE(lib.rowCount(), 2);
            QCOMPARE(lib.get(0).value("path").toString(), p2);
            QCOMPARE(lib.get(1).value("path").toString(), p1);

            // Duplicates view shows benchy_dup.stl or gear_2.stl (whichever is second lexicographically).
            lib.setView(":duplicates");
            QCOMPARE(lib.rowCount(), 1);
            QCOMPARE(lib.get(0).value("path").toString(), p1);
            QCOMPARE(lib.get(0).value("duplicateOf").toString(), p3);

            // Category view.
            lib.setView("Custom Parts");
            QCOMPARE(lib.rowCount(), 1);
            QCOMPARE(lib.get(0).value("path").toString(), p1);
        }

        // Reload from disk and verify favorite, manual category, and recent list survived.
        {
            Library reloaded(dataDir.path());
            QCOMPARE(reloaded.total(), 3);

            reloaded.setView(":favorites");
            QCOMPARE(reloaded.rowCount(), 1);
            QCOMPARE(reloaded.get(0).value("path").toString(), p2);

            reloaded.setView("Custom Parts");
            QCOMPARE(reloaded.rowCount(), 1);
            QCOMPARE(reloaded.get(0).value("path").toString(), p1);

            // Rescanning preserves favorites and manual categories.
            reloaded.setView("");
            reloaded.scan();
            QTRY_VERIFY(!reloaded.scanning());

            reloaded.setView(":favorites");
            QCOMPARE(reloaded.rowCount(), 1);
            QCOMPARE(reloaded.get(0).value("path").toString(), p2);

            reloaded.setView("Custom Parts");
            QCOMPARE(reloaded.rowCount(), 1);
            QCOMPARE(reloaded.get(0).value("path").toString(), p1);
        }
    }

    void launcherAndCliContracts()
    {
        QCOMPARE(Launcher::commands("orca"),
                 (QStringList{"orca-slicer", "OrcaSlicer", "orcaslicer"}));
        QCOMPARE(Launcher::commands("freecad"),
                 (QStringList{"freecad", "FreeCAD"}));
        QCOMPARE(Launcher::commands("layerling"),
                 (QStringList{"layerling"}));
        QCOMPARE(Launcher::commands("folder"),
                 (QStringList{"xdg-open"}));

        Launcher launcher;
        QSignalSpy failedSpy(&launcher, &Launcher::failed);
        QVERIFY(!launcher.send("unknown_app", "/nonexistent/mesh.stl"));
        QCOMPARE(failedSpy.count(), 1);

        char arg0[] = "meshvault";
        char argOpen[] = "open";
        char *argvGui[] = {arg0, argOpen, nullptr};
        QCOMPARE(runCli(1, argvGui), -1);
        QCOMPARE(runCli(2, argvGui), -1);
    }

private:
    static void writeDummyFile(const QString &path, int byteCount)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        if (path.endsWith(".obj", Qt::CaseInsensitive)) {
            f.write("v 0 0 0\nv 10 0 0\nv 0 10 0\nf 1 2 3\n");
            return;
        }
        // Write a valid binary STL when byteCount == 134 (1 triangle) or 184 (2 triangles).
        if (byteCount == 134 || byteCount == 184) {
            const quint32 triCount = (byteCount == 184) ? 2 : 1;
            QByteArray data(80, '\0');
            data.append(reinterpret_cast<const char *>(&triCount), 4);
            for (quint32 i = 0; i < triCount; ++i) {
                const float coords[12] = {
                    0.0f, 0.0f, 1.0f,
                    0.0f, 0.0f, 0.0f,
                    10.0f, 0.0f, 0.0f,
                    0.0f, 10.0f, 0.0f
                };
                data.append(reinterpret_cast<const char *>(coords), sizeof(coords));
                const quint16 attr = 0;
                data.append(reinterpret_cast<const char *>(&attr), 2);
            }
            f.write(data);
        } else {
            f.write(QByteArray(byteCount, 'x'));
        }
    }
};

REGISTER_TEST(LibraryTests)
#include "test_library.moc"
