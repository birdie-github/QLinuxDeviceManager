#include "measurement.h"
#include <cerrno>
#include <utility>

namespace Measurement {
bool isOmissibleOptional(const Attribute &raw)
{
    return (raw.state == ReadState::Unavailable && raw.error == ENOENT)
        || raw.state == ReadState::Unsupported || raw.state == ReadState::NotApplicable;
}

static bool shouldDisplay(const Definition &def, const Attribute &raw)
{
    return def.presence == Presence::Required || !isOmissibleOptional(raw);
}

Reading::Reading(Definition def, Attribute attribute, QString origin)
    : definition(def), raw(std::move(attribute)), source(std::move(origin)),
      parsed_(decimal(raw))
{
}

bool Reading::visible() const
{
    return shouldDisplay(definition, raw);
}

bool Reading::unavailableZero() const
{
    return definition.zero == Zero::Unavailable && parsed_ == 0;
}

std::optional<qint64> Reading::value() const
{
    if (!parsed_ || unavailableZero()) return {};
    const auto n = *parsed_;
    if (n < definition.range.minimum || n > definition.range.maximum) return {};
    if (definition.unit == Unit::Percent && (n < 0 || n > 100)) return {};
    return n;
}

Reading lookup(Definition def, const QHash<QString, Attribute> &values, const QString &path)
{
    const QString key = QString::fromLatin1(def.key);
    auto raw = values.value(key, {ReadState::Unavailable, {}, ENOENT});
    auto source = shouldDisplay(def, raw) ? path + '/' + key : QString();
    return {def, std::move(raw), std::move(source)};
}
}
