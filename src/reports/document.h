#pragma once

#include <QStringList>
#include <QVector>
#include <deque>
#include <utility>
#include <variant>

namespace DeviceReport {
enum class ActionId { None, TestGpuLink, CopyValue };

struct Action {
    ActionId id = ActionId::None;
    QString caption, hint, accessibleName;
    bool enabled = false;
    QString fallback = {}; // Text for frontends without this action.
};

// A standalone report is an explicit projection. Local hints, clipboard
// overrides and action payloads are never used as export data.
enum class Disclosure { Local, Include, Private };

struct Field {
    QString caption, value, source;
    QString copySource;
    Action action = {};
    QString copyNote = {};
    QString copyText = {};
    Disclosure disclosure = Disclosure::Local;
};

struct CellInfo {
    QString hint, notice;
};

struct Row {
    QStringList cells;
    QString hint;
    QString copyText;
    QVector<CellInfo> info = {};
    QString id = {};
};

struct Table {
    explicit Table(QStringList columns) : headers(std::move(columns)) {}
    QStringList headers;
    QVector<Row> rows;
    QString title;
    QString copySource;
    QStringList headerHints;
    QVector<int> numericColumns;
    QString noticeTitle, hint;
    bool stretchLast = false;
    bool selectRows = false;
    QString reportTitle; // Empty tables and unnamed projections stay local.
    QVector<qsizetype> privateColumns;
};

struct Content {
    QVector<std::variant<Field, Table>> items;

    Field &field(const QString &caption, const QString &value, const QString &source = {},
               const QString &copySource = {})
    {
        items.append(Field{caption, value, source, copySource});
        return std::get<Field>(items.last());
    }
    void reportField(const QString &caption, const QString &value, const QString &source = {})
    {
        field(caption, value, source).disclosure = Disclosure::Include;
    }
    void table(Table value) { items.append(std::move(value)); }
};

struct Record {
    QString id, title;
    Content body;
};

struct Subgroup : Content {
    QString title;
};

struct Section : Content {
    QString title, hint;
    QVector<Subgroup> subgroups;
    Subgroup &subgroup(const QString &name)
    {
        subgroups.append(Subgroup{});
        subgroups.last().title = name;
        return subgroups.last();
    }
    QString selectorLabel;
    QVector<Record> records;
    QString footer, footerHint;
};

struct Body {
    // Builders may return to an earlier section after adding another.
    std::deque<Section> sections;

    Section *group(const QString &title)
    {
        auto &section = sections.emplace_back();
        section.title = title;
        return &section;
    }
};

struct Entry : Body {
    QString id, title, hint, copyText;
    QStringList cells;
};

// Preserve input order for copying. The picker groups unavailable values last.
struct Value {
    QString id, label, text, source, status;
    bool advanced = false;
    bool preformatted = false;
};

// A page with entries uses a fixed selector or a summary table with a details dialog.
struct Document : Body {
    enum class Mode { Report, Selector, Summary, Rows, Values };
    Mode mode = Mode::Report;
    // Notices are essential context. Hints may be shown on demand.
    QString notice, hint;
    QStringList copyPreamble;
    QString copyFooter;
    QVector<Entry> entries;
    QString preferredId, selectorLabel, emptyText, copySelected;
    QStringList summaryHeaders;
    QVector<Row> rows;
    bool hasRowDetails = false;
    QString detailsAction, detailsTitle, detailsCopy;
    QVector<Value> values;
    QString advancedCaption, copyValue;
    QStringList copyIntroduction() const;
    QString text(bool includeAdvanced = false) const;
};
}
