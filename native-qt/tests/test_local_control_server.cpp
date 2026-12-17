#include <QtTest/QtTest>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTcpSocket>
#include <QThread>

#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <aclapi.h>
#else
#include <sys/stat.h>
#endif

#include "versus/control/local_control_server.h"

namespace {

void verifyPrivateDocument(const QString &path) {
#ifdef Q_OS_WIN
    auto native = QDir::toNativeSeparators(path).toStdWString();
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PSID owner = nullptr;
    PACL acl = nullptr;
    QCOMPARE(GetNamedSecurityInfoW(native.data(), SE_FILE_OBJECT,
                                   OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                   &owner, nullptr, &acl, nullptr, &descriptor), DWORD(ERROR_SUCCESS));
    const auto cleanup = qScopeGuard([&] { LocalFree(descriptor); });
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision = 0;
    QVERIFY(GetSecurityDescriptorControl(descriptor, &control, &revision));
    QVERIFY(control & SE_DACL_PROTECTED);
    QVERIFY(owner && acl && acl->AceCount == 1);
    void *entry = nullptr;
    QVERIFY(GetAce(acl, 0, &entry));
    auto *allow = static_cast<ACCESS_ALLOWED_ACE *>(entry);
    QVERIFY(allow->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
    QVERIFY(!(allow->Header.AceFlags & INHERITED_ACE));
    QVERIFY(EqualSid(owner, &allow->SidStart));
    QVERIFY((allow->Mask & FILE_GENERIC_READ) == FILE_GENERIC_READ);
    QVERIFY((allow->Mask & FILE_GENERIC_WRITE) == FILE_GENERIC_WRITE);
#else
    struct stat info{};
    QCOMPARE(::stat(QFile::encodeName(path).constData(), &info), 0);
    QCOMPARE(int(info.st_mode & 0777), 0600);
#endif
}

QByteArray httpRequest(quint16 port, const QByteArray &request) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(1000)) {
        return {};
    }
    socket.write(request);
    socket.flush();

    QByteArray response;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        response += socket.readAll();
        if (socket.state() == QAbstractSocket::UnconnectedState && !response.isEmpty()) {
            break;
        }
        QThread::msleep(10);
    }
    response += socket.readAll();
    return response;
}

int statusCode(const QByteArray &response) {
    const QList<QByteArray> parts = response.left(response.indexOf("\r\n")).split(' ');
    return parts.size() >= 2 ? parts[1].toInt() : 0;
}

QByteArray responseBody(const QByteArray &response) {
    const qsizetype bodyStart = response.indexOf("\r\n\r\n");
    return bodyStart >= 0 ? response.mid(bodyStart + 4) : QByteArray{};
}

QJsonObject responseObject(const QByteArray &response) {
    return QJsonDocument::fromJson(responseBody(response)).object();
}

QByteArray authGet(const QString &path) {
    return QByteArray("GET ") + path.toUtf8() + " HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Authorization: Bearer test-token\r\n"
        "\r\n";
}

QByteArray authPost(const QString &path, const QByteArray &body) {
    return QByteArray("POST ") + path.toUtf8() + " HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Authorization: Bearer test-token\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
        "\r\n" + body;
}

}  // namespace

class TestLocalControlServer : public QObject {
    Q_OBJECT

  private slots:
    void testHealthAndDiscovery();
    void testAuthAndDiagnostics();
    void testPrivateDiagnosticsReplacement();
    void testRoomQualityDiagnosticsPassThrough();
    void testSourcesAndIssueReport();
    void testRecentLogTailReadsFromEnd();
    void testIssueReportFailureReturnsServerError();
    void testStopCommand();
    void testRefreshPeerTransportsCommand();
    void testFailedStartDoesNotRemoveDiscovery();
};

