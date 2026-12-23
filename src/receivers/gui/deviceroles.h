#pragma once
#include <Qt>

namespace DeviceRoles {
enum Role {
    PathRole = Qt::UserRole + 1,
    GenerationRole,
    CategoryRole,
    NodeKeyRole,
    ResourceRole,
    OwnerPathRole,
    OwnerGenerationRole,
};
}
