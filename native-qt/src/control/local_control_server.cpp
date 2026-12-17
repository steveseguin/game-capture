#include "versus/control/local_control_server.h"
#if defined(__APPLE__) || defined(__linux__)
#include "versus/platform/app_paths.h"
#endif

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <cstring>
#include <vector>
#endif

#include <spdlog/spdlog.h>

namespace versus::control {

namespace {

constexpr qsizetype kMaxRequestBytes = 1024 * 1024;
constexpr qsizetype kMaxHeaderBytes = 16 * 1024;
constexpr qsizetype kMaxConnections = 32;
constexpr int kConnectionDeadlineMs = 10000;
constexpr int kDefaultLogLines = 250;

bool isHttpToken(const QByteArray &value) {
    return !value.isEmpty() && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || QByteArray("!#$%&'*+-.^_`|~").contains(c);
    });
}

QByteArray reasonPhrase(int status) {
    switch (status) {
        case 200:
            return "OK";
        case 201:
            return "Created";
        case 400:
            return "Bad Request";
        case 401:
            return "Unauthorized";
        case 404:
            return "Not Found";
        case 409:
            return "Conflict";
        case 500:
            return "Internal Server Error";
        default:
            return "Error";
    }
}

QString appDataPath(const QString &leaf) {
#if defined(__APPLE__) || defined(__linux__)
    return QDir(platform::dataDirectory()).filePath(leaf);
#else
#ifdef _WIN32
    const QString base = qEnvironmentVariable("LOCALAPPDATA");
    QDir dir(base.isEmpty() ? QDir::currentPath() : base);
#else
    QDir dir(QDir::homePath());
#endif
    if (!dir.exists("GameCapture")) {
        dir.mkpath("GameCapture");
    }
    dir.cd("GameCapture");
    return dir.filePath(leaf);
#endif
}

bool ensureParentDir(const QString &path) {
    const QFileInfo info(path);
    const QDir parent = info.dir();
    return parent.exists() || QDir().mkpath(parent.absolutePath());
}

