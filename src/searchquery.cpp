#include "searchquery.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {

QStringList tokenize(const QString &text)
{
    QStringList tokens;
    QString token;
    bool quoted = false;
    for (QChar ch : text) {
        if (ch == u'"') {
            quoted = !quoted;
        } else if (!quoted && ch.isSpace()) {
            if (!token.isEmpty())
                tokens.append(std::exchange(token, QString()));
        } else {
            token += ch;
        }
    }
    if (!token.isEmpty())
        tokens.append(token);
    return tokens;
}

template<typename Number>
void restrictRange(Number &minimum, Number &maximum, bool greater, Number value)
{
    if (greater)
        minimum = std::max(minimum, value);
    else
        maximum = maximum < 0 ? value : std::min(maximum, value);
}

QStringList tagWords(const QString &text)
{
    static const QRegularExpression separators(QStringLiteral(R"([^\p{L}\p{M}\p{N}]+)"));
    return text.toCaseFolded().split(separators, Qt::SkipEmptyParts);
}

bool sameTagWord(const QString &left, const QString &right)
{
    return left == right || (left.endsWith('s') && QStringView(left).chopped(1) == right)
        || (right.endsWith('s') && QStringView(right).chopped(1) == left);
}

bool matchesTag(const QStringList &tags, const QString &query)
{
    if (tags.contains(query, Qt::CaseInsensitive))
        return true;
    const auto words = tagWords(query);
    if (words.isEmpty())
        return false;
    for (const auto &tag : tags) {
        const auto candidates = tagWords(tag);
        if (std::search(candidates.cbegin(), candidates.cend(), words.cbegin(), words.cend(), sameTagWord)
            != candidates.cend())
            return true;
    }
    return false;
}

} // namespace

SearchQuery SearchQuery::parse(const QString &text)
{
    static const QRegularExpression comparison(
        QStringLiteral(R"(^(size|tri)([<>])([0-9]+(?:\.[0-9]+)?|\.[0-9]+)([km]?)$)"),
        QRegularExpression::CaseInsensitiveOption);
    SearchQuery query;

    for (const auto &term : tokenize(text)) {
        const QString token = term.toLower();
        const auto match = comparison.match(token);
        if (token == "-is:ai") {
            query.flags.append("-ai");
        } else if (token.startsWith('-') && token.size() > 1) {
            query.excluded.append(term.mid(1));
        } else if (token.startsWith('#') && token.size() > 1) {
            query.tags.append(term.mid(1));
        } else if (token.startsWith("ext:") && token.size() > 4) {
            query.exts.append(term.mid(4));
        } else if (token.startsWith("cat:") && token.size() > 4) {
            query.categories.append(term.mid(4));
        } else if (token == "is:fav" || token == "is:dup" || token == "is:broken" || token == "is:ai") {
            query.flags.append(token.mid(3));
        } else if (match.hasMatch()) {
            bool ok;
            const double value = match.capturedView(3).toDouble(&ok);
            const bool greater = match.capturedView(2) == u">";
            const auto suffix = match.capturedView(4);
            if (ok && match.capturedView(1) == u"size" && suffix.isEmpty()) {
                restrictRange(query.minSize, query.maxSize, greater, value);
            } else if (ok && match.capturedView(1) == u"tri") {
                const double scaled = value * (suffix == u"k" ? 1000.0 : suffix == u"m" ? 1000000.0 : 1.0);
                const double boundary = greater ? std::floor(scaled) : std::ceil(scaled);
                if (boundary < std::ldexp(1.0, std::numeric_limits<qint64>::digits))
                    restrictRange(query.minTriangles, query.maxTriangles, greater, qint64(boundary));
                else
                    query.words.append(term);
            } else {
                query.words.append(term);
            }
        } else {
            query.words.append(term);
        }
    }
    return query;
}

bool SearchQuery::matches(const LibraryEntry &entry) const
{
    const auto entryTags = entry.allTags();
    const auto matchWord = [&entry, &entryTags](const QString &term) {
        const auto contains = [&term](const QString &field) { return field.contains(term, Qt::CaseInsensitive); };
        return contains(entry.name) || contains(entry.category) || contains(entry.path)
            || std::any_of(entryTags.cbegin(), entryTags.cend(), contains);
    };

    if (!std::all_of(words.cbegin(), words.cend(), matchWord)
        || std::any_of(excluded.cbegin(), excluded.cend(), matchWord))
        return false;

    for (const auto &tag : tags) {
        if (!matchesTag(entryTags, tag))
            return false;
    }
    for (const auto &ext : exts) {
        if (entry.ext.compare(ext, Qt::CaseInsensitive) != 0)
            return false;
    }
    for (const auto &category : categories) {
        if (entry.category.compare(category, Qt::CaseInsensitive) != 0)
            return false;
    }

    const double largest = std::max({entry.dims.x(), entry.dims.y(), entry.dims.z()});
    return (minSize < 0 || largest > minSize)
        && (maxSize < 0 || (largest > 0 && largest < maxSize))
        && (minTriangles < 0 || entry.triangles > minTriangles)
        && (maxTriangles < 0 || (entry.triangles >= 0 && entry.triangles < maxTriangles))
        && (!flags.contains("fav") || entry.favorite)
        && (!flags.contains("dup") || !entry.duplicateOf.isEmpty())
        && (!flags.contains("broken") || !entry.health.isEmpty())
        && (!flags.contains("ai") || entry.aiTagged) && (!flags.contains("-ai") || !entry.aiTagged);
}

bool SearchQuery::isEmpty() const
{
    return words.isEmpty() && excluded.isEmpty() && tags.isEmpty() && exts.isEmpty()
        && categories.isEmpty() && flags.isEmpty() && minSize < 0 && maxSize < 0
        && minTriangles < 0 && maxTriangles < 0;
}
