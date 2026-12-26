#pragma once
#include <final/final.h>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <initializer_list>
finalcut::FString display(QString value);

// Wrap one physical line using the full available display columns.
QStringList wrapTerminalLine(QString line, std::size_t columns);

// A trailing action anchors the strip at the bottom and aligns right.
// Returns the extra rows to reserve for wrapped controls.
std::size_t placeButtons(std::size_t width, int row,
                         std::initializer_list<finalcut::FButton *> buttons,
                         finalcut::FButton *trailing = nullptr);
