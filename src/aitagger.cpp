// Stub — codex implements (phase 3).
#include "aitagger.h"
#include "library.h"
#include "vault.h"
namespace AiClient {
QByteArray buildRequest(const QString &, const QByteArray &, const QVariantMap &) { return {}; }
AiSuggestion parseResponse(const QByteArray &, const QString &path) { AiSuggestion s; s.path = path; s.error = "not implemented"; return s; }
QString targetFileName(const QString &currentPath, const QString &) { return currentPath; }
}
Tagger::Tagger(Library *library, Vault *vault, const QString &configDir, const QString &dataDir,
               const QString &endpoint, QObject *parent)
    : QObject(parent), m_library(library), m_vault(vault), m_configDir(configDir), m_dataDir(dataDir),
      m_endpoint(endpoint), m_model("nvidia/nemotron-3.5-super-vl-120b-a12b") {}
Tagger::~Tagger() = default;
bool Tagger::hasKey() const { return false; }
void Tagger::setModel(const QString &model) { m_model = model; emit configChanged(); }
QVariantList Tagger::suggestions() const { return {}; }
int Tagger::untaggedCount() const { return 0; }
void Tagger::setApiKey(const QString &) { emit configChanged(); }
void Tagger::tagPaths(const QStringList &) { emit failed(tr("Not implemented yet")); }
void Tagger::tagUntagged() { emit failed(tr("Not implemented yet")); }
void Tagger::cancel() {}
void Tagger::setAccepted(int, bool) {}
void Tagger::setAllAccepted(bool) {}
void Tagger::edit(int, const QString &, const QVariant &) {}
void Tagger::clearSuggestions() {}
void Tagger::apply() {}
