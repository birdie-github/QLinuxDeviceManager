#pragma once

#include <QDialog>

class DocumentPage;
class QHBoxLayout;
class QPushButton;
class QTabWidget;
class QVBoxLayout;

class ReportDialog : public QDialog {
    Q_OBJECT
public:
    virtual void setBusy(bool busy);

signals:
    void refreshRequested();

protected:
    struct WindowSize {
        QString key;
        double width, height;
        QSize minimum, maximum;
    };
    ReportDialog(QWidget *parent, const WindowSize &size, const QString &refreshLabel);
    DocumentPage *addPage(const QString &title);
    void setPageVisible(DocumentPage *page, bool visible, const QString &title, int index = -1);
    void setCopyEnabled(bool enabled);
    virtual QString copyHeading() const { return windowTitle(); }

    QVBoxLayout *layout_;
    QTabWidget *tabs_;
    QHBoxLayout *footer_;
    QPushButton *refresh_;

private:
    void copyInformation(bool all) const;
    const QString refreshLabel_;
    QPushButton *copyTab_;
    QPushButton *copyAll_;
};
