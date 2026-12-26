#pragma once
#include "core/attribute.h"
#include <QDBusMessage>
#include <QVariant>

namespace SystemBusQuery {
// Worker-only reads with exactly one output argument. Callers validate its type.
QDBusMessage call(const QString &service, const QString &path, const QString &interface,
                  const QString &method, const QVariantList &arguments, int timeoutMs,
                  Attribute &state, ReadState missingService = ReadState::Unavailable);

// An invalid message represents an unfinished wait. Interruption takes precedence.
Attribute replyStatus(const QDBusMessage &reply, bool interrupted, ReadState missingService);
}