bool saveDocument(const QString &path, const QByteArray &bytes) {
#ifdef Q_OS_WIN
    // Qt's Windows permissions only control the read-only attribute. Give the
    // staging file a protected, single-user DACL at creation, even in a shared
    // report directory. Renaming it also replaces any old destination ACL.
    struct {
        TOKEN_USER user;
        BYTE sid[SECURITY_MAX_SID_SIZE];
    } identity{};
    DWORD size = 0;
    if (!GetTokenInformation(GetCurrentProcessToken(), TokenUser, &identity, sizeof(identity), &size)) {
        return false;
    }
    const PSID user = identity.user.User.Sid;
    alignas(ACL) BYTE storage[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]{};
    auto *acl = reinterpret_cast<ACL *>(storage);
    SECURITY_DESCRIPTOR descriptor{};
    if (!InitializeAcl(acl, sizeof(storage), ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, user) ||
        !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorOwner(&descriptor, user, FALSE) ||
        !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
        !SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) {
        return false;
    }

    const QFileInfo destination(path);
    const auto temporary = QDir::toNativeSeparators(destination.absoluteDir().filePath(
        ".gc-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".tmp")).toStdWString();
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES | DELETE,
                                    0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool published = false;
    const auto cleanup = qScopeGuard([&] {
        if (!published) {
            FILE_DISPOSITION_INFO discard{TRUE};
            SetFileInformationByHandle(file, FileDispositionInfo, &discard, sizeof(discard));
        }
        CloseHandle(file);
    });
    DWORD flags = 0;
    DWORD written = 0;
    if (!GetVolumeInformationByHandleW(file, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0) ||
        !(flags & FILE_PERSISTENT_ACLS) || bytes.size() > MAXDWORD ||
        !WriteFile(file, bytes.constData(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
        written != bytes.size() || !FlushFileBuffers(file)) {
        return false;
    }

    // Keep the exclusive handle until the complete document has its final name.
    const auto name = QDir::toNativeSeparators(destination.absoluteFilePath()).toStdWString();
    const auto nameBytes = static_cast<DWORD>(name.size() * sizeof(wchar_t));
    std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + nameBytes);
    auto *rename = reinterpret_cast<FILE_RENAME_INFO *>(buffer.data());
    rename->ReplaceIfExists = TRUE;
    rename->FileNameLength = nameBytes;
    std::memcpy(rename->FileName, name.data(), nameBytes);
    published = SetFileInformationByHandle(file, FileRenameInfo, rename, static_cast<DWORD>(buffer.size()));
    return published;
#else
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
           file.write(bytes) == bytes.size() && file.commit();
#endif
}

QJsonDocument jsonDocumentFromBytes(const QByteArray &bytes) {
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError) {
        return {};
    }
    return doc;
}

QByteArray bearerValue(const QByteArray &value) {
    const QByteArray prefix = "Bearer ";
    if (value.size() >= prefix.size() &&
        value.left(prefix.size()).compare(prefix, Qt::CaseInsensitive) == 0) {
        return value.mid(prefix.size()).trimmed();
    }
    return {};
}

QString uniqueReportFileSuffix() {
    // Multiple requests (or publishers) can create reports in one millisecond.
    // Keep the readable timestamp without using it as the report's identity.
    return QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz") +
           '-' + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QJsonArray readLogTail(const QString &path, int maxLines) {
    QJsonArray lines;
    if (path.isEmpty() || maxLines <= 0) {
        return lines;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return lines;
    }

    constexpr qint64 kReadChunkBytes = 64 * 1024;
    constexpr qint64 kMaximumTailBytes = 2 * 1024 * 1024;
    QByteArray tail;
    qint64 position = file.size();
    qsizetype newlineCount = 0;
    while (position > 0 && newlineCount <= maxLines && tail.size() < kMaximumTailBytes) {
        const qint64 remainingCapacity = kMaximumTailBytes - tail.size();
        const qint64 bytesToRead = std::min({position, kReadChunkBytes, remainingCapacity});
        position -= bytesToRead;
        if (!file.seek(position)) {
            return {};
        }
        const QByteArray chunk = file.read(bytesToRead);
        if (chunk.size() != bytesToRead) {
            return {};
        }
        newlineCount += chunk.count('\n');
        tail.prepend(chunk);
    }

    if (position > 0) {
        const qsizetype firstCompleteLine = tail.indexOf('\n');
        if (firstCompleteLine < 0) {
            return lines;
        }
        tail.remove(0, firstCompleteLine + 1);
    }

    QStringList tailLines = QString::fromUtf8(tail).split('\n');
    if (!tailLines.isEmpty() && tailLines.constLast().isEmpty()) {
        tailLines.removeLast();
    }
    const qsizetype firstLine = std::max<qsizetype>(0, tailLines.size() - maxLines);
    for (qsizetype i = firstLine; i < tailLines.size(); ++i) {
        QString line = tailLines.at(i);
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        lines.append(line);
    }
    return lines;
}

}  // namespace

LocalControlServer::LocalControlServer(QObject *parent)
    : QObject(parent),
      server_(new QTcpServer(this)) {
    connect(server_, &QTcpServer::newConnection, this, [this]() {
        while (server_->hasPendingConnections()) {
            QTcpSocket *socket = server_->nextPendingConnection();
            if (buffers_.size() >= kMaxConnections) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            socket->setReadBufferSize(64 * 1024);
            buffers_.insert(socket, {});
            // An absolute deadline also bounds slow trickles and stalled readers.
            // The timer belongs to this socket and is canceled when it is deleted.
            QTimer::singleShot(kConnectionDeadlineMs, socket, [socket]() { socket->abort(); });
            connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                handleReadyRead(socket);
            });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
                buffers_.remove(socket);
                socket->deleteLater();
            });
        }
    });
}

LocalControlServer::~LocalControlServer() {
    stop();
}

bool LocalControlServer::start(const LocalControlServerConfig &config) {
    if (server_->isListening()) {
        return true;
    }

    config_ = config;
    if (config_.token.isEmpty()) {
        config_.token = generateToken();
    }
    if (config_.discoveryPath.isEmpty()) {
        config_.discoveryPath = defaultDiscoveryPath();
    }
    if (config_.reportDir.isEmpty()) {
        config_.reportDir = defaultReportDir();
    }

    if (!server_->listen(QHostAddress::LocalHost, config_.port)) {
        spdlog::warn("[LocalControl] Failed to listen on 127.0.0.1:{} ({})",
                     config_.port,
                     server_->errorString().toStdString());
        return false;
    }

    discoveryFileWritten_ = writeDiscoveryFile();
    if (!discoveryFileWritten_) {
        spdlog::warn("[LocalControl] Started but failed to write discovery file");
    }
    spdlog::info("[LocalControl] Listening on http://127.0.0.1:{} discovery={}",
                 port(),
                 config_.discoveryPath.toStdString());
    return true;
}

