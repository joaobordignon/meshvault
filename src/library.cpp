#include "library.h"
#include "meshloader.h"
#include "searchquery.h"
#include "thumbnailer.h"

#include <QCollator>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMap>
#include <QMutex>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent>
#include <algorithm>
#include <atomic>
#include <limits>
#include <utility>

QStringList LibraryEntry::allTags() const {
    if (customTags.isEmpty())
        return tags;
    auto combined = tags;
    for (const auto &tag : customTags)
        if (!combined.contains(tag, Qt::CaseInsensitive))
            combined.append(tag);
    return combined;
}

namespace {

constexpr int kIndexVersion = 2;
constexpr qint64 kMaxInspectSizeBytes = 200LL * 1024 * 1024;
constexpr int kMaxRecentEntries = 50;

// Directories that never hold user meshes and would stall a recursive scan.
const QSet<QString> &skipDirectoryNames() {
    static const QSet<QString> names = {
        ".cache", ".local", ".config", ".npm", ".node_modules", "node_modules",
        ".git", ".svn", ".hg", "__pycache__", ".venv", "venv", ".env",
        "site-packages", "dist-packages", "proc", "sys", "dev", "run", "tmp",
        "var", "etc", "root", ".steam", ".gradle", ".m2", ".cargo", ".rustup",
        "build", "target", "dist", "out", "CMakeFiles"
    };
    return names;
}

struct CategoryRule {
    const char *keyword;
    const char *category;
};

// Ordered keyword-to-category mapping ported from the reference Python scanner.
constexpr CategoryRule kCategoryRules[] = {
    {"mini", "Miniatures"},
    {"miniature", "Miniatures"},
    {"dnd", "Miniatures"},
    {"warhammer", "Miniatures"},
    {"mech", "Mechanical"},
    {"gear", "Mechanical"},
    {"bracket", "Mechanical"},
    {"mount", "Mechanical"},
    {"hinge", "Mechanical"},
    {"clamp", "Mechanical"},
    {"part", "Mechanical"},
    {"print", "Test Prints"},
    {"calibration", "Test Prints"},
    {"benchy", "Test Prints"},
    {"tolerance", "Test Prints"},
    {"art", "Art"},
    {"sculpt", "Art"},
    {"statue", "Art"},
    {"prop", "Props"},
    {"cosplay", "Props"},
    {"helmet", "Props"},
    {"weapon", "Props"},
    {"toy", "Toys"},
    {"puzzle", "Toys"},
    {"figure", "Toys"},
};

QVariant entryRole(const LibraryEntry &e, int role) {
    using Role = Library;
    switch (role) {
    case Role::PathRole: return e.path;
    case Role::NameRole: return e.name;
    case Role::ExtRole: return e.ext;
    case Role::CategoryRole: return e.category;
    case Role::TagsRole: return e.allTags();
    case Role::SizeRole: return e.size;
    case Role::ModifiedRole: return e.modified;
    case Role::TrianglesRole: return e.triangles;
    case Role::DimsRole: return e.dims;
    case Role::VolumeRole: return e.volumeMm3;
    case Role::ManifoldRole: return e.manifold;
    case Role::DuplicateOfRole: return e.duplicateOf;
    case Role::HealthRole: return e.health;
    case Role::FavoriteRole: return e.favorite;
    default: return {};
    }
}

QVariantMap entryMap(const LibraryEntry &entry, const QHash<int, QByteArray> &roles) {
    QVariantMap map;
    for (auto it = roles.cbegin(); it != roles.cend(); ++it)
        map.insert(QString::fromUtf8(it.value()), entryRole(entry, it.key()));
    return map;
}

bool matchesView(const LibraryEntry &entry, const QString &view, const QStringList &recent) {
    if (view == ":favorites")
        return entry.favorite;
    if (view == ":recent")
        return recent.contains(entry.path);
    if (view == ":duplicates")
        return !entry.duplicateOf.isEmpty();
    if (view == ":unhealthy")
        return !entry.health.isEmpty();
    if (view == ":cleanup")
        return !entry.duplicateOf.isEmpty() || !entry.health.isEmpty();
    if (view == ":trash" || view == ":online")
        return false;
    if (view.startsWith('#'))
        return entry.allTags().contains(view.mid(1), Qt::CaseInsensitive);
    if (view.startsWith(":tag:"))
        return entry.allTags().contains(view.mid(5), Qt::CaseInsensitive);
    return view.isEmpty() || view == ":all" || view == ":inbox"
        || entry.category.compare(view, Qt::CaseInsensitive) == 0;
}

QCollator naturalCollator() {
    // Qt's C-locale collator cannot sort numbers numerically.
    const QLocale locale;
    QCollator collator(locale.language() == QLocale::C ? QLocale(QLocale::English) : locale);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    return collator;
}

QString markdownCode(QString value) {
    value.replace(u'\n', u' ').replace(u'\r', u' ');
    int ticks = 1;
    while (value.contains(QString(ticks, u'`')))
        ++ticks;
    const QString fence(ticks, u'`');
    if (ticks > 1 || value.startsWith(' ') || value.endsWith(' '))
        return fence + u' ' + value + u' ' + fence;
    return fence + value + fence;
}

QString markdownTitle(QString value) {
    value.replace(u'\n', u' ').replace(u'\r', u' ');
    static const QRegularExpression markup(QStringLiteral(R"([\\`*_{}\[\]()<>])"));
    auto markers = markup.globalMatch(value);
    QList<qsizetype> offsets;
    while (markers.hasNext())
        offsets.append(markers.next().capturedStart());
    for (auto it = offsets.crbegin(); it != offsets.crend(); ++it)
        value.insert(*it, u'\\');
    return value;
}

QString normalizePath(const QString &pathOrUrl) {
    QString raw = pathOrUrl.trimmed();
    if (raw.startsWith("file://"))
        raw = QUrl(raw).toLocalFile();
    if (raw.startsWith("~/"))
        raw = QDir::homePath() + raw.mid(1);
    else if (raw == "~")
        raw = QDir::homePath();
    if (raw.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(raw).absoluteFilePath());
}

bool shouldSkipDir(const QFileInfo &dirInfo) {
    const QString name = dirInfo.fileName();
    if (name.startsWith('.'))
        return true;
    return skipDirectoryNames().contains(name);
}

QString categorizePath(const QString &path, const QStringList &roots, QStringList *tags) {
    const QFileInfo info(path);
    const QString directory = QDir::cleanPath(info.absolutePath());
    QString relative = directory;
    qsizetype deepestRoot = -1;
    for (const auto &root : roots) {
        const auto prefix = root.endsWith('/') ? root : root + u'/';
        if (root.size() <= deepestRoot)
            continue;
        if (directory == root || directory.startsWith(prefix)) {
            relative = directory == root ? QString() : directory.mid(prefix.size());
            deepestRoot = root.size();
        }
    }

    auto folders = relative.split('/', Qt::SkipEmptyParts);
    // A scan root and its immediate children describe storage, not individual projects.
    if (deepestRoot >= 0 && !folders.isEmpty())
        folders.removeFirst();

    static const QRegularExpression words(QStringLiteral("[^a-z0-9]+"));
    static const QRegularExpression meshSuffix(QStringLiteral(R"((?:[_\s-]+stls?)$)"));
    static const QSet<QString> ignored{
        "home", "users", "user", "projects", "downloads", "documents", "work", "desktop",
        "tmp", "var", "opt", "usr", "src", "files", "models", "stl", "stls", "3mf",
        "obj", "print", "prints", "export"
    };

    const auto filenameTokens = info.fileName().toLower().split(words, Qt::SkipEmptyParts);
    const auto parentTokens = info.dir().dirName().toLower().split(words, Qt::SkipEmptyParts);
    QString category = QStringLiteral("Uncategorized");
    QStringList collected;
    for (const auto &rule : kCategoryRules) {
        const auto keyword = QString::fromLatin1(rule.keyword);
        const bool inFilename = filenameTokens.contains(keyword);
        if (inFilename || parentTokens.contains(keyword)) {
            category = QString::fromLatin1(rule.category);
            if (!ignored.contains(keyword) && (inFilename || !folders.isEmpty()))
                collected.append(keyword);
            break;
        }
    }

    if (tags) {
        const auto homeName = QFileInfo(QDir::homePath()).fileName().toLower();
        for (auto it = folders.crbegin(); it != folders.crend() && collected.size() < 6; ++it) {
            QString folder = it->trimmed().toLower();
            folder.remove(meshSuffix);
            folder = folder.trimmed();
            if (!folder.isEmpty() && !folder.startsWith('.') && folder != homeName
                && !ignored.contains(folder) && !collected.contains(folder))
                collected.append(folder);
        }
        *tags = collected;
    }
    return category;
}

void markDuplicatesWithGeometry(QVector<LibraryEntry> &entries, const QHash<QString, MeshData> &geometry);

QVector<LibraryEntry> scanDirectoriesWithProgress(const QStringList &dirs, int maxFiles,
                                                  std::atomic<bool> *cancelFlag,
                                                  std::atomic<int> *progressCounter,
                                                  const QHash<QString, LibraryEntry> *previous = nullptr) {
    QVector<LibraryEntry> results;
    if (maxFiles <= 0)
        return results;

    QStringList roots;
    for (const auto &dir : dirs) {
        const auto root = normalizePath(dir);
        if (!root.isEmpty())
            roots.append(root);
    }

    QSet<QString> visitedDirs;
    QSet<QString> seenFiles;
    QVector<int> pending;

    auto walkDir = [&](auto &self, const QString &dirPath) -> void {
        if ((cancelFlag && cancelFlag->load()) || results.size() >= maxFiles)
            return;

        const QFileInfo dirInfo(dirPath);
        if (!dirInfo.exists() || !dirInfo.isDir())
            return;

        // Canonical path guards against symlink cycles across the directory tree.
        const QString canonicalDir = dirInfo.canonicalFilePath();
        if (canonicalDir.isEmpty() || visitedDirs.contains(canonicalDir))
            return;
        visitedDirs.insert(canonicalDir);

        QDirIterator it(dirPath, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
        while (it.hasNext()) {
            if ((cancelFlag && cancelFlag->load()) || results.size() >= maxFiles)
                return;

            it.next();
            const QFileInfo info = it.fileInfo();
            if (info.isDir()) {
                if (!shouldSkipDir(info))
                    self(self, info.absoluteFilePath());
                continue;
            }
            if (!info.isFile() || !MeshLoader::isSupported(info.fileName()))
                continue;

            const QString absPath = QDir::cleanPath(info.absoluteFilePath());
            if (seenFiles.contains(absPath))
                continue;
            seenFiles.insert(absPath);

            LibraryEntry entry;
            entry.path = absPath;
            entry.name = info.fileName();
            entry.ext = info.suffix().toLower();
            entry.size = info.size();
            entry.modified = info.lastModified();
            entry.category = categorizePath(entry.path, roots, &entry.tags);

            // Parsing is the slow part, so the walk only collects files and the
            // stats are computed afterwards in parallel. A file whose size and
            // modification time match the previous scan keeps its old stats.
            const auto old = previous ? previous->constFind(entry.path) : QHash<QString, LibraryEntry>::const_iterator();
            // Entries without stats are retried, since a newer build may read them.
            if (previous && old != previous->constEnd() && old->size == entry.size
                && old->modified == entry.modified && old->triangles >= 0
                && (old->triangles == 0 || !old->shapeSignature.isEmpty())) {
                entry.shapeSignature = old->shapeSignature;
                entry.triangles = old->triangles;
                entry.dims = old->dims;
                entry.volumeMm3 = old->volumeMm3;
                entry.manifold = old->manifold;
                entry.health = old->health;
                if (progressCounter)
                    progressCounter->fetch_add(1);
            } else {
                pending.append(results.size());
            }
            results.append(entry);
        }
    };

    for (const auto &root : roots) {
        if ((cancelFlag && cancelFlag->load()) || results.size() >= maxFiles)
            break;
        walkDir(walkDir, root);
    }

    // Workers write distinct elements through a raw pointer, so the vector
    // is never detached or reallocated while they run.
    // Retain a bounded amount of parsed 3MF geometry for collision checks. Reopening
    // STL positions is cheap, while expanding the same compressed 3MF twice is costly.
    QHash<QString, MeshData> geometry;
    QMutex geometryMutex;
    qint64 retainedBytes = 0;
    constexpr qint64 geometryBudget = 512LL * 1024 * 1024;
    LibraryEntry *rows = results.data();
    QtConcurrent::blockingMap(pending, [&](int index) {
        if (cancelFlag && cancelFlag->load())
            return;
        LibraryEntry &entry = rows[index];
        if (entry.size > kMaxInspectSizeBytes) {
            entry.health.append(QCoreApplication::translate("Library", "too large to inspect"));
        } else {
            MeshData parsed;
            const MeshStats st = MeshLoader::statsWithShape(entry.path, entry.shapeSignature,
                                                            entry.ext == "3mf" ? &parsed : nullptr);
            if (!parsed.positions.isEmpty()) {
                const auto bytes = parsed.positions.capacity() * qint64(sizeof(float));
                QMutexLocker lock(&geometryMutex);
                if (bytes <= geometryBudget - retainedBytes) {
                    retainedBytes += bytes;
                    geometry.insert(entry.path, std::move(parsed));
                }
            }
            if (st.ok()) {
                entry.triangles = st.triangles;
                entry.dims = st.size();
                entry.volumeMm3 = st.volumeMm3;
                entry.manifold = st.manifold ? 1 : 0;
            } else if (entry.size == 0) {
                entry.triangles = 0;
            }
            entry.health = Library::healthFlags(entry);
        }
        if (progressCounter)
            progressCounter->fetch_add(1);
    });

    // An unchanged index already contains verified duplicate relationships.
    const bool knownShapes = previous && std::any_of(previous->cbegin(), previous->cend(), [](const auto &entry) {
        return !entry.shapeSignature.isEmpty();
    });
    const bool unchanged = knownShapes && results.size() == previous->size()
        && std::all_of(results.cbegin(), results.cend(), [&](const auto &entry) {
            const auto old = previous->constFind(entry.path);
            return old != previous->cend() && old->size == entry.size && old->modified == entry.modified
                && old->shapeSignature == entry.shapeSignature && old->triangles == entry.triangles;
        });
    if (unchanged) {
        for (auto &entry : results)
            entry.duplicateOf = previous->value(entry.path).duplicateOf;
    } else {
        markDuplicatesWithGeometry(results, geometry);
    }
    return results;
}

} // namespace

Library::Library(const QString &dataDir, QObject *parent)
    : QAbstractListModel(parent),
      m_dataDir(dataDir.isEmpty() ? QDir::homePath() + "/.local/share/meshvault" : dataDir) {
    m_thumbnailPool.setMaxThreadCount(2);
    m_thumbnailPool.setThreadPriority(QThread::IdlePriority);
    load();
    refilter();
}

Library::~Library() {
    cancelThumbnailWarmup();
    cancelScan();
    if (m_scan.isRunning())
        m_scan.waitForFinished();
}

int Library::rowCount(const QModelIndex &parent) const {
    if (parent.isValid())
        return 0;
    return m_visible.size();
}

QVariant Library::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};

    const LibraryEntry &e = m_entries.at(m_visible.at(index.row()));
    return entryRole(e, role);
}

