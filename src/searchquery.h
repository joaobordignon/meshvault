#pragma once

// Parses the search bar text (see docs/SPEC-v2.md "Search query syntax") and
// matches library entries. Pure logic, unit-tested. Owned by codex.

#include <QString>
#include <QStringList>

#include "library.h"

class SearchQuery {
public:
    static SearchQuery parse(const QString &text);
    bool matches(const LibraryEntry &entry) const;
    bool isEmpty() const;

    // Parsed parts, exposed for tests and for the Advanced panel.
    QStringList words, excluded, tags, exts, categories, flags;   // flags: fav, dup, broken
    double minSize = -1, maxSize = -1;        // mm, largest bbox dimension
    qint64 minTriangles = -1, maxTriangles = -1;
};
