#include "cli.h"
#include "library.h"
#include "meshloader.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>

namespace {

QJsonObject entryToJson(const LibraryEntry &e) {
    QJsonObject obj;
    obj.insert("path", e.path);
    obj.insert("name", e.name);
    obj.insert("ext", e.ext);
    obj.insert("category", e.category);
    obj.insert("tags", QJsonArray::fromStringList(e.tags));
    obj.insert("size", e.size);
    obj.insert("modified", e.modified.isValid() ? e.modified.toString(Qt::ISODate) : QString());
    obj.insert("triangles", e.triangles);
    obj.insert("dims", QJsonArray{e.dims.x(), e.dims.y(), e.dims.z()});
    obj.insert("volumeMm3", e.volumeMm3);
    obj.insert("manifold", e.manifold);
    obj.insert("duplicateOf", e.duplicateOf);
    obj.insert("health", QJsonArray::fromStringList(e.health));
    obj.insert("favorite", e.favorite);
    return obj;
}

void printHelp(QTextStream &out) {
    out << "Usage:\n"
        << "  meshvault [open] [file]           Open the MeshVault GUI\n"
        << "  meshvault info <file> [--json]    Inspect stats and health for one mesh\n"
        << "  meshvault scan [dir...] [--json]  Scan directories and update the library index\n"
        << "  meshvault list [query] [--json]   List indexed meshes matching optional query\n"
        << "  meshvault skill install           Install the bundled agent skill\n"
        << "  meshvault --version               Print version\n"
        << "  meshvault help | --help           Show this help\n";
}

void printTable(QTextStream &out, const QVector<LibraryEntry> &entries) {
    out << QStringLiteral("%1  %2  %3  %4  %5\n")
               .arg(QStringLiteral("NAME"), -32)
               .arg(QStringLiteral("CATEGORY"), -14)
               .arg(QStringLiteral("TRIANGLES"), 10)
               .arg(QStringLiteral("DIMS (mm)"), -22)
               .arg(QStringLiteral("PATH"));
    for (const LibraryEntry &e : entries) {
        const QString triStr = e.triangles >= 0 ? QString::number(e.triangles) : QStringLiteral("-");
        const QString dimsStr = (e.dims.x() > 0 || e.dims.y() > 0 || e.dims.z() > 0)
            ? QStringLiteral("%1x%2x%3")
                  .arg(e.dims.x(), 0, 'f', 1)
                  .arg(e.dims.y(), 0, 'f', 1)
                  .arg(e.dims.z(), 0, 'f', 1)
            : QStringLiteral("-");
        out << QStringLiteral("%1  %2  %3  %4  %5\n")
                   .arg(e.name.left(32), -32)
                   .arg(e.category.left(14), -14)
                   .arg(triStr, 10)
                   .arg(dimsStr, -22)
                   .arg(e.path);
    }
}

int handleInfo(const QStringList &args, bool jsonOutput, QTextStream &out, QTextStream &err) {
    QString targetPath;
    for (const QString &a : args) {
        if (a != "--json") {
            targetPath = a;
            break;
        }
    }
    if (targetPath.isEmpty()) {
        err << "meshvault info: missing <file> argument\n";
        return 1;
    }

    const QFileInfo info(targetPath);
    if (!info.exists() || !info.isFile()) {
        err << "meshvault info: file not found: " << targetPath << "\n";
        return 1;
    }

    LibraryEntry entry;
    entry.path = info.absoluteFilePath();
    entry.name = info.fileName();
    entry.ext = info.suffix().toLower();
    entry.size = info.size();
    entry.modified = info.lastModified();
    entry.category = Library::categorize(entry.path, &entry.tags);

    const MeshStats st = MeshLoader::stats(entry.path);
    if (!st.ok()) {
        if (jsonOutput) {
            QJsonObject obj = entryToJson(entry);
            obj.insert("error", st.error);
            out << QJsonDocument(obj).toJson(QJsonDocument::Indented);
        } else {
            err << "meshvault info: " << st.error << "\n";
        }
        return 1;
    }

    entry.triangles = st.triangles;
    entry.dims = st.size();
    entry.volumeMm3 = st.volumeMm3;
    entry.manifold = st.manifold ? 1 : 0;
    entry.health = Library::healthFlags(entry);

    if (jsonOutput) {
        QJsonObject obj = entryToJson(entry);
        obj.insert("bboxMin", QJsonArray{st.bboxMin.x(), st.bboxMin.y(), st.bboxMin.z()});
        obj.insert("bboxMax", QJsonArray{st.bboxMax.x(), st.bboxMax.y(), st.bboxMax.z()});
        out << QJsonDocument(obj).toJson(QJsonDocument::Indented);
    } else {
        out << "File:      " << entry.name << "\n"
            << "Path:      " << entry.path << "\n"
            << "Format:    " << entry.ext.toUpper() << "\n"
            << "Size:      " << entry.size << " bytes\n"
            << "Category:  " << entry.category << "\n"
            << "Tags:      " << (entry.tags.isEmpty() ? QStringLiteral("-") : entry.tags.join(", ")) << "\n"
            << "Triangles: " << entry.triangles << "\n"
            << "Dims (mm): " << QStringLiteral("%1 x %2 x %3")
                                    .arg(entry.dims.x(), 0, 'f', 2)
                                    .arg(entry.dims.y(), 0, 'f', 2)
                                    .arg(entry.dims.z(), 0, 'f', 2) << "\n"
            << "Volume:    " << QString::number(entry.volumeMm3 / 1000.0, 'f', 2) << " cm3 ("
                             << QString::number(entry.volumeMm3, 'f', 1) << " mm3)\n"
            << "Manifold:  " << (st.manifold ? "yes" : "no") << "\n"
            << "Health:    " << (entry.health.isEmpty() ? QStringLiteral("ok") : entry.health.join(", ")) << "\n";
    }
    return 0;
}

int handleScan(const QStringList &args, bool jsonOutput, QTextStream &out) {
    QStringList customDirs;
    for (const QString &a : args) {
        if (a != "--json")
            customDirs.append(a);
    }

    Library lib;
    for (const QString &d : customDirs)
        lib.addDirectory(d);

    if (!customDirs.isEmpty()) {
        // When explicit directories are passed, still update the persistent index via scan().
        lib.scan();
    } else {
        lib.scan();
    }

    // Wait for the asynchronous scan to complete on the CLI event loop.
    while (lib.scanning())
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);

