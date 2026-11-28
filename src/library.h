#pragma once

// The mesh library: scans configured folders, keeps an index on disk, and
// exposes the (filtered) entries to QML as `library`. Owned by the library
// worker (agy). Uses MeshLoader::stats() for STL/3MF/OBJ metadata.

#include <QAbstractListModel>
#include <QDateTime>
#include <QFutureWatcher>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <memory>
#include <QVector3D>

struct LibraryEntry {
    QString path, name, ext, category;
    QStringList tags;
    qint64 size = 0;
    QDateTime modified;
    qint64 triangles = -1;     // -1 when unknown
    QVector3D dims;            // bbox size in mm, zero when unknown
    double volumeMm3 = -1;
    int manifold = -1;         // -1 unknown, 0 no, 1 yes
    QString duplicateOf;       // path of the first copy, empty if unique
    QStringList health;        // human readable warnings
    bool favorite = false;
    bool categoryManual = false;
    QByteArray shapeSignature;
    QStringList customTags;
    bool aiTagged = false;
    QStringList allTags() const;
};

class Library : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int scanned READ scanned NOTIFY progressChanged)
    Q_PROPERTY(QString scanError READ scanError NOTIFY scanningChanged)
    Q_PROPERTY(QStringList directories READ directories NOTIFY directoriesChanged)
    Q_PROPERTY(QStringList categories READ categories NOTIFY countChanged)
    // Free-text search over name, tags, category, path.
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    // "" = all, a category name, or one of the smart folders:
    // ":favorites", ":recent", ":duplicates", ":unhealthy".
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY filterChanged)
    // v2: "name" (default), "modified", "size", "triangles"; prefix "-" for
    // descending ("-modified" = newest first).
    Q_PROPERTY(QString sort READ sort WRITE setSort NOTIFY filterChanged)

public:
    enum Role {
        PathRole = Qt::UserRole + 1, NameRole, ExtRole, CategoryRole, TagsRole, SizeRole,
        ModifiedRole, TrianglesRole, DimsRole, VolumeRole, ManifoldRole, DuplicateOfRole,
        HealthRole, FavoriteRole
    };

    // dataDir holds library.json + config.json; empty means
    // ~/.local/share/meshvault. Tests pass a temp dir.
    explicit Library(const QString &dataDir = {}, QObject *parent = nullptr);
    ~Library() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int total() const { return m_entries.size(); }
    bool scanning() const;
    int scanned() const { return m_scanned; }
    QString scanError() const { return m_scanError; }
    QStringList directories() const { return m_directories; }
    QStringList categories() const;
    QString filter() const { return m_filter; }
    void setFilter(const QString &text);
    QString view() const { return m_view; }
    void setView(const QString &view);

    Q_INVOKABLE void scan();                 // async; keeps manual categories/favorites
    Q_INVOKABLE void cancelScan();
    Q_INVOKABLE void addDirectory(const QString &pathOrUrl);
    Q_INVOKABLE void removeDirectory(const QString &path);
    Q_INVOKABLE void setCategory(const QString &path, const QString &category);
    Q_INVOKABLE void toggleFavorite(const QString &path);
    Q_INVOKABLE void markOpened(const QString &path);   // feeds ":recent"
    Q_INVOKABLE int indexOf(const QString &path) const; // row in filtered view, -1
    Q_INVOKABLE QVariantMap get(int row) const;         // all roles by name

    // --- v2 phase 1 (owned by codex) ---
    // `filter` is now parsed with SearchQuery (docs/SPEC-v2.md syntax).
    QString sort() const { return m_sort; }
    void setSort(const QString &sort);
    // Most used tags across the whole library: [{tag, count}], for the sidebar.
    Q_INVOKABLE QVariantList topTags(int limit = 12) const;
    // Entry count for a view ("" , ":favorites", ":recent", ":duplicates",
    // ":unhealthy", or a category) ignoring the search text, for badges.
    Q_INVOKABLE int viewCount(const QString &view) const;
    // Short markdown block for pasting to an AI agent: absolute path,
    // format, dims, triangles, volume, tags, category, health.
    Q_INVOKABLE QString agentSummary(const QString &path) const;
    // Entry by path regardless of filter (empty map if not indexed).
    Q_INVOKABLE QVariantMap entry(const QString &path) const;

    // --- v2 phase 2 (codex): keep the index in step with Vault's changes
    // without a full rescan. All save the index and refilter.
    // {old, new} pairs flattened; favorites, manual category and recent
    // follow the file.
    void followMoves(const QStringList &oldNewPairs);
    void removePaths(const QStringList &paths);     // trashed
    void addPaths(const QStringList &paths);        // created/restored; stats on the spot

    // --- v2 phase 3 (codex): user/AI tags, persisted in config.json
    // ("tags": {path: [...]}, follows moves like favorites). The TagsRole
    // and search see auto tags + these, de-duplicated. aiTagged: has an
    // applied AI suggestion (for Tagger::untaggedCount and an "is:ai"
    // search flag).
    Q_INVOKABLE void setTags(const QString &path, const QStringList &tags);
    Q_INVOKABLE QStringList userTags(const QString &path) const;
    void markAiTagged(const QString &path);
    bool aiTagged(const QString &path) const;
    bool applyAiMetadata(const QVariantList &rows);
    QVariantList snapshotAiMetadata(const QStringList &paths) const;
    bool restoreAiMetadata(const QVariantList &rows);

    // Synchronous building blocks, used by scan(), the CLI, and tests.
    static QVector<LibraryEntry> scanDirectories(const QStringList &dirs, int maxFiles = 8000);
    static QString categorize(const QString &path, QStringList *tags = nullptr);
    static void markDuplicates(QVector<LibraryEntry> &entries);
    static QStringList healthFlags(const LibraryEntry &entry);

    QVector<LibraryEntry> entries() const { return m_entries; }

signals:
    void countChanged();
    void scanningChanged();
    void progressChanged();
    void directoriesChanged();
    void filterChanged();

private:
    friend class Vault;
    bool m_fileWorkActive = false;
    bool m_scanActive = false;
    void load();
    bool save() const;            // atomic: write beside, then rename
    void refilter();
    void warmThumbnails();
    void cancelThumbnailWarmup();

    QString m_dataDir;
    QVector<LibraryEntry> m_entries;
    QVector<int> m_visible;       // indices into m_entries
    QStringList m_directories, m_recent;
    QString m_filter, m_view, m_scanError, m_sort = "name";
    int m_scanned = 0;
    QFutureWatcher<QVector<LibraryEntry>> m_scan;
    QThreadPool m_thumbnailPool;
    std::shared_ptr<std::atomic_bool> m_thumbnailCancel;
};
