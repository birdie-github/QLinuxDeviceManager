#include "core/fileread.h"
#include "receivers/iconfiles.h"
#include "receivers/web/http.h"
#include "receivers/web/package.h"
#include "receivers/web/serialize.h"
#include "receivers/web/server.h"
#include "receivers/web/runtimeport.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct RawReply {
    int status = 0;
    QByteArray rawHeaders;
    QHash<QByteArray, QByteArray> headers;
    QVector<QByteArray> setCookies;
    QByteArray body;
    bool ok = false;
};

RawReply sendRawRequest(quint16 port, const QByteArray &payload, int timeoutMs = 5000, bool fragment = false)
{
    RawReply reply;
    QTcpSocket sock;
    QByteArray raw;
    bool done = false;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] { loop.quit(); });
    QObject::connect(&sock, &QTcpSocket::connected, &loop, [&] {
        if (fragment) {
            sock.write(payload.left(payload.size() - 1));
            QTimer::singleShot(10, &loop, [&] { sock.write(payload.right(1)); });
        } else {
            sock.write(payload);
        }
        sock.flush();
    });
    QObject::connect(&sock, &QTcpSocket::readyRead, &loop, [&] { raw.append(sock.readAll()); });
    QObject::connect(&sock, &QTcpSocket::disconnected, &loop, [&] {
        raw.append(sock.readAll());
        done = true;
        loop.quit();
    });
    QObject::connect(&sock, &QTcpSocket::errorOccurred, &loop, [&](QAbstractSocket::SocketError) {
        if (sock.state() == QAbstractSocket::UnconnectedState) {
            raw.append(sock.readAll());
            done = !raw.isEmpty();
            loop.quit();
        }
    });
    timer.start(timeoutMs);
    sock.connectToHost(QHostAddress::LocalHost, port);
    loop.exec();
    if (!done || raw.isEmpty())
        return reply;

    const qsizetype sep = raw.indexOf("\r\n\r\n");
    if (sep < 0)
        return reply;
    reply.rawHeaders = raw.left(sep);
    reply.body = raw.mid(sep + 4);
    const QList<QByteArray> lines = reply.rawHeaders.split('\n');
    if (lines.isEmpty())
        return reply;
    const QList<QByteArray> statusParts = lines.first().trimmed().split(' ');
    if (statusParts.size() < 2)
        return reply;
    reply.status = statusParts.at(1).toInt();
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const qsizetype colon = line.indexOf(':');
        if (colon <= 0) continue;
        const QByteArray name = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        if (name == "set-cookie") reply.setCookies.append(value);
        reply.headers.insert(name, value);
    }
    reply.ok = true;
    return reply;
}

QByteArray buildRequest(const QByteArray &method, const QByteArray &target, quint16 port,
                        const QVector<QPair<QByteArray, QByteArray>> &extraHeaders = {},
                        const QByteArray &body = {})
{
    QByteArray out = method + " " + target + " HTTP/1.1\r\n";
    bool hasHost = false;
    for (const auto &h : extraHeaders) {
        if (h.first.toLower() == "host") hasHost = true;
        out += h.first + ": " + h.second + "\r\n";
    }
    if (!hasHost)
        out += "Host: 127.0.0.1:" + QByteArray::number(port) + "\r\n";
    if (!body.isEmpty())
        out += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    out += "\r\n";
    out += body;
    return out;
}