    const int count = lib.rowCount();
    if (jsonOutput) {
        QJsonArray arr;
        for (int i = 0; i < count; ++i) {
            const QVariantMap m = lib.get(i);
            QJsonObject obj;
            for (auto it = m.begin(); it != m.end(); ++it)
                obj.insert(it.key(), QJsonValue::fromVariant(it.value()));
            arr.append(obj);
        }
        out << QJsonDocument(arr).toJson(QJsonDocument::Indented);
    } else {
        QVector<LibraryEntry> visibleEntries;
        const QVector<LibraryEntry> all = lib.entries();
        QHash<QString, LibraryEntry> byPath;
        for (const LibraryEntry &e : all)
            byPath.insert(e.path, e);
        for (int i = 0; i < count; ++i) {
            const QString p = lib.get(i).value("path").toString();
            if (byPath.contains(p))
                visibleEntries.append(byPath.value(p));
        }
        printTable(out, visibleEntries);
        out << "\nScanned " << visibleEntries.size() << " files.\n";
    }
    return 0;
}

int handleList(const QStringList &args, bool jsonOutput, QTextStream &out) {
    QStringList queryParts;
    for (const QString &a : args) {
        if (a != "--json")
            queryParts.append(a);
    }

    Library lib;
    const QString query = queryParts.join(' ').trimmed();
    if (query.startsWith(':'))
        lib.setView(query);
    else if (!query.isEmpty())
        lib.setFilter(query);

    const int count = lib.rowCount();
    const QVector<LibraryEntry> all = lib.entries();
    QHash<QString, LibraryEntry> byPath;
    for (const LibraryEntry &e : all)
        byPath.insert(e.path, e);

    QVector<LibraryEntry> visibleEntries;
    visibleEntries.reserve(count);
    for (int i = 0; i < count; ++i) {
        const QString p = lib.get(i).value("path").toString();
        if (byPath.contains(p))
            visibleEntries.append(byPath.value(p));
    }

    if (jsonOutput) {
        QJsonArray arr;
        for (const LibraryEntry &e : visibleEntries)
            arr.append(entryToJson(e));
        out << QJsonDocument(arr).toJson(QJsonDocument::Indented);
    } else {
        printTable(out, visibleEntries);
    }
    return 0;
}

int handleSkill(const QStringList &args, QTextStream &out, QTextStream &err) {
    if (args.isEmpty() || args.first() != "install") {
        err << "Usage: meshvault skill install\n";
        return 1;
    }

    QFile src(QStringLiteral(":/skill/SKILL.md"));
    if (!src.open(QIODevice::ReadOnly)) {
        err << "meshvault skill install: bundled skill resource not found\n";
        return 1;
    }
    const QByteArray payload = src.readAll();

    const QString home = QDir::homePath();
    const QStringList targets = {
        home + "/.claude/skills/meshvault/SKILL.md",
        home + "/.agents/skills/meshvault/SKILL.md"
    };

    for (const QString &destPath : targets) {
        const QFileInfo fi(destPath);
        if (!QDir().mkpath(fi.absolutePath())) {
            err << "meshvault skill install: failed to create directory " << fi.absolutePath() << "\n";
            return 1;
        }
        QSaveFile save(destPath);
        if (!save.open(QIODevice::WriteOnly) || save.write(payload) != payload.size() || !save.commit()) {
            err << "meshvault skill install: failed to write " << destPath << "\n";
            return 1;
        }
        out << "Installed " << destPath << "\n";
    }
    return 0;
}

} // namespace

int runCli(int argc, char *argv[]) {
    if (argc < 2)
        return -1;

    const QString cmd = QString::fromLocal8Bit(argv[1]);
    if (cmd != "info" && cmd != "scan" && cmd != "list" && cmd != "skill"
        && cmd != "help" && cmd != "--help" && cmd != "-h" && cmd != "--version" && cmd != "-v") {
        return -1;
    }

    // Headless mode ensures CLI commands never require a Wayland or X11 display server.
    qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("meshvault"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    QTextStream out(stdout);
    QTextStream err(stderr);

    if (cmd == "help" || cmd == "--help" || cmd == "-h") {
        printHelp(out);
        return 0;
    }

    if (cmd == "--version" || cmd == "-v") {
        out << "meshvault " << app.applicationVersion() << "\n";
        return 0;
    }

    const QStringList tail = app.arguments().mid(2);
    const bool jsonOutput = tail.contains(QStringLiteral("--json"));

    if (cmd == "info")
        return handleInfo(tail, jsonOutput, out, err);
    if (cmd == "scan")
        return handleScan(tail, jsonOutput, out);
    if (cmd == "list")
        return handleList(tail, jsonOutput, out);
    if (cmd == "skill")
        return handleSkill(tail, out, err);

    return -1;
}
