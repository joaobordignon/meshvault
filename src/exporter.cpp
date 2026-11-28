// Stub — codex implements (phase 2).
#include "exporter.h"
namespace Exporter {
ExportResult exportStl(const QString &, const QString &) { ExportResult r; r.error = "not implemented"; return r; }
bool writeBinaryStl(const QString &, const QVector<float> &, const QString &, QString *error) { if (error) *error = "not implemented"; return false; }
}
