#include "internal.h"
#include "iconcredits.h"

QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options)
{
    using namespace ReportInternal;

    const ReportRedactor redactor = options.redactPrivate
        ? ReportRedactor(data.system, data.tree)
        : ReportRedactor();
    const QVector<ReportSection> sections = options.includeSystem
        ? buildSystemSections(data.system, options.redactPrivate, redactor)
        : QVector<ReportSection>();

    const QString title = options.includeSystem && options.includeTree
        ? trExport("QLinuxDeviceManager — System Report")
        : options.includeSystem
            ? trExport("QLinuxDeviceManager — System Information")
            : trExport("Device Tree — %1").arg(data.tree.view);

    QString html = QStringLiteral(
        "<!doctype html>\n"
        "<html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>%1</title>\n").arg(title.toHtmlEscaped());

    html += QStringLiteral(R"(<style>
:root {
  color-scheme: light dark;
  --bg: #f8f9fb;
  --surface: #ffffff;
  --surface-alt: #f2f4f8;
  --border: #d8dee6;
  --text: #1b222c;
  --muted: #5a6573;
  --accent: #2563eb;
  --accent-soft: #e8f0fe;
}
@media (prefers-color-scheme: dark) {
  :root {
    --bg: #12151a;
    --surface: #1a1f27;
    --surface-alt: #212732;
    --border: #303947;
    --text: #e6ebf2;
    --muted: #98a4b3;
    --accent: #60a5fa;
    --accent-soft: #1e2d44;
  }
}
html { scroll-behavior: smooth; }
body {
  font-family: system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
  line-height: 1.5;
  margin: 0;
  color: var(--text);
  background: var(--bg);
}
main { max-width: 1120px; margin: 0 auto; padding: 1.5rem 1.5rem 4rem; }
header { margin-bottom: 1.25rem; }
h1 { font-size: 1.55rem; margin: 0 0 .4rem; }
h2 {
  font-size: 1.15rem;
  margin: 0 0 .75rem;
  padding-bottom: .35rem;
  border-bottom: 1px solid var(--border);
}
h3 { font-size: .96rem; margin: 1rem 0 .45rem; color: var(--muted); }
.meta {
  display: flex;
  flex-wrap: wrap;
  gap: .45rem .9rem;
  font-size: .88rem;
  color: var(--muted);
}
.badge {
  display: inline-block;
  padding: .1rem .5rem;
  border-radius: 999px;
  background: var(--accent-soft);
  color: var(--accent);
  font-weight: 500;
}
nav.toc {
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 8px;
  padding: .85rem 1.1rem;
  margin-bottom: 1.25rem;
}
nav.toc .toc-title {
  font-size: .82rem;
  font-weight: 600;
  text-transform: uppercase;
  letter-spacing: .04em;
  color: var(--muted);
  margin-bottom: .5rem;
}
nav.toc ul {
  list-style: none;
  margin: 0;
  padding: 0;
  display: flex;
  flex-wrap: wrap;
  gap: .4rem .6rem;
}
nav.toc a {
  display: inline-block;
  padding: .25rem .65rem;
  border-radius: 6px;
  background: var(--surface-alt);
  color: var(--text);
  text-decoration: none;
  font-size: .9rem;
  border: 1px solid var(--border);
}
nav.toc a:hover { border-color: var(--accent); color: var(--accent); }
section.card {
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 8px;
  padding: 1rem 1.2rem;
  margin-bottom: 1.15rem;
}
table {
  width: 100%;
  border-collapse: collapse;
  font-size: .92rem;
}
table.kv th, table.kv td, table.grid th, table.grid td {
  text-align: left;
  vertical-align: top;
  padding: .42rem .65rem;
  border-bottom: 1px solid var(--border);
  overflow-wrap: anywhere;
}
table.kv th {
  width: 14rem;
  color: var(--muted);
  font-weight: 600;
  white-space: nowrap;
}
table.kv td, table.grid td { white-space: pre-wrap; }
table.grid thead th {
  background: var(--surface-alt);
  font-weight: 600;
  color: var(--text);
  border-top: 1px solid var(--border);
}
table.grid tbody tr:nth-child(even) { background: var(--surface-alt); }
.tree-controls { margin-bottom: .75rem; }
.tree-controls button {
  font: inherit;
  font-size: .88rem;
  padding: .3rem .75rem;
  margin-right: .5rem;
  cursor: pointer;
  border-radius: 6px;
  border: 1px solid var(--border);
  background: var(--surface-alt);
  color: var(--text);
}
.tree-controls button:hover { border-color: var(--accent); }
ul.tree, ul.tree ul { list-style: none; padding-left: 1.35rem; margin: 0; }
ul.tree { padding-left: 0; }
ul.tree li { margin: .2rem 0; }
ul.tree summary { cursor: pointer; }
ul.tree summary, ul.tree .leaf { white-space: pre-wrap; overflow-wrap: anywhere; }
ul.tree .leaf { display: block; padding-left: 1rem; }
.icon { width: 16px; height: 16px; margin-right: .35rem; vertical-align: -.15em; }
.icon-definitions { position: absolute; width: 0; height: 0; overflow: hidden; }
.back-to-top {
  position: fixed;
  right: 1.25rem;
  bottom: 1.25rem;
  width: 2.5rem;
  height: 2.5rem;
  border-radius: 999px;
  display: flex;
  align-items: center;
  justify-content: center;
  text-decoration: none;
  font-size: 1.2rem;
  font-weight: 700;
  background: var(--surface);
  color: var(--text);
  border: 1px solid var(--border);
  box-shadow: 0 2px 8px rgba(0, 0, 0, .18);
}
.back-to-top:hover { border-color: var(--accent); color: var(--accent); }
footer {
  margin-top: 1.5rem;
  padding-top: .75rem;
  border-top: 1px solid var(--border);
  font-size: .85rem;
  color: var(--muted);
}
@media print {
  .tree-controls, .back-to-top, nav.toc { display: none; }
  section.card { break-inside: avoid; }
}
</style></head><body><a id="top"></a>
)");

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
                html += QStringLiteral("<tr><th>%1</th><td>%2</td></tr>\n")
                    .arg(kv.key.toHtmlEscaped(), kv.value.toHtmlEscaped());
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
                for (qsizetype c = 0; c < tbl.headers.size(); ++c)
                    html += QStringLiteral("<td>%1</td>").arg(row.value(c).toHtmlEscaped());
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
            : trExport("Device Tree — %1").arg(data.tree.view);
        html += QStringLiteral("<section class=\"card\" id=\"sec-device-tree\"><h2>%1</h2>\n")
            .arg(treeTitle.toHtmlEscaped());
        html += QStringLiteral("<div class=\"tree-controls\">"
            "<button type=\"button\" id=\"expand\">%1</button>"
            "<button type=\"button\" id=\"collapse\">%2</button></div>\n<ul class=\"tree\">\n")
            .arg(trExport("Expand all").toHtmlEscaped(), trExport("Collapse all").toHtmlEscaped());
        int depth = 0;
        for (const TreeExportRow &row : data.tree.rows) {
            while (depth > row.depth) {
                html += QStringLiteral("</ul></details></li>\n");
                --depth;
            }
            QString label = treeRowLabel(row, options.redactPrivate, redactor).toHtmlEscaped();
            if (row.icon >= 0 && row.icon < data.tree.icons.size() && !data.tree.icons[row.icon].isEmpty()) {
                label.prepend(QStringLiteral(
                    "<svg class=\"icon\" viewBox=\"0 0 32 32\" aria-hidden=\"true\" focusable=\"false\">"
                    "<use href=\"#tree-icon-%1\"/></svg>").arg(row.icon));
            }
            if (row.branch) {
                html += QStringLiteral("<li><details%1><summary>%2</summary><ul>\n")
                    .arg(row.expanded ? QStringLiteral(" open") : QString(), label);
                ++depth;
            } else {
                html += QStringLiteral("<li><span class=\"leaf\">%1</span></li>\n").arg(label);
            }
        }
        while (depth-- > 0)
            html += QStringLiteral("</ul></details></li>\n");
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
