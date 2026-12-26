#include "systembusquery.h"
#include "core/propertyreadhelpers.h"

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusPendingCallWatcher>
#include <QEventLoop>
#include <QThread>
#include <QTimer>
#include <cerrno>

namespace SystemBusQuery {
using PropertyRead::failure;

Attribute replyStatus(const QDBusMessage &reply, bool interrupted, ReadState missingService)
{
    if (interrupted) return failure(ECANCELED);
    if (reply.type() == QDBusMessage::InvalidMessage) return failure(ETIMEDOUT);
    if (reply.type() == QDBusMessage::ReplyMessage && reply.arguments().size() == 1)
        return PropertyRead::available({});
    if (reply.type() != QDBusMessage::ErrorMessage) return failure(EPROTO);

    const QDBusError error(reply);
    switch (error.type()) {
    case QDBusError::NoReply:
    case QDBusError::Timeout:
    case QDBusError::TimedOut:
        return failure(ETIMEDOUT);
    case QDBusError::Disconnected:
        return failure(ENOTCONN);
    case QDBusError::AccessDenied:
        return failure(EACCES);
    case QDBusError::UnknownMethod:
    case QDBusError::UnknownInterface:
        return {ReadState::Unsupported, {}, EOPNOTSUPP};
    case QDBusError::UnknownObject:
        return failure(ENODATA);
    default:
        if (error.type() == QDBusError::ServiceUnknown
            || error.name() == "org.freedesktop.DBus.Error.NameHasNoOwner")
            return {missingService, {}, missingService == ReadState::Unsupported ? EOPNOTSUPP : ENODATA};
        return failure(EIO);
    }
}

QDBusMessage call(const QString &service, const QString &path, const QString &interface,
                  const QString &method, const QVariantList &arguments, int timeoutMs,
                  Attribute &state, ReadState missingService)
{
    auto *worker = QThread::currentThread();
    if (worker->isInterruptionRequested() || timeoutMs <= 0) {
        state = failure(worker->isInterruptionRequested() ? ECANCELED : ETIMEDOUT);
        return {};
    }
    const auto bus = QDBusConnection::systemBus();
    if (!bus.isConnected()) {
        state = failure(ENOTCONN);
        return {};
    }
    auto message = QDBusMessage::createMethodCall(service, path, interface, method);
    message.setAutoStartService(false);
    message.setInteractiveAuthorizationAllowed(false);
    message.setArguments(arguments);
    QEventLoop loop;
    QTimer deadline, cancellation;
    deadline.setSingleShot(true);
    deadline.setTimerType(Qt::PreciseTimer);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&cancellation, &QTimer::timeout, &loop, [&] {
        if (worker->isInterruptionRequested()) loop.quit();
    });
    deadline.start(timeoutMs);
    QDBusPendingCallWatcher watcher(bus.asyncCall(message, timeoutMs));
    QObject::connect(&watcher, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
    cancellation.start(50);
    if (!watcher.isFinished() && !worker->isInterruptionRequested()) loop.exec();

    // Never request a reply from a pending call after leaving the local loop.
    const auto reply = watcher.isFinished() ? watcher.reply() : QDBusMessage();
    state = replyStatus(reply, worker->isInterruptionRequested(), missingService);
    return state.state == ReadState::Available ? reply : QDBusMessage();
}
}
