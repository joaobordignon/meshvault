#include "library.h"
#include "meshloader.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent>
#include <algorithm>
#include <atomic>

namespace {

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

QVector<LibraryEntry> scanDirectoriesWithProgress(const QStringList &dirs, int maxFiles,
                                                  std::atomic<bool> *cancelFlag,
                                                  std::atomic<int> *progressCounter,
                                                  const QHash<QString, LibraryEntry> *previous = nullptr) {
    QVector<LibraryEntry> results;
    if (maxFiles <= 0)
        return results;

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
            entry.category = Library::categorize(entry.path, &entry.tags);

            // Parsing is the slow part, so the walk only collects files and the
            // stats are computed afterwards in parallel. A file whose size and
            // modification time match the previous scan keeps its old stats.
            const auto old = previous ? previous->constFind(entry.path) : QHash<QString, LibraryEntry>::const_iterator();
            // Entries without stats are retried, since a newer build may read them.
            if (previous && old != previous->constEnd() && old->size == entry.size
                && old->modified == entry.modified && old->triangles >= 0) {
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

    for (const QString &dir : dirs) {
        if ((cancelFlag && cancelFlag->load()) || results.size() >= maxFiles)
            break;
        const QString clean = normalizePath(dir);
        if (!clean.isEmpty())
            walkDir(walkDir, clean);
    }

    // Workers write distinct elements through a raw pointer, so the vector
    // is never detached or reallocated while they run.
    LibraryEntry *rows = results.data();
    QtConcurrent::blockingMap(pending, [&](int index) {
        if (cancelFlag && cancelFlag->load())
            return;
        LibraryEntry &entry = rows[index];
        if (entry.size > kMaxInspectSizeBytes) {
            entry.health.append(QCoreApplication::translate("Library", "too large to inspect"));
        } else {
            const MeshStats st = MeshLoader::stats(entry.path);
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

    Library::markDuplicates(results);
    return results;
}

} // namespace

Library::Library(const QString &dataDir, QObject *parent)
    : QAbstractListModel(parent),
      m_dataDir(dataDir.isEmpty() ? QDir::homePath() + "/.local/share/meshvault" : dataDir) {
    load();
    refilter();
}

Library::~Library() {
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
    switch (role) {
    case PathRole: return e.path;
    case NameRole: return e.name;
    case ExtRole: return e.ext;
    case CategoryRole: return e.category;
    case TagsRole: return e.tags;
    case SizeRole: return e.size;
    case ModifiedRole: return e.modified;
    case TrianglesRole: return e.triangles;
    case DimsRole: return e.dims;
    case VolumeRole: return e.volumeMm3;
    case ManifoldRole: return e.manifold;
    case DuplicateOfRole: return e.duplicateOf;
    case HealthRole: return e.health;
    case FavoriteRole: return e.favorite;
    default: return {};
    }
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
    return m_scan.isRunning();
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
    if (m_scan.isRunning())
        return;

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
            for (const LibraryEntry &oldEntry : m_entries) {
                if (oldEntry.favorite)
                    favMap.insert(oldEntry.path, true);
                if (oldEntry.categoryManual && !oldEntry.category.isEmpty())
                    manualCatMap.insert(oldEntry.path, oldEntry.category);
            }

            for (LibraryEntry &entry : scannedEntries) {
                if (favMap.value(entry.path, false))
                    entry.favorite = true;
                if (manualCatMap.contains(entry.path)) {
                    entry.category = manualCatMap.value(entry.path);
                    entry.categoryManual = true;
                }
            }

            m_entries = std::move(scannedEntries);
            save();
            refilter();
        }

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
            if (m_view == ":favorites") {
                refilter();
            } else {
                const int visibleRow = m_visible.indexOf(i);
                if (visibleRow >= 0) {
                    const QModelIndex idx = index(visibleRow, 0);
                    emit dataChanged(idx, idx, {FavoriteRole});
                }
            }
            return;
        }
    }
}

void Library::markOpened(const QString &path) {
    const QString clean = normalizePath(path);
    const QString key = clean.isEmpty() ? path : clean;
    if (key.isEmpty())
        return;

    m_recent.removeAll(key);
    m_recent.removeAll(path);
    m_recent.prepend(key);
    while (m_recent.size() > kMaxRecentEntries)
        m_recent.removeLast();

    save();
    if (m_view == ":recent")
        refilter();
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
    QVariantMap map;
    if (row < 0 || row >= m_visible.size())
        return map;

    const QModelIndex idx = index(row, 0);
    const auto roles = roleNames();
    for (auto it = roles.begin(); it != roles.end(); ++it)
        map.insert(QString::fromUtf8(it.value()), data(idx, it.key()));
    return map;
}

QVector<LibraryEntry> Library::scanDirectories(const QStringList &dirs, int maxFiles) {
    return scanDirectoriesWithProgress(dirs, maxFiles, nullptr, nullptr);
}

QString Library::categorize(const QString &path, QStringList *tags) {
    const QFileInfo info(path);
    const QString fileName = info.fileName();
    const QString parentName = info.dir().dirName();
    const QString combined = (parentName + " " + fileName).toLower();

    // Split on non-alphanumeric boundaries so whole words match (e.g. "department" does not match "art").
    static const QRegularExpression nonAlnum(QStringLiteral("[^a-z0-9]+"));
    const QStringList tokens = combined.split(nonAlnum, Qt::SkipEmptyParts);
    const QSet<QString> tokenSet(tokens.begin(), tokens.end());

    QString matchedCategory = QStringLiteral("Uncategorized");
    QStringList collectedTags;

    for (const CategoryRule &rule : kCategoryRules) {
        const QString kw = QString::fromLatin1(rule.keyword);
        if (tokenSet.contains(kw)) {
            matchedCategory = QString::fromLatin1(rule.category);
            collectedTags.append(kw);
            break;
        }
    }

    // Include meaningful parent folder names as extra tags, up to 6 total.
    static const QSet<QString> ignoredFolderTags = {
        "home", "users", "user", "projects", "downloads", "documents", "work", "desktop",
        "tmp", "var", "opt", "usr", "src", "files", "models", "stl", "3mf", "obj"
    };
    const QString homeName = QFileInfo(QDir::homePath()).fileName().toLower();
    const QStringList parts = QDir::cleanPath(info.absolutePath()).split('/', Qt::SkipEmptyParts);
    for (int i = parts.size() - 1; i >= 0 && collectedTags.size() < 6; --i) {
        const QString part = parts.at(i).toLower();
        if (part.isEmpty() || part.startsWith('.') || part == homeName)
            continue;
        if (ignoredFolderTags.contains(part))
            continue;
        if (!collectedTags.contains(part))
            collectedTags.append(part);
    }

    if (tags)
        *tags = collectedTags.mid(0, 6);
    return matchedCategory;
}

void Library::markDuplicates(QVector<LibraryEntry> &entries) {
    for (LibraryEntry &e : entries)
        e.duplicateOf.clear();

    // Sort indices by path so the earliest path lexicographically is always the canonical copy.
    QVector<int> order(entries.size());
    for (int i = 0; i < entries.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&entries](int a, int b) {
        return entries[a].path < entries[b].path;
    });

