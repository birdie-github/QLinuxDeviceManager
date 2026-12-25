#include "collectors/inventory/functionnames.h"
#include "projectmetadata.h"
#include "server.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

namespace {
int gSignalPipe[2] = {-1, -1};

void handleTerminationSignal(int)
{
    if (gSignalPipe[1] >= 0) {
        const char byte = 1;
        const ssize_t ignored = ::write(gSignalPipe[1], &byte, 1);
        (void)ignored;
    }
}

void loadAcpiDatabase(const QString &explicitPath)
{
    QString error;
    if (!explicitPath.isEmpty()) {
        if (!loadAcpiFunctionNames(explicitPath, error)) {
            std::fprintf(stderr, "%s\n", qPrintable(error));
            std::exit(1);
        }
        return;
    }
    QStringList databases{QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("acpi-pnp.ids"))};
    for (const QString &location : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation)) {
        databases.append(location + QStringLiteral("/hwdata/acpi-pnp.ids"));
        databases.append(location + QStringLiteral("/misc/acpi-pnp.ids"));
        databases.append(location + QStringLiteral("/QLinuxDeviceManager/acpi-pnp.ids"));
    }
    databases.append(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(
        QStringLiteral("../share/QLinuxDeviceManager/acpi-pnp.ids")));
#ifdef QLDM_INSTALLED_ACPI_IDS
    databases.append(QStringLiteral(QLDM_INSTALLED_ACPI_IDS));
#endif
    databases.removeDuplicates();
    for (const QString &path : databases) {
        if (!QFileInfo::exists(path))
            continue;
        if (loadAcpiFunctionNames(path, error))
            return;
    }
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QLDM_NAME);
    QCoreApplication::setApplicationName(QStringLiteral(QLDM_NAME "-web"));
    QCoreApplication::setApplicationVersion(QLDM_VERSION);

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "WebServer",
        "Read-only loopback HTTP hardware browser for QLinuxDeviceManager. "
        "Binds only to 127.0.0.1. Access-code authentication is optional for normal "
        "users (--require-auth) and mandatory when running as root."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption portOpt(
        QStringLiteral("port"),
        QCoreApplication::translate("WebServer", "Loopback TCP port to listen on (0 selects an ephemeral port)."),
        QStringLiteral("port"), QStringLiteral("0"));
    const QCommandLineOption unredactedOpt(
        QStringLiteral("unredacted"),
        QCoreApplication::translate("WebServer", "Disable default privacy redaction for this session."));
    const QCommandLineOption showAllOpt(
        QStringLiteral("show-all"),
        QCoreApplication::translate("WebServer", "Include virtual, internal, and UEFI variable records."));
    const QCommandLineOption acpiOpt(
        QStringLiteral("acpi-ids"),
        QCoreApplication::translate("WebServer", "Use an external ACPI/PNP device-name file."),
        QStringLiteral("path"));
    const QCommandLineOption iconThemeOpt(
        QStringLiteral("icon-theme"),
        QCoreApplication::translate("WebServer", "External icon theme name (or 'none' for built-in line icons)."),
        QStringLiteral("name"));
    const QCommandLineOption requireAuthOpt(
        QStringLiteral("require-auth"),
        QCoreApplication::translate("WebServer", "Require a per-launch access code (always enabled when running as root)."));
    parser.addOptions({portOpt, unredactedOpt, showAllOpt, acpiOpt, iconThemeOpt, requireAuthOpt});
    parser.process(app);

    bool portOk = false;
    const uint requestedPort = parser.value(portOpt).toUInt(&portOk);
    if (!portOk || requestedPort > 65535U) {
        std::fprintf(stderr, "Invalid --port value: expected 0..65535\n");
        return 1;
    }

    loadAcpiDatabase(parser.isSet(acpiOpt) ? parser.value(acpiOpt) : QString());

    WebReport::WebServerConfig config;
    config.port = static_cast<quint16>(requestedPort);
    config.redact = !parser.isSet(unredactedOpt);
    config.showAll = parser.isSet(showAllOpt);
    config.requireAuth = parser.isSet(requireAuthOpt);
    if (parser.isSet(iconThemeOpt)) {
        config.iconTheme = parser.value(iconThemeOpt).trimmed();
    } else {
        // Reuse the desktop GUI's saved icon theme choice when set; otherwise
        // auto-detect an installed external icon theme or fall back to line SVGs.
        config.iconTheme = QSettings(QStringLiteral(QLDM_NAME), QStringLiteral(QLDM_NAME))
            .value(QStringLiteral("icons/theme")).toString().trimmed();
    }

    WebReport::WebServer server(std::move(config));
    QString startError;
    if (!server.start(&startError)) {
        std::fprintf(stderr, "Failed to start loopback server: %s\n", qPrintable(startError));
        return 1;
    }

    if (::pipe(gSignalPipe) == 0) {
        ::fcntl(gSignalPipe[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(gSignalPipe[1], F_SETFD, FD_CLOEXEC);
        ::fcntl(gSignalPipe[0], F_SETFL, O_NONBLOCK);
        ::fcntl(gSignalPipe[1], F_SETFL, O_NONBLOCK);
        auto *notifier = new QSocketNotifier(gSignalPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, [&server, &app] {
            char sink[32];
            while (::read(gSignalPipe[0], sink, sizeof(sink)) > 0) {}
            std::fprintf(stderr, "\nShutting down local hardware browser…\n");
            server.shutdown();
            app.quit();
        });
        std::signal(SIGINT, handleTerminationSignal);
        std::signal(SIGTERM, handleTerminationSignal);
    }

    std::printf("QLinuxDeviceManager local hardware browser (read-only, loopback only)\n");
    std::printf("URL:         %s\n", qPrintable(server.url()));
    if (server.requiresAuth()) {
        std::printf("Access code: %s\n", server.accessCode().constData());
        std::printf("Auth:        %s\n", geteuid() == 0
            ? "Mandatory access code (running as root)"
            : "Per-launch access code (--require-auth)");
        std::printf("Enter the access code on the unlock page. Do not put credentials in URLs.\n");
    } else {
        std::printf("Auth:        Direct loopback session (use --require-auth on shared hosts)\n");
    }
    std::printf("Privacy:     %s\n", parser.isSet(unredactedOpt)
        ? "Unredacted (--unredacted)"
        : "Private information redacted (default)");
    std::printf("Press Ctrl+C to stop.\n");
    std::fflush(stdout);

    const int exitCode = app.exec();
    server.shutdown();
    if (gSignalPipe[0] >= 0) ::close(gSignalPipe[0]);
    if (gSignalPipe[1] >= 0) ::close(gSignalPipe[1]);
    return exitCode;
}
