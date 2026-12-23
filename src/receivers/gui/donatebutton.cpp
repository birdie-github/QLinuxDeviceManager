#include "donatebutton.h"
#include <QCoreApplication>
#include <QFontMetrics>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionFocusRect>
#include <QtMath>

namespace {
QString caption()
{
    return QCoreApplication::translate("DonateButton", "Donate with ");
}

qreal kofiWidth(const QPixmap &logo, const QFontMetrics &metrics, qreal logoHeight)
{
    if (logo.isNull() || logo.height() <= 0)
        return metrics.horizontalAdvance(QStringLiteral("Ko-fi"));
    return logoHeight * logo.width() / qreal(logo.height());
}
}

DonateButton::DonateButton(QWidget *parent)
    : QPushButton(parent),
      logo_(QStringLiteral(":/icons/kofi"))
{
    setText(caption() + QStringLiteral("Ko-fi"));
    setToolTip(QCoreApplication::translate("DonateButton", "Support development via Ko-fi"));
    setAutoDefault(false);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover);
}

QSize DonateButton::sizeHint() const
{
    const QFontMetrics metrics = fontMetrics();
    const int logoHeight = metrics.height();
    const int logoWidth = qCeil(kofiWidth(logo_, metrics, logoHeight));
    return QSize(metrics.horizontalAdvance(caption()) + logoWidth + 24,
        logoHeight + 12);
}

void DonateButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) painter.setOpacity(0.5);
    const QRectF pill = QRectF(rect()).adjusted(1, 1, -1, -1);
    const auto shade = [this](QColor color) {
        if (isDown()) return color.darker(110);
        return underMouse() ? color.lighter(105) : color;
    };
    painter.setPen(Qt::NoPen);
    painter.setBrush(shade(QColor("#349596")));
    painter.drawRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);

    const QFontMetrics metrics = fontMetrics();
    const int prefixWidth = metrics.horizontalAdvance(caption());
    const qreal logoHeight = metrics.height();
    const qreal logoWidth = kofiWidth(logo_, metrics, logoHeight);
    const qreal contentWidth = prefixWidth + logoWidth;
    qreal x = (width() - contentWidth) / 2.0;
    const qreal baseline = (height() - metrics.height()) / 2.0 + metrics.ascent();
    painter.setFont(font());
    painter.setPen(QColor("#1a1a1a"));
    painter.drawText(QPointF(x, baseline), caption());
    x += prefixWidth;
    if (logo_.isNull() || logo_.height() <= 0) {
        painter.drawText(QPointF(x, baseline), QStringLiteral("Ko-fi"));
    } else {
        const qreal logoY = (height() - logoHeight) / 2.0;
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(QRectF(x, logoY, logoWidth, logoHeight), logo_, QRectF(logo_.rect()));
    }

    if (hasFocus()) {
        QStyleOptionFocusRect focus;
        focus.initFrom(this);
        focus.rect = rect().adjusted(5, 5, -5, -5);
        focus.backgroundColor = QColor("#349596");
        style()->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, &painter, this);
    }
}