QHash<int, QByteArray> Library::roleNames() const {
    return {
        {PathRole, "path"},
        {NameRole, "name"},
        {ExtRole, "ext"},
        {CategoryRole, "category"},
        {TagsRole, "tags"},
        {SizeRole, "size"},
        {ModifiedRole, "modified"},
        {TrianglesRole, "triangles"},
        {DimsRole, "dims"},
        {VolumeRole, "volume"},
        {ManifoldRole, "manifold"},
        {DuplicateOfRole, "duplicateOf"},
        {HealthRole, "health"},
        {FavoriteRole, "favorite"},
    };
}

bool Library::scanning() const {
    return m_scanActive;
}

QStringList Library::categories() const {
    QSet<QString> unique;
    for (const LibraryEntry &e : m_entries) {
        if (!e.category.isEmpty())
            unique.insert(e.category);
    }
    QStringList list = unique.values();
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::sort(list.begin(), list.end(), collator);
    return list;
}

void Library::setFilter(const QString &text) {
    if (m_filter == text)
        return;
    m_filter = text;
    refilter();
    emit filterChanged();
}

void Library::setView(const QString &view) {
    if (m_view == view)
        return;
    m_view = view;
    refilter();
    emit filterChanged();
}

void Library::scan() {
    if (m_fileWorkActive || m_scanActive)
        return;

    m_scanActive = true;
    cancelThumbnailWarmup();
    m_scanError.clear();
    m_scanned = 0;
    emit progressChanged();

    auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
    auto progressCounter = std::make_shared<std::atomic<int>>(0);

    // Poll the atomic counter from the GUI thread so QML sees live progress without flooding queued signals.
    auto *pollTimer = new QTimer(this);
    pollTimer->setInterval(50);
    connect(pollTimer, &QTimer::timeout, this, [this, progressCounter]() {
        const int current = progressCounter->load();
        if (current != m_scanned) {
            m_scanned = current;
            emit progressChanged();
        }
    });

    disconnect(&m_scan, nullptr, this, nullptr);
    connect(&m_scan, &QFutureWatcher<QVector<LibraryEntry>>::canceled, this, [cancelFlag]() {
        cancelFlag->store(true);
    });
    connect(&m_scan, &QFutureWatcher<QVector<LibraryEntry>>::finished, this,
            [this, pollTimer, cancelFlag, progressCounter]() {
        pollTimer->stop();
        pollTimer->deleteLater();

        const int finalCount = progressCounter->load();
        if (finalCount != m_scanned) {
            m_scanned = finalCount;
            emit progressChanged();
        }

        if (!cancelFlag->load() && !m_scan.isCanceled()) {
            QVector<LibraryEntry> scannedEntries = m_scan.result();

            // Preserve user overrides (favorites and manual categories) from the existing library.
            QHash<QString, bool> favMap;
            QHash<QString, QString> manualCatMap;
            QHash<QString, QPair<QStringList, bool>> aiMetadata;
            for (const LibraryEntry &oldEntry : m_entries) {
                if (!oldEntry.customTags.isEmpty() || oldEntry.aiTagged)
                    aiMetadata.insert(oldEntry.path, {oldEntry.customTags, oldEntry.aiTagged});
                if (oldEntry.favorite)
                    favMap.insert(oldEntry.path, true);
                if (oldEntry.categoryManual && !oldEntry.category.isEmpty())
                    manualCatMap.insert(oldEntry.path, oldEntry.category);
            }

            for (LibraryEntry &entry : scannedEntries) {
                const auto metadata = aiMetadata.value(entry.path);
                entry.customTags = metadata.first;
                entry.aiTagged = metadata.second;
                if (favMap.value(entry.path, false))
                    entry.favorite = true;
                if (manualCatMap.contains(entry.path)) {
                    entry.category = manualCatMap.value(entry.path);
                    entry.categoryManual = true;
                }
            }

            m_entries = std::move(scannedEntries);
            save();
            // Only the viewer benefits from warming after a scan. The headless CLI can opt in.
            if (qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
                warmThumbnails();
            refilter();
        }

        m_scanActive = false;
        emit scanningChanged();
    });

    const QStringList dirs = m_directories;
    QHash<QString, LibraryEntry> previous;
    for (const LibraryEntry &entry : m_entries)
        previous.insert(entry.path, entry);
    pollTimer->start();
    m_scan.setFuture(QtConcurrent::run([dirs, cancelFlag, progressCounter, previous]() {
        return scanDirectoriesWithProgress(dirs, 8000, cancelFlag.get(), progressCounter.get(), &previous);
    }));
    emit scanningChanged();
}

void Library::cancelThumbnailWarmup() {
    if (m_thumbnailCancel)
        m_thumbnailCancel->store(true);
    m_thumbnailPool.clear();
}

void Library::warmThumbnails() {
    struct Batch {
        QStringList paths;
        std::atomic<qsizetype> next{0};
    };

    auto batch = std::make_shared<Batch>();
    for (const auto &entry : m_entries) {
        if (entry.triangles > 0)
            batch->paths.append(entry.path);
    }
    if (batch->paths.isEmpty())
        return;

    m_thumbnailCancel = std::make_shared<std::atomic_bool>(false);
    const auto run = [batch, canceled = m_thumbnailCancel] {
        while (!canceled->load()) {
            const auto i = batch->next.fetch_add(1);
            if (i >= batch->paths.size())
                break;
            const auto &path = batch->paths.at(i);
            // Cache hits do not need to decode a PNG during warmup.
            if (!QFileInfo::exists(Thumbnailer::cachePath(path)) && !canceled->load())
                Thumbnailer::thumbnail(path, QSize(256, 256));
        }
    };
    for (int worker = 0; worker < m_thumbnailPool.maxThreadCount() && worker < batch->paths.size(); ++worker)
        m_thumbnailPool.start(run);
}

void Library::cancelScan() {
    if (m_scan.isRunning())
        m_scan.cancel();
}

void Library::addDirectory(const QString &pathOrUrl) {
    const QString clean = normalizePath(pathOrUrl);
    if (clean.isEmpty() || !QFileInfo(clean).isDir() || m_directories.contains(clean))
        return;
    m_directories.append(clean);
    save();
    emit directoriesChanged();
}

void Library::removeDirectory(const QString &path) {
    const QString clean = normalizePath(path);
    if (m_directories.removeAll(clean) == 0 && m_directories.removeAll(path) == 0)
        return;
    save();
    emit directoriesChanged();
}

void Library::setCategory(const QString &path, const QString &category) {
    const QString clean = normalizePath(path);
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].path == path || m_entries[i].path == clean) {
            const QString trimmed = category.trimmed();
            if (trimmed.isEmpty()) {
                m_entries[i].category = categorize(m_entries[i].path);
                m_entries[i].categoryManual = false;
            } else {
                m_entries[i].category = trimmed;
                m_entries[i].categoryManual = true;
            }
            save();
            refilter();
            return;
        }
    }
}

