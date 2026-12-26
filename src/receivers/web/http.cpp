#include "http.h"
#include <QUrl>
#include <QUrlQuery>
#include <limits>

namespace WebReport {
namespace {

// Host and Origin can independently omit the default HTTP port.
QByteArray httpAuthority(const QByteArray &authority)
{
    QByteArray host = authority.toLower();
    if (host == "127.0.0.1" || host == "localhost")
        host += ":80";
    return host;
}

bool isHeaderNameChar(unsigned char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return true;
    switch (c) {
    case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
    case '+': case '-': case '.': case '^': case '_': case '`': case '|': case '~':
        return true;
    default:
        return false;
    }
}

bool hasUnsafeControlChars(QByteArrayView bytes)
{
    for (const char ch : bytes) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7f)
            return true;
    }
    return false;
}

bool isValidTarget(QByteArrayView target)
{
    if (target.isEmpty() || target.at(0) != '/')
        return false;
    for (const char ch : target) {
        const auto c = static_cast<unsigned char>(ch);
        if (c <= 0x20 || c >= 0x7f || c == '\\' || c == '#')
            return false;
    }
    return true;
}

bool parseUnsignedLength(QByteArrayView value, qsizetype &out)
{
    if (value.isEmpty() || value.size() > 16)
        return false;
    quint64 acc = 0;
    for (const char ch : value) {
        if (ch < '0' || ch > '9')
            return false;
        const quint64 digit = static_cast<quint64>(ch - '0');
        if (acc > (std::numeric_limits<quint64>::max() - digit) / 10)
            return false;
        acc = acc * 10 + digit;
    }
    if (acc > static_cast<quint64>(std::numeric_limits<qsizetype>::max()))
        return false;
    out = static_cast<qsizetype>(acc);
    return true;
}

bool isSingletonHeader(QByteArrayView name)
{
    return name == "host" || name == "content-length" || name == "origin"
        || name == "cookie" || name == "sec-fetch-site"
        || name == "x-qldm-csrf" || name == "x-qldm-request"
        || name == "content-type";
}

} // namespace

