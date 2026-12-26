#include "receivers/compact.h"
#include "reports/iconcredits.h"
#include "reports/valueformat.h"
#include <QFile>
#include <QResource>

static const QString &embeddedReportCss()
{
    static const QString css = [] {
        Q_INIT_RESOURCE(report_assets);
        QFile file(QStringLiteral(":/report/report.css"));
        if (!file.open(QIODevice::ReadOnly))
            return QString();
        return QString::fromUtf8(file.readAll());
    }();
    return css;
}

QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options)
{
    using namespace ReportInternal;

    const auto redactor = compactRedactor(data, options.redactPrivate);
    const auto view = options.redactPrivate ? redactor.redact(data.tree.view) : data.tree.view;
    const QVector<ReportSection> sections = options.includeSystem
        ? buildSystemSections(data.system, options.redactPrivate, redactor)
        : QVector<ReportSection>();

    const QString title = options.includeSystem && options.includeTree
        ? trExport("QLinuxDeviceManager — System Report")
        : options.includeSystem
            ? trExport("QLinuxDeviceManager — System Information")
            : trExport("Device Tree — %1").arg(view);

    QString html = QStringLiteral(
        "<!doctype html>\n"
        "<html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>%1</title>\n").arg(title.toHtmlEscaped());

    html += QStringLiteral("<style>\n");
    html += embeddedReportCss();
    html += QStringLiteral("</style></head><body><a id=\"top\"></a>\n");

    if (options.includeTree && !data.tree.icons.isEmpty()) {
        html += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" class=\"icon-definitions\" aria-hidden=\"true\"><defs>\n");
        for (qsizetype id = 0; id < data.tree.icons.size(); ++id) {
            if (data.tree.icons[id].isEmpty()) continue;
            html += QStringLiteral("<image id=\"tree-icon-%1\" width=\"32\" height=\"32\" href=\"data:image/png;base64,%2\"/>\n")
                .arg(id).arg(QString::fromLatin1(data.tree.icons[id].toBase64()));
        }
        html += QStringLiteral("</defs></svg>\n");
    }

    html += QStringLiteral("<main><header><h1>%1</h1><div class=\"meta\">").arg(title.toHtmlEscaped());
    const QString version = !data.appVersion.isEmpty() ? data.appVersion : QCoreApplication::applicationVersion();
    if (!version.isEmpty())
        html += QStringLiteral("<span>%1</span>").arg(QStringLiteral("QLinuxDeviceManager %1").arg(version).toHtmlEscaped());
    const QString stamp = !data.capturedAt.isEmpty() ? data.capturedAt : data.tree.capturedAt;
    if (!stamp.isEmpty())
        html += QStringLiteral("<span>%1</span>").arg(trExport("Captured: %1").arg(stamp).toHtmlEscaped());
    if (options.includeTree && !data.tree.query.isEmpty()) {
        const QString filterMeta = options.redactPrivate
            ? trExport("Filtered device tree")
            : trExport("Search filter: %1").arg(data.tree.query);
        html += QStringLiteral("<span>%1</span>").arg(filterMeta.toHtmlEscaped());
    }
    if (options.redactPrivate)
        html += QStringLiteral("<span class=\"badge\">%1</span>").arg(trExport("Private information redacted").toHtmlEscaped());
    html += QStringLiteral("</div></header>\n");

    // Table of Contents (shown whenever there are 2+ sections).
    const int totalSections = static_cast<int>(sections.size()) + (options.includeTree ? 1 : 0);
    if (totalSections >= 2) {
        html += QStringLiteral("<nav class=\"toc\" aria-label=\"%1\"><div class=\"toc-title\">%1</div><ul>\n")
            .arg(trExport("Contents").toHtmlEscaped());
        for (const ReportSection &sec : sections) {
            html += QStringLiteral("<li><a href=\"#%1\">%2</a></li>\n")
                .arg(sec.id.toHtmlEscaped(), sec.title.toHtmlEscaped());
        }
        if (options.includeTree) {
            html += QStringLiteral("<li><a href=\"#sec-device-tree\">%1</a></li>\n")
                .arg(trExport("Device Tree").toHtmlEscaped());
        }
        html += QStringLiteral("</ul></nav>\n");
    }

    // System Information sections
    for (const ReportSection &sec : sections) {
        html += QStringLiteral("<section class=\"card\" id=\"%1\"><h2>%2</h2>\n")
            .arg(sec.id.toHtmlEscaped(), sec.title.toHtmlEscaped());
        if (!sec.fields.isEmpty()) {
            html += QStringLiteral("<table class=\"kv\"><tbody>\n");
            for (const ReportKV &kv : sec.fields) {
                const QString cls = isPureHexValue(kv.value) ? QStringLiteral(" class=\"mono\"") : QString();
                html += QStringLiteral("<tr><th>%1</th><td%2>%3</td></tr>\n")
                    .arg(kv.key.toHtmlEscaped(), cls, kv.value.toHtmlEscaped());
            }
            html += QStringLiteral("</tbody></table>\n");
        }
        for (const ReportTableBlock &tbl : sec.tables) {
            if (!tbl.title.isEmpty())
                html += QStringLiteral("<h3>%1</h3>\n").arg(tbl.title.toHtmlEscaped());
            html += QStringLiteral("<table class=\"grid\"><thead><tr>");
            for (const QString &h : tbl.headers)
                html += QStringLiteral("<th>%1</th>").arg(h.toHtmlEscaped());
            html += QStringLiteral("</tr></thead><tbody>\n");
            for (const QStringList &row : tbl.rows) {
                html += QStringLiteral("<tr>");
                for (qsizetype c = 0; c < tbl.headers.size(); ++c) {
                    const QString cell = row.value(c);
                    const QString cls = isPureHexValue(cell) ? QStringLiteral(" class=\"mono\"") : QString();
                    html += QStringLiteral("<td%1>%2</td>").arg(cls, cell.toHtmlEscaped());
                }
                html += QStringLiteral("</tr>\n");
            }
            html += QStringLiteral("</tbody></table>\n");
        }
        html += QStringLiteral("</section>\n");
    }

    // Device Tree section
    if (options.includeTree) {
        const QString treeTitle = data.tree.view.isEmpty()
            ? trExport("Device Tree")
            : trExport("Device Tree — %1").arg(view);
        html += QStringLiteral("<section class=\"card\" id=\"sec-device-tree\"><h2>%1</h2>\n")
            .arg(treeTitle.toHtmlEscaped());
        html += QStringLiteral("<div class=\"tree-controls\">"
            "<button type=\"button\" id=\"expand\">%1</button>"
            "<button type=\"button\" id=\"collapse\">%2</button></div>\n<ul class=\"tree\">\n")
            .arg(trExport("Expand all").toHtmlEscaped(), trExport("Collapse all").toHtmlEscaped());
        int depth = 0;
        bool fixedRoot = false;
        const auto closeBranch = [&] {
            --depth;
            html += depth == 0 && fixedRoot ? QStringLiteral("</ul></li>\n")
                                             : QStringLiteral("</ul></details></li>\n");
        };
        for (const TreeExportRow &row : data.tree.rows) {
            while (depth > row.depth)
                closeBranch();
            QString label = treeRowLabel(row, options.redactPrivate, redactor).toHtmlEscaped();
            if (row.icon >= 0 && row.icon < data.tree.icons.size() && !data.tree.icons[row.icon].isEmpty()) {
                label.prepend(QStringLiteral(
                    "<svg class=\"icon\" viewBox=\"0 0 32 32\" aria-hidden=\"true\" focusable=\"false\">"
                    "<use href=\"#tree-icon-%1\"/></svg>").arg(row.icon));
            }
            if (row.branch) {
                if (depth == 0)
                    fixedRoot = row.computer;
                if (depth == 0 && fixedRoot)
                    html += QStringLiteral("<li><strong>%1</strong><ul>\n").arg(label);
                else
                    html += QStringLiteral("<li><details%1><summary>%2</summary><ul>\n")
                        .arg(row.expanded ? QStringLiteral(" open") : QString(), label);
                ++depth;
            } else {
                html += QStringLiteral("<li><span class=\"leaf\">%1</span></li>\n").arg(label);
            }
        }
        while (depth > 0)
            closeBranch();
        html += QStringLiteral("</ul></section>\n");
    }

    if (options.includeTree && data.tree.icons8)
        html += QStringLiteral("<footer><p>%1</p></footer>\n").arg(icons8AttributionHtml());

    html += QStringLiteral("</main>\n"
        "<a href=\"#top\" class=\"back-to-top\" title=\"%1\" aria-label=\"%1\">&#8593;</a>\n")
        .arg(trExport("Back to top").toHtmlEscaped());

    if (options.includeTree) {
        html += QStringLiteral(R"(<script>
for (const [id, open] of [['expand', true], ['collapse', false]]) {
  const btn = document.getElementById(id);
  if (btn) btn.addEventListener('click', () => {
    for (const branch of document.querySelectorAll('details')) branch.open = open;
  });
}
</script>
)");
    }

    html += QStringLiteral("</body></html>\n");
    return html.toUtf8();
}