void Library::toggleFavorite(const QString &path) {
    const QString clean = normalizePath(path);
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].path == path || m_entries[i].path == clean) {
            m_entries[i].favorite = !m_entries[i].favorite;
            save();
            if (m_view == ":favorites" || SearchQuery::parse(m_filter).flags.contains("fav")) {
                refilter();
            } else {
                const int visibleRow = m_visible.indexOf(i);
                if (visibleRow >= 0) {
                    const QModelIndex idx = index(visibleRow, 0);
                    emit dataChanged(idx, idx, {FavoriteRole});
                }
                emit countChanged();
            }
            return;
        }
    }
}

void Library::markOpened(const QString &path) {
    const QString clean = normalizePath(path);
    const QString key = clean.isEmpty() ? path : clean;
    if (key.isEmpty() || (!m_recent.isEmpty() && m_recent.first() == key))
        return;

    const bool newToRecent = !m_recent.contains(key) && !m_recent.contains(path);
    m_recent.removeAll(key);
    m_recent.removeAll(path);
    m_recent.prepend(key);
    while (m_recent.size() > kMaxRecentEntries)
        m_recent.removeLast();

    save();
    if (m_view == ":recent")
        refilter();
    else if (newToRecent)
        emit countChanged();
}

int Library::indexOf(const QString &path) const {
    const QString clean = normalizePath(path);
    for (int row = 0; row < m_visible.size(); ++row) {
        const QString &entryPath = m_entries.at(m_visible.at(row)).path;
        if (entryPath == path || entryPath == clean)
            return row;
    }
    return -1;
}

