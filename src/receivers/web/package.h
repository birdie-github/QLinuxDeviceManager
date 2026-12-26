#pragma once

#include "collectors/collectionsession.h"
#include "receivers/treesnapshot.h"
#include <QByteArray>
#include <QStringView>
#include <functional>

namespace WebReport {

inline constexpr qsizetype maxStandalonePayloadBytes = 128 * 1024 * 1024;

// Escapes every literal '<' as "\u003c" so UTF-8 JSON cannot terminate an
// enclosing HTML <script type="application/json"> element or open comments.
QByteArray escapeEmbeddedJson(const QByteArray &json);

bool standaloneAssetsAvailable();
QByteArray liveIndexHtml(const QByteArray &csrfToken);
QByteArray liveAsset(QStringView name);

// Packages a complete UTF-8 JSON snapshot bundle into one self-contained
// offline HTML document using the shared assets in resources/embedded/web/.
// Returns an empty byte array if input is empty or embedded assets are invalid.
QByteArray packageStandaloneHtml(const QByteArray &jsonBundle);

enum class CollectionPurpose { Export, Scope };
QString collectionFailureMessage(Collection::Status status, CollectionPurpose purpose);

struct StandaloneExportResult {
    Collection::Result collection;
    QByteArray html;
};

// Runs one bounded detailed collection session, projects each observation
// through shared disclosure and the v1 browser JSON contract, releases raw
// snapshots immediately, and packages one standalone HTML document on Complete.
// Visuals must match request.selection (or be empty when no tree visuals apply).
// A cached system snapshot supplies known secrets for tree-only redaction.
// It never causes an extra collection or adds a system page.
StandaloneExportResult collectStandaloneHtml(
    const Collection::Request &request,
    const TreeExportSnapshot &visuals,
    bool redact,
    const std::function<bool(int, int, const Device *)> &progress = {},
    const std::function<bool()> &cancelled = {},
    const Collection::Reader &read = collectDeviceProperties,
    const SystemProperties &redactionContext = {});

} // namespace WebReport