    QHash<QString, QString> firstByKey;
    for (int idx : order) {
        LibraryEntry &e = entries[idx];
        if (e.size <= 0)
            continue;

        QString key;
        if (e.triangles >= 0) {
            key = QStringLiteral("tri:%1:%2").arg(e.size).arg(e.triangles);
        } else {
            const QString stem = QFileInfo(e.name).completeBaseName().toLower();
            key = QStringLiteral("stem:%1:%2").arg(e.size).arg(stem);
        }

        const auto it = firstByKey.constFind(key);
        if (it == firstByKey.cend()) {
            firstByKey.insert(key, e.path);
        } else if (it.value() != e.path) {
            e.duplicateOf = it.value();
        }
    }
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
            e.duplicateOf = obj.value("duplicateOf").toString();
            for (const QJsonValue &h : obj.value("health").toArray())
                e.health.append(h.toString());
            e.favorite = obj.value("favorite").toBool(false) || configFavorites.value(e.path, false);
            e.categoryManual = obj.value("categoryManual").toBool(false);
            if (configManualCategories.contains(e.path)) {
                e.category = configManualCategories.value(e.path);
                e.categoryManual = true;
            }
            m_entries.append(e);
        }
    }
}

void Library::save() const {
    QDir().mkpath(m_dataDir);

    QJsonArray favArray;
    QJsonObject manualCategoriesObj;
    QJsonArray entriesArray;

    for (const LibraryEntry &e : m_entries) {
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
        obj.insert("modified", e.modified.isValid() ? e.modified.toString(Qt::ISODate) : QString());
        obj.insert("triangles", e.triangles);
        obj.insert("dims", QJsonArray{e.dims.x(), e.dims.y(), e.dims.z()});
        obj.insert("volumeMm3", e.volumeMm3);
        obj.insert("manifold", e.manifold);
        obj.insert("duplicateOf", e.duplicateOf);
        obj.insert("health", QJsonArray::fromStringList(e.health));
        obj.insert("favorite", e.favorite);
        obj.insert("categoryManual", e.categoryManual);
        entriesArray.append(obj);
    }

    QJsonObject configObj;
    configObj.insert("directories", QJsonArray::fromStringList(m_directories));
    configObj.insert("recent", QJsonArray::fromStringList(m_recent));
    configObj.insert("favorites", favArray);
    configObj.insert("manualCategories", manualCategoriesObj);

    QSaveFile configSave(m_dataDir + "/config.json");
    if (configSave.open(QIODevice::WriteOnly)) {
        configSave.write(QJsonDocument(configObj).toJson(QJsonDocument::Indented));
        configSave.commit();
    }

    QSaveFile libSave(m_dataDir + "/library.json");
    if (libSave.open(QIODevice::WriteOnly)) {
        libSave.write(QJsonDocument(entriesArray).toJson(QJsonDocument::Indented));
        libSave.commit();
    }
}

