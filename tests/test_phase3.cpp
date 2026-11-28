#include "aitagger.h"
#include "fileops.h"
#include "library.h"
#include "testregistry.h"
#include "vault.h"

#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <sys/stat.h>
#include <algorithm>

namespace {

constexpr auto DummyKey = "meshvault-mock-credential-only";
constexpr auto Mesh = "v 0 0 0\nv 20 0 0\nv 0 20 5\nf 1 2 3\n";
constexpr auto Answer = "{\"name\":\"Left Arm\",\"category\":\"Miniatures\",\"project\":\"Dragon Set\","
                        "\"tags\":[\"#Dragon\",\"dragon\",\" left arm \",\"MINIATURE\"],\"confidence\":0.9}";

QByteArray responseBody(int code)
{
    if (code != 200)
        return "{\"error\":\"private detail\"}";
    const QJsonObject message{{"content", QString::fromLatin1(Answer)}};
    return QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{{"message", message}}}}})
        .toJson(QJsonDocument::Compact);
}

class MockReply : public QNetworkReply {
public:
    MockReply(const QNetworkRequest &request, int code, QObject *parent)
        : QNetworkReply(parent), m_body(responseBody(code))
    {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, code);
        setRawHeader("Retry-After", "0");
        QTimer::singleShot(0, this, [this] {
            if (isFinished())
                return;
            emit readyRead();
            setFinished(true);
            emit finished();
        });
    }

    void abort() override {
        if (!isFinished()) {
            setError(OperationCanceledError, "Canceled");
            setFinished(true);
            emit finished();
        }
    }

    qint64 bytesAvailable() const override { return m_body.size() - m_read + QNetworkReply::bytesAvailable(); }

protected:
    qint64 readData(char *data, qint64 maxSize) override {
        const auto size = std::min(maxSize, qint64(m_body.size() - m_read));
        if (!size)
            return -1;
        std::copy_n(m_body.constData() + m_read, size, data);
        m_read += size;
        return size;
    }

private:
    QByteArray m_body;
    qsizetype m_read = 0;
};

class MockNvidia : public QNetworkAccessManager {
public:
    MockNvidia()
    {
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            while (auto *socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    auto buffer = socket->property("request").toByteArray() + socket->readAll();
                    const auto separator = buffer.indexOf("\r\n\r\n");
                    if (separator < 0) {
                        socket->setProperty("request", buffer);
                        return;
                    }
                    const auto lines = buffer.left(separator).split('\n');
                    int length = -1;
                    for (const auto &line : lines) {
                        if (line.toLower().startsWith("content-length:"))
                            length = line.mid(15).trimmed().toInt();
                    }
                    if (length < 0 || buffer.size() < separator + 4 + length) {
                        socket->setProperty("request", buffer);
                        return;
                    }
                    if (socket->property("answered").toBool())
                        return;
                    socket->setProperty("answered", true);
                    requests.append({buffer.left(separator), buffer.mid(separator + 4, length)});
                    const auto code = nextStatus();
                    const auto reply = responseBody(code);
                    const auto response = "HTTP/1.1 " + QByteArray::number(code) + " Test\r\n"
                        "Content-Type: application/json\r\nConnection: close\r\nRetry-After: 0\r\nContent-Length: "
                        + QByteArray::number(reply.size()) + "\r\n\r\n" + reply;
                    socket->write(response);
                    socket->disconnectFromHost();
                });
                QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });

        // The desktop sandbox can deny bind(). Feed the same HTTP reply to the
        // application through Qt's transport hook in that environment.
        server.listen(QHostAddress::LocalHost, 0);
    }

    QNetworkAccessManager *network() { return server.isListening() ? nullptr : this; }
    QString endpoint() const {
        return QStringLiteral("http://127.0.0.1:%1/v1/chat/completions").arg(server.isListening() ? server.serverPort() : 1);
    }

    struct Request { QByteArray headers, body; };
    QList<Request> requests;
    QList<int> statuses;

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request, QIODevice *device) override
    {
        if (operation != PostOperation || !device)
            return QNetworkAccessManager::createRequest(operation, request, device);
        requests.append({QByteArray("Authorization: ") + request.rawHeader("Authorization"), device->readAll()});
        return new MockReply(request, nextStatus(), this);
    }

