#pragma once

// Low-level file moves for the managed library. Owned by codex (phase 2).
// Every function is synchronous, safe to call from a worker thread, and
// refuses to touch anything outside `allowedRoots` (the managed root plus
// the import folders), so a bug elsewhere can't reach code repos or the
// rest of $HOME.

#include <QString>
#include <QStringList>

class QFile;

namespace FileOps {

// True when `path` (after resolving "..", not symlinks) is inside one of
// `roots`.
bool isInside(const QString &path, const QStringList &roots);

// Decodes URL-style download names before callers sanitize them for the filesystem.
QString decodeDownloadName(QString name);

// "<dir>/<name>" if free, else "<dir>/<base> (2).<ext>", "(3)", … Never
// returns an existing path.
QString uniquePath(const QString &dir, const QString &fileName);
QString uniquePath(const QString &dir, const QString &fileName, bool plainNumber);

// Opens a fresh file with 0644 masked by the process umask.
bool openNewFile(QFile &file);

// Moves src → dst (dst must not exist; parent dirs are created). Same
// filesystem: rename(). Otherwise copy to "dst.part", fsync, compare size
// and SHA-256 with src, rename to dst, then remove src. On any failure the
// source is left untouched and *error says why. Both paths must pass
// isInside(allowedRoots) unless allowedRoots is empty (used by Trash for
// its own store, which it always passes explicitly).
bool move(const QString &src, const QString &dst, const QStringList &allowedRoots,
          QString *error = nullptr);

// Writes bytes atomically: "<path>.part" then rename().
bool writeAtomic(const QString &path, const QByteArray &bytes, QString *error = nullptr);

// Removes empty directories from `dir` upwards, stopping at (and never
// removing) any of `stopAt`. Used after moves so cleanup doesn't leave
// empty shells behind.
void pruneEmptyDirs(const QString &dir, const QStringList &stopAt);

}
