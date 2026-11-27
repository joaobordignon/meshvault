#include "launcher.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMimeDatabase>
#include <QMutex>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <array>
#include <utility>

namespace {

QString flatpakAppId(const QString &target) {
    if (target == "orca")
        return QStringLiteral("com.orcaslicer.OrcaSlicer");
    if (target == "freecad")
        return QStringLiteral("org.freecad.FreeCAD");
    return {};
}

QString targetDisplayName(const QString &target) {
    if (target == "orca")
        return QStringLiteral("OrcaSlicer");
    if (target == "freecad")
        return QStringLiteral("FreeCAD");
    if (target == "layerling")
        return QStringLiteral("Layerling");
    if (target == "folder")
        return QStringLiteral("xdg-open");
    return target;
}

bool hasFlatpakApp(const QString &appId) {
    if (appId.isEmpty())
        return false;
    const QString flatpak = QStandardPaths::findExecutable(QStringLiteral("flatpak"));
    if (flatpak.isEmpty())
        return false;

    QProcess proc;
    proc.start(flatpak, {QStringLiteral("info"), appId});
    if (!proc.waitForFinished(1500)) {
        proc.kill();
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

QString findNativeExecutable(const QString &target) {
    const QStringList candidates = Launcher::commands(target);
    for (const QString &cmd : candidates) {
        const QString found = QStandardPaths::findExecutable(cmd);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

struct KnownApp {
    QString name;
    QString icon;
    QStringList ids, executables;
};

const std::array<KnownApp, 7> &knownApps() {
    static const std::array<KnownApp, 7> apps{{
        {"OrcaSlicer", "orca-slicer", {"orca-slicer", "orcaslicer", "com.orcaslicer.orcaslicer"},
            Launcher::commands("orca")},
        {"Layerling", "layerling", {"layerling", "com.layerling.layerling"}, Launcher::commands("layerling")},
        {"Blender", "blender", {"blender", "org.blender.blender"}, {"blender"}},
        {"FreeCAD", "freecad", {"freecad", "org.freecad.freecad"}, Launcher::commands("freecad")},
        {"PrusaSlicer", "prusa-slicer", {"prusa-slicer", "com.prusa3d.prusaslicer"}, {"prusa-slicer", "prusaslicer"}},
        {"Cura", "cura", {"cura", "ultimaker-cura", "com.ultimaker.cura"}, {"cura", "ultimaker-cura"}},
        {"f3d", "f3d", {"f3d", "io.github.f3d_app.f3d"}, {"f3d"}}
    }};
    return apps;
}

int knownIndex(const QString &id) {
    const auto name = id.chopped(8);
    const auto &apps = knownApps();
    for (size_t i = 0; i < apps.size(); ++i) {
        if (apps[i].ids.contains(name, Qt::CaseInsensitive))
            return int(i);
    }
    return -1;
}

QString desktopString(const QString &value) {
    QString result;
    for (qsizetype i = 0; i < value.size(); ++i) {
        const auto ch = value.at(i);
        if (ch != u'\\' || i + 1 == value.size()) {
            result += ch;
            continue;
        }
        const auto escaped = value.at(i + 1);
        switch (escaped.unicode()) {
        case 's': result += u' '; break;
        case 'n': result += u'\n'; break;
        case 't': result += u'\t'; break;
        case 'r': result += u'\r'; break;
        case '\\': result += u'\\'; break;
        default: result += ch; continue;
        }
        ++i;
    }
    return result;
}

QStringList splitExec(const QString &exec) {
    QStringList tokens;
    QString token;
    bool quoted = false, started = false;
    for (qsizetype i = 0; i < exec.size(); ++i) {
        const auto ch = exec.at(i);
        if (ch == u'"') {
            quoted = !quoted;
            started = true;
        } else if (ch == u'\\' && i + 1 < exec.size()) {
            token += exec.at(++i);
            started = true;
        } else if (ch.isSpace() && !quoted) {
            if (started) {
                tokens.append(token);
                token.clear();
                started = false;
            }
        } else {
            token += ch;
            started = true;
        }
    }
    if (quoted)
        return {};
    if (started)
        tokens.append(token);
    return tokens;
}

bool expandExec(const QStringList &tokens, const QString &path, QStringList &arguments) {
    bool passedFile = false;
    const auto url = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
    for (qsizetype i = 1; i < tokens.size(); ++i) {
        const auto &token = tokens.at(i);
        QString expanded;
        bool dropped = false;
        for (qsizetype pos = 0; pos < token.size(); ++pos) {
            const auto ch = token.at(pos);
            if (ch != u'%') {
                expanded += ch;
                continue;
            }
            if (++pos == token.size())
                return false;
            switch (token.at(pos).unicode()) {
            case '%': expanded += u'%'; break;
            case 'f':
            case 'F': expanded += path; passedFile = true; break;
            case 'u':
            case 'U': expanded += url; passedFile = true; break;
            case 'i': case 'c': case 'k':
            case 'd': case 'D': case 'n': case 'N': case 'v': case 'm':
                dropped = true;
                break;
            default: return false;
            }
        }
        if (!expanded.isEmpty() || !dropped)
            arguments.append(expanded);
    }
    // Known apps such as Layerling advertise an Exec command without a file placeholder.
    if (!passedFile)
        arguments.append(path);
    return true;
}

struct DesktopApp {
    QString id, name, icon;
    QStringList exec, mimes;
    int known = -1;
    bool mimeVisible = false;
};

QStringList desktopDirectories() {
    const auto local = qEnvironmentVariable("XDG_DATA_HOME", QDir::home().filePath(".local/share"));
    const auto system = qEnvironmentVariable("XDG_DATA_DIRS", QStringLiteral("/usr/local/share:/usr/share"));
    QStringList dataDirs{local, QDir::home().filePath(".local/share/flatpak/exports/share")};
    dataDirs += system.split(':', Qt::SkipEmptyParts);
    dataDirs.append(QStringLiteral("/var/lib/flatpak/exports/share"));
    QStringList directories;
    for (const auto &dir : dataDirs) {
        if (QDir::isAbsolutePath(dir))
            directories.append(QDir(dir).filePath("applications"));
    }
    directories.removeDuplicates();
    return directories;
}

QString localizedName(const QHash<QString, QString> &fields) {
    const auto locale = QLocale().name();
    const auto language = locale.section('_', 0, 0);
    return desktopString(fields.value(QStringLiteral("Name[%1]").arg(locale),
                         fields.value(QStringLiteral("Name[%1]").arg(language), fields.value("Name"))));
}

DesktopApp readDesktopApp(const QString &id, const QString &path, bool &hidden) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text) || file.size() > 1024 * 1024)
        return {};

    QHash<QString, QString> fields;
    bool inEntry = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith('[')) {
            if (inEntry)
                break;
            inEntry = line == "[Desktop Entry]";
        } else if (inEntry && !line.startsWith('#')) {
            const auto eq = line.indexOf('=');
            if (eq > 0)
                fields.insert(line.left(eq), line.mid(eq + 1));
        }
    }

