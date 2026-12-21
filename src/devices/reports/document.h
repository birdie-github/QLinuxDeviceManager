#pragma once

#include <QStringList>
#include <QVector>
#include <deque>
#include <utility>
#include <variant>

namespace DeviceReport {
struct Field {
    QString caption, value, source;
    QString copySource;
};

struct Row {
    QStringList cells;
    QString hint;
    QString copyText;
};

struct Table {
    explicit Table(QStringList columns) : headers(std::move(columns)) {}
    QStringList headers;
    QVector<Row> rows;
    QString title;
    QString copySource;
    bool selectRows = false;
};

struct Content {
    QVector<std::variant<Field, Table>> items;

    void field(const QString &caption, const QString &value, const QString &source = {},
               const QString &copySource = {})
    {
        items.append(Field{caption, value, source, copySource});
    }
    void table(Table value) { items.append(std::move(value)); }
};

struct Record {
    QString id, title;
    Content body;
};

struct Section : Content {
    QString title;
    QString selectorLabel;
    QVector<Record> records;
    QString footer;
};

struct Document {
    QString heading, hint, copyCaption;
    QStringList preamble;
    QString copyFooter;
    // Builders may return to an earlier section after adding another.
    std::deque<Section> sections;

    Section *group(const QString &title)
    {
        auto &section = sections.emplace_back();
        section.title = title;
        return &section;
    }
    QString text() const;
};
}