void LocalControlServer::stop() {
    if (!server_) {
        return;
    }
    if (server_->isListening()) {
        server_->close();
    }
    const auto sockets = buffers_.keys();
    for (QTcpSocket *socket : sockets) {
        if (socket) {
            socket->abort();
        }
    }
    buffers_.clear();
    removeDiscoveryFile();
}

bool LocalControlServer::isRunning() const {
    return server_ && server_->isListening();
}

quint16 LocalControlServer::port() const {
    return server_ ? server_->serverPort() : 0;
}

QString LocalControlServer::token() const {
    return config_.token;
}

QString LocalControlServer::discoveryPath() const {
    return config_.discoveryPath;
}

void LocalControlServer::setDiagnosticsProvider(DiagnosticsProvider provider) {
    diagnosticsProvider_ = std::move(provider);
}

void LocalControlServer::setWindowSourcesProvider(SourcesProvider provider) {
    windowSourcesProvider_ = std::move(provider);
}

void LocalControlServer::setCameraSourcesProvider(SourcesProvider provider) {
    cameraSourcesProvider_ = std::move(provider);
}

#ifdef __APPLE__
void LocalControlServer::setSyphonSourcesProvider(SourcesProvider provider) {
    syphonSourcesProvider_ = std::move(provider);
}
#endif

void LocalControlServer::setSpoutSourcesProvider(SourcesProvider provider) {
    spoutSourcesProvider_ = std::move(provider);
}

void LocalControlServer::setAudioInputSourcesProvider(SourcesProvider provider) {
    audioInputSourcesProvider_ = std::move(provider);
}

void LocalControlServer::setStopCallback(StopCallback callback) {
    stopCallback_ = std::move(callback);
}

void LocalControlServer::setQuitCallback(QuitCallback callback) {
    quitCallback_ = std::move(callback);
}

void LocalControlServer::setBitrateLimitCallback(BitrateLimitCallback callback) {
    bitrateLimitCallback_ = std::move(callback);
}

void LocalControlServer::setRefreshPeerTransportsCallback(RefreshPeerTransportsCallback callback) {
    refreshPeerTransportsCallback_ = std::move(callback);
}

QString LocalControlServer::defaultDiscoveryPath() {
    return appDataPath("control.json");
}

QString LocalControlServer::defaultReportDir() {
    return appDataPath("reports");
}

QString LocalControlServer::generateToken() {
    QByteArray bytes;
    bytes.reserve(32);
    for (int i = 0; i < 4; ++i) {
        const quint64 value = QRandomGenerator::global()->generate64();
        bytes.append(QByteArray::number(static_cast<qulonglong>(value), 16).rightJustified(16, '0'));
    }
    return QString::fromLatin1(bytes);
}

void LocalControlServer::handleReadyRead(QTcpSocket *socket) {
    if (!socket) {
        return;
    }
    auto buffer = buffers_.find(socket);
    if (buffer == buffers_.end()) {
        return;
    }
    buffer->append(socket->read(kMaxRequestBytes - buffer->size() + 1));
    if (buffer->size() > kMaxRequestBytes) {
        sendError(socket, 400, "Request too large");
        return;
    }

    HttpRequest request;
    if (!tryParseRequest(socket, request)) {
        return;
    }
    routeRequest(socket, request);
}

