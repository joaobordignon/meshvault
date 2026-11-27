#include "library.h"
// STUB — agy implements.
Library::Library(const QString &dataDir, QObject *parent) : QAbstractListModel(parent), m_dataDir(dataDir) {}
Library::~Library() {}
int Library::rowCount(const QModelIndex &) const { return m_visible.size(); }
QVariant Library::data(const QModelIndex &, int) const { return {}; }
QHash<int, QByteArray> Library::roleNames() const { return {}; }
bool Library::scanning() const { return false; }
QStringList Library::categories() const { return {}; }
void Library::setFilter(const QString &t) { m_filter = t; emit filterChanged(); }
void Library::setView(const QString &v) { m_view = v; emit filterChanged(); }
void Library::scan() {}
void Library::cancelScan() {}
void Library::addDirectory(const QString &) {}
void Library::removeDirectory(const QString &) {}
void Library::setCategory(const QString &, const QString &) {}
void Library::toggleFavorite(const QString &) {}
void Library::markOpened(const QString &) {}
int Library::indexOf(const QString &) const { return -1; }
QVariantMap Library::get(int) const { return {}; }
QVector<LibraryEntry> Library::scanDirectories(const QStringList &, int) { return {}; }
QString Library::categorize(const QString &, QStringList *) { return "Uncategorized"; }
void Library::markDuplicates(QVector<LibraryEntry> &) {}
QStringList Library::healthFlags(const LibraryEntry &) { return {}; }
void Library::load() {}
void Library::save() const {}
void Library::refilter() {}