QVariantMap Library::get(int row) const {
    if (row < 0 || row >= m_visible.size())
        return {};
    return entryMap(m_entries.at(m_visible.at(row)), roleNames());
}

QVector<LibraryEntry> Library::scanDirectories(const QStringList &dirs, int maxFiles) {
    return scanDirectoriesWithProgress(dirs, maxFiles, nullptr, nullptr);
}

QString Library::categorize(const QString &path, QStringList *tags) {
    return categorizePath(path, {}, tags);
}

namespace {

void markDuplicatesWithGeometry(QVector<LibraryEntry> &entries, const QHash<QString, MeshData> &geometry) {
    for (LibraryEntry &e : entries)
        e.duplicateOf.clear();

    // Sort indices by path so the earliest path lexicographically is always the canonical copy.
    QVector<int> order(entries.size());
    for (int i = 0; i < entries.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&entries](int a, int b) {
        return entries[a].path < entries[b].path;
    });

    QHash<qint64, int> sizeCounts;
    for (const auto &entry : std::as_const(entries))
        if (entry.size > 0)
            ++sizeCounts[entry.size];
    QHash<QByteArray, QString> firstByHash;
    QHash<QByteArray, QVector<int>> shapeCandidates;
    for (const int idx : order) {
        auto &entry = entries[idx];
        if (sizeCounts.value(entry.size) > 1) {
            QFile file(entry.path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (file.open(QIODevice::ReadOnly) && hash.addData(&file)) {
                const auto key = hash.result();
                const auto known = firstByHash.constFind(key);
                if (known != firstByHash.cend()) {
                    entry.duplicateOf = known.value();
                    continue;
                }
                firstByHash.insert(key, entry.path);
            }
        }
        if (entry.shapeSignature.isEmpty())
            continue;
        shapeCandidates[entry.shapeSignature].append(idx);
    }
    auto groups = shapeCandidates.values();
    groups.removeIf([](const auto &group) { return group.size() < 2; });
    auto *rows = entries.data();
    const auto meshFor = [&geometry](const QString &path) {
        const auto known = geometry.constFind(path);
        return known == geometry.cend() ? MeshLoader::loadForShape(path) : known.value();
    };
    QThreadPool comparisons;
    comparisons.setMaxThreadCount(2);
    QtConcurrent::blockingMap(&comparisons, groups, [&](auto &candidates) {
        while (candidates.size() > 1) {
            const auto keeper = candidates.takeFirst();
            const auto shape = meshFor(rows[keeper].path);
            candidates.removeIf([&](int idx) {
                auto &entry = rows[idx];
                if (!MeshLoader::sameShape(shape, meshFor(entry.path)))
                    return false;
                entry.duplicateOf = rows[keeper].path;
                return true;
            });
        }
    });
}

} // namespace

