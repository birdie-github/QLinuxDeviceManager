#include "receivers/tui/buttonlayout.h"
#include <cstdio>
#include <string_view>

namespace {
bool fits(std::initializer_list<std::string_view> names, bool trailing, std::size_t singleRowAt)
{
    // ASCII fixtures count mnemonic markers too, matching getColumnWidth.
    std::vector<std::size_t> labels;
    for (const auto name : names) labels.push_back(name.size());
    for (std::size_t w = 40; w <= 120; ++w) {
        const auto positions = Tui::buttonLayout(w, labels, trailing);
        if (positions.size() != labels.size()) return false;
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const auto p = positions[i];
            if (p.x < 2 || p.x + p.width > w - 2 || p.width < labels[i] + 2) return false;
            if (i == 0) continue;
            const auto prev = positions[i - 1];
            if (p.y == prev.y ? p.x <= prev.x + prev.width : p.y != prev.y + 2) return false;
        }
        const auto last = positions.back();
        if (w >= singleRowAt && last.y != 0) return false;
        if (trailing && last.x + last.width != w - 2) return false;
    }
    return true;
}
}

int main()
{
    if (!fits({"By &connection", "&Refresh", "&Quit"}, true, 40)
        || !fits({"By &type", "&Refresh", "&Quit"}, true, 40)
        || !fits({"&General", "&Driver", "De&tails", "&Resources", "&USB4 / Thunderbolt", "&Close"}, true, 80)
        || !fits({"&General", "&Driver", "De&tails", "&USB Type-C", "&Close"}, true, 80)
        || !fits({"&General", "&Driver", "De&tails", "&Close"}, true, 80)
        || !fits({"Operating System", "Motherboard", "Processor", "Power and Clocks", "RAM", "DMI"}, false, 80)) {
        std::fputs("Unexpected TUI button overlap, clipping or wrapping\n", stderr);
        return 1;
    }
    for (std::size_t w = 0; w <= 5; ++w) {
        const auto row = Tui::buttonLayout(w, {20, 10}, true);
        if (row.back().width != 1 || row.back().x != 2) return 2;
    }
}
