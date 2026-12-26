#include "package.h"
#include "serialize.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonObject>
#include <QResource>

static void initWebAssetsResource()
{
    Q_INIT_RESOURCE(web_assets);
}

namespace WebReport {
QString exportFailureMessage(Collection::Status status)
{
    switch (status) {
    case Collection::Status::LimitExceeded:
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
    return QCoreApplication::translate("ExportDialog", "Could not package the detailed HTML report.");
}

namespace {

struct WebAssets {
    QByteArray indexHtml;
    QByteArray styleCss;
    QByteArray providerJs;
    QByteArray browserJs;
    bool valid = false;
};

QByteArray readEmbeddedAsset(const QString &resourcePath)
{
    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

const WebAssets &embeddedWebAssets()
{
    static const WebAssets assets = [] {
        initWebAssetsResource();
        WebAssets loaded;
        loaded.indexHtml = readEmbeddedAsset(QStringLiteral(":/web/index.html"));
        loaded.styleCss = readEmbeddedAsset(QStringLiteral(":/web/style.css"));
        loaded.providerJs = readEmbeddedAsset(QStringLiteral(":/web/provider.js"));
        loaded.browserJs = readEmbeddedAsset(QStringLiteral(":/web/browser.js"));
        loaded.valid = !loaded.indexHtml.isEmpty() && !loaded.styleCss.isEmpty()
            && !loaded.providerJs.isEmpty() && !loaded.browserJs.isEmpty();
        return loaded;
    }();
    return assets;
}

QByteArray assembleStandaloneHtml(const QByteArray &escapedJson)
{
    const WebAssets &assets = embeddedWebAssets();
    if (!assets.valid || escapedJson.isEmpty())
        return {};

    const QByteArray &html = assets.indexHtml;
    const QByteArray styleMark = QByteArrayLiteral("/* STYLE */");
    const QByteArray dataMark = QByteArrayLiteral(">DATA<");
    const QByteArray providerMark = QByteArrayLiteral("/* PROVIDER */");
    const QByteArray scriptMark = QByteArrayLiteral("/* SCRIPT */");

    const qsizetype stylePos = html.indexOf(styleMark);
    const qsizetype dataPos = stylePos >= 0 ? html.indexOf(dataMark, stylePos + styleMark.size()) : -1;
    const qsizetype providerPos = dataPos >= 0 ? html.indexOf(providerMark, dataPos + dataMark.size()) : -1;
    const qsizetype scriptPos = providerPos >= 0 ? html.indexOf(scriptMark, providerPos + providerMark.size()) : -1;
    if (stylePos < 0 || dataPos < 0 || providerPos < 0 || scriptPos < 0)
        return {};

    QByteArray out;
    out.reserve(html.size() - styleMark.size() - 4 - providerMark.size() - scriptMark.size()
                + assets.styleCss.size() + escapedJson.size()
                + assets.providerJs.size() + assets.browserJs.size());

    out.append(html.constData(), stylePos);
    out.append(assets.styleCss);

    const qsizetype afterStyle = stylePos + styleMark.size();
    out.append(html.constData() + afterStyle, (dataPos + 1) - afterStyle);
    out.append(escapedJson);

    const qsizetype afterData = dataPos + dataMark.size() - 1;
    out.append(html.constData() + afterData, providerPos - afterData);
    out.append(assets.providerJs);

    const qsizetype afterProvider = providerPos + providerMark.size();
    out.append(html.constData() + afterProvider, scriptPos - afterProvider);
    out.append(assets.browserJs);

    const qsizetype afterScript = scriptPos + scriptMark.size();
    out.append(html.constData() + afterScript, html.size() - afterScript);
    return out;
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
    return embeddedWebAssets().valid;
}

QByteArray packageStandaloneHtml(const QByteArray &jsonBundle)
{
    if (jsonBundle.isEmpty())
        return {};
    return assembleStandaloneHtml(escapeEmbeddedJson(jsonBundle));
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
