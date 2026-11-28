// Stub — codex implements (phase 2). Signals fire so the UI can be built
// against it.
#include "vault.h"
#include "library.h"
#include <QDir>
Vault::Vault(Library *library, const QString &dataDir, QObject *parent)
    : QObject(parent), m_library(library), m_dataDir(dataDir),
      m_root(QDir::homePath() + "/Work/3d-prints"), m_importDirs{QDir::homePath() + "/Downloads"},
      m_trash(std::make_unique<Trash>(dataDir)), m_journal(std::make_unique<Journal>(dataDir)) {}
Vault::~Vault() = default;
bool Vault::busy() const { return false; }
void Vault::setManagedRoot(const QString &dir) { m_root = dir; emit configChanged(); }
QVariantList Vault::trashItems() const { return {}; }
qint64 Vault::trashSize() const { return 0; }
QString Vault::undoLabel() const { return {}; }
QVariantList Vault::plan() const { return {}; }
bool Vault::planning() const { return false; }
bool Vault::canModify(const QString &path) const { return path.startsWith(m_root + "/"); }
void Vault::rename(const QString &, const QString &) { emit finished(false, tr("Not implemented yet")); }
void Vault::trashFiles(const QStringList &) { emit finished(false, tr("Not implemented yet")); }
void Vault::restore(const QStringList &) { emit finished(false, tr("Not implemented yet")); }
void Vault::exportStl(const QString &, bool) { emit finished(false, tr("Not implemented yet")); }
void Vault::undo() { emit finished(false, tr("Not implemented yet")); }
void Vault::purgeNow() {}
void Vault::buildPlan() { emit planChanged(); }
void Vault::setPlanSelected(int, bool) {}
void Vault::setPlanKindSelected(const QString &, bool) {}
void Vault::applyPlan() { emit finished(false, tr("Not implemented yet")); }
void Vault::cancel() {}
QVector<PlanItem> Vault::makePlan(const QVector<LibraryEntry> &, const QString &, const QStringList &) { return {}; }
QString Vault::targetDirFor(const LibraryEntry &, const QString &, const QStringList &) { return {}; }