QJsonObject normalizeRevision(QJsonObject obj)
{
    if (obj.contains(QStringLiteral("revision")))
        obj.insert(QStringLiteral("revision"), QStringLiteral("normalized"));
    return obj;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace WebReport;
    int failures = 0;
    const auto check = [&](bool cond, const char *msg) {
        if (!cond) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            ++failures;
        }
    };

    // 1. HTTP parser & security primitive unit checks.
    {
        QTemporaryDir runtime;
        if (!runtime.isValid()) return 1;
        const auto path = runtime.filePath(QStringLiteral("browser.port"));
        PropertyRead::Descriptor owner(-1), other(-1);
        check(lockRuntimePort({}, owner) == InstanceLock::Failed
              && lockRuntimePort(path, owner) == InstanceLock::Acquired,
              "Require a runtime path and acquire the default server lock");
        check(lockRuntimePort(path, other) == InstanceLock::Busy && other.fd < 0,
              "A second launch cannot start before the first publishes its port");
        pid_t pid = 0;
        quint16 port = 0;
        check(WebReport::writeRuntimePortFile(path, 65535)
              && WebReport::readPortRecord(path, pid, port) && pid == getpid() && port == 65535,
              "Private runtime file round trip");
        QFile record(path);
        check(record.open(QIODevice::WriteOnly | QIODevice::Truncate), "Rewrite port fixture");
        record.write("4294967298\n1234\n");
        record.close();
        check(!WebReport::readPortRecord(path, pid, port), "Reject PID narrowing");
        check(lockRuntimePort(path, other) == InstanceLock::Busy,
              "An unreadable port record does not release the server lock");
        owner.reset();
        check(lockRuntimePort(path, other) == InstanceLock::Acquired,
              "Closing the owner descriptor permits restart despite a stale record");
        const auto link = runtime.filePath(QStringLiteral("link"));
        check(QFile::link(path, link) && !WebReport::readPortRecord(link, pid, port),
              "Refuse linked port records");
        check(WebReport::writeRuntimePortFile(link, 4321)
              && WebReport::readPortRecord(link, pid, port) && port == 4321
              && !WebReport::readPortRecord(path, pid, port), "Replace link without touching target");
    }
    {
        check(parseHttpRequest("GET / HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n").status
                  == HttpParseStatus::Complete, "Valid GET parses");
        check(parseHttpRequest("GET / HTTP/1.1\r\n\r\n").status
                  == HttpParseStatus::BadRequest, "Missing Host rejected in HTTP/1.1");
        check(parseHttpRequest("GET / HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nHost: 127.0.0.1:8080\r\n\r\n").status
                  == HttpParseStatus::BadRequest, "Duplicate Host rejected");
        check(parseHttpRequest("DELETE /api/inventory HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n").status
                  == HttpParseStatus::MethodNotAllowed, "DELETE rejected");
        check(parseHttpRequest("OPTIONS /api/inventory HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n").status
                  == HttpParseStatus::MethodNotAllowed, "OPTIONS rejected");
        check(parseHttpRequest("GET /../etc/passwd HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n").status
                  == HttpParseStatus::BadRequest, "Path traversal rejected");
        check(parseHttpRequest("GET /%2e%2e/secret HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\n").status
                  == HttpParseStatus::BadRequest, "Encoded path traversal rejected");
        check(parseHttpRequest("POST /api/auth HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nTransfer-Encoding: chunked\r\n\r\n").status
                  == HttpParseStatus::UnsupportedTransferEncoding, "Chunked transfer encoding rejected");
        check(parseHttpRequest("POST /api/auth HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nContent-Length: 99999\r\n\r\n").status
                  == HttpParseStatus::TooLarge, "Oversized body rejected");
        check(parseHttpRequest("GET / HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n\r\nGET / HTTP/1.1\r\n\r\n").status
                  == HttpParseStatus::BadRequest, "Pipelined trailing request rejected");
        const QByteArray hugeHeaders = "GET / HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nX-Pad: "
            + QByteArray(maxHttpHeaderSectionBytes + 16, 'a') + "\r\n\r\n";
        check(parseHttpRequest(hugeHeaders).status == HttpParseStatus::TooLarge, "Oversized headers rejected");

        const QByteArray prefix = "POST /api/options HTTP/1.1\r\nHost: localhost:12345\r\nContent-Length: 2\r\nX-Pad: ";
        const QByteArray maximal = prefix + QByteArray(maxHttpHeaderSectionBytes - prefix.size(), 'a') + "\r\n\r\n{}";
        for (qsizetype n = maxHttpHeaderSectionBytes; n < maximal.size(); ++n)
            check(parseHttpRequest(maximal.left(n)).status == HttpParseStatus::Incomplete,
                  "Fragmented delimiter and body stay incomplete at header limit");
        check(parseHttpRequest(maximal).status == HttpParseStatus::Complete, "Exact header limit accepted");
        check(parseHttpRequest("GET / HTTP/1.1\r\nHost: localhost:12345\n\r\n\r\n").status
              == HttpParseStatus::BadRequest, "Reject bare newline before trimming header");
        check(validateLoopbackHost("127.0.0.1:12345", 12345), "IPv4 loopback host accepted");
        check(validateLoopbackHost("localhost:12345", 12345), "localhost host accepted");
        check(validateLoopbackHost("127.0.0.1", 80) && validateLoopbackHost("LOCALHOST", 80)
              && validateLoopbackHost("localhost:80", 80) && validateLoopbackHost("127.0.0.1:80", 80),
              "Default HTTP port may be implicit or explicit");
        check(!validateLoopbackHost("localhost", 12345) && !validateLoopbackHost("127.0.0.1", 0)
              && !validateLoopbackHost("localhost:", 80) && !validateLoopbackHost("evil.example", 80)
              && !validateLoopbackHost("localhost:80:80", 80),
              "Only exact loopback hosts on port 80 may omit the port");
        check(!validateLoopbackHost("evil.example:12345", 12345), "DNS rebinding host rejected");
        check(!validateLoopbackHost("127.0.0.1:9999", 12345), "Wrong port rejected");
        check(validateOrigin("http://127.0.0.1:12345", "127.0.0.1:12345", true), "Same-origin accepted");
        check(validateOrigin("http://localhost", "LOCALHOST:80", true)
              && validateOrigin("http://127.0.0.1:80", "127.0.0.1", true),
              "Origin and Host may independently omit port 80");
        check(!validateOrigin("http://localhost", "127.0.0.1:80", true)
              && !validateOrigin("http://localhost", "localhost:8080", true)
              && !validateOrigin("http://localhost:8080", "localhost", true)
              && !validateOrigin("https://localhost", "localhost:80", true)
              && !validateOrigin("http://localhost:80:80", "localhost:80", true),
              "Default port handling preserves scheme, hostname and port checks");
        check(!validateOrigin("https://evil.example", "127.0.0.1:12345", true), "Cross-origin rejected");
        check(!validateOrigin("", "127.0.0.1:12345", true), "Missing required Origin without Sec-Fetch-Site rejected");
        check(validateOrigin("null", "127.0.0.1:12345", false, "none", true), "Opaque Origin: null allowed on top-level nav");
        check(validateOrigin("null", "127.0.0.1:12345", true, "same-origin", false), "Same-origin form POST with Origin: null under no-referrer accepted");
        check(!validateOrigin("null", "127.0.0.1:12345", true, "cross-site", false), "Cross-site sandboxed Origin: null rejected");
        check(!validateOrigin("null", "127.0.0.1:12345", true, "", false), "Bare Origin: null on POST without Sec-Fetch-Site rejected");
        check(validateFetchSite("none", true) && !validateFetchSite("none", false), "Sec-Fetch-Site none limited to nav");
        check(validateFetchSite("same-origin", false) && !validateFetchSite("cross-site", true), "Sec-Fetch-Site blocks cross-site");
        check(constantTimeEqual("abc123", "abc123") && !constantTimeEqual("abc123", "abc124")
                  && !constantTimeEqual("", ""), "Constant-time compare");
        check(extractCookie("a=1; qldm_session=secret42; b=2", "qldm_session") == "secret42", "Cookie extraction");
    }

    // 2. Live loopback server integration tests with deterministic synthetic devices.
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) return 1;
    QFile liveFile(tempDir.filePath(QStringLiteral("var-entry")));
    if (!liveFile.open(QIODevice::WriteOnly) || liveFile.write("local-efi-secret") != 16
        || !liveFile.flush()
        || !liveFile.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther))
        return 1;
    struct stat fileStat {};
    if (fstat(liveFile.handle(), &fileStat) != 0) return 1;

    Device liveDevice;
    liveDevice.path = liveFile.fileName();
    liveDevice.subsystem = QStringLiteral("efivarfs");
    liveDevice.category = QStringLiteral("efi");
    liveDevice.incarnation = PropertyRead::inodeIdentity(fileStat);
    liveDevice.name = QStringLiteral("Synthetic Firmware Entry alice-secret-host");

    Device absentDevice = liveDevice;
    absentDevice.path = tempDir.filePath(QStringLiteral("absent-entry"));
    absentDevice.name = QStringLiteral("Removed Firmware Entry");

    Inventory syntheticInventory;
    syntheticInventory.devices = {liveDevice, absentDevice};

    {
        Inventory sample = syntheticInventory;
        sample.devices[0].properties.insert("EFI_VENDOR_GUID", "private-vendor");
        sample.devices[1].category = QStringLiteral("future-category");
        const auto normal = buildWebSelection(sample, false, 1);
        const auto all = buildWebSelection(sample, true, 2);
        const auto containsVendor = [](const Collection::Selection &selection) {
            for (const auto &row : selection.rows())
                if (row.label.contains("private-vendor")) return true;
            return false;
        };
        check(normal.valid() && normal.devices().size() == 2 && !containsVendor(normal)
                  && all.valid() && containsVendor(all),
              "Live web selection retains unknown categories and respects normal EFI labels");
    }

    SystemProperties syntheticSystem;
    syntheticSystem.values.insert(QStringLiteral("hostname"), {ReadState::Available, QStringLiteral("alice-secret-host"), 0});
    syntheticSystem.values.insert(QStringLiteral("os"), {ReadState::Available, QStringLiteral("Synthetic Linux"), 0});
    syntheticSystem.values.insert(QStringLiteral("kernel"), {ReadState::Available, QStringLiteral("6.18.0-test"), 0});

    std::atomic<int> deviceReads{0};
    std::atomic<int> slowDelayMs{0};

    WebServerConfig cfg;
    cfg.port = 0; // Ephemeral loopback port.
    cfg.redact = true;
    cfg.showAll = true; // Include efivarfs test devices.
    cfg.requireAuth = true; // Exercise explicit access-code authentication mode.
    cfg.iconTheme = QStringLiteral("none"); // Keep parity snapshot deterministic without ambient installed themes.
    cfg.accessCode = QByteArrayLiteral("test-launch-secret-code-1234");
    cfg.authFailureLimit = 2;
    cfg.authCooldownMs = 300;
    cfg.exportTtlMs = 500;
    cfg.inventoryLoader = [&](const std::function<bool()> &) { return syntheticInventory; };
    cfg.systemLoader = [&]() { return syntheticSystem; };
    cfg.deviceReader = [&](const Device &d, ::CollectionPurpose purpose, StorageObservations *obs) {
        deviceReads.fetch_add(1, std::memory_order_relaxed);
        const int delay = slowDelayMs.load(std::memory_order_relaxed);
        if (delay > 0)
            QThread::msleep(static_cast<unsigned long>(delay));
        return collectDeviceProperties(d, purpose, obs);
    };

    WebServer server(cfg);
    QString err;
    check(server.start(&err) && server.port() > 0 && server.url().startsWith(QStringLiteral("http://127.0.0.1:")),
          "Server binds to loopback ephemeral port");
    const quint16 port = server.port();
    const QByteArray origin = "http://127.0.0.1:" + QByteArray::number(port);

    // 2a. Host / Origin / Sec-Fetch-Site protections and security headers.
    {
        const auto badHost = sendRawRequest(port, buildRequest("GET", "/", port, {{"Host", "evil.example:" + QByteArray::number(port)}}));
        check(badHost.ok && badHost.status == 403, "DNS rebinding Host rejected with 403");

        const auto badOrigin = sendRawRequest(port, buildRequest("GET", "/", port, {{"Origin", "https://evil.example"}}));
        check(badOrigin.ok && badOrigin.status == 403, "Cross-origin Origin rejected with 403");

        const auto crossSite = sendRawRequest(port, buildRequest("GET", "/", port, {{"Sec-Fetch-Site", "cross-site"}}));
        check(crossSite.ok && crossSite.status == 403, "Sec-Fetch-Site cross-site rejected with 403");

        const auto unlock = sendRawRequest(port, buildRequest("GET", "/", port, {{"Sec-Fetch-Site", "none"}}), 5000, true);
        check(unlock.ok && unlock.status == 200 && unlock.body.contains("action=\"/api/auth\"")
                  && !unlock.body.contains("alice-secret-host")
                  && !unlock.body.contains(cfg.accessCode),
              "Unauthenticated GET / renders unlock page without leaking secrets");
        check(unlock.headers.value("cache-control") == "no-store"
                  && unlock.headers.value("referrer-policy") == "no-referrer"
                  && unlock.headers.value("x-frame-options") == "DENY"
                  && unlock.headers.value("x-content-type-options") == "nosniff"
                  && unlock.headers.value("content-security-policy").contains("default-src 'none'")
                  && !unlock.headers.value("content-security-policy").contains("unsafe-inline")
                  && !unlock.headers.contains("access-control-allow-origin"),
              "Restrictive security headers enforced with no CORS or unsafe-inline");

        const auto unauthApi = sendRawRequest(port, buildRequest("GET", "/api/inventory", port));
        check(unauthApi.ok && unauthApi.status == 401, "Unauthenticated /api/inventory returns 401");

        const auto unauthJs = sendRawRequest(port, buildRequest("GET", "/assets/browser.js", port));
        check(unauthJs.ok && unauthJs.status == 401, "Unauthenticated /assets/browser.js returns 401");

        const auto opaqueNav = sendRawRequest(port, buildRequest("GET", "/", port,
            {{"Origin", "null"}, {"Sec-Fetch-Site", "none"}}));
        check(opaqueNav.ok && opaqueNav.status == 200 && opaqueNav.body.contains("action=\"/api/auth\""),
              "Top-level GET / with Origin: null serves unlock page");

        const auto sandboxPost = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", "null"}, {"Sec-Fetch-Site", "cross-site"}, {"Content-Type", "application/x-www-form-urlencoded"}},
            "code=" + cfg.accessCode));
        check(sandboxPost.ok && sandboxPost.status == 403,
              "Sandboxed cross-site POST with Origin: null rejected with 403");

        const auto formPost = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", "null"}, {"Sec-Fetch-Site", "same-origin"}, {"Content-Type", "application/x-www-form-urlencoded"}},
            "code=" + cfg.accessCode));
        check(formPost.ok && formPost.status == 303 && formPost.setCookies.size() == 1
                  && formPost.headers.value("location") == "/",
              "Same-origin form POST with Origin: null under Referrer-Policy: no-referrer unlocks cleanly");
    }

    // 2b. Authentication rate limit and cookie + CSRF login.
    QByteArray cookieHeader;
    QByteArray csrfToken;
    {
        const QByteArray wrongBody = "{\"code\":\"wrong\"}";
        const auto fail1 = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", origin}, {"Content-Type", "application/json"}}, wrongBody), 5000);
        const auto fail2 = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", origin}, {"Content-Type", "application/json"}}, wrongBody), 5000);
        const auto limited = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", origin}, {"Content-Type", "application/json"}}, wrongBody), 5000);
        check(fail1.status == 401 && fail2.status == 401 && limited.status == 429,
              "Repeated failed auth attempts trigger rate limiting (429)");

        QThread::msleep(350);
        const QByteArray okBody = "{\"code\":\"" + cfg.accessCode + "\"}";
        const auto authed = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", origin}, {"Content-Type", "application/json"}}, okBody));
        check(authed.ok && authed.status == 200 && authed.setCookies.size() == 1
                  && authed.setCookies.first().contains("HttpOnly")
                  && authed.setCookies.first().contains("SameSite=Strict"),
              "Valid auth sets HttpOnly SameSite=Strict session cookie");
        const QByteArray rawCookie = authed.setCookies.first().split(';').first().trimmed();
        cookieHeader = rawCookie;
        csrfToken = QJsonDocument::fromJson(authed.body).object().value(QStringLiteral("csrf")).toString().toLatin1();
        check(!cookieHeader.isEmpty() && !csrfToken.isEmpty(), "Session cookie and CSRF token issued");

        const auto shell = sendRawRequest(port, buildRequest("GET", "/", port, {{"Cookie", cookieHeader}}));
        check(shell.ok && shell.status == 200 && shell.body.contains("/assets/browser.js")
                  && shell.body.contains("/assets/live.js") && shell.body.contains(csrfToken)
                  && shell.body.contains("/assets/provider.js") && shell.body.contains("/assets/style.css")
                  && !shell.body.contains("id=\"snapshot\"") && !shell.body.contains("<script>")
                  && !shell.body.contains("<!-- SCRIPTS -->"),
              "Authenticated GET / serves shared browser shell with live provider");

        const auto noCsrf = sendRawRequest(port, buildRequest("POST", "/api/refresh", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}}, "{}"));
        check(noCsrf.ok && noCsrf.status == 403, "POST without CSRF header rejected with 403");
    }

    // 2c. Initial inventory walks 0 devices; on-demand device read, cache hit, redaction, and offline parity.
    QString rev1;
    QByteArray unclaimed, activeScope;
    QJsonObject liveInvObj, liveSysObj, liveDevObj;
    {
        const auto invReply = sendRawRequest(port, buildRequest("GET", "/api/inventory", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(invReply.ok && invReply.status == 200, "Authenticated /api/inventory returns 200");
        check(deviceReads.load(std::memory_order_relaxed) == 0, "Initial inventory load does not walk devices");
        liveInvObj = QJsonDocument::fromJson(invReply.body).object();
        const auto dialog = liveInvObj.take("exportDialog").toObject();
        const auto defaults = dialog.value("defaults").toObject();
        check(dialog.value("formats").toArray().size() == 4 && !dialog.value("exportDetailsHint").toString().isEmpty()
                  && defaults.value("format").toString() == QLatin1String("text")
                  && defaults.value("includeSystem").toBool() && defaults.value("includeTree").toBool()
                  && defaults.value("redact").toBool() && defaults.value("includeIcons").toBool()
                  && !defaults.value("detailed").toBool(true) && !defaults.value("filtered").toBool(true),
              "Live inventory supplies export hints and safe initial choices");
        rev1 = liveInvObj.value(QStringLiteral("revision")).toString();
        check(liveInvObj.value(QStringLiteral("version")).toInt() == 1 && !rev1.isEmpty()
                  && !invReply.body.contains("alice-secret-host"),
              "Inventory follows v1 contract and applies default redaction");

        // Use the scrubbed live label even when the download itself is unredacted.
        QString displayed;
        for (const auto &entry : liveInvObj.value("rows").toArray()) {
            const auto row = entry.toObject();
            if (row.value("id").toString() == QLatin1String("d2"))
                displayed = row.value("name").toString();
        }
        const auto filtered = [&](const QString &query, const QString &format) {
            const QJsonObject body{{"revision", rev1}, {"format", format}, {"detailed", format == QLatin1String("html")}, {"redact", false},
                                   {"includeSystem", false}, {"query", query}};
            return sendRawRequest(port, buildRequest("POST", "/api/export", port,
                {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
                 {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
                QJsonDocument(body).toJson(QJsonDocument::Compact)));
        };
        const auto start = filtered(displayed, QStringLiteral("text"));
        const auto job = QJsonDocument::fromJson(start.body).object().value("job").toString().toLatin1();
        const auto file = sendRawRequest(port, buildRequest("GET", "/api/export/" + job + "/file", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(displayed.contains("Synthetic Firmware Entry [redacted]") && file.status == 200 && file.body.contains("Synthetic Firmware Entry")
                  && !file.body.contains("Removed Firmware Entry"),
              "Redacted live filter selects only the displayed label for an unredacted download");
        const auto groupOnly = filtered(categoryLabel(QStringLiteral("efi")), QStringLiteral("html"));
        check(groupOnly.status == 200 && QJsonDocument::fromJson(groupOnly.body).object().value("error").toString() == QLatin1String("empty")
                  && deviceReads.load() == 0,
              "A category label alone cannot select its devices for a filtered download");
        const auto hidden = filtered(liveDevice.name, QStringLiteral("html"));
        check(hidden.status == 200 && QJsonDocument::fromJson(hidden.body).object().value("error").toString() == QLatin1String("empty")
                  && deviceReads.load() == 0,
              "Hidden hostname fragments cannot trigger filtered detailed collection");

        const auto sysReply = sendRawRequest(port, buildRequest("GET", "/api/system?revision=" + rev1.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(sysReply.ok && sysReply.status == 200 && !sysReply.body.contains("alice-secret-host")
                  && sysReply.body.contains("Synthetic Linux"),
              "System endpoint returns redacted v1 pages");
        liveSysObj = QJsonDocument::fromJson(sysReply.body).object();

        // Find the live device ID in inventory (selection sorts alphabetically:
        // "Removed Firmware Entry" is d1, "Synthetic Firmware Entry" is d2).
        const auto alias = sendRawRequest(port, buildRequest("GET", "/api/device/d02?revision=" + rev1.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(alias.ok && alias.status == 400, "Reject noncanonical device IDs before scheduling a read");
        const auto dev2Reply = sendRawRequest(port, buildRequest("GET", "/api/device/d2?revision=" + rev1.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(dev2Reply.ok && dev2Reply.status == 200 && deviceReads.load(std::memory_order_relaxed) == 1
                  && !dev2Reply.body.contains("local-efi-secret"),
              "On-demand device endpoint queries exactly one device and omits raw EFI");
        liveDevObj = QJsonDocument::fromJson(dev2Reply.body).object();
        check(!liveDevObj.value(QStringLiteral("pages")).toArray().isEmpty(), "Available device returns pages");

        const auto dev2Cached = sendRawRequest(port, buildRequest("GET", "/api/device/d2?revision=" + rev1.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(dev2Cached.ok && dev2Cached.status == 200 && deviceReads.load(std::memory_order_relaxed) == 1,
              "Repeated device request serves bounded cache without re-reading hardware");

        // Offline vs live parity using equivalent snapshots.
        Inventory offlineInv = syntheticInventory;
        quint64 gen = 0;
        reconcile(offlineInv.devices, {}, gen);
        const auto offlineSel = buildWebSelection(offlineInv, true, gen + 1);
        const Serializer offlineSerializer(offlineSel, syntheticSystem, true);
        const QJsonObject offlineInvObj = offlineSerializer.inventory();
        const QJsonObject offlineSysObj = offlineSerializer.system(syntheticSystem);
        const auto offlineProps = collectDeviceProperties(offlineSel.devices().at(1), ::CollectionPurpose::DetailedExport);
        const QJsonObject offlineDevObj = offlineSerializer.device(1, offlineProps);
        check(normalizeRevision(liveInvObj) == normalizeRevision(offlineInvObj)
                  && normalizeRevision(liveSysObj) == normalizeRevision(offlineSysObj)
                  && normalizeRevision(liveDevObj) == normalizeRevision(offlineDevObj),
              "Offline and live providers emit identical v1 JSON for equivalent snapshots");
    }

    // 2d. Bulk scope collection (Document / Print all) with partial failure reporting.
    {
        slowDelayMs.store(40);
        const QByteArray scopeReq = "{\"revision\":\"" + rev1.toLatin1() + "\"}";
        const auto started = sendRawRequest(port, buildRequest("POST", "/api/scope", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}}, scopeReq));
        check(started.ok && started.status == 202, "POST /api/scope returns 202 Accepted");
        const QString jobId = QJsonDocument::fromJson(started.body).object().value(QStringLiteral("job")).toString();
        check(!jobId.isEmpty(), "Scope job ID returned");

        QJsonObject finalPoll;
        QElapsedTimer waitTimer;
        waitTimer.start();
        while (waitTimer.elapsed() < 5000) {
            const auto poll = sendRawRequest(port, buildRequest("GET", "/api/scope/" + jobId.toLatin1(), port,
                {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
            check(poll.ok && poll.status == 200, "GET /api/scope/<job> succeeds");
            finalPoll = QJsonDocument::fromJson(poll.body).object();
            check(finalPoll.value("current").toString().isEmpty(), "Redacted progress omits device names and paths");
            if (finalPoll.value(QStringLiteral("status")).toString() != QLatin1String("running"))
                break;
            QThread::msleep(20);
        }
        slowDelayMs.store(0);
        check(finalPoll.value(QStringLiteral("status")).toString() == QLatin1String("complete")
                  && finalPoll.value(QStringLiteral("failed")).toInt() == 1
                  && finalPoll.value(QStringLiteral("devices")).toObject().size() == 2
                  && finalPoll.contains(QStringLiteral("system")),
              "Scope job completes with full devices, system, and explicit partial failure count");
        const int reads = deviceReads.load();
        const auto reused = sendRawRequest(port, buildRequest("POST", "/api/scope", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}}, scopeReq));
        check(reused.status == 202 && QJsonDocument::fromJson(reused.body).object() == finalPoll
                  && deviceReads.load() == reads,
              "Repeated document requests reuse the complete response without another scan");
    }

    // 2e. Refresh advances revision, rejects stale requests, and scope cancellation works cleanly.
    {
        const auto refreshed = sendRawRequest(port, buildRequest("POST", "/api/refresh", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}}, "{}"));
        check(refreshed.ok && refreshed.status == 200, "POST /api/refresh succeeds");
        const QString rev2 = QJsonDocument::fromJson(refreshed.body).object().value(QStringLiteral("revision")).toString();
        check(!rev2.isEmpty() && rev2 != rev1, "Refresh generates a fresh revision");

        const auto staleDev = sendRawRequest(port, buildRequest("GET", "/api/device/d1?revision=" + rev1.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        const auto staleSys = sendRawRequest(port, buildRequest("GET", "/api/system?revision=" + rev1.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(QJsonDocument::fromJson(staleDev.body).object().value(QStringLiteral("error")).toString() == QLatin1String("stale")
                  && QJsonDocument::fromJson(staleSys.body).object().value(QStringLiteral("error")).toString() == QLatin1String("stale"),
              "Stale revision returns explicit stale error for device and system endpoints");

        // Exercise live /api/options toggling redact and showAll (with CSRF check).
        const auto noCsrfOpt = sendRawRequest(port, buildRequest("POST", "/api/options", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"Content-Type", "application/json"}},
            "{\"redact\":false}"));
        check(noCsrfOpt.ok && noCsrfOpt.status == 403, "POST /api/options without CSRF rejected with 403");

        const auto unredactedOpt = sendRawRequest(port, buildRequest("POST", "/api/options", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"redact\":false}"));
        const QJsonObject unredInv = QJsonDocument::fromJson(unredactedOpt.body).object();
        const QString rev3 = unredInv.value(QStringLiteral("revision")).toString();
        check(unredactedOpt.ok && unredactedOpt.status == 200
                  && !unredInv.value(QStringLiteral("redacted")).toBool(true)
                  && !rev3.isEmpty() && rev3 != rev2,
              "POST /api/options toggles redaction off and advances revision");
        const auto unredSys = sendRawRequest(port, buildRequest("GET", "/api/system?revision=" + rev3.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(unredSys.ok && unredSys.body.contains("alice-secret-host"),
              "Unredacted live system response includes hostname");
        const auto unredDev = sendRawRequest(port, buildRequest("GET", "/api/device/d2?revision=" + rev3.toLatin1(), port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
#ifdef QLDM_HAVE_EFIVARDECODE
        check(unredDev.ok && unredDev.body.contains("\"title\":\"Value\""),
              "Unredacted live web view includes decoded EFI Value tab");
#else
        check(unredDev.ok && !unredDev.body.contains("local-efi-secret"),
              "Without libefivardecode raw EFI bytes stay excluded");
#endif

        const auto reRedacted = sendRawRequest(port, buildRequest("POST", "/api/options", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"redact\":true,\"showAll\":false}"));
        const QJsonObject reRedInv = QJsonDocument::fromJson(reRedacted.body).object();
        check(reRedacted.ok && reRedacted.status == 200
                  && reRedInv.value(QStringLiteral("redacted")).toBool(false)
                  && !reRedInv.value(QStringLiteral("showAll")).toBool(true),
              "POST /api/options re-enables redaction and toggles showAll");

        // Exercise cancellation on a slow scope job.
        const QString rev4 = reRedInv.value(QStringLiteral("revision")).toString();
        slowDelayMs.store(150, std::memory_order_relaxed);
        const auto slowStart = sendRawRequest(port, buildRequest("POST", "/api/scope", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + rev4.toLatin1() + "\"}"));
        const QString slowJob = QJsonDocument::fromJson(slowStart.body).object().value(QStringLiteral("job")).toString();
        const auto cancelled = sendRawRequest(port, buildRequest("POST", "/api/scope/" + slowJob.toLatin1() + "/cancel", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}}, "{}"));
        check(cancelled.ok && cancelled.status == 200
                  && QJsonDocument::fromJson(cancelled.body).object().value(QStringLiteral("status")).toString() == QLatin1String("cancelled"),
              "Scope cancellation marks job cancelled");
        slowDelayMs.store(0, std::memory_order_relaxed);

        // 2e2. Live web export & download (Plain text, HTML overview, Detailed HTML + cancellation).
        // Re-enable showAll so the synthetic efivarfs devices are in the tree.
        const auto showAllAgain = sendRawRequest(port, buildRequest("POST", "/api/options", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"redact\":false,\"showAll\":true}"));
        const QString revExp = QJsonDocument::fromJson(showAllAgain.body).object().value(QStringLiteral("revision")).toString();
        check(showAllAgain.ok && !revExp.isEmpty(), "Prepare revision for export tests");

        const auto expNoCsrf = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1() + "\",\"format\":\"text\"}"));
        check(expNoCsrf.ok && expNoCsrf.status == 403, "POST /api/export without CSRF rejected with 403");

        const auto expBadFmt = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1() + "\",\"format\":\"pdf\"}"));
        check(expBadFmt.ok && expBadFmt.status == 400, "Invalid export format rejected with 400");

        const auto expEmpty = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1() + "\",\"format\":\"text\",\"includeSystem\":false,\"includeTree\":false}"));
        check(expEmpty.ok && expEmpty.status == 400, "Empty export selection rejected with 400");

        const auto expStale = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"stale-rev\",\"format\":\"text\"}"));
        check(expStale.ok && expStale.status == 200
                  && QJsonDocument::fromJson(expStale.body).object().value(QStringLiteral("status")).toString() == QLatin1String("stale"),
              "Export with stale revision returns stale");

        // Synchronous Plain text export (default redacted).
        const auto startText = [&] {
            return sendRawRequest(port, buildRequest("POST", "/api/export", port,
                {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
                 {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
                "{\"revision\":\"" + revExp.toLatin1() + "\"}"));
        };
        const auto txtStart = startText();
        const QJsonObject txtObj = QJsonDocument::fromJson(txtStart.body).object();
        const QString txtJob = txtObj.value(QStringLiteral("job")).toString();
        check(txtStart.ok && txtStart.status == 200
                  && txtObj.value(QStringLiteral("status")).toString() == QLatin1String("complete")
                  && txtObj.value(QStringLiteral("filename")).toString() == QLatin1String("system-report.txt")
                  && !txtJob.isEmpty(),
              "Synchronous plain text export prepares downloadable job");
        const auto txtFile = sendRawRequest(port, buildRequest("GET", "/api/export/" + txtJob.toLatin1() + "/file", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(txtFile.ok && txtFile.status == 200
                  && txtFile.headers.value("content-disposition").contains("system-report.txt")
                  && txtFile.body.contains("Synthetic Linux")
                  && !txtFile.body.contains("alice-secret-host"),
              "Redacted plain text download includes system overview and masks private hostname");
        const auto txtAgain = sendRawRequest(port, buildRequest("GET", "/api/export/" + txtJob.toLatin1() + "/file", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(txtAgain.ok && txtAgain.status == 404, "Export download payload is one-shot and freed after fetch");

        const auto noMatch = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1()
            + "\",\"format\":\"html\",\"detailed\":true,\"includeSystem\":false,\"query\":\"no-match-secret-987\"}"));
        check(noMatch.ok && QJsonDocument::fromJson(noMatch.body).object().value("error").toString() == "empty"
                  && !noMatch.body.contains("no-match-secret-987"),
              "Empty filtered tree does not start a scan or echo private query text");

        // Unredacted filtered plain text export.
        const auto filtStart = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1() + "\",\"format\":\"text\",\"redact\":false,\"query\":\"Synthetic\"}"));
        const QString filtJob = QJsonDocument::fromJson(filtStart.body).object().value(QStringLiteral("job")).toString();
        const auto filtFile = sendRawRequest(port, buildRequest("GET", "/api/export/" + filtJob.toLatin1() + "/file", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(filtFile.ok && filtFile.status == 200
                  && filtFile.body.contains("alice-secret-host")
                  && filtFile.body.contains("Synthetic Firmware Entry")
                  && !filtFile.body.contains("Removed Firmware Entry"),
              "Filtered unredacted plain text export preserves hostname and matching tree branch only");

        // Synchronous HTML overview export (tree only).
        const int readsBeforeOverview = deviceReads.load();
        const auto compactStart = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1() + "\",\"format\":\"html\",\"includeSystem\":false,\"includeTree\":true}"));
        const QJsonObject compactObj = QJsonDocument::fromJson(compactStart.body).object();
        const QString compactJob = compactObj.value(QStringLiteral("job")).toString();
        const auto compactFile = sendRawRequest(port, buildRequest("GET", "/api/export/" + compactJob.toLatin1() + "/file", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(compactStart.ok && compactStart.status == 200
                  && compactObj.value(QStringLiteral("filename")).toString() == QLatin1String("device-tree.html")
                  && compactFile.ok && compactFile.status == 200
                  && compactFile.headers.value("content-disposition").contains("device-tree.html")
                  && compactFile.body.startsWith("<!doctype html>")
                  && compactFile.body.contains("\"overview\":true")
                  && compactFile.body.contains("Synthetic Firmware Entry [redacted]")
                  && !compactFile.body.contains("alice-secret-host") && !compactFile.body.contains("Synthetic Linux")
                  && deviceReads.load() == readsBeforeOverview,
              "HTML overview tree-only export downloads self-contained HTML");

        // All formats use the same asynchronous collection and exclude local EFI.
        for (const auto &item : reportFormats) {
            const QString filename = QStringLiteral("device-report.") + item.extension;
            const auto detStart = sendRawRequest(port, buildRequest("POST", "/api/export", port,
                {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
                 {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
                "{\"revision\":\"" + revExp.toLatin1()
                + "\",\"format\":\"" + QByteArray(item.id) + "\",\"detailed\":true,\"includeSystem\":false,\"includeTree\":true,\"redact\":false}"));
            const QJsonObject detObj = QJsonDocument::fromJson(detStart.body).object();
            const QString detJob = detObj.value(QStringLiteral("job")).toString();
            check(detStart.ok && detStart.status == 202
                      && detObj.value(QStringLiteral("filename")).toString() == filename
                      && !detJob.isEmpty(),
                  "Detailed export starts async job (202 Accepted)");
            QJsonObject detFinal;
            QElapsedTimer detTimer;
            detTimer.start();
            while (detTimer.elapsed() < 5000) {
                const auto poll = sendRawRequest(port, buildRequest("GET", "/api/export/" + detJob.toLatin1(), port,
                    {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
                check(poll.ok && poll.status == 200, "GET /api/export/<job> succeeds");
                detFinal = QJsonDocument::fromJson(poll.body).object();
                if (detFinal.value(QStringLiteral("status")).toString() != QLatin1String("running"))
                    break;
                QThread::msleep(20);
            }
            check(detFinal.value(QStringLiteral("status")).toString() == QLatin1String("complete")
                      && detFinal.value(QStringLiteral("failed")).toInt() == 1
                      && detFinal.value(QStringLiteral("deviceTotal")).toInt() == 2,
                  "Detailed export completes with explicit partial failure count");
            const auto detFile = sendRawRequest(port, buildRequest("GET", "/api/export/" + detJob.toLatin1() + "/file", port,
                {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
            check(detFile.ok && detFile.status == 200
                      && detFile.headers.value("content-disposition").contains(filename.toLatin1())
                      && detFile.headers.value("content-type") == item.contentType
                      && !detFile.body.contains("local-efi-secret"),
                  "Detailed download has the selected format and excludes raw EFI");
            if (item.format == ReportFormat::Html)
                check(detFile.body.startsWith("<!doctype html>")
                          && detFile.body.contains("<script id=\"snapshot\" type=\"application/json\">")
                          && !detFile.body.contains("createLiveProvider")
                          && !detFile.body.contains("\"title\":\"Value\""),
                      "Detailed HTML is standalone without live.js or EFI Value tab");
            else
                check(detFile.body.contains("General") && detFile.body.contains("1 of 2 devices")
                          && !detFile.body.contains("Synthetic Linux"),
                      "Detailed text includes device pages and failures without a system overview");
        }

        // Detailed HTML cancellation.
        slowDelayMs.store(150, std::memory_order_relaxed);
        const auto detSlow = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1()
            + "\",\"format\":\"html\",\"detailed\":true,\"includeSystem\":false,\"includeTree\":true}"));
        const QString detSlowJob = QJsonDocument::fromJson(detSlow.body).object().value(QStringLiteral("job")).toString();
        const auto busy = sendRawRequest(port, buildRequest("POST", "/api/export", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            "{\"revision\":\"" + revExp.toLatin1() + "\",\"format\":\"text\"}"));
        check(busy.status == 409 && QJsonDocument::fromJson(busy.body).object().value("error").toString() == QLatin1String("busy"),
              "Text export cannot replace a running detailed download");
        const auto detCancelled = sendRawRequest(port, buildRequest("POST", "/api/export/" + detSlowJob.toLatin1() + "/cancel", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}}, "{}"));
        check(detCancelled.ok && detCancelled.status == 200
                  && QJsonDocument::fromJson(detCancelled.body).object().value(QStringLiteral("status")).toString() == QLatin1String("cancelled"),
              "Detailed HTML export cancellation marks job cancelled");
        const auto textJob = [&] {
            return QJsonDocument::fromJson(startText().body).object().value("job").toString().toLatin1();
        };
        const auto expired = textJob();
        QEventLoop waitForExpiry;
        QTimer::singleShot(cfg.exportTtlMs + 150, &waitForExpiry, &QEventLoop::quit);
        waitForExpiry.exec();
        const auto expiredFile = sendRawRequest(port, buildRequest("GET", "/api/export/" + expired + "/file", port,
            {{"Cookie", cookieHeader}, {"X-QLDM-Request", "1"}}));
        check(!expired.isEmpty() && expiredFile.status == 404, "Unclaimed export expires without another export");

        unclaimed = textJob();
        const auto scopeStart = sendRawRequest(port, buildRequest("POST", "/api/scope", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}},
            QJsonDocument(QJsonObject{{"revision", revExp}}).toJson(QJsonDocument::Compact)));
        activeScope = QJsonDocument::fromJson(scopeStart.body).object().value("job").toString().toLatin1();
        check(!unclaimed.isEmpty() && !activeScope.isEmpty(), "Prepare both job types for logout");
        slowDelayMs.store(0, std::memory_order_relaxed);
    }

    // 2f. Logout invalidates session and shutdown stops listening cleanly.
    {
        const auto logout = sendRawRequest(port, buildRequest("POST", "/api/logout", port,
            {{"Origin", origin}, {"Cookie", cookieHeader}, {"X-QLDM-Request", "1"},
             {"X-QLDM-CSRF", csrfToken}, {"Content-Type", "application/json"}}, "{}"));
        check(logout.ok && logout.status == 200, "POST /api/logout succeeds");
        const auto afterLogout = sendRawRequest(port, buildRequest("GET", "/api/inventory", port,
            {{"Cookie", cookieHeader}}));
        check(afterLogout.ok && afterLogout.status == 401, "Old session cookie rejected after logout");
        const auto login = sendRawRequest(port, buildRequest("POST", "/api/auth", port,
            {{"Origin", origin}, {"Content-Type", "application/json"}},
            QJsonDocument(QJsonObject{{"code", QString::fromLatin1(cfg.accessCode)}}).toJson(QJsonDocument::Compact)));
        const auto nextCookie = login.setCookies.value(0).split(';').first();
        const auto oldJob = [&](const QByteArray &path) {
            return sendRawRequest(port, buildRequest("GET", path, port,
                {{"Cookie", nextCookie}, {"X-QLDM-Request", "1"}})).status;
        };
        check(login.status == 200 && oldJob("/api/export/" + unclaimed + "/file") == 404
              && oldJob("/api/scope/" + activeScope) == 404, "New session cannot inherit either bulk job");
    }

    server.shutdown();
    check(!server.isRunning() && server.port() == 0, "Shutdown closes listener cleanly");

    // 3. External PNG icon theme loading (deduplicated PNGs + Icons8 attribution).
    {
        QTemporaryDir iconRoot;
        if (!iconRoot.isValid()) return 1;
        // A 32x32 grayscale image matching the theme directory.
        const QByteArray png = QByteArray::fromBase64(
            "iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAAAAABWESUoAAAAEklEQVR4nGNgGAWjYBSMAuwAAAQgAAGGsz1EAAAAAElFTkSuQmCC");
        const QDir theme(iconRoot.filePath(QStringLiteral("Icons8 Test")));
        check(QDir().mkpath(theme.filePath("32x32")), "Create synthetic icon theme directory");
        const auto writeIcon = [&](const QString &name, const QByteArray &data) {
            QFile file(theme.filePath("32x32/" + name + ".png"));
            check(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "Write synthetic theme PNG");
        };
        check(ReceiverIcons::themeDirectories("Icons8 Test", iconRoot.path()).size() == 1
                  && ReceiverIcons::themeDirectories("../Icons8 Test", iconRoot.path()).isEmpty(),
              "Theme lookup accepts only exact entries in the requested root");
        const auto rejected = [&](const QByteArray &data) {
            writeIcon("computer", data);
            return ReceiverIcons::readThemePng(theme, 32, "computer").isEmpty();
        };
        auto wrongSize = png;
        wrongSize[19] = 16;
        check(rejected(wrongSize) && rejected(png.left(8)) && rejected(png.chopped(1))
                  && rejected(png.leftJustified(256 * 1024 + 1, 'x')),
              "Ignore wrong dimensions, signature-only, truncated and oversized PNG files");
        writeIcon("computer", png);
        writeIcon("uefi", png);
        WebServerConfig iconCfg = cfg;
        iconCfg.iconTheme = QStringLiteral("Icons8 Test");
        iconCfg.iconThemeDir = iconRoot.path();
        WebServer iconServer(iconCfg);
        check(iconServer.start(&err), "Start server with external icon theme");
        const quint16 iPort = iconServer.port();
        const QByteArray iOrigin = "http://127.0.0.1:" + QByteArray::number(iPort);
        const auto iAuth = sendRawRequest(iPort, buildRequest("POST", "/api/auth", iPort,
            {{"Origin", iOrigin}, {"Content-Type", "application/json"}},
            "{\"code\":\"" + iconCfg.accessCode + "\"}"));
        check(iAuth.ok && iAuth.status == 200 && !iAuth.setCookies.isEmpty(), "Auth succeeds for icon theme server");
        if (!iAuth.setCookies.isEmpty()) {
            const QByteArray iCookie = iAuth.setCookies.first().split(';').first().trimmed();
            const auto iInv = sendRawRequest(iPort, buildRequest("GET", "/api/inventory", iPort,
                {{"Cookie", iCookie}, {"X-QLDM-Request", "1"}}));
            const QJsonObject iObj = QJsonDocument::fromJson(iInv.body).object();
            check(iInv.ok && iInv.status == 200
                      && iObj.value(QStringLiteral("icons")).toArray().size() == 1
                      && iObj.value(QStringLiteral("credit")).toString().contains(QStringLiteral("Icons8"))
                      && iObj.value(QStringLiteral("rows")).toArray().first().toObject().value(QStringLiteral("icon")).toInt(-1) == 0,
                  "External PNG icon theme populates deduplicated inventory icons and Icons8 attribution");
        }
        iconServer.shutdown();
    }

    // 4. Direct loopback mode for normal users (no unlock form, still sets
    //    HttpOnly SameSite=Strict session + CSRF and enforces Host/Origin/CSRF);
    //    under root, authentication remains mandatory and cannot be disabled.
    {
        WebServerConfig directCfg = cfg;
        directCfg.requireAuth = false;
        WebServer directServer(directCfg);
        check(directServer.start(&err), "Start server with requireAuth=false");
        if (geteuid() == 0) {
            check(directServer.requiresAuth() && !directServer.accessCode().isEmpty(),
                  "Root always enforces mandatory access-code authentication");
        } else {
            check(!directServer.requiresAuth() && directServer.accessCode().isEmpty(),
                  "Non-root defaults to direct loopback mode without unlock code");
            const quint16 dPort = directServer.port();
            const QByteArray dOrigin = "http://127.0.0.1:" + QByteArray::number(dPort);
            const auto unauthApi = sendRawRequest(dPort, buildRequest("GET", "/api/inventory", dPort));
            check(unauthApi.ok && unauthApi.status == 401,
                  "Direct /api/inventory without session cookie still returns 401");
            const auto rootResp = sendRawRequest(dPort, buildRequest("GET", "/", dPort, {{"Sec-Fetch-Site", "none"}}));
            check(rootResp.ok && rootResp.status == 200 && rootResp.body.contains("/assets/live.js")
                      && rootResp.setCookies.size() == 1
                      && rootResp.setCookies.first().contains("HttpOnly")
                      && rootResp.setCookies.first().contains("SameSite=Strict"),
                  "GET / in direct mode immediately serves browser shell and sets SameSite=Strict cookie");
            const auto noAuthRoute = sendRawRequest(dPort, buildRequest("POST", "/api/auth", dPort,
                {{"Origin", dOrigin}, {"Content-Type", "application/json"}}, "{}"));
            check(noAuthRoute.ok && noAuthRoute.status == 404,
                  "/api/auth is disabled when requireAuth is false");
        }
        directServer.shutdown();
    }

    return failures ? 1 : 0;
}
