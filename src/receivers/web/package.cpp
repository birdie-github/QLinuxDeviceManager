#include "package.h"
#include "serialize.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonObject>
#include <QResource>
#include <optional>
#include <utility>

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

bool appendBounded(QByteArray &buffer, const QByteArray &chunk)
{
    if (chunk.size() > maxStandalonePayloadBytes - buffer.size())
        return false;
    buffer.append(chunk);
    return true;
}

bool isValidDeviceId(const QString &id)
{
    if (id.size() < 2 || id.at(0) != QLatin1Char('d'))
        return false;
    for (qsizetype i = 1; i < id.size(); ++i)
        if (id.at(i) < QLatin1Char('0') || id.at(i) > QLatin1Char('9'))
            return false;
    return true;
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

QByteArray packageStandaloneHtml(const QByteArray &jsonBundle)
{
    if (jsonBundle.isEmpty())
        return {};
    return assembleStandaloneHtml(escapeEmbeddedJson(jsonBundle));
}

StandaloneExportResult collectStandaloneHtml(
    const Collection::Request &request,
    const TreeExportSnapshot &visuals,
    bool redact,
    const std::function<bool(int, int, const Device *)> &progress,
    const std::function<bool()> &cancelled,
    const Collection::Reader &read)
{
    StandaloneExportResult result;
    result.collection.started = QDateTime::currentDateTimeUtc();
    const auto failEarly = [&](Collection::Status status) {
        result.collection.status = status;
        result.collection.finished = QDateTime::currentDateTimeUtc();
        return result;
    };

    if (request.single.has_value() || !request.selection.valid())
        return failEarly(Collection::Status::InvalidSelection);
    if (!visuals.rows.isEmpty()) {
        if (visuals.rows.size() != request.selection.rows().size())
            return failEarly(Collection::Status::InvalidSelection);
        for (qsizetype i = 0; i < visuals.rows.size(); ++i) {
            const auto &row = request.selection.rows().at(i);
            const auto &visual = visuals.rows.at(i);
            if (visual.depth != row.depth || visual.label != row.label)
                return failEarly(Collection::Status::InvalidSelection);
        }
    }
    if (!embeddedWebAssets().valid)
        return failEarly(Collection::Status::OutputFailed);

    std::optional<Serializer> serializer;
    QByteArray json;
    bool hasDevice = false;

    const auto beginBundle = [&](const SystemProperties &systemSnapshot, bool includeSystem) -> bool {
        serializer.emplace(request.selection, systemSnapshot, redact);
        const QJsonObject inv = serializer->inventory(visuals);
        if (inv.isEmpty())
            return false;
        if (!appendBounded(json, QByteArrayLiteral("{\"inventory\":"))
            || !appendBounded(json, escapeEmbeddedJson(Serializer::encode(inv))))
            return false;
        if (includeSystem) {
            const QJsonObject sys = serializer->system(systemSnapshot);
            if (sys.isEmpty())
                return false;
            if (!appendBounded(json, QByteArrayLiteral(",\"system\":"))
                || !appendBounded(json, escapeEmbeddedJson(Serializer::encode(sys))))
                return false;
        }
        return appendBounded(json, QByteArrayLiteral(",\"devices\":{"));
    };

    if (!request.selection.includeSystem && !beginBundle(SystemProperties{}, false))
        return failEarly(Collection::Status::InvalidSelection);

    Collection::Callbacks callbacks;
    callbacks.progress = progress;
    callbacks.cancelled = cancelled;
    if (request.selection.includeSystem) {
        callbacks.system = [&](const SystemProperties &systemSnapshot) {
            return beginBundle(systemSnapshot, true);
        };
    }
    callbacks.device = [&](int index, const DeviceProperties &snapshot) {
        if (!serializer)
            return false;
        const QJsonObject response = serializer->device(index, snapshot);
        if (response.isEmpty())
            return false;
        const QString id = response.value(QStringLiteral("id")).toString();
        if (!isValidDeviceId(id))
            return false;
        QByteArray prefix;
        if (hasDevice)
            prefix.append(',');
        prefix.append('"');
        prefix.append(id.toLatin1());
        prefix.append("\":");
        if (!appendBounded(json, prefix)
            || !appendBounded(json, escapeEmbeddedJson(Serializer::encode(response))))
            return false;
        hasDevice = true;
        return true;
    };

    result.collection = Collection::run(request, callbacks, read);
    if (result.collection.status != Collection::Status::Complete) {
        json.clear();
        return result;
    }
    if (!serializer || !appendBounded(json, QByteArrayLiteral("}}"))) {
        json.clear();
        result.collection.status = Collection::Status::OutputFailed;
        return result;
    }
    result.html = assembleStandaloneHtml(json);
    json.clear();
    json.squeeze();
    if (result.html.isEmpty())
        result.collection.status = Collection::Status::OutputFailed;
    return result;
}

} // namespace WebReport
