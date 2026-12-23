#pragma once
#include "devices/reports/document.h"
#include <cstddef>
#include <final/final.h>

struct PropertyPage {
    QString text;
    QVector<int> shadedLines;
};

// A record selector keeps the summary fixed while its body scrolls.
PropertyPage renderReport(const DeviceReport::Document &doc, std::size_t columns = 0);
PropertyPage renderRecord(const DeviceReport::Record &record);
void setContent(finalcut::FTextView &view, const PropertyPage &content, bool resetScroll = true);
