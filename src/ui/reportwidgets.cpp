#include "reportwidgets.h"

#include <QDialog>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QLabel>
#include <QScreen>
#include <QScrollArea>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <utility>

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

void setReportScrollContent(QScrollArea *scroll, QWidget *content)
{
    scroll->setWidget(content);
    // QScrollArea::setWidget enables autoFillBackground on content. A tab's
    // style-drawn surface may differ from the palette's Window brush; allow
    // parent-background propagation through these plain container layers.
    scroll->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    content->setAutoFillBackground(false);
}

PropertyPageWidgets setupPropertyPage(QWidget *page)
{
    page->hide();
    auto *layout = new QVBoxLayout(page);
    auto *notice = plainLabel({}, page);
    // Preserve QLabel's height-for-width flag when changing vertical sizing.
    auto policy = notice->sizePolicy();
    policy.setVerticalPolicy(QSizePolicy::Maximum);
    notice->setSizePolicy(policy);
    layout->addWidget(notice);

    auto *scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *content = new QWidget(scroll);
    auto *groups = new QVBoxLayout(content);
    groups->setSizeConstraint(QLayout::SetMinAndMaxSize);
    setReportScrollContent(scroll, content);
    layout->addWidget(scroll, 1);

    auto *actions = new QHBoxLayout;
    layout->addLayout(actions);
    return {layout, actions, groups, notice, scroll};
}

namespace {
QRect activeScreenGeometry(const QWidget *reference)
{
    const QScreen *screen = nullptr;
    if (reference) {
        if (const QWidget *top = reference->window())
            screen = top->screen();
        if (!screen && reference->parentWidget())
            if (const QWidget *parentTop = reference->parentWidget()->window())
                screen = parentTop->screen();
    }
    if (!screen) screen = QGuiApplication::primaryScreen();
    return screen ? screen->availableGeometry() : QRect();
}

QHash<QString, QSize> &sessionDialogSizes()
{
    static QHash<QString, QSize> sizes;
    return sizes;
}

class SessionSizeTracker final : public QObject {
public:
    SessionSizeTracker(QDialog *dialog, QString key)
        : QObject(dialog), dialog_(dialog), key_(std::move(key))
    {
        dialog_->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == dialog_ && event->type() == QEvent::Resize
            && dialog_->isVisible() && !dialog_->isMaximized()) {
            const QSize size = dialog_->size();
            if (size.isValid()) sessionDialogSizes().insert(key_, size);
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QDialog *dialog_ = nullptr;
    QString key_;
};
} // namespace

QSize screenScaledSize(const QWidget *reference, double widthFraction, double heightFraction,
                       const QSize &minSize, const QSize &maxSize)
{
    const QRect avail = activeScreenGeometry(reference);
    if (!avail.isValid()) return minSize;
    const int capW = qMax(480, static_cast<int>(avail.width() * 0.85));
    const int capH = qMax(360, static_cast<int>(avail.height() * 0.85));
    const int w = qBound(minSize.width(), static_cast<int>(avail.width() * widthFraction), maxSize.width());
    const int h = qBound(minSize.height(), static_cast<int>(avail.height() * heightFraction), maxSize.height());
    return QSize(qMin(w, capW), qMin(h, capH));
}

void applySessionDialogSize(QDialog *dialog, const QString &key,
                            double widthFraction, double heightFraction,
                            const QSize &minSize, const QSize &maxSize)
{
    if (!dialog) return;
    QSize target = screenScaledSize(dialog->parentWidget() ? dialog->parentWidget() : dialog,
                                    widthFraction, heightFraction, minSize, maxSize);
    const auto it = sessionDialogSizes().constFind(key);
    if (it != sessionDialogSizes().cend() && it->isValid()) {
        const QRect avail = activeScreenGeometry(dialog->parentWidget() ? dialog->parentWidget() : dialog);
        if (avail.isValid()) {
            const int capW = qMax(480, static_cast<int>(avail.width() * 0.90));
            const int capH = qMax(360, static_cast<int>(avail.height() * 0.90));
            target = QSize(qMin(it->width(), capW), qMin(it->height(), capH));
        } else {
            target = *it;
        }
    }
    dialog->resize(target);
    new SessionSizeTracker(dialog, key);
}