void Library::markDuplicates(QVector<LibraryEntry> &entries) {
    markDuplicatesWithGeometry(entries, {});
}

QStringList Library::healthFlags(const LibraryEntry &entry) {
    QStringList flags;

    if (entry.size > kMaxInspectSizeBytes) {
        flags.append(tr("too large to inspect"));
        return flags;
    }

    if (entry.size <= 0 || entry.triangles <= 0) {
        flags.append(tr("empty or unreadable"));
        return flags;
    }

    if (entry.triangles > 200000)
        flags.append(tr("high triangle count"));

    if (entry.volumeMm3 >= 0.0 && entry.volumeMm3 < 1.0)
        flags.append(tr("tiny volume"));

    if (entry.manifold == 0)
        flags.append(tr("non-manifold edges"));

    const float dx = entry.dims.x();
    const float dy = entry.dims.y();
    const float dz = entry.dims.z();
    const bool hasDims = (dx > 0.0f || dy > 0.0f || dz > 0.0f);
    if (hasDims) {
        if (dx < 3.0f && dy < 3.0f && dz < 3.0f)
            flags.append(tr("maybe inches"));
        else if (dx > 2000.0f || dy > 2000.0f || dz > 2000.0f)
            flags.append(tr("maybe metres"));
    }

    return flags;
}