HttpParseResult parseHttpRequest(const QByteArray &raw)
{
    const QByteArray separator = QByteArrayLiteral("\r\n\r\n");
    const qsizetype headerEnd = raw.indexOf(separator);
    if (headerEnd < 0) {
        // A maximal header can arrive with only part of the delimiter.
        const auto extra = raw.size() - maxHttpHeaderSectionBytes;
        if (extra > 0 && (extra >= separator.size() || !raw.endsWith(separator.left(extra))))
            return {HttpParseStatus::TooLarge, {}};
        return {HttpParseStatus::Incomplete, {}};
    }
    if (headerEnd > maxHttpHeaderSectionBytes)
        return {HttpParseStatus::TooLarge, {}};

    const qsizetype firstBreak = raw.indexOf("\r\n");
    if (firstBreak <= 0 || firstBreak > maxHttpRequestLineBytes)
        return {firstBreak > maxHttpRequestLineBytes ? HttpParseStatus::TooLarge : HttpParseStatus::BadRequest, {}};

    const QByteArray requestLine = raw.left(firstBreak);
    if (hasUnsafeControlChars(requestLine))
        return {HttpParseStatus::BadRequest, {}};
    const QList<QByteArray> parts = requestLine.split(' ');
    if (parts.size() != 3)
        return {HttpParseStatus::BadRequest, {}};

    HttpRequest req;
    req.method = parts.at(0);
    req.rawTarget = parts.at(1);
    const QByteArray &version = parts.at(2);
    if (version != "HTTP/1.1" && version != "HTTP/1.0")
        return {HttpParseStatus::BadRequest, {}};
    if (req.method != "GET" && req.method != "HEAD" && req.method != "POST")
        return {HttpParseStatus::MethodNotAllowed, {}};
    if (!isValidTarget(req.rawTarget))
        return {HttpParseStatus::BadRequest, {}};

    const qsizetype queryPos = req.rawTarget.indexOf('?');
    const QByteArray rawPath = queryPos >= 0 ? req.rawTarget.left(queryPos) : req.rawTarget;
    const QByteArray rawQuery = queryPos >= 0 ? req.rawTarget.mid(queryPos + 1) : QByteArray();
    if (rawPath.contains("..") || rawPath.contains("%2e") || rawPath.contains("%2E")
        || rawPath.contains("%2f") || rawPath.contains("%2F") || rawPath.contains("%5c")
        || rawPath.contains("%5C") || rawPath.contains("%00"))
        return {HttpParseStatus::BadRequest, {}};

    req.path = QString::fromLatin1(rawPath);
    if (!rawQuery.isEmpty()) {
        const QUrlQuery parsed(QString::fromLatin1(rawQuery));
        for (const auto &item : parsed.queryItems(QUrl::FullyDecoded))
            req.query.insert(item.first, item.second);
    }

    qsizetype pos = firstBreak + 2;
    int headerCount = 0;
    qsizetype contentLength = 0;
    bool hasContentLength = false;
    while (pos < headerEnd) {
        const qsizetype nextBreak = raw.indexOf("\r\n", pos);
        const qsizetype lineEnd = (nextBreak >= 0 && nextBreak < headerEnd) ? nextBreak : headerEnd;
        const QByteArray line = raw.mid(pos, lineEnd - pos);
        pos = lineEnd + 2;
        if (line.isEmpty())
            return {HttpParseStatus::BadRequest, {}};
        if (++headerCount > maxHttpHeaderCount)
            return {HttpParseStatus::TooLarge, {}};
        if (line.at(0) == ' ' || line.at(0) == '\t')
            return {HttpParseStatus::BadRequest, {}};
        const qsizetype colon = line.indexOf(':');
        if (colon <= 0)
            return {HttpParseStatus::BadRequest, {}};

        QByteArray name = line.left(colon);
        for (char &ch : name) {
            if (!isHeaderNameChar(static_cast<unsigned char>(ch)))
                return {HttpParseStatus::BadRequest, {}};
            if (ch >= 'A' && ch <= 'Z')
                ch = static_cast<char>(ch - 'A' + 'a');
        }
        const QByteArray field = line.mid(colon + 1);
        const QByteArray value = field.trimmed();
        if (field.contains('\r') || field.contains('\n') || field.contains('\v')
            || field.contains('\f') || hasUnsafeControlChars(value))
            return {HttpParseStatus::BadRequest, {}};
        if (name == "transfer-encoding")
            return {HttpParseStatus::UnsupportedTransferEncoding, {}};
        if (isSingletonHeader(name) && req.headers.contains(name))
            return {HttpParseStatus::BadRequest, {}};
        if (name == "content-length") {
            if (!parseUnsignedLength(value, contentLength))
                return {HttpParseStatus::BadRequest, {}};
            if (contentLength > maxHttpBodyBytes)
                return {HttpParseStatus::TooLarge, {}};
            hasContentLength = true;
        }
        req.headers.insert(name, value);
    }

    if (version == "HTTP/1.1" && !req.headers.contains("host"))
        return {HttpParseStatus::BadRequest, {}};
    if ((req.method == "GET" || req.method == "HEAD") && hasContentLength && contentLength > 0)
        return {HttpParseStatus::BadRequest, {}};

    const qsizetype bodyStart = headerEnd + separator.size();
    const qsizetype available = raw.size() - bodyStart;
    if (available < contentLength)
        return {HttpParseStatus::Incomplete, {}};
    if (available > contentLength)
        return {HttpParseStatus::BadRequest, {}}; // Reject pipelined or smuggled trailing bytes.

    if (contentLength > 0)
        req.body = raw.mid(bodyStart, contentLength);
    return {HttpParseStatus::Complete, std::move(req)};
}

bool validateLoopbackHost(const QByteArray &hostHeader, quint16 port)
{
    if (port == 0 || hostHeader.isEmpty())
        return false;
    const QByteArray portBytes = QByteArray::number(port);
    const QByteArray ipHost = QByteArrayLiteral("127.0.0.1:") + portBytes;
    const QByteArray localHost = QByteArrayLiteral("localhost:") + portBytes;
    const QByteArray host = httpAuthority(hostHeader);
    return host == ipHost || host == localHost;
}

