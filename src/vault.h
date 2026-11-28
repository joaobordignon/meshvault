#pragma once

// The file-management side of MeshVault, exposed to QML as `vault`:
// rename, trash/restore, undo, 3MF → STL export, and the cleanup plan that
// sorts the library into the managed root. Every change goes through the
// Journal and is undoable; work runs on a worker thread and the Library is
// told which paths moved. Owned by codex (phase 2).
//
// Safety rules (docs/SPEC-v2.md), enforced here, not in QML:
// - Files are only moved/renamed/trashed when inside managedRoot or one of
//   importDirs. Everything else the library indexes is read-only
//   ("index-only"); canModify() says which.
// - The last copy of a model is never trashed.
// - A 3MF is only trashed after its exported STLs re-read and verify.
// - Nothing is hard-deleted except Trash::purge after 10 days.

#include <QFutureWatcher>
#include <QObject>
#include <QVariantList>

#include <atomic>
#include <functional>
#include <memory>

#include "journal.h"
#include "trash.h"

class Library;

struct PlanItem {
    // move:        file in an import dir → <root>/<Category>/<Project>/<name>
    // export:      3MF → STLs in `target` dir, then 3MF to trash
    // duplicate:   trash this copy; `target` is the copy that's kept
    // placeholder: MakerWorld "MW 1.0" stub / unreadable tiny file → trash
    // platecopy:   same part as `target` (moved/rotated on the plate, never a
    //              mirror) → trash; `target` is kept and renamed to
    //              `keepAs` ("katana x3.stl"). Unselected by default.
    QString kind, path, target, reason;
    qint64 size = 0;
    bool selected = true;
    QString keepAs;       // platecopy: new file name for `target`, same for every row of a group
    QString group;        // platecopy: id shared by the rows of one part
};

class Vault : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)      // done ops
    Q_PROPERTY(int progressTotal READ progressTotal NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)      // current step, human readable
    Q_PROPERTY(QString managedRoot READ managedRoot WRITE setManagedRoot NOTIFY configChanged)
    Q_PROPERTY(QStringList importDirs READ importDirs NOTIFY configChanged)
    // [{id, name, originalPath, storedPath, trashedAt (ISO), daysLeft, size, reason}]
    Q_PROPERTY(QVariantList trashItems READ trashItems NOTIFY trashChanged)
    Q_PROPERTY(qint64 trashSize READ trashSize NOTIFY trashChanged)
    // Label of the batch Ctrl+Z would undo ("" = nothing to undo).
    Q_PROPERTY(QString undoLabel READ undoLabel NOTIFY journalChanged)
    // Last built plan: [{kind, path, target, reason, size, selected}].
    Q_PROPERTY(QVariantList plan READ plan NOTIFY planChanged)
    Q_PROPERTY(bool planning READ planning NOTIFY planChanged)

public:
    // dataDir empty = ~/.local/share/meshvault (config.json gains
    // "managedRoot" and "importDirs"; defaults ~/Work/3d-prints and
    // ~/Downloads). Tests pass temp dirs.
    explicit Vault(Library *library, const QString &dataDir = {}, QObject *parent = nullptr);
    ~Vault() override;

    bool busy() const;
    int progress() const { return m_progress; }
    int progressTotal() const { return m_progressTotal; }
    QString status() const { return m_status; }
    QString managedRoot() const { return m_root; }
    void setManagedRoot(const QString &dir);
    QStringList importDirs() const { return m_importDirs; }
    QVariantList trashItems() const;
    qint64 trashSize() const;
    QString undoLabel() const;
    QVariantList plan() const;
    bool planning() const;

    // True when MeshVault may move/rename/trash this path.
    Q_INVOKABLE bool canModify(const QString &path) const;

    // Single-file actions. Async; finished(ok, message) when done. The
    // library follows renamed/moved paths (favorites and manual category
    // carry over).
    Q_INVOKABLE void rename(const QString &path, const QString &newFileName);
    Q_INVOKABLE void trashFiles(const QStringList &paths);            // one batch
    Q_INVOKABLE void restore(const QStringList &trashIds);            // one batch
    Q_INVOKABLE void exportStl(const QString &threeMfPath, bool trashSource); // STLs beside it
    Q_INVOKABLE void undo();
    // Applies reviewed AI rows, including metadata-only rows.
    void applyRenames(const QVariantList &rows);
    static bool hasPendingPlateCopy(const QString &path);
    // CLI variants use the same worker and journal as the GUI actions.
    void exportStlTo(const QString &threeMfPath, const QString &directory, bool trashSource);
    void purgeOlderThan(int days);
    QVariantList purgeCandidates(int days) const;
    QVariantList operationItems() const { return m_operationItems; }
    Q_INVOKABLE void purgeNow();                                     // > 10 days only

    // Cleanup: build the plan from the library (async, planChanged), let
    // the user untick rows, then apply the selected rows as ONE batch.
    Q_INVOKABLE void buildPlan();
    Q_INVOKABLE void setPlanSelected(int row, bool selected);
    Q_INVOKABLE void setPlanKindSelected(const QString &kind, bool selected);
    Q_INVOKABLE void applyPlan();
    Q_INVOKABLE void cancel();       // stops after the current op; done ops stay journaled

    // Synchronous core, used by the async wrappers, the CLI and tests.
    static QVector<PlanItem> makePlan(const QVector<struct LibraryEntry> &entries,
                                      const QString &root, const QStringList &importDirs);
    // Where an import-dir file should live: <root>/<Category>/<Project>/,
    // Project = the file's parent folder name in the import dir (cleaned:
    // "+" → space, "_stls"/"_files"/"-main" stripped) or its base name for
    // loose files. Category = Library::categorize().
    static QString targetDirFor(const struct LibraryEntry &entry, const QString &root,
                                const QStringList &importDirs);

signals:
    void busyChanged();
    void progressChanged();
    void configChanged();
    void trashChanged();
    void journalChanged();
    void planChanged();
    // After every async action. message is short and translated
    // ("Moved 3 files to trash", "Couldn't rename: … ").
    void finished(bool ok, const QString &message);

private:
    struct Work;
    void startWork(int total, std::function<void(Work &)> action);
    Library *m_library;
    QString m_dataDir, m_root, m_status;
    QStringList m_importDirs;
    int m_progress = 0, m_progressTotal = 0;
    std::unique_ptr<Trash> m_trash;
    std::unique_ptr<Journal> m_journal;
    QVector<PlanItem> m_plan;
    bool m_running = false;
    bool m_planning = false;
    std::atomic_bool m_canceled{false};
    QVariantList m_operationItems;
    QFutureWatcher<void> m_work;
    QFutureWatcher<QVector<PlanItem>> m_planWork;
};
