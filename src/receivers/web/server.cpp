#include "server.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QResource>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <unistd.h>
#include <utility>

static void initServerWebAssetsResource()
{
    static const bool initialized = [] {
        Q_INIT_RESOURCE(web_assets);
        return true;
    }();
    (void)initialized;
}

namespace WebReport {
namespace {

constexpr QByteArrayView kSessionCookieName = "qldm_session";

QByteArray readWebResource(const QString &path)
{
    initServerWebAssetsResource();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool parseDeviceId(const QString &id, int &indexOut)
{
    if (id.size() < 2 || id.at(0) != QLatin1Char('d') || id.size() > 10)
        return false;
    qint64 number = 0;
    for (qsizetype i = 1; i < id.size(); ++i) {
        const QChar c = id.at(i);
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
            return false;
        number = number * 10 + (c.unicode() - '0');
        if (number > Collection::Selection::maxDevices)
            return false;
    }
    if (number < 1)
        return false;
    indexOut = static_cast<int>(number - 1);
    return true;
}

} // namespace

QByteArray WebServer::randomHex(int numBytes)
{
    QByteArray raw(numBytes, Qt::Uninitialized);
    auto *gen = QRandomGenerator::system();
    int offset = 0;
    while (offset < numBytes) {
        const quint32 word = gen->generate();
        const int take = std::min(4, numBytes - offset);
        for (int i = 0; i < take; ++i)
            raw[offset + i] = static_cast<char>((word >> (i * 8)) & 0xffU);
        offset += take;
    }
    return raw.toHex();
}

HttpResponse WebServer::jsonResponse(int status, const QByteArray &reason, const QByteArray &body)
{
    return {status, reason, QByteArrayLiteral("application/json; charset=utf-8"), body, {}};
}

HttpResponse WebServer::plainResponse(int status, const QByteArray &reason, const QByteArray &message)
{
    return {status, reason, QByteArrayLiteral("text/plain; charset=utf-8"), message, {}};
}

WebServer::WebServer(WebServerConfig config, QObject *parent)
    : QObject(parent), config_(std::move(config)), server_(this), worker_(config_)
{
    clock_.start();
    // Authentication is mandatory under root and cannot be disabled.
    requireAuth_ = config_.requireAuth || (geteuid() == 0);
    if (requireAuth_)
        accessCode_ = config_.accessCode.isEmpty() ? randomHex(16) : config_.accessCode;
    connect(&worker_, &QThread::finished, this, &WebServer::onWorkerFinished, Qt::QueuedConnection);
    connect(&server_, &QTcpServer::newConnection, this, &WebServer::onNewConnection);
}

WebServer::~WebServer()
{
    shutdown();
}

bool WebServer::start(QString *errorOut)
{
    if (server_.isListening())
        return true;
    shutdownRequested_ = false;
    // Bind strictly to loopback (127.0.0.1). Remote binding is never supported.
    if (!server_.listen(QHostAddress::LocalHost, config_.port)) {
        if (errorOut)
            *errorOut = server_.errorString();
        return false;
    }
    return true;
}

void WebServer::shutdown()
{
    shutdownRequested_ = true;
    if (server_.isListening())
        server_.close();

    worker_.requestInterruption();
    scopeJob_.stop(QStringLiteral("cancelled"));
    exportJob_.stop(QStringLiteral("cancelled"));
    pendingBulk_.reset();
    refreshWaiters_.clear();
    deviceQueue_.clear();
    activeDeviceReply_ = {};
    refreshPending_ = false;

    const auto sockets = activeSockets_.values();
    activeSockets_.clear();
    for (QTcpSocket *socket : sockets) {
        if (socket) {
            socket->disconnect(this);
            socket->abort();
            socket->deleteLater();
        }
    }

    worker_.wait();
    worker_.result.reset();
}

quint16 WebServer::port() const
{
    return server_.isListening() ? server_.serverPort() : 0;
}

QString WebServer::url() const
{
    return server_.isListening()
        ? QStringLiteral("http://127.0.0.1:%1/").arg(server_.serverPort())
        : QString();
}

void WebServer::onNewConnection()
{
    while (QTcpSocket *socket = server_.nextPendingConnection()) {
        if (shutdownRequested_ || activeSockets_.size() >= config_.maxConnections) {
            socket->write(formatHttpResponse(plainResponse(503, "Service Unavailable", "Too many connections\n")));
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        activeSockets_.insert(socket);
        socket->setReadBufferSize(maxHttpHeaderSectionBytes + maxHttpBodyBytes + 5);

        auto buffer = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);
        auto *timer = new QTimer(socket);
        timer->setSingleShot(true);
        timer->setInterval(config_.requestTimeoutMs);
        connect(timer, &QTimer::timeout, socket, [this, socket, handled] {
            if (*handled)
                return;
            *handled = true;
            sendResponse(socket, plainResponse(408, "Request Timeout", "Request timed out\n"));
        });
        timer->start();

        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            activeSockets_.remove(socket);
            socket->deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer, handled, timer] {
            if (*handled)
                return;
            const qsizetype limit = maxHttpHeaderSectionBytes + maxHttpBodyBytes + 4;
            const QByteArray chunk = socket->read(limit - buffer->size() + 1);
            buffer->append(chunk);
            if (buffer->size() > limit) {
                *handled = true;
                timer->stop();
                sendResponse(socket, plainResponse(413, "Payload Too Large", "Request exceeds size limits\n"));
                return;
            }
            const HttpParseResult parsed = parseHttpRequest(*buffer);
            if (parsed.status == HttpParseStatus::Incomplete)
                return;
            *handled = true;
            timer->stop();
            switch (parsed.status) {
            case HttpParseStatus::Complete:
                handleRequest(socket, parsed.request);
                return;
            case HttpParseStatus::TooLarge:
                sendResponse(socket, plainResponse(413, "Payload Too Large", "Request exceeds size limits\n"));
                return;
            case HttpParseStatus::MethodNotAllowed: {
                HttpResponse resp = plainResponse(405, "Method Not Allowed", "Only GET, HEAD and POST are supported\n");
                resp.extraHeaders.append({QByteArrayLiteral("Allow"), QByteArrayLiteral("GET, HEAD, POST")});
                sendResponse(socket, resp);
                return;
            }
            case HttpParseStatus::UnsupportedTransferEncoding:
                sendResponse(socket, plainResponse(501, "Not Implemented", "Transfer-Encoding is not supported\n"));
                return;
            case HttpParseStatus::BadRequest:
            case HttpParseStatus::Incomplete:
                sendResponse(socket, plainResponse(400, "Bad Request", "Malformed HTTP request\n"));
                return;
            }
        });
    }
}

