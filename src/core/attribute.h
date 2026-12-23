#pragma once
#include <QString>

enum class ReadState { Available, Unavailable, PermissionDenied, Removed, Error, Unsupported, NotApplicable };
struct Attribute {
    ReadState state = ReadState::Unavailable;
    QString value;
    int error = 0;
};