void TestLocalControlServer::testHealthAndDiscovery() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    versus::control::LocalControlServer server;
    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    QVERIFY(server.start(config));

    const QByteArray response = httpRequest(server.port(), "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QCOMPARE(statusCode(response), 200);
    const QJsonObject health = responseObject(response);
    QCOMPARE(health.value("schema").toString(), QString("game-capture-local-control-v1"));
    QCOMPARE(health.value("port").toInt(), static_cast<int>(server.port()));

    verifyPrivateDocument(config.discoveryPath);
    QFile discovery(config.discoveryPath);
    QVERIFY(discovery.open(QIODevice::ReadOnly));
    const QJsonObject discovered = QJsonDocument::fromJson(discovery.readAll()).object();
    QCOMPARE(discovered.value("token").toString(), QString("test-token"));
    QCOMPARE(discovered.value("port").toInt(), static_cast<int>(server.port()));
}

void TestLocalControlServer::testAuthAndDiagnostics() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    versus::control::LocalControlServer server;
    server.setDiagnosticsProvider([]() {
        return QByteArray(R"({"ok":true,"answer":42})");
    });

    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    QVERIFY(server.start(config));

    const QByteArray rejected = httpRequest(server.port(), "GET /diagnostics HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    QCOMPARE(statusCode(rejected), 401);

    const QByteArray accepted = httpRequest(server.port(), authGet("/diagnostics"));
    QCOMPARE(statusCode(accepted), 200);
    QCOMPARE(responseObject(accepted).value("answer").toInt(), 42);
}

void TestLocalControlServer::testPrivateDiagnosticsReplacement() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("previous diagnostics.json");
    QFile old(path);
    QVERIFY(old.open(QIODevice::WriteOnly));
    QCOMPARE(old.write("previous"), qint64(8));
    old.close();
#ifndef Q_OS_WIN
    QVERIFY(old.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadOther));
#endif

    versus::control::LocalControlServer server;
    server.setDiagnosticsProvider([] { return QByteArray(R"({"updated":true})"); });
    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    QVERIFY(server.start(config));
    auto exportTo = [&](const QString &target) {
        const QJsonObject request{{"command", "export_diagnostics"}, {"path", target}};
        return httpRequest(server.port(), authPost("/commands", QJsonDocument(request).toJson()));
    };
    QCOMPARE(statusCode(exportTo(path)), 200);
    verifyPrivateDocument(path);
    QVERIFY(old.open(QIODevice::ReadOnly));
    QCOMPARE(old.readAll(), QByteArray("{\"updated\":true}\n"));
    old.close();

    // A failed replacement must not leave the staging document behind.
    const QString blocked = dir.filePath("existing-directory");
    QVERIFY(QDir().mkdir(blocked));
    const auto entries = QDir(dir.path()).entryList(QDir::Files | QDir::Hidden);
    QCOMPARE(statusCode(exportTo(blocked)), 500);
    QVERIFY(QFileInfo(blocked).isDir());
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), entries);
}

void TestLocalControlServer::testRoomQualityDiagnosticsPassThrough() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    versus::control::LocalControlServer server;
    server.setDiagnosticsProvider([]() {
        return QByteArray(
            R"({"room_quality":{"requested":true,"effective":false,"reason":"codec-not-h264"}})");
    });

    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    QVERIFY(server.start(config));

    const QByteArray accepted = httpRequest(
        server.port(),
        authGet("/diagnostics"));
    QCOMPARE(statusCode(accepted), 200);
    const QJsonObject roomQuality =
        responseObject(accepted).value("room_quality").toObject();
    QCOMPARE(roomQuality.value("requested").toBool(), true);
    QCOMPARE(roomQuality.value("effective").toBool(), false);
    QCOMPARE(roomQuality.value("reason").toString(), QString("codec-not-h264"));
}