void Library::load() {
    m_entries.clear();
    m_directories.clear();
    m_recent.clear();

    QHash<QString, bool> configFavorites;
    QHash<QString, QString> configManualCategories;
    QJsonObject configTags;
    QSet<QString> taggedPaths;

    QFile configFile(m_dataDir + "/config.json");
    const bool configExists = configFile.exists();
    if (configExists && configFile.open(QIODevice::ReadOnly)) {
        const QJsonObject cfg = QJsonDocument::fromJson(configFile.readAll()).object();
        for (const QJsonValue &v : cfg.value("directories").toArray()) {
            const QString clean = normalizePath(v.toString());
            if (!clean.isEmpty() && !m_directories.contains(clean))
                m_directories.append(clean);
        }
        for (const QJsonValue &v : cfg.value("recent").toArray()) {
            const QString p = v.toString();
            if (!p.isEmpty() && !m_recent.contains(p))
                m_recent.append(p);
        }
        for (const QJsonValue &v : cfg.value("favorites").toArray()) {
            const QString p = v.toString();
            if (!p.isEmpty())
                configFavorites.insert(p, true);
        }
        configTags = cfg.value("tags").toObject();
        for (const auto &path : cfg.value("aiTagged").toArray())
            taggedPaths.insert(path.toString());
        const QJsonObject manualObj = cfg.value("manualCategories").toObject();
        for (auto it = manualObj.begin(); it != manualObj.end(); ++it) {
            if (!it.value().toString().isEmpty())
                configManualCategories.insert(it.key(), it.value().toString());
        }
    }

    // On first run, seed default directories with those that exist in the user's home folder.
    if (!configExists && m_directories.isEmpty()) {
        const QString home = QDir::homePath();
        const QStringList defaults = {
            home + "/Downloads",
            home + "/Documents",
            home + "/Projects",
            home + "/Work"
        };
        for (const QString &candidate : defaults) {
            if (QFileInfo(candidate).isDir())
                m_directories.append(QDir::cleanPath(candidate));
        }
    }

    QFile libFile(m_dataDir + "/library.json");
    if (libFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(libFile.readAll());
        const bool currentIndex = doc.object().value("version").toInt() == kIndexVersion;
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value("entries").toArray();
        m_entries.reserve(arr.size());
        for (const QJsonValue &val : arr) {
            const QJsonObject obj = val.toObject();
            LibraryEntry e;
            e.path = obj.value("path").toString();
            if (e.path.isEmpty())
                continue;
            e.name = obj.value("name").toString(QFileInfo(e.path).fileName());
            e.ext = obj.value("ext").toString(QFileInfo(e.path).suffix().toLower());
            e.category = obj.value("category").toString("Uncategorized");
            for (const QJsonValue &t : obj.value("tags").toArray())
                e.tags.append(t.toString());
            e.size = static_cast<qint64>(obj.value("size").toDouble(0));
            const QString modStr = obj.value("modified").toString();
            if (!modStr.isEmpty())
                e.modified = QDateTime::fromString(modStr, Qt::ISODate);
            e.triangles = static_cast<qint64>(obj.value("triangles").toDouble(-1));
            const QJsonArray dimsArr = obj.value("dims").toArray();
            if (dimsArr.size() == 3) {
                e.dims = QVector3D(static_cast<float>(dimsArr.at(0).toDouble()),
                                   static_cast<float>(dimsArr.at(1).toDouble()),
                                   static_cast<float>(dimsArr.at(2).toDouble()));
            }
            e.volumeMm3 = obj.value("volumeMm3").toDouble(-1.0);
            e.manifold = obj.value("manifold").toInt(-1);
            if (currentIndex) {
                e.duplicateOf = obj.value("duplicateOf").toString();
                e.shapeSignature = obj.value("shapeSignature").toString().toLatin1();
            }
            for (const QJsonValue &h : obj.value("health").toArray())
                e.health.append(h.toString());
            e.favorite = obj.value("favorite").toBool(false) || configFavorites.value(e.path, false);
            e.categoryManual = obj.value("categoryManual").toBool(false);
            if (configManualCategories.contains(e.path)) {
                e.category = configManualCategories.value(e.path);
                e.categoryManual = true;
            }
            for (const auto &tag : configTags.value(e.path).toArray())
                if (tag.isString() && !tag.toString().isEmpty())
                    e.customTags.append(tag.toString());
            e.aiTagged = taggedPaths.contains(e.path);
            m_entries.append(e);
        }
    }
}

bool Library::save() const {
    QDir().mkpath(m_dataDir);

    QJsonArray favArray;
    QJsonObject manualCategoriesObj;
    QJsonArray entriesArray;
    QJsonObject tags;
    QJsonArray aiTaggedPaths;

    for (const LibraryEntry &e : m_entries) {
        if (!e.customTags.isEmpty())
            tags.insert(e.path, QJsonArray::fromStringList(e.customTags));
        if (e.aiTagged)
            aiTaggedPaths.append(e.path);
        if (e.favorite)
            favArray.append(e.path);
        if (e.categoryManual && !e.category.isEmpty())
            manualCategoriesObj.insert(e.path, e.category);

        QJsonObject obj;
        obj.insert("path", e.path);
        obj.insert("name", e.name);
        obj.insert("ext", e.ext);
        obj.insert("category", e.category);
        obj.insert("tags", QJsonArray::fromStringList(e.tags));
        obj.insert("size", e.size);
        obj.insert("modified", e.modified.isValid() ? e.modified.toString(Qt::ISODateWithMs) : QString());
        obj.insert("triangles", e.triangles);
        obj.insert("dims", QJsonArray{e.dims.x(), e.dims.y(), e.dims.z()});
        obj.insert("volumeMm3", e.volumeMm3);
        obj.insert("manifold", e.manifold);
        obj.insert("duplicateOf", e.duplicateOf);
        obj.insert("shapeSignature", QString::fromLatin1(e.shapeSignature));
        obj.insert("health", QJsonArray::fromStringList(e.health));
        obj.insert("favorite", e.favorite);
        obj.insert("categoryManual", e.categoryManual);
        entriesArray.append(obj);
    }

    QJsonObject configObj;
    QFile existingConfig(m_dataDir + "/config.json");
    if (existingConfig.open(QIODevice::ReadOnly))
        configObj = QJsonDocument::fromJson(existingConfig.readAll()).object();
    configObj.insert("tags", tags);
    configObj.insert("aiTagged", aiTaggedPaths);
    configObj.insert("directories", QJsonArray::fromStringList(m_directories));
    configObj.insert("recent", QJsonArray::fromStringList(m_recent));
    configObj.insert("favorites", favArray);
    configObj.insert("manualCategories", manualCategoriesObj);

    const auto atomicSave = [](const QString &path, const QJsonDocument &document) {
        const auto bytes = document.toJson(QJsonDocument::Indented);
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    };
    const bool configSaved = atomicSave(m_dataDir + "/config.json", QJsonDocument(configObj));
    const bool indexSaved = atomicSave(m_dataDir + "/library.json",
        QJsonDocument(QJsonObject{{"version", kIndexVersion}, {"entries", entriesArray}}));
    return configSaved && indexSaved;
}

