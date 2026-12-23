#pragma once
#include "collectors/inventory/device.h"
#include "deviceroles.h"
#include "receivers/search/devicesearch.h"
#include <QAbstractItemModel>
#include <memory>
#include <optional>
#include <vector>

class DeviceModel final : public QAbstractItemModel {
    Q_OBJECT
public:
    enum {
        PathRole = DeviceRoles::PathRole,
        GenerationRole = DeviceRoles::GenerationRole,
        CategoryRole = DeviceRoles::CategoryRole,
        NodeKeyRole = DeviceRoles::NodeKeyRole,
        ResourceRole = DeviceRoles::ResourceRole,
        OwnerPathRole = DeviceRoles::OwnerPathRole,
        OwnerGenerationRole = DeviceRoles::OwnerGenerationRole,
    };
    enum class View { Type, Connection, DevicesByDriver, DriversByDevice, DriversByType,
                      ResourcesByType, ResourcesByConnection };
    View view() const { return view_; }
    void setView(View view);
    static QString viewId(View view);
    static QString viewLabel(View view);
    explicit DeviceModel(QObject *parent = nullptr);
    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex & = {}) const override { return 1; }
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    bool setInventory(QVector<Device> devices, const QSet<QString> &removedPaths = {},
                      bool identityLost = false);
    std::optional<Device> device(const QString &path, quint64 generation) const;
    void setShowInternal(bool show);
    void refreshIcons();
    QModelIndex findDevice(const QString &path, quint64 generation) const;
    QModelIndex findNode(const QString &key, const QString &path, quint64 generation) const;
    QVector<SearchRecord> searchRecords() const;
    int visibleCount() const { return visible_; }
    quint64 inventoryRevision() const { return revision_; }
    int inventoryCount() const { return static_cast<int>(devices_.size()); }
private:
    struct Node {
        Node *parent = nullptr;
        int row = 0;
        QString category;
        QString key;
        bool context = false;
        quint64 generation = 0; // Projection identity; replacements are removed/inserted.
        QString path; // Record lookup ID, never a pointer into inventory storage.
        QString label; // GUI-translated display text, rebuilt with the inventory.
        QString ownerPath; // Resource rows target this device, but are not device records.
        QString description; // Plain resource metadata/provenance for tooltips.
        std::vector<std::unique_ptr<Node>> children;
    };
    Node *node(const QModelIndex &index) const;
    void rebuild();
    void synchronize(Node *parent, Node *desired, const QSet<QString> &changedPaths);
    QVector<Device> devices_;
    QHash<QString, int> lookup_;
    Node root_;
    bool showInternal_ = false;
    View view_ = View::Type;
    quint64 generation_ = 0;
    quint64 revision_ = 0;
    int visible_ = 0;
};
