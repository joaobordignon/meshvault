#include "launcher.h"

#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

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

// STUBS — v2 phase 1, codex implements.
QVariantList Launcher::openWithApps(const QString &) const { return {}; }
bool Launcher::openWith(const QString &, const QString &) { return false; }
void Launcher::copyToClipboard(const QString &) {}