void Library::refilter() {
    beginResetModel();
    m_visible.clear();

    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    const QStringList terms = m_filter.trimmed().split(whitespace, Qt::SkipEmptyParts);

    auto matchesTerms = [&terms](const LibraryEntry &e) {
        for (const QString &term : terms) {
            const bool hit = e.name.contains(term, Qt::CaseInsensitive)
                          || e.category.contains(term, Qt::CaseInsensitive)
                          || e.path.contains(term, Qt::CaseInsensitive)
                          || std::any_of(e.tags.begin(), e.tags.end(), [&term](const QString &tag) {
                                 return tag.contains(term, Qt::CaseInsensitive);
                             });
            if (!hit)
                return false;
        }
        return true;
    };

    if (m_view == ":recent") {
        // Order recent entries by most recently opened first.
        QHash<QString, int> indexByPath;
        for (int i = 0; i < m_entries.size(); ++i)
            indexByPath.insert(m_entries.at(i).path, i);

        for (const QString &recentPath : m_recent) {
            const int idx = indexByPath.value(recentPath, -1);
            if (idx >= 0 && matchesTerms(m_entries.at(idx)))
                m_visible.append(idx);
        }
    } else {
        for (int i = 0; i < m_entries.size(); ++i) {
            const LibraryEntry &e = m_entries.at(i);
            if (m_view == ":favorites" && !e.favorite)
                continue;
            if (m_view == ":duplicates" && e.duplicateOf.isEmpty())
                continue;
            if (m_view == ":unhealthy" && e.health.isEmpty())
                continue;
            if (!m_view.isEmpty() && !m_view.startsWith(':')
                && e.category.compare(m_view, Qt::CaseInsensitive) != 0)
                continue;

            if (!matchesTerms(e))
                continue;
            m_visible.append(i);
        }

        // Natural case-insensitive sort by filename.
        QCollator collator;
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        collator.setNumericMode(true);
        std::sort(m_visible.begin(), m_visible.end(), [this, &collator](int a, int b) {
            const int cmp = collator.compare(m_entries.at(a).name, m_entries.at(b).name);
            if (cmp != 0)
                return cmp < 0;
            return m_entries.at(a).path < m_entries.at(b).path;
        });
    }

    endResetModel();
    emit countChanged();
}

// STUBS — v2 phase 1, codex implements.
void Library::setSort(const QString &sort) { m_sort = sort; emit filterChanged(); }
QVariantList Library::topTags(int) const { return {}; }
int Library::viewCount(const QString &) const { return 0; }
QString Library::agentSummary(const QString &path) const { return path; }
QVariantMap Library::entry(const QString &) const { return {}; }