bool LocalControlServer::tryParseRequest(QTcpSocket *socket, HttpRequest &request) {
    QByteArray &buffer = buffers_[socket];
    const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd > kMaxHeaderBytes || (headerEnd < 0 && buffer.size() > kMaxHeaderBytes)) {
        sendError(socket, 400, "Headers too large");
        return false;
    }
    if (headerEnd < 0) {
        return false;
    }

    const QByteArray headerBytes = buffer.left(headerEnd);
    QList<QByteArray> lines = headerBytes.split('\n');
    if (lines.empty()) {
        sendError(socket, 400, "Malformed HTTP request");
        return false;
    }

    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (i < lines.size() - 1) {
            if (!lines[i].endsWith('\r')) {
                sendError(socket, 400, "Malformed HTTP line ending");
                return false;
            }
            lines[i].chop(1);
        }
    }
    const QList<QByteArray> requestLine = lines[0].split(' ');
    if (requestLine.size() != 3 || !isHttpToken(requestLine[0]) ||
        !requestLine[1].startsWith('/') ||
        std::any_of(requestLine[1].begin(), requestLine[1].end(), [](unsigned char c) { return c <= 0x20 || c == 0x7f; }) ||
        (requestLine[2] != "HTTP/1.1" && requestLine[2] != "HTTP/1.0")) {
        sendError(socket, 400, "Malformed HTTP request line");
        return false;
    }

    request.method = requestLine[0];
    request.path = QString::fromUtf8(requestLine[1]);
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray &line = lines[i];
        const qsizetype colon = line.indexOf(':');
        if (colon <= 0 || !isHttpToken(line.left(colon)) ||
            std::any_of(line.begin() + colon + 1, line.end(), [](unsigned char c) {
                return (c < 0x20 && c != '\t') || c == 0x7f;
            })) {
            sendError(socket, 400, "Malformed HTTP header");
            return false;
        }
        const QByteArray name = line.left(colon).toLower();
        if ((name == "content-length" || name == "authorization" || name == "x-game-capture-token" || name == "host") &&
            request.headers.contains(name)) {
            sendError(socket, 400, "Duplicate HTTP framing or authentication header");
            return false;
        }
        request.headers.insert(name, line.mid(colon + 1).trimmed());
    }

    // This API accepts fixed-length bodies only. Never interpret unsupported
    // transfer coding or invalid lengths as an empty request body.
    if (request.headers.contains("transfer-encoding")) {
        sendError(socket, 400, "Transfer-Encoding is not supported");
        return false;
    }
    qint64 contentLength = 0;
    if (request.headers.contains("content-length")) {
        const QByteArray value = request.headers.value("content-length");
        bool valid = false;
        contentLength = value.toLongLong(&valid);
        if (!valid || value.isEmpty() ||
            !std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            sendError(socket, 400, "Invalid Content-Length");
            return false;
        }
    }
    if (contentLength > kMaxRequestBytes - headerEnd - 4) {
        sendError(socket, 400, "Request too large");
        return false;
    }
    const qsizetype totalNeeded = headerEnd + 4 + static_cast<qsizetype>(contentLength);
    if (buffer.size() < totalNeeded) {
        return false;
    }
    request.body = buffer.mid(headerEnd + 4, static_cast<qsizetype>(contentLength));
    buffer.remove(0, totalNeeded);
    return true;
}

