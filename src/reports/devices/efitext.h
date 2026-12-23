#pragma once
#include "core/attribute.h"
#include <QByteArray>

QString efiHexDump(const QByteArray &bytes);
QString efiSnapshotText(const Attribute &status, const QByteArray &bytes, bool truncated);
