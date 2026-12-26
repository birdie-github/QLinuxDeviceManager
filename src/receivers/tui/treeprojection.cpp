#include "treeprojection.h"
#include "inventoryfilter.h"
#include "collectors/inventory/inventorytree.h"
#include "terminaltext.h"
#include <QSysInfo>
#include <algorithm>
#include <stdexcept>

using namespace finalcut;

// FINAL CUT returns vector iterators. Retain only item addresses between
// insertions: adding siblings may reallocate the containing vector.
FListViewItem *TreeProjection::insertItem(const FString &label, int index, FListViewItem *parent)
{
    if (!parent) {
        const auto inserted = tree_.insert(FStringList{label}, int(index));
        auto *item = static_cast<FListViewItem*>(*inserted);
        keys_.insert(item, "computer");
        return item;
    }
    auto &siblings = parent->getParent()->getChildren();
    const auto position = std::find(siblings.begin(), siblings.end(), parent);
    if (position == siblings.end())
        throw std::logic_error("Device tree parent is not attached");
    const auto inserted = tree_.insert(FStringList{label}, int(index), position);
    auto *item = static_cast<FListViewItem*>(*inserted);
    keys_.insert(item, index >= 0 ? "device:" + inventory_->devices.at(index).path
        : "group:" + QString::fromStdWString(label.toWString()));
    return item;
}

void TreeProjection::saveState()
{
    auto &state = states_[connection_ ? 1 : 0];
    state = {};
    state.valid = true;
    state.selected = keys_.value(tree_.getCurrentItem());
    for (auto it = keys_.cbegin(); it != keys_.cend(); ++it)
        if (it.key()->isExpand()) state.expanded.insert(it.value());
}

void TreeProjection::restoreState()
{
    const auto &state = states_[connection_ ? 1 : 0];
    if (!state.valid) return;
    FListViewItem *selected = nullptr;
    for (auto it = keys_.cbegin(); it != keys_.cend(); ++it) {
        if (state.expanded.contains(it.value())) it.key()->expand();
        else it.key()->collapse();
        if (it.value() == state.selected) selected = it.key();
    }
    tree_.redraw();
    if (selected) tree_.selectItem(selected, false);
}

int TreeProjection::rebuild(const Inventory &inventory, bool connection, const QString &query, bool showAll)
{
    // A visibility toggle should retain a selected search result if it survives.
    const QString selected = initialized_ && connection_ == connection && showAll_ != showAll
        ? keys_.value(tree_.getCurrentItem()) : QString();
    if (initialized_ && query_.isEmpty()) saveState();
    initialized_ = true;
    connection_ = connection;
    showAll_ = showAll;
    query_ = query;
    inventory_ = &inventory;
    hits_.clear();
    // Rebuild in projection order, even after a header-click sort. FINAL
    // CUT sorts on insertion; disable it before consuming returned positions.
    tree_.setColumnSort(-1);
    keys_.clear();
    tree_.clear();
    const QString hostname = QSysInfo::machineHostName();
    auto *root = insertItem(display(hostname.isEmpty() ? "This computer" : hostname), -1);
    const auto &devices = inventory.devices;
    const auto view = connection ? InventoryTree::View::Connection : InventoryTree::View::Type;
    const auto rows = InventoryTree::build(devices, view, showAll);
    QVector<bool> keep;
    if (!query.isEmpty()) {
        keep = InventoryTree::matchingRows(rows, [&](const InventoryTree::Row &row) {
            if (!row.label.contains(query, Qt::CaseInsensitive) && !matches(devices.at(row.device), query))
                return false;
            hits_.insert(row.device);
            return true;
        });
    }
    QVector<FListViewItem *> items(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (!query.isEmpty() && !keep.at(i)) continue;
        const auto &row = rows.at(i);
        auto *parent = row.parent < 0 ? root : items.at(row.parent);
        items[i] = insertItem(display(row.label), row.device, parent);
    }
    root->expand();

    if (query.isEmpty()) restoreState();
    else {
        for (auto *item : keys_.keys()) item->expand();
        tree_.redraw();
    }
    if (!selected.isEmpty()) {
        for (auto it = keys_.cbegin(); it != keys_.cend(); ++it)
            if (it.value() == selected) { tree_.selectItem(it.key(), false); break; }
    }
    inventory_ = nullptr;
    return static_cast<int>(hits_.size());
}