void WebServer::sendResponse(QTcpSocket *socket, const HttpResponse &response, bool headOnly)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState)
        return;
    // Bound the lifetime of queued output when a client stops reading.
    QTimer::singleShot(60000, socket, [socket] { socket->abort(); });
    socket->write(formatHttpResponse(response, headOnly));
    socket->disconnectFromHost();
}

bool WebServer::isAuthenticated(const HttpRequest &req) const
{
    if (sessionCookie_.isEmpty())
        return false;
    const QByteArray provided = extractCookie(req.headers.value("cookie"), kSessionCookieName);
    return constantTimeEqual(provided, sessionCookie_);
}

bool WebServer::hasValidCsrf(const HttpRequest &req) const
{
    if (csrfToken_.isEmpty())
        return false;
    if (req.headers.value("x-qldm-request") != "1")
        return false;
    return constantTimeEqual(req.headers.value("x-qldm-csrf"), csrfToken_);
}

QByteArray WebServer::renderUnlockHtml(bool failed, bool rateLimited) const
{
    QByteArray notice;
    if (rateLimited)
        notice = QByteArrayLiteral("<p class=\"notice\">Too many failed attempts. Wait a few seconds and try again.</p>");
    else if (failed)
        notice = QByteArrayLiteral("<p class=\"notice\">Invalid access code. Check the terminal where the server was launched.</p>");
    return QByteArrayLiteral(
        "<!doctype html>\n"
        "<html lang=\"en\">\n"
        "<meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
        "<meta name=\"color-scheme\" content=\"light dark\">\n"
        "<meta name=\"referrer\" content=\"no-referrer\">\n"
        "<title>Unlock · QLinuxDeviceManager</title>\n"
        "<link rel=\"stylesheet\" href=\"/assets/style.css\">\n"
        "<header><strong>QLinuxDeviceManager</strong></header>\n"
        "<main><section class=\"auth-card\">"
        "<h1>Local Hardware Browser</h1>"
        "<p>Enter the per-launch access code printed in the terminal. Credentials stay out of URLs and logs.</p>")
        + notice
        + QByteArrayLiteral(
        "<form method=\"post\" action=\"/api/auth\">"
        "<label for=\"code\">Access code</label>"
        "<input id=\"code\" name=\"code\" type=\"password\" autocomplete=\"off\" required autofocus>"
        "<button type=\"submit\">Unlock</button>"
        "</form></section></main>\n</html>\n");
}

