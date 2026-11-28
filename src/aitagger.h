#pragma once

// AI names, tags and categories (phase 3). Owned by codex.
//
// For each file it sends NVIDIA's vision model (OpenAI-compatible chat
// completions at integrate.api.nvidia.com) a 512 px thumbnail plus the
// file name, path relative to the library, sibling file names, dims,
// triangle count and any 3MF metadata (title, designer), and asks for
// strict JSON: {"name","category","project","tags":[...],"confidence"}.
// Results are SUGGESTIONS: nothing changes until the user applies them
// from the review screen, and file changes go through Vault (journaled,
// undoable).
//
// API key: $NVIDIA_API_KEY if set, else ~/.config/meshvault/nvidia-key
// (written by setApiKey with mode 0600). Never logged, never in
// library.json/config.json, never in error messages.

#include <QObject>
#include <QStringList>
#include <QSet>
#include <QVariantList>
#include <memory>

class Library;
class Vault;
class QNetworkAccessManager;

struct AiSuggestion {
    QString path;
    QString name;          // clean file name without extension ("Katana")
    QString category;      // one of the root's top-level folders, or a new short one
    QString project;       // folder name for the model ("Baby Dragonpool")
    QStringList tags;      // 3–8 lowercase tags, no '#'
    double confidence = 0; // 0..1 from the model
    QString error;         // empty on success
    bool accepted = true;  // review state
};

namespace AiClient {
// Pure helpers, unit-tested without network.
QByteArray buildRequest(const QString &model, const QByteArray &pngThumbnail,
                        const QVariantMap &context);   // JSON body
AiSuggestion parseResponse(const QByteArray &body, const QString &path);
// Plan-relevant: the file name AiSuggestion.name implies ("Katana x2.stl"
// keeps an existing " xN" suffix and the extension; filesystem-safe).
QString targetFileName(const QString &currentPath, const QString &cleanName);
}

class Tagger : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY configChanged)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY configChanged)
    Q_PROPERTY(bool running READ running NOTIFY progressChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)
    // [{path, currentName, name, targetName, category, currentCategory,
    //   project, tags, confidence, error, accepted, willMove, targetPath, canRename, renameNote}]
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY suggestionsChanged)
    Q_PROPERTY(int untaggedCount READ untaggedCount NOTIFY suggestionsChanged)

public:
    // configDir empty = ~/.config/meshvault; dataDir empty =
    // ~/.local/share/meshvault (ai-cache.json: results keyed by
    // path+size+mtime+model, so re-runs don't re-bill). endpoint empty =
    // https://integrate.api.nvidia.com/v1/chat/completions (tests pass a
    // local mock server).
    Tagger(Library *library, Vault *vault, const QString &configDir = {},
           const QString &dataDir = {}, const QString &endpoint = {},
           QObject *parent = nullptr);
    Tagger(Library *library, Vault *vault, const QString &configDir, const QString &dataDir,
           const QString &endpoint, QNetworkAccessManager *network, QObject *parent);
    ~Tagger() override;

    bool hasKey() const;
    QString model() const { return m_model; }   // default nvidia/nemotron-3.5-super-vl-120b-a12b
    void setModel(const QString &model);
    bool running() const { return m_running; }
    int progress() const { return m_progress; }
    int total() const { return m_total; }
    QString status() const { return m_status; }
    QVariantList suggestions() const;
    int untaggedCount() const;    // indexed files never AI-tagged

    Q_INVOKABLE void setApiKey(const QString &key);   // saves 0600; empty removes
    Q_INVOKABLE void tagPaths(const QStringList &paths);   // async, 2 in flight, 429 backoff
    Q_INVOKABLE void tagUntagged();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void setAccepted(int row, bool accepted);
    Q_INVOKABLE void setAllAccepted(bool accepted);
    // field: "name" | "category" | "project" | "tags" (QStringList)
    Q_INVOKABLE void edit(int row, const QString &field, const QVariant &value);
    Q_INVOKABLE void clearSuggestions();
    // Applies accepted rows: tags + category into the library (metadata),
    // then ONE Vault batch "AI: N files" for renames (all modifiable
    // files) and moves (only files in <root>/Unsorted → <root>/<Category>/
    // <Project>/). Emits vault.finished as usual.
    Q_INVOKABLE void apply();

signals:
    void configChanged();
    void progressChanged();
    void suggestionsChanged();
    void failed(const QString &message);   // e.g. "NVIDIA rejected the API key"

private:
    struct State;
    void pump();
    void sendRow(int row, const QByteArray &body, int rateRetries, int serverRetries);
    void completeRow(int row, AiSuggestion suggestion);
    QByteArray effectiveKey() const;
    QVariantMap suggestionRow(int index, QSet<QString> &reserved) const;

    Library *m_library;
    std::unique_ptr<State> m_state;
    Vault *m_vault;
    QString m_configDir, m_dataDir, m_endpoint, m_model, m_status;
    bool m_running = false;
    int m_progress = 0, m_total = 0;
    QList<AiSuggestion> m_suggestions;
    QNetworkAccessManager *m_net = nullptr;
};