private:
    int nextStatus() { return statuses.isEmpty() ? 200 : statuses.takeFirst(); }
    QTcpServer server;
};

} // namespace

class PhaseThreeTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The test process must only authenticate with the synthetic key file.
        qunsetenv("NVIDIA_API_KEY");
    }

    void requestAndResponseHelpers()
    {
        const auto request = QJsonDocument::fromJson(AiClient::buildRequest("test/model", "png", {{"fileName", "part.obj"}})).object();
        QCOMPARE(request.value("model").toString(), QString("test/model"));
        const auto messages = request.value("messages").toArray();
        QCOMPARE(messages.size(), 2);
        QVERIFY(messages.at(0).toObject().value("content").toString().contains("ONLY a JSON object"));
        const auto content = messages.at(1).toObject().value("content").toArray();
        QVERIFY(content.at(0).toObject().value("text").toString().contains("part.obj"));
        QCOMPARE(content.at(1).toObject().value("image_url").toObject().value("url").toString(),
                 QString("data:image/png;base64,cG5n"));

        const auto fenced = AiClient::parseResponse(QByteArray("Here is the result:\n```json\n") + Answer + "\n```", "/some/file.obj");
        QVERIFY(fenced.error.isEmpty());
        QCOMPARE(fenced.tags, QStringList({"dragon", "left arm", "miniature"}));
        QCOMPARE(fenced.confidence, 0.9);
        QByteArray overconfident = Answer;
        overconfident.replace("0.9", "2");
        QCOMPARE(AiClient::parseResponse(overconfident, {}).confidence, 1.0);
        QVERIFY(!AiClient::parseResponse("{\"name\":42}", {}).error.isEmpty());
        QVERIFY(!AiClient::parseResponse("{\"choices\":[]}", {}).error.isEmpty());
        QVERIFY(!AiClient::parseResponse("junk", {}).error.isEmpty());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto current = dir.filePath("obj_1_arm x4.STL");
        QCOMPARE(AiClient::targetFileName(current, "obj_1_Left/Arm.stl"), QString("Left-Arm x4.STL"));
        QVERIFY(FileOps::writeAtomic(dir.filePath("Left-Arm x4.STL"), "occupied"));
        QCOMPARE(AiClient::targetFileName(current, "Left/Arm"), QString("Left-Arm 2 x4.STL"));
    }

    void retriesAndPersistentCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MockNvidia mock;
        mock.statuses = {429, 500, 200};
        const auto file = dir.filePath("model.obj");
        QVERIFY(FileOps::writeAtomic(file, Mesh));
        const auto config = dir.filePath("config");
        const auto data = dir.filePath("data");
        {
            Tagger tagger(nullptr, nullptr, config, data, mock.endpoint(), mock.network(), nullptr);
            tagger.setApiKey(DummyKey);
            QVERIFY(tagger.hasKey());
            tagger.setModel("test/model");
            struct stat attrs{};
            QVERIFY(::stat(QFile::encodeName(QDir(config).filePath("nvidia-key")).constData(), &attrs) == 0);
            QCOMPARE(attrs.st_mode & 0777, mode_t(0600));
            tagger.tagPaths({file});
            QTRY_VERIFY(!tagger.running());
            QCOMPARE(tagger.progress(), 1);
            QCOMPARE(mock.requests.size(), 3);
            const auto &req = mock.requests.first();
            QVERIFY(req.headers.contains(QByteArray("Authorization: Bearer ") + DummyKey));
            QVERIFY(!req.body.contains(DummyKey));
            QVERIFY(req.body.contains("data:image/png;base64,"));
            QCOMPARE(QJsonDocument::fromJson(req.body).object().value("model").toString(), QString("test/model"));
            QVERIFY(tagger.suggestions().first().toMap().value("error").toString().isEmpty());
        }
        Tagger reopened(nullptr, nullptr, config, data, mock.endpoint(), mock.network(), nullptr);
        reopened.tagPaths({file});
        QTRY_VERIFY(!reopened.running());
        QCOMPARE(mock.requests.size(), 3);
        QCOMPARE(reopened.suggestions().first().toMap().value("name").toString(), QString("Left Arm"));

        mock.statuses = {401};
        reopened.setModel("test/invalid-key");
        reopened.tagPaths({file});
        QTRY_VERIFY(!reopened.running());
        QCOMPARE(mock.requests.size(), 4);
        QCOMPARE(reopened.suggestions().first().toMap().value("error").toString(),
                 QString("NVIDIA rejected the API key"));
        reopened.setApiKey({});
        QVERIFY(!reopened.hasKey());
    }

    void applyMovesOnlyManagedFilesAndUndoRestoresMetadata()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MockNvidia mock;
        const auto root = dir.filePath("library");
        const auto data = dir.filePath("data");
        const auto source = dir.filePath("library/Unsorted/obj_1_arm x4.obj");
        const auto outside = dir.filePath("index-only/leave-me.obj");
        const auto second = dir.filePath("library/Unsorted/second x4.obj");
        const auto secondTarget = dir.filePath("library/Miniatures/Dragon Set/Left Arm 2 x4.obj");
        const auto target = dir.filePath("library/Miniatures/Dragon Set/Left Arm x4.obj");
        QVERIFY(FileOps::writeAtomic(source, Mesh));
        QVERIFY(FileOps::writeAtomic(outside, Mesh));
        QVERIFY(FileOps::writeAtomic(second, "v 0 0 0\nv 24 0 0\nv 0 18 3\nf 1 2 3\n"));
        QVERIFY(FileOps::writeAtomic(QDir(data).filePath("config.json"),
            QJsonDocument(QJsonObject{{"managedRoot", root}, {"importDirs", QJsonArray{}}}).toJson()));
        Library library(data);
        library.addPaths({source, outside, second});
        library.setTags(source, {"User tag"});
        library.setCategory(outside, "Original manual category");
        library.markAiTagged(outside);
        const QString originalCategory = library.entry(source).value("category").toString();
        Vault vault(&library, data);
        Tagger tagger(&library, &vault, dir.filePath("config"), data, mock.endpoint(), mock.network(), nullptr);
        tagger.setApiKey(DummyKey);
        QCOMPARE(tagger.untaggedCount(), 2);
        tagger.tagPaths({source, outside, second});
        QTRY_VERIFY(!tagger.running());
        QCOMPARE(mock.requests.size(), 3);
        const auto suggestions = tagger.suggestions();
        QCOMPARE(suggestions.at(0).toMap().value("targetPath").toString(), target);
        QCOMPARE(suggestions.at(1).toMap().value("targetPath").toString(), outside);
        QVERIFY(!suggestions.at(1).toMap().value("willMove").toBool());
        QVERIFY(!suggestions.at(1).toMap().value("canRename").toBool());
        QCOMPARE(suggestions.at(2).toMap().value("targetPath").toString(), secondTarget);
        tagger.edit(0, "name", "Hand");
        QCOMPARE(tagger.suggestions().at(2).toMap().value("targetPath").toString(), target);
        tagger.edit(0, "name", "Left Arm");
        QCOMPARE(tagger.suggestions().at(2).toMap().value("targetPath").toString(), secondTarget);

        QSignalSpy finished(&vault, &Vault::finished);
        tagger.apply();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY2(finished.first().first().toBool(), qPrintable(finished.first().last().toString()));
        QVERIFY(QFileInfo::exists(target));
        QVERIFY(QFileInfo::exists(secondTarget));
        QVERIFY(!QFileInfo::exists(source));
        QVERIFY(!QFileInfo::exists(second));
        QVERIFY(QFileInfo::exists(outside));
        QCOMPARE(library.userTags(target), QStringList({"User tag", "dragon", "left arm", "miniature"}));
        QCOMPARE(library.entry(target).value("category").toString(), QString("Miniatures"));
        QCOMPARE(tagger.untaggedCount(), 0);
        library.setFilter("is:ai #dragon");
        QCOMPARE(library.rowCount(), 3);
        library.setFilter("-is:ai");
        QCOMPARE(library.rowCount(), 0);
        QVERIFY(vault.undoLabel().startsWith("AI:"));

        vault.undo();
        QTRY_COMPARE(finished.size(), 2);
        QVERIFY(finished.last().first().toBool());
        QVERIFY(QFileInfo::exists(source));
        QVERIFY(QFileInfo::exists(second));
        QVERIFY(!QFileInfo::exists(target));
        QVERIFY(!QFileInfo::exists(secondTarget));
        const Library persisted(data);
        QVERIFY(!persisted.aiTagged(source));
        QVERIFY(persisted.aiTagged(outside));
        QCOMPARE(persisted.userTags(source), QStringList{"User tag"});
        QCOMPARE(persisted.entry(source).value("category").toString(), originalCategory);
        QCOMPARE(persisted.entry(outside).value("category").toString(), QString("Original manual category"));
        const auto before = persisted.snapshotAiMetadata({source, outside});
        QCOMPARE(before.size(), 2);
        for (const auto &row : before) {
            const auto metadata = row.toMap();
            QCOMPARE(metadata.value("categoryManual").toBool(), metadata.value("path").toString() == outside);
        }
    }

    void plateRowsApplyTagsOnlyAndAreUndoableAfterRestart()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MockNvidia mock;
        const auto data = dir.filePath("data");
        const auto root = dir.filePath("library");
        const auto first = dir.filePath("library/project/obj_1_hand.obj");
        const auto second = dir.filePath("library/project/obj_2_hand.obj");
        const auto collapsed = dir.filePath("library/project/Hand x4.obj");
        QVERIFY(FileOps::writeAtomic(first, Mesh));
        QVERIFY(FileOps::writeAtomic(second, "v 100 0 0\nv 120 0 0\nv 100 20 5\nf 1 2 3\n"));
        QVERIFY(FileOps::writeAtomic(collapsed, Mesh));
        QVERIFY(FileOps::writeAtomic(QDir(data).filePath("config.json"),
            QJsonDocument(QJsonObject{{"managedRoot", root}, {"importDirs", QJsonArray{}}}).toJson()));
        QString originalCategory;
        {
            Library library(data);
            library.addPaths({first, second, collapsed});
            originalCategory = library.entry(first).value("category").toString();
            Vault vault(&library, data);
            Tagger tagger(&library, &vault, dir.filePath("config"), data, mock.endpoint(), mock.network(), nullptr);
            tagger.setApiKey(DummyKey);
            tagger.tagPaths({first, second, collapsed});
            QTRY_VERIFY(!tagger.running());
            const auto rows = tagger.suggestions();
            QCOMPARE(rows.size(), 3);
            QVERIFY(!rows.at(0).toMap().value("canRename").toBool());
            QCOMPARE(rows.at(0).toMap().value("renameNote").toString(),
                     QString("Plate copy — collapse it in Cleanup first"));
            QVERIFY(!rows.at(1).toMap().value("canRename").toBool());
            QVERIFY(rows.at(2).toMap().value("canRename").toBool());
            QVERIFY(rows.at(2).toMap().value("targetName").toString().endsWith(" x4.obj"));
            tagger.setAccepted(2, false);

            QSignalSpy finished(&vault, &Vault::finished);
            tagger.apply();
            QTRY_COMPARE(finished.size(), 1);
            QVERIFY2(finished.first().first().toBool(), qPrintable(finished.first().last().toString()));
            QCOMPARE(vault.undoLabel(), QString("AI: 2 files tagged"));
            QVERIFY(library.aiTagged(first));
            QVERIFY(library.aiTagged(second));
            QVERIFY(!library.aiTagged(collapsed));
            QVERIFY(QFileInfo::exists(first));
            QVERIFY(QFileInfo::exists(second));
        }

        Library reopened(data);
        Vault vault(&reopened, data);
        QSignalSpy finished(&vault, &Vault::finished);
        QCOMPARE(vault.undoLabel(), QString("AI: 2 files tagged"));
        vault.undo();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY2(finished.first().first().toBool(), qPrintable(finished.first().last().toString()));
        QVERIFY(vault.undoLabel().isEmpty());
        QVERIFY(!reopened.aiTagged(first));
        QVERIFY(!reopened.aiTagged(second));
        QVERIFY(reopened.userTags(first).isEmpty());
        QCOMPARE(reopened.entry(first).value("category").toString(), originalCategory);
    }
};

REGISTER_TEST(PhaseThreeTests)
#include "test_phase3.moc"
