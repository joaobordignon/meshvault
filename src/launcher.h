#pragma once

// Hands a mesh to another app (OrcaSlicer, FreeCAD, Layerling) or the file
// manager. Exposed to QML as `launcher`. Owned by the library worker (agy).
// Detached processes; a missing app is reported via `failed`, never silent.

#include <QObject>
#include <QVariantList>

class Launcher : public QObject {
    Q_OBJECT
public:
    explicit Launcher(QObject *parent = nullptr) : QObject(parent) {}

    // target: "orca", "freecad", "layerling", "folder"
    Q_INVOKABLE bool available(const QString &target) const;
    Q_INVOKABLE bool send(const QString &target, const QString &path);

    // Candidate executables per target, first found on PATH wins.
    static QStringList commands(const QString &target);

    // --- v2 phase 1: Open with / Share (owned by codex) ---
    // Every installed app that can open this file: .desktop entries (system,
    // ~/.local/share/applications, flatpak exports) whose MimeType covers the
    // file's type (model/stl, model/3mf, model/obj, application/sla,
    // model/x.stl-binary, model/x.stl-ascii …) plus known 3D apps found on
    // PATH (blender, layerling, freecad, orca-slicer, prusa-slicer, cura, f3d).
    // Each item: {id, name, icon (theme icon name or path)}; sorted with
    // Orca, Layerling, Blender, FreeCAD first. Cached; cheap to call.
    Q_INVOKABLE QVariantList openWithApps(const QString &path) const;
    // Launch app `id` (a desktop id like "blender.desktop", or "path:<exe>")
    // with the file, honoring Exec field codes (%f %F %u %U, drop %i %c %k).
    Q_INVOKABLE bool openWith(const QString &id, const QString &path);
    Q_INVOKABLE void copyToClipboard(const QString &text);

signals:
    void failed(const QString &message);
    void sent(const QString &target, const QString &path);
};