    DesktopApp app;
    app.known = knownIndex(id);
    hidden = fields.value("Hidden") == "true";
    if (fields.value("Type") != "Application" || (hidden && app.known < 0))
        return {};
    const auto tryExec = desktopString(fields.value("TryExec"));
    if (!tryExec.isEmpty() && QStandardPaths::findExecutable(tryExec).isEmpty())
        return {};
    auto tokens = splitExec(desktopString(fields.value("Exec")));
    if (tokens.isEmpty())
        return {};
    tokens[0] = QStandardPaths::findExecutable(tokens.first());
    if (tokens.first().isEmpty())
        return {};

    app.id = id;
    app.name = localizedName(fields);
    if (app.name.isEmpty())
        app.name = app.known >= 0 ? knownApps()[app.known].name : id.chopped(8);
    app.icon = desktopString(fields.value("Icon"));
    app.exec = std::move(tokens);
    app.mimeVisible = !hidden && fields.value("NoDisplay") != "true";
    app.mimes = fields.value("MimeType").split(';', Qt::SkipEmptyParts);
    return app;
}

QVector<DesktopApp> discoverApps(const QStringList &directories) {
    QVector<DesktopApp> apps;
    QSet<QString> seen;
    QSet<int> represented;
    for (const auto &directory : directories) {
        QDirIterator files(directory, {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories);
        QStringList sortedPaths;
        while (files.hasNext())
            sortedPaths.append(files.next());
        std::sort(sortedPaths.begin(), sortedPaths.end());
        for (const auto &file : sortedPaths) {
            QString id = QDir(directory).relativeFilePath(file);
            id.replace('/', '-');
            if (seen.contains(id) || id.compare(QStringLiteral("meshvault.desktop"), Qt::CaseInsensitive) == 0
                || id.startsWith("f3d-plugin-", Qt::CaseInsensitive))
                continue;
            bool hidden = false;
            const auto app = readDesktopApp(id, file, hidden);
            if (hidden || !app.id.isEmpty())
                seen.insert(id);
            if (app.id.isEmpty())
                continue;
            if (app.known >= 0)
                represented.insert(app.known);
            if (app.known >= 0 || (app.mimeVisible && !app.mimes.isEmpty()))
                apps.append(app);
        }
    }
    const auto &known = knownApps();
    for (size_t i = 0; i < known.size(); ++i) {
        if (represented.contains(int(i)))
            continue;
        for (const auto &command : known[i].executables) {
            const auto executable = QStandardPaths::findExecutable(command);
            if (!executable.isEmpty()) {
                apps.append({QStringLiteral("path:%1").arg(command), known[i].name, known[i].icon,
                             {executable}, {}, int(i), false});
                break;
            }
        }
    }
    std::sort(apps.begin(), apps.end(), [](const DesktopApp &a, const DesktopApp &b) {
        const int aPriority = a.known >= 0 && a.known < 4 ? a.known : 4;
        const int bPriority = b.known >= 0 && b.known < 4 ? b.known : 4;
        if (aPriority != bPriority)
            return aPriority < bPriority;
        const int order = QString::localeAwareCompare(a.name, b.name);
        return order == 0 ? a.id < b.id : order < 0;
    });
    return apps;
}

QVector<DesktopApp> desktopApps() {
    static QMutex mutex;
    static QStringList lastKey;
    static QVector<DesktopApp> apps;
    const auto dirs = desktopDirectories();
    auto key = dirs;
    key += {qEnvironmentVariable("PATH"), QLocale().name()};
    for (const auto &directory : dirs)
        key.append(QString::number(QFileInfo(directory).lastModified().toMSecsSinceEpoch()));

    QMutexLocker lock(&mutex);
    if (lastKey != key) {
        apps = discoverApps(dirs);
        lastKey = key;
    }
    return apps;
}

QStringList fileMimeTypes(const QString &path) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    QStringList aliases;
    if (suffix == "stl")
        aliases = {"model/stl", "application/sla", "application/vnd.ms-pki.stl", "application/x-stl",
                   "model/x.stl-binary", "model/x.stl-ascii", "model/x-stl"};
    else if (suffix == "3mf")
        aliases = {"model/3mf", "application/vnd.ms-3mfdocument", "application/x-3mf"};
    else if (suffix == "obj")
        aliases = {"model/obj", "application/prs.wavefront-obj", "application/x-wavefront-obj",
                   "model/x-wavefront-obj"};
    else
        return {};

    const auto mime = QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchExtension);
    if (!mime.isDefault()) {
        aliases.append(mime.name());
        aliases.append(mime.aliases());
    }
    return aliases;
}

} // namespace