QByteArray WebServer::renderLiveIndexHtml() const
{
    QByteArray html = readWebResource(QStringLiteral(":/web/index.html"));
    if (html.isEmpty())
        return {};
    const QByteArray styleTag = QByteArrayLiteral("<style>/* STYLE */</style>");
    const qsizetype stylePos = html.indexOf(styleTag);
    const QByteArray snapTag = QByteArrayLiteral("<script id=\"snapshot\" type=\"application/json\">DATA</script>");
    const qsizetype snapPos = stylePos >= 0 ? html.indexOf(snapTag, stylePos + styleTag.size()) : -1;
    const QByteArray endHtml = QByteArrayLiteral("</html>");
    const qsizetype endPos = snapPos >= 0 ? html.indexOf(endHtml, snapPos + snapTag.size()) : -1;
    if (stylePos < 0 || snapPos < 0 || endPos < 0)
        return {};

    QByteArray out;
    out.reserve(html.size() + 256);
    out.append(html.constData(), stylePos);
    out.append("<meta name=\"referrer\" content=\"no-referrer\">\n");
    out.append("<meta name=\"qldm-csrf\" content=\"");
    out.append(csrfToken_);
    out.append("\">\n<link rel=\"stylesheet\" href=\"/assets/style.css\">");
    const qsizetype afterStyle = stylePos + styleTag.size();
    out.append(html.constData() + afterStyle, snapPos - afterStyle);
    out.append("<script src=\"/assets/provider.js\" defer></script>\n"
               "<script src=\"/assets/browser.js\" defer></script>\n"
               "<script src=\"/assets/live.js\" defer></script>\n");
    out.append(html.constData() + endPos, html.size() - endPos);
    return out;
}