void LocalControlServer::routeRequest(QTcpSocket *socket, const HttpRequest &request) {
    const QUrl url(request.path);
    const QString path = url.path();

    if (request.method == "GET" && path == "/health") {
        sendJson(socket, 200, healthJson());
        return;
    }

    if (!isAuthorized(request)) {
        sendError(socket, 401, "Missing or invalid local control token");
        return;
    }

    if (request.method == "GET" && path == "/diagnostics") {
        if (!diagnosticsProvider_) {
            sendError(socket, 500, "Diagnostics provider unavailable");
            return;
        }
        sendJson(socket, 200, diagnosticsProvider_());
        return;
    }

    if (request.method == "GET" && path == "/schema") {
        sendJson(socket, 200, schemaJson());
        return;
    }

    if (uiCallback_ && path == "/ui" && (request.method == "GET" || request.method == "POST")) {
        QJsonObject action;
        if (request.method == "POST") {
            action = jsonDocumentFromBytes(request.body).object();
            if (!action.value("confirm").toBool() || action.value("control").toString().isEmpty()) {
                sendError(socket, 400, "Provide a control and confirm=true.");
                return;
            }
        }
        const auto result = uiCallback_(action);
        sendJson(socket, result.value("ok").toBool() ? 200 : 409, QJsonDocument(result).toJson(QJsonDocument::Compact));
        return;
    }

    if (request.method == "GET" && path == "/sources/windows") {
        sendJson(socket, 200, sourcesJson(windowSourcesProvider_));
        return;
    }
    if (request.method == "GET" && path == "/sources/cameras") {
        sendJson(socket, 200, sourcesJson(cameraSourcesProvider_));
        return;
    }
#ifdef __APPLE__
    if (request.method == "GET" && path == "/sources/syphon") {
        sendJson(socket, 200, sourcesJson(syphonSourcesProvider_));
        return;
    }
#endif
    if (request.method == "GET" && path == "/sources/spout") {
        sendJson(socket, 200, sourcesJson(spoutSourcesProvider_));
        return;
    }
    if (request.method == "GET" && path == "/sources/audio-inputs") {
        sendJson(socket, 200, sourcesJson(audioInputSourcesProvider_));
        return;
    }
    if (request.method == "GET" && path == "/logs/recent") {
        const QUrlQuery query(url);
        const int lines = std::clamp(query.hasQueryItem("lines")
                                         ? query.queryItemValue("lines").toInt()
                                         : kDefaultLogLines,
                                     1,
                                     2000);
        sendJson(socket, 200, recentLogJson(lines));
        return;
    }
    if (request.method == "POST" && path == "/commands") {
        const QJsonDocument doc = jsonDocumentFromBytes(request.body);
        if (!doc.isObject()) {
            sendError(socket, 400, "Expected JSON object command body");
            return;
        }
        const QJsonObject body = doc.object();
        const QString command = body.value("command").toString().trimmed();
        if (command == "stop") {
            if (stopCallback_) {
                stopCallback_();
            }
            sendJson(socket, 200, R"({"ok":true,"command":"stop"})");
            return;
        }
        if (command == "quit") {
            sendJson(socket, 200, R"({"ok":true,"command":"quit"})");
            QTimer::singleShot(100, this, [this]() {
                if (quitCallback_) {
                    quitCallback_();
                } else {
                    QCoreApplication::quit();
                }
            });
            return;
        }
        if (command == "export_diagnostics") {
            if (!diagnosticsProvider_) {
                sendError(socket, 500, "Diagnostics provider unavailable");
                return;
            }
            QString pathOut = body.value("path").toString();
            if (pathOut.isEmpty()) {
                QDir().mkpath(config_.reportDir);
                pathOut = QDir(config_.reportDir).filePath(QString("diagnostics-%1.json").arg(uniqueReportFileSuffix()));
            }
            if (!ensureParentDir(pathOut)) {
                sendError(socket, 500, "Could not create diagnostics output directory");
                return;
            }
            if (!saveDocument(pathOut, diagnosticsProvider_() + '\n')) {
                sendError(socket, 500, "Could not write diagnostics file");
                return;
            }
            QJsonObject response{{"ok", true}, {"command", command}, {"path", pathOut}};
            sendJson(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
            return;
        }
        if (command == "set_bitrate_limit") {
            const int kbps = body.value("kbps").toInt(-1);
            if (kbps != 0 && (kbps < 250 || kbps > 100000)) {
                sendError(socket, 400, "Use an integer bitrate in kbps or 0 to restore the configured target.");
                return;
            }
            if (!bitrateLimitCallback_ || !bitrateLimitCallback_(kbps)) {
                sendError(socket, 409, "Enable live tuning on a compatible direct H.264 stream and stay within its configured bitrate.");
                return;
            }
            const QJsonObject result{{"ok", true}, {"command", command}, {"kbps", kbps}};
            sendJson(socket, 200, QJsonDocument(result).toJson(QJsonDocument::Compact));
            return;
        }
        if (command == "refresh_peer_transports") {
            if (!refreshPeerTransportsCallback_) {
                sendError(socket, 500, "Peer transport refresh callback unavailable");
                return;
            }
            const int acceptedPeerCount = refreshPeerTransportsCallback_();
            QJsonObject response{
                {"ok", acceptedPeerCount > 0},
                {"command", command},
                {"accepted_peer_count", acceptedPeerCount},
            };
            sendJson(socket,
                     acceptedPeerCount > 0 ? 200 : 409,
                     QJsonDocument(response).toJson(QJsonDocument::Compact));
            return;
        }
        if (command == "issue_report") {
            const QByteArray response = issueReportJson(request.body);
            const QJsonDocument responseDoc = jsonDocumentFromBytes(response);
            const bool created = responseDoc.isObject() && responseDoc.object().value("ok").toBool();
            sendJson(socket, created ? 201 : 500, response);
            return;
        }
        sendError(socket, 400, "Unknown command");
        return;
    }

    sendError(socket, 404, "Unknown local control endpoint");
}

bool LocalControlServer::isAuthorized(const HttpRequest &request) const {
    if (config_.token.isEmpty()) {
        return false;
    }
    const QByteArray authToken = bearerValue(request.headers.value("authorization"));
    if (QString::fromUtf8(authToken) == config_.token) {
        return true;
    }
    return QString::fromUtf8(request.headers.value("x-game-capture-token")) == config_.token;
}

void LocalControlServer::sendJson(QTcpSocket *socket, int status, const QByteArray &body) {
    // Exactly one request per connection, including while a response drains.
    disconnect(socket, &QTcpSocket::readyRead, this, nullptr);
    buffers_[socket].clear();
    const QByteArray response =
        "HTTP/1.1 " + QByteArray::number(status) + " " + reasonPhrase(status) + "\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" +
        body;
    socket->write(response);
    socket->disconnectFromHost();
}

void LocalControlServer::sendError(QTcpSocket *socket, int status, const QString &message) {
    QJsonObject error{{"ok", false}, {"error", message}};
    sendJson(socket, status, QJsonDocument(error).toJson(QJsonDocument::Compact));
}

QByteArray LocalControlServer::healthJson() const {
    QJsonObject health{
        {"ok", true},
        {"schema", "game-capture-local-control-v1"},
        {"pid", QCoreApplication::applicationPid()},
        {"version", QString(APP_VERSION)},
        {"port", static_cast<int>(port())},
        {"auth", "bearer"},
    };
    return QJsonDocument(health).toJson(QJsonDocument::Compact);
}

QByteArray LocalControlServer::schemaJson() const {
    QJsonObject root;
    root["ok"] = true;
    root["schema"] = "game-capture-local-control-v1";
    root["transport"] = "http-json-loopback";
    root["auth"] = "Authorization: Bearer <token>";
    root["notes"] = "Local control is opt-in, bound to 127.0.0.1, and intended for same-user automation.";
    root["endpoints"] = QJsonArray{
        QJsonObject{{"method", "GET"}, {"path", "/health"}, {"auth_required", false}},
        QJsonObject{{"method", "GET"}, {"path", "/schema"}, {"auth_required", true}},
        QJsonObject{{"method", "GET"}, {"path", "/diagnostics"}, {"auth_required", true}},
        QJsonObject{{"method", "GET"}, {"path", "/sources/windows"}, {"auth_required", true}},
        QJsonObject{{"method", "GET"}, {"path", "/sources/cameras"}, {"auth_required", true}},
#ifdef __APPLE__
        QJsonObject{{"method", "GET"}, {"path", "/sources/syphon"}, {"auth_required", true}},
#endif
        QJsonObject{{"method", "GET"}, {"path", "/sources/spout"}, {"auth_required", true}},
        QJsonObject{{"method", "GET"}, {"path", "/sources/audio-inputs"}, {"auth_required", true}},
        QJsonObject{{"method", "GET"}, {"path", "/logs/recent?lines=250"}, {"auth_required", true}},
        QJsonObject{{"method", "POST"}, {"path", "/commands"}, {"auth_required", true}},
    };
    if (uiCallback_) {
        auto endpoints = root.value("endpoints").toArray();
        for (const auto method : {"GET", "POST"}) {
            endpoints.append(QJsonObject{{"method", method}, {"path", "/ui"}, {"auth_required", true}});
        }
        root["endpoints"] = endpoints;
    }
    root["commands"] = QJsonArray{
        QJsonObject{
            {"command", "stop"},
            {"description", "Stop the active stream and capture without closing the app."},
            {"body", QJsonObject{{"command", "stop"}}},
        },
        QJsonObject{
            {"command", "quit"},
            {"description", "Stop capture/stream state through the app callback, then quit the process."},
            {"body", QJsonObject{{"command", "quit"}}},
        },
        QJsonObject{
            {"command", "export_diagnostics"},
            {"description", "Write the current diagnostics JSON to the provided path or the default reports folder."},
            {"body", QJsonObject{{"command", "export_diagnostics"}, {"path", "<optional-path>"}}},
        },
        QJsonObject{
            {"command", "set_bitrate_limit"},
            {"description", "Limit live video bitrate for this session with live tuning enabled. Use 0 to reset."},
            {"body", QJsonObject{{"command", "set_bitrate_limit"}, {"kbps", 2500}}},
        },
        QJsonObject{
            {"command", "refresh_peer_transports"},
            {"description", "Rebuild each active peer transport while preserving its logical VDO.Ninja peer session."},
            {"body", QJsonObject{{"command", "refresh_peer_transports"}}},
        },
        QJsonObject{
            {"command", "issue_report"},
            {"description", "Write diagnostics, recent logs, and optional notes to a report JSON file."},
            {"body", QJsonObject{{"command", "issue_report"}, {"notes", "<optional-notes>"}}},
        },
    };
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QByteArray LocalControlServer::sourcesJson(const SourcesProvider &provider) const {
    QJsonObject root{{"ok", true}, {"sources", provider ? provider() : QJsonArray{}}};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QByteArray LocalControlServer::recentLogJson(int maxLines) const {
    QJsonObject root{
        {"ok", true},
        {"path", config_.logPath},
        {"lines", readLogTail(config_.logPath, maxLines)},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QByteArray LocalControlServer::issueReportJson(const QByteArray &requestBody) {
    const QJsonDocument commandDoc = jsonDocumentFromBytes(requestBody);
    const QJsonObject command = commandDoc.isObject() ? commandDoc.object() : QJsonObject{};
    if (!QDir(config_.reportDir).exists() && !QDir().mkpath(config_.reportDir)) {
        QJsonObject error{{"ok", false}, {"error", "Could not create issue report directory"}, {"path", config_.reportDir}};
        return QJsonDocument(error).toJson(QJsonDocument::Compact);
    }
    const QString reportPath = QDir(config_.reportDir).filePath(QString("issue-report-%1.json").arg(uniqueReportFileSuffix()));

    QJsonObject report;
    report["schema"] = "game-capture-issue-report-v1";
    report["generated_utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    report["notes"] = command.value("notes").toString();
    report["log_path"] = config_.logPath;
    report["log_tail"] = readLogTail(config_.logPath, kDefaultLogLines);

    if (diagnosticsProvider_) {
        const QJsonDocument diagnosticsDoc = jsonDocumentFromBytes(diagnosticsProvider_());
        report["diagnostics"] = diagnosticsDoc.isObject() ? diagnosticsDoc.object() : QJsonObject{};
    }

    if (!saveDocument(reportPath, QJsonDocument(report).toJson(QJsonDocument::Indented) + '\n')) {
        QJsonObject error{{"ok", false}, {"error", "Could not write issue report"}, {"path", reportPath}};
        return QJsonDocument(error).toJson(QJsonDocument::Compact);
    }

    QJsonObject response{{"ok", true}, {"command", "issue_report"}, {"path", reportPath}};
    return QJsonDocument(response).toJson(QJsonDocument::Compact);
}

bool LocalControlServer::writeDiscoveryFile() {
    if (config_.discoveryPath.isEmpty() || !ensureParentDir(config_.discoveryPath)) {
        return false;
    }
    // Serialize replacement and ownership-checked cleanup across app instances.
    QLockFile lock(config_.discoveryPath + ".lock");
    if (!lock.tryLock(100)) {
        return false;
    }
    QJsonObject root{
        {"schema", "game-capture-local-control-v1"},
        {"pid", QCoreApplication::applicationPid()},
        {"version", QString(APP_VERSION)},
        {"host", "127.0.0.1"},
        {"port", static_cast<int>(port())},
        {"base_url", QString("http://127.0.0.1:%1").arg(port())},
        {"token", config_.token},
        {"auth_header", "Authorization: Bearer <token>"},
        {"created_utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"endpoints", QJsonArray{
            "/health",
            "/diagnostics",
            "/schema",
            "/sources/windows",
            "/sources/cameras",
#ifdef __APPLE__
            "/sources/syphon",
#endif
            "/sources/spout",
            "/sources/audio-inputs",
            "/logs/recent",
            "/commands",
        }},
        {"commands", QJsonArray{"stop", "quit", "export_diagnostics", "refresh_peer_transports", "set_bitrate_limit", "issue_report"}},
    };
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented) + '\n';
    if (!saveDocument(config_.discoveryPath, bytes)) {
        return false;
    }
    discoveryFileContents_ = bytes;
    return true;
}

void LocalControlServer::removeDiscoveryFile() {
    if (config_.discoveryPath.isEmpty() || !discoveryFileWritten_) {
        return;
    }
    discoveryFileWritten_ = false;
    QLockFile lock(config_.discoveryPath + ".lock");
    if (!lock.tryLock(100)) {
        return;
    }
    QFile file(config_.discoveryPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const bool ownsFile = file.readAll() == discoveryFileContents_;
    file.close();
    if (ownsFile) {
        QFile::remove(config_.discoveryPath);
    }
}

}  // namespace versus::control