void Library::refilter() {
    const auto query = SearchQuery::parse(m_filter);
    beginResetModel();
    m_visible.clear();

    if (m_view == ":recent" && m_sort == "name") {
        // Keep the historical most-recently-opened order until another sort is selected.
        QHash<QString, int> indexByPath;
        for (int i = 0; i < m_entries.size(); ++i)
            indexByPath.insert(m_entries.at(i).path, i);
        for (const QString &path : std::as_const(m_recent)) {
            const int index = indexByPath.value(path, -1);
            if (index >= 0 && query.matches(m_entries.at(index)))
                m_visible.append(index);
        }
    } else {
        for (int i = 0; i < m_entries.size(); ++i) {
            const auto &entry = m_entries.at(i);
            if (matchesView(entry, m_view, m_recent) && query.matches(entry))
                m_visible.append(i);
        }

        const bool descending = m_sort.startsWith('-');
        const auto field = QStringView(m_sort).mid(descending ? 1 : 0);
        const auto collator = naturalCollator();
        std::sort(m_visible.begin(), m_visible.end(), [&](int a, int b) {
            const auto &left = m_entries.at(a);
            const auto &right = m_entries.at(b);
            int comparison = 0;
            const auto compare = [](const auto &lhs, const auto &rhs) {
                return int(rhs < lhs) - int(lhs < rhs);
            };
            if (field == u"modified")
                comparison = compare(left.modified, right.modified);
            else if (field == u"size")
                comparison = compare(left.size, right.size);
            else if (field == u"triangles")
                comparison = compare(left.triangles, right.triangles);
            if (comparison == 0) {
                comparison = collator.compare(left.name, right.name);
                if (field != u"name")
                    return comparison == 0 ? left.path < right.path : comparison < 0;
            }
            return comparison == 0 ? left.path < right.path : (descending ? comparison > 0 : comparison < 0);
        });
    }

    endResetModel();
    emit countChanged();
}

void Library::setSort(const QString &sort) {
    const auto field = QStringView(sort).mid(sort.startsWith('-') ? 1 : 0);
    if (sort == m_sort || (field != u"name" && field != u"modified" && field != u"size" && field != u"triangles"))
        return;
    m_sort = sort;
    refilter();
    emit filterChanged();
}

QVariantList Library::topTags(int limit) const {
    QMap<QString, QPair<QString, int>> counts;
    for (const auto &entry : m_entries) {
        QSet<QString> seen;
        for (const auto &tag : entry.allTags()) {
            const auto key = tag.toCaseFolded();
            if (key.isEmpty() || seen.contains(key))
                continue;
            seen.insert(key);
            auto &count = counts[key];
            if (count.first.isEmpty() || tag < count.first)
                count.first = tag;
            ++count.second;
        }
    }
    auto ranked = counts.values();
    const auto collator = naturalCollator();
    std::sort(ranked.begin(), ranked.end(), [&collator](const auto &a, const auto &b) {
        if (a.second != b.second)
            return a.second > b.second;
        const int comparison = collator.compare(a.first, b.first);
        return comparison == 0 ? a.first < b.first : comparison < 0;
    });
    QVariantList result;
    for (int i = 0; i < limit && i < ranked.size(); ++i)
        result.append(QVariantMap{{"tag", ranked.at(i).first}, {"count", ranked.at(i).second}});
    return result;
}

int Library::viewCount(const QString &view) const {
    return std::count_if(m_entries.cbegin(), m_entries.cend(), [&](const auto &entry) {
        return matchesView(entry, view, m_recent);
    });
}

QVariantMap Library::entry(const QString &path) const {
    const auto clean = normalizePath(path);
    for (const auto &entry : m_entries) {
        if (entry.path == path || entry.path == clean)
            return entryMap(entry, roleNames());
    }
    return {};
}

QString Library::agentSummary(const QString &path) const {
    const auto model = entry(path);
    if (model.isEmpty())
        return {};

    const auto dims = model.value("dims").value<QVector3D>();
    const auto triangles = model.value("triangles").toLongLong();
    const auto volume = model.value("volume").toDouble();
    const auto tags = model.value("tags").toStringList();
    const auto health = model.value("health").toStringList();
    const auto locale = QLocale();
    const auto format = [&locale](double value) { return locale.toString(value, 'f', 1); };
    QStringList metrics{model.value("ext").toString().toUpper()};
    if (!dims.isNull())
        metrics.append(tr("%1 × %2 × %3 mm").arg(format(dims.x()), format(dims.y()), format(dims.z())));
    if (triangles >= 0 && triangles <= std::numeric_limits<int>::max())
        metrics.append(tr("%n triangles", nullptr, int(triangles)));
    if (volume >= 0)
        metrics.append(tr("%1 cm³").arg(format(volume / 1000)));

    QStringList lines{
        QStringLiteral("**%1** — %2").arg(markdownTitle(model.value("name").toString()),
                                         markdownCode(model.value("path").toString())),
        QStringLiteral("- %1").arg(metrics.join(QStringLiteral(" · ")))
    };
    if (!tags.isEmpty()) {
        QStringList prefixed;
        for (const auto &tag : tags)
            prefixed.append(u'#' + markdownTitle(tag));
        lines.append(QStringLiteral("- %1").arg(tr("tags: %1").arg(prefixed.join(' '))));
    }
    lines.append(QStringLiteral("- %1 · %2").arg(tr("category: %1").arg(model.value("category").toString()),
                 tr("health: %1").arg(health.isEmpty() ? tr("ok") : health.join(", "))));
    return lines.join('\n');
}



void Library::followMoves(const QStringList &oldNewPairs) {
    bool changed = false;
    for (qsizetype i = 0; i + 1 < oldNewPairs.size(); i += 2) {
        const auto from = normalizePath(oldNewPairs.at(i));
        const auto to = normalizePath(oldNewPairs.at(i + 1));
        if (from.isEmpty() || to.isEmpty() || from == to)
            continue;
        for (auto &path : m_recent) {
            if (path == from) {
                path = to;
                changed = true;
            }
        }
        const auto row = std::find_if(m_entries.begin(), m_entries.end(), [&](const auto &entry) {
            return entry.path == from;
        });
        if (row == m_entries.end())
            continue;
        auto moved = *row;
        m_entries.erase(row);
        m_entries.removeIf([&](const auto &entry) { return entry.path == to; });
        const QFileInfo file(to);
        moved.path = to;
        moved.name = file.fileName();
        moved.ext = file.suffix().toLower();
        if (file.isFile()) {
            moved.size = file.size();
            moved.modified = file.lastModified();
        }
        const auto category = categorizePath(to, m_directories, &moved.tags);
        if (!moved.categoryManual)
            moved.category = category;
        m_entries.append(std::move(moved));
        changed = true;
    }
    if (changed) {
        m_recent.removeDuplicates();
        markDuplicates(m_entries);
        save();
        refilter();
    }
}