void WebServer::handleRequest(QTcpSocket *socket, const HttpRequest &req)
{
    const bool headOnly = (req.method == "HEAD");
    const QByteArray host = req.headers.value("host");
    if (!validateLoopbackHost(host, port())) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid Host header\n"), headOnly);
        return;
    }

    const bool isPost = (req.method == "POST");
    const bool isRootNav = !isPost && req.path == QLatin1String("/");
    const QByteArray fetchSite = req.headers.value("sec-fetch-site");
    if (!validateFetchSite(fetchSite, isRootNav)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Cross-site request rejected\n"), headOnly);
        return;
    }
    if (!validateOrigin(req.headers.value("origin"), host, isPost, fetchSite, isRootNav)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Cross-origin request rejected\n"), headOnly);
        return;
    }

    if (req.path == QLatin1String("/")) {
        if (isPost) {
            sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
            return;
        }
        if (requireAuth_ && !isAuthenticated(req)) {
            const bool failed = req.query.value(QStringLiteral("auth")) == QLatin1String("failed");
            const bool limited = req.query.value(QStringLiteral("auth")) == QLatin1String("limited");
            sendResponse(socket, {200, "OK", "text/html; charset=utf-8", renderUnlockHtml(failed, limited), {}}, headOnly);
            return;
        }
        HttpResponse resp{200, "OK", "text/html; charset=utf-8", {}, {}};
        if (!requireAuth_ && !isAuthenticated(req)) {
            if (sessionCookie_.isEmpty()) {
                sessionCookie_ = randomHex(32);
                csrfToken_ = randomHex(32);
            }
            resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"),
                kSessionCookieName.toByteArray() + "=" + sessionCookie_
                + "; HttpOnly; SameSite=Strict; Path=/"});
        }
        resp.body = renderLiveIndexHtml();
        if (resp.body.isEmpty()) {
            sendResponse(socket, plainResponse(500, "Internal Server Error", "Embedded browser assets unavailable\n"), headOnly);
            return;
        }
        sendResponse(socket, resp, headOnly);
        return;
    }

    if (!isPost && req.path == QLatin1String("/assets/style.css")) {
        sendResponse(socket, {200, "OK", "text/css; charset=utf-8", readWebResource(QStringLiteral(":/web/style.css")), {}}, headOnly);
        return;
    }
    if (!isPost && (req.path == QLatin1String("/assets/provider.js")
                    || req.path == QLatin1String("/assets/browser.js")
                    || req.path == QLatin1String("/assets/live.js"))) {
        if (!isAuthenticated(req)) {
            sendResponse(socket, plainResponse(401, "Unauthorized", "Authentication required\n"), headOnly);
            return;
        }
        const QString name = req.path.mid(8); // after "/assets/"
        sendResponse(socket, {200, "OK", "application/javascript; charset=utf-8",
                              readWebResource(QStringLiteral(":/web/") + name), {}}, headOnly);
        return;
    }

    if (req.path == QLatin1String("/api/auth")) {
        if (!requireAuth_) {
            sendResponse(socket, plainResponse(404, "Not Found", "Not found\n"), headOnly);
            return;
        }
        handleAuth(socket, req);
        return;
    }

    if (!isAuthenticated(req)) {
        sendResponse(socket, jsonResponse(401, "Unauthorized", QByteArrayLiteral("{\"error\":\"unauthorized\"}")), headOnly);
        return;
    }

    if (req.path == QLatin1String("/api/logout")) {
        handleLogout(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/inventory")) {
        handleInventory(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/system")) {
        handleSystem(socket, req);
        return;
    }
    if (req.path.startsWith(QLatin1String("/api/device/"))) {
        handleDevice(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/refresh") || req.path == QLatin1String("/api/options")) {
        handleRefresh(socket, req);
        return;
    }
    if (req.path == QLatin1String("/api/scope") || req.path == QLatin1String("/api/export")) {
        handleJobStart(socket, req);
        return;
    }
    const bool scope = req.path.startsWith(QLatin1String("/api/scope/"));
    if (scope || req.path.startsWith(QLatin1String("/api/export/"))) {
        if (!scope && req.path.endsWith(QLatin1String("/file")))
            handleExportFile(socket, req);
        else
            handleJob(socket, req, scope);
        return;
    }

    sendResponse(socket, plainResponse(404, "Not Found", "Not found\n"), headOnly);
}

void WebServer::handleAuth(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    const bool wantsJson = req.headers.value("content-type").toLower().startsWith("application/json");
    const qint64 now = clock_.elapsed();
    if (now < authBlockedUntilMs_) {
        if (wantsJson) {
            HttpResponse resp = jsonResponse(429, "Too Many Requests", QByteArrayLiteral("{\"error\":\"rate_limited\"}"));
            resp.extraHeaders.append({QByteArrayLiteral("Retry-After"), QByteArrayLiteral("5")});
            sendResponse(socket, resp);
        } else {
            HttpResponse resp = plainResponse(303, "See Other", {});
            resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/?auth=limited")});
            sendResponse(socket, resp);
        }
        return;
    }

    QByteArray providedCode;
    if (wantsJson) {
        const QJsonObject obj = QJsonDocument::fromJson(req.body).object();
        providedCode = obj.value(QStringLiteral("code")).toString().trimmed().toUtf8();
    } else {
        const QUrlQuery form(QString::fromUtf8(req.body));
        providedCode = form.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded).trimmed().toUtf8();
    }

    if (!constantTimeEqual(providedCode, accessCode_)) {
        ++authFailures_;
        if (authFailures_ >= config_.authFailureLimit) {
            authBlockedUntilMs_ = now + config_.authCooldownMs;
            authFailures_ = 0;
        }
        if (wantsJson) {
            sendResponse(socket, jsonResponse(401, "Unauthorized", QByteArrayLiteral("{\"error\":\"invalid_code\"}")));
        } else {
            HttpResponse resp = plainResponse(303, "See Other", {});
            resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/?auth=failed")});
            sendResponse(socket, resp);
        }
        return;
    }

    authFailures_ = 0;
    authBlockedUntilMs_ = 0;
    sessionCookie_ = randomHex(32);
    csrfToken_ = randomHex(32);
    const QByteArray cookie = kSessionCookieName.toByteArray() + "=" + sessionCookie_
        + "; HttpOnly; SameSite=Strict; Path=/";
    if (wantsJson) {
        HttpResponse resp = jsonResponse(200, "OK",
            Serializer::encode(QJsonObject{{"authenticated", true}, {"csrf", QString::fromLatin1(csrfToken_)}}));
        resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"), cookie});
        sendResponse(socket, resp);
    } else {
        HttpResponse resp = plainResponse(303, "See Other", {});
        resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"), cookie});
        resp.extraHeaders.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/")});
        sendResponse(socket, resp);
    }
}

void WebServer::handleLogout(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    sessionCookie_.clear();
    csrfToken_.clear();
    HttpResponse resp = jsonResponse(200, "OK", QByteArrayLiteral("{\"authenticated\":false}"));
    resp.extraHeaders.append({QByteArrayLiteral("Set-Cookie"),
                              kSessionCookieName.toByteArray() + "=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0"});
    sendResponse(socket, resp);
}

void WebServer::handleInventory(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    if (snapshot_) {
        sendResponse(socket, jsonResponse(200, "OK", snapshot_->inventoryJson), headOnly);
        return;
    }
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"), headOnly);
        return;
    }
    refreshWaiters_.append({socket, headOnly, {}, -1});
    if (!worker_.refreshing()) {
        refreshPending_ = true;
        pumpWorker();
    }
}