void TestLocalControlServer::testSourcesAndIssueReport() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString logPath = dir.filePath("game-capture-debug.log");
    {
        QFile log(logPath);
        QVERIFY(log.open(QIODevice::WriteOnly | QIODevice::Text));
        log.write("first\nsecond\n");
    }

    versus::control::LocalControlServer server;
    server.setDiagnosticsProvider([]() {
        return QByteArray(R"({"schema":"diagnostics","app":{"live":false}})");
    });
    server.setCameraSourcesProvider([]() {
        QJsonArray sources;
        sources.append(QJsonObject{{"id", "camera-a"}, {"name", "Camera A"}});
        return sources;
    });
    server.setSpoutSourcesProvider([]() {
        QJsonArray sources;
        sources.append(QJsonObject{{"id", "spout-a"}, {"name", "Spout A"}});
        return sources;
    });
    server.setAudioInputSourcesProvider([]() {
        QJsonArray sources;
        sources.append(QJsonObject{{"id", "mic-default"}, {"name", "Default Microphone"}, {"isDefault", true}});
        return sources;
    });

    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    config.reportDir = dir.filePath("reports");
    config.logPath = logPath;
    QVERIFY(server.start(config));

    const QByteArray sourcesResponse = httpRequest(server.port(), authGet("/sources/spout"));
    QCOMPARE(statusCode(sourcesResponse), 200);
    QCOMPARE(responseObject(sourcesResponse).value("sources").toArray().first().toObject().value("id").toString(),
             QString("spout-a"));

    const QByteArray cameraSourcesResponse = httpRequest(server.port(), authGet("/sources/cameras"));
    QCOMPARE(statusCode(cameraSourcesResponse), 200);
    QCOMPARE(
        responseObject(cameraSourcesResponse)
            .value("sources")
            .toArray()
            .first()
            .toObject()
            .value("id")
            .toString(),
        QString("camera-a"));

    const QByteArray audioSourcesResponse = httpRequest(server.port(), authGet("/sources/audio-inputs"));
    QCOMPARE(statusCode(audioSourcesResponse), 200);
    QCOMPARE(responseObject(audioSourcesResponse).value("sources").toArray().first().toObject().value("id").toString(),
             QString("mic-default"));

    const QByteArray schemaResponse = httpRequest(server.port(), authGet("/schema"));
    QCOMPARE(statusCode(schemaResponse), 200);
    QVERIFY(!responseObject(schemaResponse).value("commands").toArray().isEmpty());

    const QByteArray reportResponse = httpRequest(
        server.port(),
        authPost("/commands", R"({"command":"issue_report","notes":"local control test"})"));
    QCOMPARE(statusCode(reportResponse), 201);
    const QString reportPath = responseObject(reportResponse).value("path").toString();
    QVERIFY(QFile::exists(reportPath));
    verifyPrivateDocument(reportPath);

    QFile report(reportPath);
    QVERIFY(report.open(QIODevice::ReadOnly));
    const QJsonObject reportJson = QJsonDocument::fromJson(report.readAll()).object();
    QCOMPARE(reportJson.value("notes").toString(), QString("local control test"));
    QCOMPARE(reportJson.value("diagnostics").toObject().value("schema").toString(), QString("diagnostics"));
    QCOMPARE(reportJson.value("log_tail").toArray().last().toString(), QString("second"));
}

void TestLocalControlServer::testRecentLogTailReadsFromEnd() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString logPath = dir.filePath("large.log");
    QFile log(logPath);
    QVERIFY(log.open(QIODevice::WriteOnly));
    for (int i = 0; i < 10000; ++i) {
        const QByteArray line = QByteArray("line-") + QByteArray::number(i).rightJustified(5, '0') + "\n";
        QCOMPARE(log.write(line), line.size());
    }
    log.close();

    versus::control::LocalControlServer server;
    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    config.logPath = logPath;
    QVERIFY(server.start(config));

    const QByteArray response = httpRequest(server.port(), authGet("/logs/recent?lines=2"));
    QCOMPARE(statusCode(response), 200);
    const QJsonArray lines = responseObject(response).value("lines").toArray();
    QCOMPARE(lines.size(), 2);
    QCOMPARE(lines.at(0).toString(), QString("line-09998"));
    QCOMPARE(lines.at(1).toString(), QString("line-09999"));
    for (const QString &query : {QString("headlines=2"), QString("filter=lines=2")}) {
        const QByteArray ignored = httpRequest(server.port(), authGet("/logs/recent?" + query));
        QCOMPARE(statusCode(ignored), 200);
        const QJsonArray defaultLines = responseObject(ignored).value("lines").toArray();
        QCOMPARE(defaultLines.size(), 250);
        QCOMPARE(defaultLines.first().toString(), QString("line-09750"));
        QCOMPARE(defaultLines.last().toString(), QString("line-09999"));
    }
}

