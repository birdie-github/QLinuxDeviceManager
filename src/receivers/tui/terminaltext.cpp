#include "terminaltext.h"
#include "buttonlayout.h"
#include <QTextBoundaryFinder>
#include <algorithm>
using finalcut::FString;

// Never pass terminal control characters from firmware/udev through to rendering.
FString display(QString value)
{
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar c = value.at(i);
        const auto category = c.category();
        if ((category == QChar::Other_Control || category == QChar::Other_Format)
            && c != '\n' && c != '\t')
            value[i] = QChar(0xfffd);
    }
    return FString(value.toStdWString());
}

QStringList wrapTerminalLine(QString line, std::size_t columns)
{
    line.replace('\t', "    ");
    columns = std::max<std::size_t>(2, columns);
    QStringList result;
    while (finalcut::getColumnWidth(display(line)) > columns) {
        QTextBoundaryFinder boundaries(QTextBoundaryFinder::Grapheme, line);
        qsizetype fit = 0, whitespace = 0, punctuation = 0;
        for (int end = boundaries.toNextBoundary(); end >= 0; end = boundaries.toNextBoundary()) {
            if (finalcut::getColumnWidth(display(line.left(end))) > columns) break;
            fit = end;
            const QChar last = line.at(end - 1);
            if (last.isSpace()) whitespace = end;
            else if (!last.isLetterOrNumber() && last != '_' && !last.isMark()
                     && last.category() != QChar::Punctuation_Open)
                punctuation = end;
        }
        // A grapheme wider than the viewport cannot be split safely.
        if (!fit) { result.append(line); return result; }
        // Keep space-delimited values (e.g. [0000:00:14.3]) together first.
        const qsizetype cut = whitespace ? whitespace : punctuation ? punctuation : fit;
        result.append(line.left(cut));
        line.remove(0, cut);
    }
    result.append(line);
    return result;
}

std::size_t placeButtons(std::size_t width, int row,
                         std::initializer_list<finalcut::FButton *> buttons,
                         finalcut::FButton *trailing)
{
    std::vector<finalcut::FButton *> controls;
    for (auto *button : buttons)
        if (button) controls.push_back(button);
    if (trailing) controls.push_back(trailing);
    if (controls.empty()) return 0;

    std::vector<std::size_t> labels;
    for (auto *button : controls)
        labels.push_back(finalcut::getColumnWidth(button->getText()));
    const auto positions = Tui::buttonLayout(width, labels, trailing != nullptr);
    const auto extra = positions.back().y;
    const int first = std::max(1, trailing ? row - int(extra) : row);
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const auto &p = positions[i];
        controls[i]->setGeometry(finalcut::FPoint{int(p.x), first + int(p.y)}, finalcut::FSize{p.width, 1});
    }
    return extra;
}