void WebServer::handleSystem(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString rev = req.query.value(QStringLiteral("revision"));
    if (!snapshot_ || rev != currentRevision()) {
        sendResponse(socket, jsonResponse(200, "OK", staleJson(QStringLiteral("pc"))), headOnly);
        return;
    }
    sendResponse(socket, jsonResponse(200, "OK", snapshot_->systemJson), headOnly);
}

void WebServer::handleDevice(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method == "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use GET\n"));
        return;
    }
    const bool headOnly = (req.method == "HEAD");
    const QString id = req.path.mid(12); // after "/api/device/"
    int index = -1;
    if (!parseDeviceId(id, index)) {
        sendResponse(socket, plainResponse(400, "Bad Request", "Invalid device identifier\n"), headOnly);
        return;
    }
    const QString rev = req.query.value(QStringLiteral("revision"));
    if (!snapshot_ || rev != currentRevision()) {
        sendResponse(socket, jsonResponse(200, "OK", staleJson(id)), headOnly);
        return;
    }
    if (index < 0 || index >= snapshot_->selection.devices().size()) {
        sendResponse(socket, jsonResponse(200, "OK", errorJson(id, QStringLiteral("Unknown device identifier"))), headOnly);
        return;
    }

    evictExpiredCache();
    const auto cached = deviceCache_.constFind(index);
    if (cached != deviceCache_.cend()) {
        sendResponse(socket, jsonResponse(200, "OK", cached->json), headOnly);
        return;
    }

    if (bulkBusy()) {
        sendResponse(socket, jsonResponse(503, "Service Unavailable",
            errorJson(id, QStringLiteral("Bulk collection or export is in progress"))), headOnly);
        return;
    }
    if (deviceQueue_.size() >= config_.maxPendingDeviceRequests) {
        sendResponse(socket, jsonResponse(503, "Service Unavailable",
            errorJson(id, QStringLiteral("Too many pending device requests"))), headOnly);
        return;
    }

    deviceQueue_.enqueue({socket, headOnly, rev, index});
    pumpWorker();
}

