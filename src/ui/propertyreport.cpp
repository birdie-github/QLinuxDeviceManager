#include "propertyreport.h"

#include <QLabel>
#include <QSizePolicy>

QString propertyToolTip(const QString &source)
{
    if (source.trimmed().isEmpty()) return {};
    return "<qt>" + source.toHtmlEscaped().replace('\n', "<br>") + "</qt>";
}

namespace {
QLabel *selectableLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    return label;
}
}
QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = selectableLabel(text, parent);
    label->setFocusPolicy(Qt::StrongFocus);
    return label;
}
QLabel *propertyValueLabel(const QString &text, QWidget *parent)
{
    auto *label = selectableLabel(text, parent);
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    label->setSizePolicy(policy);
    label->setAlignment(Qt::AlignLeading | Qt::AlignTop);
    label->setMinimumWidth(120);
    return label;
}
