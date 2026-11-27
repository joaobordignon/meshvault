#pragma once

// Hands a mesh to another app (OrcaSlicer, FreeCAD, Layerling) or the file
// manager. Exposed to QML as `launcher`. Owned by the library worker (agy).
// Detached processes; a missing app is reported via `failed`, never silent.

#include <QObject>

class Launcher : public QObject {
    Q_OBJECT
public:
    explicit Launcher(QObject *parent = nullptr) : QObject(parent) {}

    // target: "orca", "freecad", "layerling", "folder"
    Q_INVOKABLE bool available(const QString &target) const;
    Q_INVOKABLE bool send(const QString &target, const QString &path);

    // Candidate executables per target, first found on PATH wins.
    static QStringList commands(const QString &target);

signals:
    void failed(const QString &message);
    void sent(const QString &target, const QString &path);
};