QStringList Launcher::commands(const QString &target) {
    if (target == "orca")
        return {QStringLiteral("orca-slicer"), QStringLiteral("OrcaSlicer"), QStringLiteral("orcaslicer")};
    if (target == "freecad")
        return {QStringLiteral("freecad"), QStringLiteral("FreeCAD")};
    if (target == "layerling")
        return {QStringLiteral("layerling")};
    if (target == "folder")
        return {QStringLiteral("xdg-open")};
    return {};
}

bool Launcher::available(const QString &target) const {
    if (!findNativeExecutable(target).isEmpty())
        return true;
    return hasFlatpakApp(flatpakAppId(target));
}

bool Launcher::send(const QString &target, const QString &path) {
    const QFileInfo info(path);
    if (path.isEmpty() || !info.exists()) {
        emit failed(tr("File not found: %1").arg(path));
        return false;
    }

    const QString argPath = (target == "folder") ? info.absolutePath() : info.absoluteFilePath();
    const QString exe = findNativeExecutable(target);

    if (!exe.isEmpty()) {
        if (QProcess::startDetached(exe, {argPath})) {
            emit sent(target, path);
            return true;
        }
        emit failed(tr("Failed to launch %1").arg(targetDisplayName(target)));
        return false;
    }

    const QString appId = flatpakAppId(target);
    if (hasFlatpakApp(appId)) {
        const QString flatpak = QStandardPaths::findExecutable(QStringLiteral("flatpak"));
        if (QProcess::startDetached(flatpak, {QStringLiteral("run"), appId, argPath})) {
            emit sent(target, path);
            return true;
        }
        emit failed(tr("Failed to launch %1").arg(targetDisplayName(target)));
        return false;
    }

    emit failed(tr("%1 is not installed").arg(targetDisplayName(target)));
    return false;
}

QVariantList Launcher::openWithApps(const QString &path) const {
    const auto mimes = fileMimeTypes(path);
    if (mimes.isEmpty())
        return {};

    QVariantList result;
    for (const auto &app : desktopApps()) {
        const bool matchesMime = app.mimeVisible && std::any_of(app.mimes.cbegin(), app.mimes.cend(),
            [&mimes](const QString &mime) { return mimes.contains(mime, Qt::CaseInsensitive); });
        if (app.known >= 0 || matchesMime)
            result.append(QVariantMap{{"id", app.id}, {"name", app.name}, {"icon", app.icon}});
    }
    return result;
}

bool Launcher::openWith(const QString &id, const QString &path) {
    const QFileInfo file(path);
    if (path.isEmpty() || !file.isFile()) {
        emit failed(tr("File not found: %1").arg(path));
        return false;
    }
    const auto apps = desktopApps();
    const auto app = std::find_if(apps.cbegin(), apps.cend(), [&id](const auto &item) { return item.id == id; });
    if (app == apps.cend()) {
        emit failed(tr("%1 is not installed").arg(id));
        return false;
    }

    QStringList arguments;
    if (!expandExec(app->exec, file.absoluteFilePath(), arguments)) {
        emit failed(tr("Invalid desktop command for %1").arg(app->name));
        return false;
    }
    if (!QProcess::startDetached(app->exec.first(), arguments)) {
        emit failed(tr("Failed to launch %1").arg(app->name));
        return false;
    }
    emit sent(id, path);
    return true;
}

void Launcher::copyToClipboard(const QString &text) {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}
