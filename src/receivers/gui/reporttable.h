#pragma once
#include <QTableWidget>
#include <QVector>

// Read-only report embedded in a scrolling page. The table always exposes all
// rows/columns; its containing page owns scrolling. Callers retain selection policy.
class ReportTable final : public QTableWidget {
    Q_OBJECT
public:
    explicit ReportTable(QWidget *parent = nullptr);
    ReportTable(int rows, int columns, QWidget *parent = nullptr);
    void fitContents();
    void scrollTo(const QModelIndex &index, ScrollHint hint = EnsureVisible) override;
protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
private:
    void copySelection() const;
    bool fitQueued_ = false;
    bool fitting_ = false;
    bool refitAfterResize_ = false;
    int initializedColumns_ = -1;
    QVector<int> preferredWidths_;
};