void Library::removePaths(const QStringList &paths) {
    QSet<QString> removed;
    for (const auto &path : paths)
        removed.insert(normalizePath(path));
    const auto matches = [&](const auto &path) { return removed.contains(path); };
    const auto removedRows = m_entries.removeIf([&](const auto &entry) { return matches(entry.path); });
    const auto removedRecent = m_recent.removeIf(matches);
    if (removedRows || removedRecent) {
        markDuplicates(m_entries);
        save();
        refilter();
    }
}

void Library::addPaths(const QStringList &paths) {
    QSet<QString> indexed;
    for (const auto &entry : std::as_const(m_entries))
        indexed.insert(entry.path);
    bool changed = false;
    for (const auto &path : paths) {
        const QFileInfo file(normalizePath(path));
        const auto absolute = file.absoluteFilePath();
        if (!file.isFile() || !MeshLoader::isSupported(absolute) || indexed.contains(absolute))
            continue;
        LibraryEntry entry;
        entry.path = absolute;
        entry.name = file.fileName();
        entry.ext = file.suffix().toLower();
        entry.size = file.size();
        entry.modified = file.lastModified();
        entry.category = categorizePath(absolute, m_directories, &entry.tags);
        if (entry.size <= kMaxInspectSizeBytes) {
            const auto stats = MeshLoader::statsWithShape(absolute, entry.shapeSignature);
            if (stats.ok()) {
                entry.triangles = stats.triangles;
                entry.dims = stats.size();
                entry.volumeMm3 = stats.volumeMm3;
                entry.manifold = stats.manifold ? 1 : 0;
            } else {
                entry.health.append(stats.error);
            }
        }
        entry.health += healthFlags(entry);
        entry.health.removeDuplicates();
        indexed.insert(absolute);
        m_entries.append(std::move(entry));
        changed = true;
    }
    if (changed) {
        markDuplicates(m_entries);
        save();
        refilter();
    }
}

namespace {

QStringList cleanUserTags(const QStringList &tags)
{
    QStringList clean;
    for (const auto &tag : tags) {
        const auto text = tag.trimmed();
        if (!text.isEmpty() && !clean.contains(text, Qt::CaseInsensitive))
            clean.append(text);
    }
    return clean;
}

} // namespace

void Library::setTags(const QString &path, const QStringList &tags)
{
    const auto clean = normalizePath(path);
    for (auto &entry : m_entries) {
        if (entry.path != clean)
            continue;
        const auto updated = cleanUserTags(tags);
        if (entry.customTags != updated) {
            entry.customTags = updated;
            save();
            refilter();
        }
        break;
    }
}

QStringList Library::userTags(const QString &path) const
{
    const auto clean = normalizePath(path);
    for (const auto &entry : m_entries)
        if (entry.path == clean)
            return entry.customTags;
    return {};
}

void Library::markAiTagged(const QString &path)
{
    const auto clean = normalizePath(path);
    for (auto &entry : m_entries) {
        if (entry.path == clean && !entry.aiTagged) {
            entry.aiTagged = true;
            save();
            refilter();
            return;
        }
    }
}

bool Library::aiTagged(const QString &path) const
{
    const auto clean = normalizePath(path);
    for (const auto &entry : m_entries)
        if (entry.path == clean)
            return entry.aiTagged;
    return false;
}

bool Library::applyAiMetadata(const QVariantList &rows)
{
    QHash<QString, QVariantMap> byPath;
    for (const auto &row : rows) {
        const auto item = row.toMap();
        byPath.insert(normalizePath(item.value("path").toString()), item);
    }
    bool updated = false;
    for (auto &entry : m_entries) {
        const auto item = byPath.constFind(entry.path);
        if (item == byPath.cend())
            continue;
        entry.customTags = cleanUserTags(entry.customTags + item->value("tags").toStringList());
        const auto category = item->value("category").toString().trimmed();
        if (!category.isEmpty()) {
            entry.category = category;
            entry.categoryManual = true;
        }
        entry.aiTagged = true;
        updated = true;
    }
    if (!updated)
        return false;
    const bool saved = save();
    refilter();
    return saved;
}


QVariantList Library::snapshotAiMetadata(const QStringList &paths) const
{
    const QSet<QString> selected(paths.cbegin(), paths.cend());
    QVariantList snapshot;
    for (const auto &entry : m_entries) {
        if (selected.contains(entry.path)) {
            snapshot.append(QVariantMap{{"path", entry.path}, {"tags", entry.customTags},
                {"category", entry.category}, {"categoryManual", entry.categoryManual}, {"aiTagged", entry.aiTagged}});
        }
    }
    return snapshot;
}

bool Library::restoreAiMetadata(const QVariantList &rows)
{
    QHash<QString, QVariantMap> byPath;
    for (const auto &row : rows) {
        const auto item = row.toMap();
        byPath.insert(item.value("path").toString(), item);
    }
    const auto matches = std::count_if(m_entries.cbegin(), m_entries.cend(), [&](const auto &entry) {
        return byPath.contains(entry.path);
    });
    if (matches != byPath.size())
        return false;
    for (auto &entry : m_entries) {
        const auto state = byPath.constFind(entry.path);
        if (state != byPath.cend()) {
            entry.customTags = state->value("tags").toStringList();
            entry.category = state->value("category").toString();
            entry.categoryManual = state->value("categoryManual").toBool();
            entry.aiTagged = state->value("aiTagged").toBool();
        }
    }
    const bool saved = save();
    refilter();
    return saved;
}