void WebServer::handleRefresh(QTcpSocket *socket, const HttpRequest &req)
{
    if (req.method != "POST") {
        sendResponse(socket, plainResponse(405, "Method Not Allowed", "Use POST\n"));
        return;
    }
    if (!hasValidCsrf(req)) {
        sendResponse(socket, plainResponse(403, "Forbidden", "Invalid CSRF token\n"));
        return;
    }
    if (refreshWaiters_.size() >= config_.maxConnections) {
        sendResponse(socket, plainResponse(503, "Service Unavailable", "Server busy\n"));
        return;
    }

    if (req.path == QLatin1String("/api/options")) {
        const QJsonObject body = QJsonDocument::fromJson(req.body).object();
        if (body.contains(QStringLiteral("redact")) && body.value(QStringLiteral("redact")).isBool())
            config_.redact = body.value(QStringLiteral("redact")).toBool();
        if (body.contains(QStringLiteral("showAll")) && body.value(QStringLiteral("showAll")).isBool())
            config_.showAll = body.value(QStringLiteral("showAll")).toBool();
    }
    if (snapshot_) {
        previousDevices_ = snapshot_->devices;
        generation_ = snapshot_->generation;
        snapshot_.reset();
    }
    deviceCache_.clear();
    cacheBytes_ = 0;
    pendingBulk_.reset();
    scopeJob_.stop(QStringLiteral("stale"));
    exportJob_.stop(QStringLiteral("stale"));
    while (!deviceQueue_.isEmpty()) {
        const auto queued = deviceQueue_.dequeue();
        if (queued.socket)
            sendResponse(queued.socket, jsonResponse(200, "OK", staleJson(QStringLiteral("d%1").arg(queued.deviceIndex + 1))), queued.headOnly);
    }

    refreshWaiters_.append({socket, false, {}, -1});
    if (!worker_.refreshing())
        worker_.requestInterruption();
    refreshPending_ = true;
    pumpWorker();
}

void WebServer::evictExpiredCache()
{
    const qint64 now = clock_.elapsed();
    for (auto it = deviceCache_.begin(); it != deviceCache_.end();) {
        if (now - it->storedAtMs >= config_.cacheTtlMs) {
            cacheBytes_ -= it->json.size();
            it = deviceCache_.erase(it);
        } else {
            ++it;
        }
    }
}

void WebServer::storeCachedDevice(int index, const QByteArray &json)
{
    if (config_.maxCachedDevices <= 0 || json.isEmpty() || json.size() > config_.maxCacheBytes)
        return;
    evictExpiredCache();
    if (const auto existing = deviceCache_.find(index); existing != deviceCache_.end()) {
        cacheBytes_ -= existing->json.size();
        deviceCache_.erase(existing);
    }
    while (deviceCache_.size() >= config_.maxCachedDevices
           || json.size() > config_.maxCacheBytes - cacheBytes_) {
        auto oldest = deviceCache_.end();
        for (auto it = deviceCache_.begin(); it != deviceCache_.end(); ++it)
            if (oldest == deviceCache_.end() || it->storedAtMs < oldest->storedAtMs)
                oldest = it;
        if (oldest == deviceCache_.end())
            break;
        cacheBytes_ -= oldest->json.size();
        deviceCache_.erase(oldest);
    }
    deviceCache_.insert(index, {json, clock_.elapsed()});
    cacheBytes_ += json.size();
}

QByteArray WebServer::staleJson(const QString &id) const
{
    return Serializer::encode(QJsonObject{
        {"version", 1},
        {"revision", currentRevision()},
        {"id", id},
        {"error", QStringLiteral("stale")},
    });
}

QByteArray WebServer::errorJson(const QString &id, const QString &message) const
{
    return Serializer::encode(QJsonObject{
        {"version", 1},
        {"revision", currentRevision()},
        {"id", id},
        {"error", QStringLiteral("missing")},
        {"message", message},
    });
}

} // namespace WebReport
