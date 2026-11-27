#include "searchquery.h"
// STUB — codex implements.
SearchQuery SearchQuery::parse(const QString &text) { SearchQuery q; q.words = text.split(' ', Qt::SkipEmptyParts); return q; }
bool SearchQuery::matches(const LibraryEntry &) const { return true; }
bool SearchQuery::isEmpty() const { return words.isEmpty(); }
