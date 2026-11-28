#pragma once

// MeshVault's own trash: <dataDir>/trash/<id>/<original file name>, with an
// index (<dataDir>/trash.json) of where each item came from. Never the
// shared desktop trash, and nothing is deleted except by purge(). Owned by
// codex (phase 2).

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

struct TrashItem {
    QString id;             // unique, e.g. "20261127-153012-ab12"
    QString originalPath;   // absolute path before trashing
    QString storedPath;     // absolute path inside the trash store
    QDateTime trashedAt;    // UTC
    qint64 size = 0;
    QString reason;         // "manual", "duplicate", "converted", "placeholder", …
    QString batchId;        // journal batch, empty for none
};

class Trash {
public:
    static constexpr int RetentionDays = 10;

    // dataDir empty = ~/.local/share/meshvault. allowedRoots: where files
    // may be trashed from and restored to (see FileOps::move).
    explicit Trash(const QString &dataDir = {}, const QStringList &allowedRoots = {});

    void setAllowedRoots(const QStringList &roots) { m_roots = roots; }

    // Moves `path` into the store. Returns the new item (id empty + *error
    // on failure). Saves the index atomically after every change.
    TrashItem trash(const QString &path, const QString &reason = "manual",
                    const QString &batchId = {}, QString *error = nullptr);

    // Puts the item back at its original path; if something now lives
    // there, at FileOps::uniquePath beside it. Returns the restored path,
    // or empty + *error.
    QString restore(const QString &id, QString *error = nullptr);

    // Hard-deletes items trashed more than `days` days before `now`.
    // Returns the purged items. dryRun lists without deleting.
    QVector<TrashItem> purge(int days = RetentionDays,
                             const QDateTime &now = QDateTime::currentDateTimeUtc(),
                             bool dryRun = false);

    QVector<TrashItem> items() const { return m_items; }   // newest first
    TrashItem item(const QString &id) const;
    QString storeDir() const;
    qint64 totalSize() const;

private:
    void load();
    bool save(QString *error = nullptr) const;

    QString m_dataDir;
    QStringList m_roots;
    QVector<TrashItem> m_items;
};