bool validateOrigin(const QByteArray &originHeader, const QByteArray &hostHeader, bool required,
                    const QByteArray &fetchSiteHeader, bool navigation)
{
    const bool sameOriginFetch = fetchSiteHeader.toLower() == "same-origin";
    if (originHeader.isEmpty())
        return !required || sameOriginFetch;
    if (originHeader.toLower() == "null") {
        // Under Referrer-Policy: no-referrer, browsers may send "Origin: null"
        // on same-origin form POSTs and top-level navigations. Accept it only
        // for same-origin requests (Sec-Fetch-Site: same-origin) or top-level
        // GET navigations (already gated by validateFetchSite).
        return sameOriginFetch || (!required && navigation);
    }
    if (hostHeader.isEmpty())
        return false;
    const QByteArray scheme = QByteArrayLiteral("http://");
    return originHeader.left(scheme.size()).toLower() == scheme
        && httpAuthority(originHeader.mid(scheme.size())) == httpAuthority(hostHeader);
}

bool validateFetchSite(const QByteArray &fetchSiteHeader, bool navigation)
{
    if (fetchSiteHeader.isEmpty())
        return true;
    const QByteArray lowered = fetchSiteHeader.toLower();
    if (lowered == "same-origin")
        return true;
    return navigation && lowered == "none";
}

bool constantTimeEqual(QByteArrayView a, QByteArrayView b)
{
    const qsizetype len = a.size();
    unsigned char diff = static_cast<unsigned char>(a.size() != b.size());
    const qsizetype common = a.size() < b.size() ? a.size() : b.size();
    for (qsizetype i = 0; i < common; ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0 && len > 0;
}

QByteArray extractCookie(const QByteArray &cookieHeader, QByteArrayView name)
{
    if (cookieHeader.isEmpty() || name.isEmpty())
        return {};
    const QList<QByteArray> pairs = cookieHeader.split(';');
    for (const QByteArray &rawPair : pairs) {
        const QByteArray trimmed = rawPair.trimmed();
        const qsizetype eq = trimmed.indexOf('=');
        if (eq <= 0)
            continue;
        if (trimmed.left(eq).trimmed() == name)
            return trimmed.mid(eq + 1).trimmed();
    }
    return {};
}

QByteArray formatHttpResponse(const HttpResponse &response, bool headOnly)
{
    QByteArray out;
    out.reserve(512 + (headOnly ? 0 : response.body.size()));
    out.append("HTTP/1.1 ");
    out.append(QByteArray::number(response.status));
    out.append(' ');
    out.append(response.reason);
    out.append("\r\n");

    const auto appendHeader = [&](QByteArrayView k, QByteArrayView v) {
        if (hasUnsafeControlChars(k) || hasUnsafeControlChars(v))
            return;
        out.append(k);
        out.append(": ");
        out.append(v);
        out.append("\r\n");
    };

    appendHeader("Content-Type", response.contentType);
    appendHeader("Content-Length", QByteArray::number(response.body.size()));
    appendHeader("Connection", "close");
    appendHeader("Cache-Control", "no-store");
    appendHeader("Pragma", "no-cache");
    appendHeader("Referrer-Policy", "no-referrer");
    appendHeader("X-Content-Type-Options", "nosniff");
    appendHeader("X-Frame-Options", "DENY");
    appendHeader("Cross-Origin-Resource-Policy", "same-origin");
    appendHeader("Cross-Origin-Opener-Policy", "same-origin");
    appendHeader("Content-Security-Policy",
                 "default-src 'none'; script-src 'self'; style-src 'self'; "
                 "img-src 'self' data:; connect-src 'self'; form-action 'self'; "
                 "frame-ancestors 'none'; base-uri 'none'");

    for (const auto &extra : response.extraHeaders)
        appendHeader(extra.first, extra.second);

    out.append("\r\n");
    if (!headOnly && !response.body.isEmpty())
        out.append(response.body);
    return out;
}

} // namespace WebReport