void TestLocalControlServer::testIssueReportFailureReturnsServerError() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString blockedPath = dir.filePath("not-a-directory");
    QFile blocker(blockedPath);
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    blocker.write("blocked");
    blocker.close();

    versus::control::LocalControlServer server;
    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    config.reportDir = blockedPath;
    QVERIFY(server.start(config));

    const QByteArray response = httpRequest(
        server.port(),
        authPost("/commands", R"({"command":"issue_report"})"));
    QCOMPARE(statusCode(response), 500);
    QVERIFY(!responseObject(response).value("ok").toBool());
}

void TestLocalControlServer::testStopCommand() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    bool stopped = false;
    bool quit = false;
    versus::control::LocalControlServer server;
    server.setStopCallback([&stopped]() {
        stopped = true;
    });
    server.setQuitCallback([&quit]() {
        quit = true;
    });

    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    QVERIFY(server.start(config));

    const QByteArray response = httpRequest(server.port(), authPost("/commands", R"({"command":"stop"})"));
    QCOMPARE(statusCode(response), 200);
    QVERIFY(responseObject(response).value("ok").toBool());
    QVERIFY(stopped);

    const QByteArray quitResponse = httpRequest(server.port(), authPost("/commands", R"({"command":"quit"})"));
    QCOMPARE(statusCode(quitResponse), 200);
    QVERIFY(responseObject(quitResponse).value("ok").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(quit, 1000);
}

void TestLocalControlServer::testRefreshPeerTransportsCommand() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    int callbackCount = 0;
    versus::control::LocalControlServer server;
    server.setRefreshPeerTransportsCallback([&callbackCount]() {
        ++callbackCount;
        return 2;
    });

    versus::control::LocalControlServerConfig config;
    config.token = "test-token";
    config.discoveryPath = dir.filePath("control.json");
    QVERIFY(server.start(config));

    const QByteArray rejected = httpRequest(
        server.port(),
        QByteArray("POST /commands HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nContent-Length: 37\r\n\r\n") +
            R"({"command":"refresh_peer_transports"})");
    QCOMPARE(statusCode(rejected), 401);
    QCOMPARE(callbackCount, 0);

    const QByteArray accepted = httpRequest(
        server.port(),
        authPost("/commands", R"({"command":"refresh_peer_transports"})"));
    QCOMPARE(statusCode(accepted), 200);
    const QJsonObject response = responseObject(accepted);
    QVERIFY(response.value("ok").toBool());
    QCOMPARE(response.value("command").toString(), QString("refresh_peer_transports"));
    QCOMPARE(response.value("accepted_peer_count").toInt(), 2);
    QCOMPARE(callbackCount, 1);

    server.setRefreshPeerTransportsCallback([]() {
        return 0;
    });
    const QByteArray noOp = httpRequest(
        server.port(),
        authPost("/commands", R"({"command":"refresh_peer_transports"})"));
    QCOMPARE(statusCode(noOp), 409);
    QVERIFY(!responseObject(noOp).value("ok").toBool());
    QCOMPARE(responseObject(noOp).value("accepted_peer_count").toInt(), 0);

    const QJsonObject schema = responseObject(httpRequest(server.port(), authGet("/schema")));
    const QJsonArray commands = schema.value("commands").toArray();
    QVERIFY(std::any_of(commands.begin(), commands.end(), [](const QJsonValue &value) {
        return value.toObject().value("command").toString() == "refresh_peer_transports";
    }));
}

void TestLocalControlServer::testFailedStartDoesNotRemoveDiscovery() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString discoveryPath = dir.filePath("control.json");
    versus::control::LocalControlServer first;
    versus::control::LocalControlServerConfig firstConfig;
    firstConfig.token = "test-token";
    firstConfig.discoveryPath = discoveryPath;
    QVERIFY(first.start(firstConfig));
    QVERIFY(QFile::exists(discoveryPath));

    {
        versus::control::LocalControlServer second;
        versus::control::LocalControlServerConfig secondConfig;
        secondConfig.token = "other-token";
        secondConfig.port = first.port();
        secondConfig.discoveryPath = discoveryPath;
        QVERIFY(!second.start(secondConfig));
    }

    QVERIFY(QFile::exists(discoveryPath));
}

QTEST_MAIN(TestLocalControlServer)
#include "test_local_control_server.moc"
