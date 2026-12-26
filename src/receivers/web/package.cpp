#include "package.h"
#include "serialize.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonObject>
#include <QResource>

static void initWebAssetsResource()
{
    Q_INIT_RESOURCE(web_assets);
}

namespace WebReport {
QString collectionFailureMessage(Collection::Status status, CollectionPurpose purpose)
{
    switch (status) {
    case Collection::Status::LimitExceeded:
        if (purpose == CollectionPurpose::Scope)
            return QCoreApplication::translate("HardwareBrowser", "Scope collection exceeded the device count or time limit.");
        return QCoreApplication::translate("ExportDialog", "The export exceeded the device count or time limit.");
    case Collection::Status::CredentialsChanged:
        return QCoreApplication::translate("ExportDialog", "Effective user credentials changed during collection.");
    case Collection::Status::InvalidSelection:
        return QCoreApplication::translate("ExportDialog", "The captured device selection is no longer valid.");
    case Collection::Status::OutputFailed:
    case Collection::Status::Complete:
    case Collection::Status::Cancelled:
        break;
    }
    if (purpose == CollectionPurpose::Scope)
        return QCoreApplication::translate("HardwareBrowser", "Scope collection failed or exceeded the response memory limit.");
    return QCoreApplication::translate("ExportDialog", "Could not package the detailed HTML report.");
}

namespace {

struct WebAssets {
    QByteArray head, body, tail;
    QByteArray styleCss, providerJs, browserJs, offlineJs, liveJs;

    bool ready() const
    {
        return !head.isEmpty() && !body.isEmpty() && !tail.isEmpty()
            && !styleCss.isEmpty() && !providerJs.isEmpty() && !browserJs.isEmpty();
    }
};

QByteArray readEmbeddedAsset(const QString &name)
{
    QFile file(QStringLiteral(":/web/") + name);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

const WebAssets &embeddedWebAssets()
{
    static const WebAssets assets = [] {
        initWebAssetsResource();
        const auto html = readEmbeddedAsset(QStringLiteral("index.html"));
        const QByteArray style = QByteArrayLiteral("<!-- STYLE -->");
        const QByteArray scripts = QByteArrayLiteral("<!-- SCRIPTS -->");
        const auto first = html.indexOf(style);
        const auto last = html.indexOf(scripts);
        if (first < 0 || last < first + style.size()
            || first != html.lastIndexOf(style) || last != html.lastIndexOf(scripts))
            return WebAssets{};

        // Split the template once. Never search inserted scripts or report data for markers.
        WebAssets loaded;
        loaded.head = html.left(first);
        loaded.body = html.mid(first + style.size(), last - first - style.size());
        loaded.tail = html.mid(last + scripts.size());
        loaded.styleCss = readEmbeddedAsset(QStringLiteral("style.css"));
        loaded.providerJs = readEmbeddedAsset(QStringLiteral("provider.js"));
        loaded.browserJs = readEmbeddedAsset(QStringLiteral("browser.js"));
        loaded.offlineJs = readEmbeddedAsset(QStringLiteral("offline.js"));
        loaded.liveJs = readEmbeddedAsset(QStringLiteral("live.js"));
        return loaded;
    }();
    return assets;
}

} // namespace

QByteArray escapeEmbeddedJson(const QByteArray &json)
{
    const qsizetype count = json.count('<');
    if (!count)
        return json;
    QByteArray out;
    out.reserve(json.size() + count * 5);
    qsizetype pos = 0;
    while (pos < json.size()) {
        const qsizetype next = json.indexOf('<', pos);
        if (next < 0) {
            out.append(json.constData() + pos, json.size() - pos);
            break;
        }
        if (next > pos)
            out.append(json.constData() + pos, next - pos);
        out.append("\\u003c", 6);
        pos = next + 1;
    }
    return out;
}

bool standaloneAssetsAvailable()
{
    const auto &assets = embeddedWebAssets();
    return assets.ready() && !assets.offlineJs.isEmpty();
}

QByteArray packageStandaloneHtml(const QByteArray &jsonBundle)
{
    if (jsonBundle.isEmpty() || !standaloneAssetsAvailable())
        return {};
    const auto &assets = embeddedWebAssets();
    const auto json = escapeEmbeddedJson(jsonBundle);
    QByteArray out;
    out.reserve(assets.head.size() + assets.body.size() + assets.tail.size() + assets.styleCss.size()
                + json.size() + assets.providerJs.size() + assets.browserJs.size() + assets.offlineJs.size() + 256);
    out += assets.head;
    out += "<style>";
    out += assets.styleCss;
    out += "</style>";
    out += assets.body;
    out += "<script id=\"snapshot\" type=\"application/json\">";
    out += json;
    out += "</script>\n<script>";
    out += assets.providerJs;
    out += '\n';
    out += assets.browserJs;
    out += '\n';
    out += assets.offlineJs;
    out += "</script>";
    out += assets.tail;
    return out;
}

QByteArray liveIndexHtml(const QByteArray &csrfToken)
{
    const auto &assets = embeddedWebAssets();
    if (!assets.ready() || assets.liveJs.isEmpty() || csrfToken.isEmpty())
        return {};
    return assets.head
        + "<meta name=\"referrer\" content=\"no-referrer\">\n"
          "<meta name=\"qldm-csrf\" content=\"" + csrfToken + "\">\n"
          "<link rel=\"stylesheet\" href=\"/assets/style.css\">"
        + assets.body
        + "<script src=\"/assets/provider.js\" defer></script>\n"
          "<script src=\"/assets/browser.js\" defer></script>\n"
          "<script src=\"/assets/live.js\" defer></script>"
        + assets.tail;
}

QByteArray liveAsset(QStringView name)
{
    const auto &assets = embeddedWebAssets();
    if (name == u"style.css") return assets.styleCss;
    if (name == u"provider.js") return assets.providerJs;
    if (name == u"browser.js") return assets.browserJs;
    if (name == u"live.js") return assets.liveJs;
    return {};
}

} // namespace WebReport

QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options)
{
    using namespace WebReport;
    const auto json = Serializer::encode(Serializer::overview(data, options));
    if (json.size() > maxStandalonePayloadBytes)
        return {};
    return packageStandaloneHtml(json);
}
