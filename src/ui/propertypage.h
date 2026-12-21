#pragma once

#include <QFrame>
#include <QLayout>
#include <QSize>
#include <QSizePolicy>
#include <QString>

class QDialog;
class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

class QScrollArea;
class QHBoxLayout;
struct PropertyPageWidgets {
    QVBoxLayout *layout;
    QHBoxLayout *actions;
    QVBoxLayout *groups;
    QPushButton *copyButton;
    QLabel *notice;
    QScrollArea *scroll;
};

// The caller inserts the initially hidden page and supplies the document.
PropertyPageWidgets setupPropertyPage(QWidget *page);

struct ReportPageLayout {
    QVBoxLayout *contents;
    QHBoxLayout *actions;
};
ReportPageLayout reportPageLayout(QWidget *parent);

// Install plain report content without painting a separate palette background.
// Call after constructing the content layout. Child controls retain their paint.
void setReportScrollContent(QScrollArea *scroll, QWidget *content);

// Screen-aware default size clamped to [minSize, maxSize] and 85% of the active screen.
QSize screenScaledSize(const QWidget *reference, double widthFraction, double heightFraction,
                       const QSize &minSize, const QSize &maxSize);
// Applies the runtime-remembered size for key (in-memory only, no disk writes) or a
// screen-aware default, and tracks subsequent manual resizes during the current session.
void applySessionDialogSize(QDialog *dialog, const QString &key,
                            double widthFraction, double heightFraction,
                            const QSize &minSize, const QSize &maxSize);
