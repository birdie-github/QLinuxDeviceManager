#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QHash>
#include <QPair>
#include <QString>
#include <QVector>

namespace WebReport {

inline constexpr qsizetype maxHttpRequestLineBytes = 1024;
inline constexpr qsizetype maxHttpHeaderSectionBytes = 8192;
inline constexpr int maxHttpHeaderCount = 32;
inline constexpr qsizetype maxHttpBodyBytes = 1024;

struct HttpRequest {
    QByteArray method;
    QByteArray rawTarget;
    QString path;
    QHash<QString, QString> query;
    QHash<QByteArray, QByteArray> headers; // Lowercased header names.
    QByteArray body;
};

struct HttpResponse {
    int status = 200;
    QByteArray reason = QByteArrayLiteral("OK");
    QByteArray contentType = QByteArrayLiteral("text/plain; charset=utf-8");
    QByteArray body;
    QVector<QPair<QByteArray, QByteArray>> extraHeaders;
};

enum class HttpParseStatus {
    Incomplete,
    Complete,
    BadRequest,
    TooLarge,
    MethodNotAllowed,
    UnsupportedTransferEncoding,
};

struct HttpParseResult {
    HttpParseStatus status = HttpParseStatus::Incomplete;
    HttpRequest request;
};

HttpParseResult parseHttpRequest(const QByteArray &raw);
bool validateLoopbackHost(const QByteArray &hostHeader, quint16 port);
bool validateOrigin(const QByteArray &originHeader, const QByteArray &hostHeader, bool required,
                    const QByteArray &fetchSiteHeader = {}, bool navigation = false);
bool validateFetchSite(const QByteArray &fetchSiteHeader, bool navigation);
bool constantTimeEqual(QByteArrayView a, QByteArrayView b);
QByteArray extractCookie(const QByteArray &cookieHeader, QByteArrayView name);
QByteArray formatHttpResponse(const HttpResponse &response, bool headOnly = false);

} // namespace WebReport
