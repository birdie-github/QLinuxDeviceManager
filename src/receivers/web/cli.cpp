#include "receivers/translations.h"
#include "cli.h"
#include "collectors/inventory/functionnames.h"
#include "projectmetadata.h"
#include "server.h"
#include "runtimeport.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QLockFile>
#include <QProcess>
#include <QSettings>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTcpSocket>
#include <cerrno>
#include <csignal>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
int gSignalPipe[2] = {-1, -1};

void handleTerminationSignal(int)
{
    const int saved = errno;
    if (gSignalPipe[1] >= 0) {
        const char byte = 1;
        const ssize_t ignored = ::write(gSignalPipe[1], &byte, 1);
        (void)ignored;
    }
    errno = saved;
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

QString runtimePortFilePath()
{
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtimeDir.isEmpty() || !QDir::isAbsolutePath(runtimeDir))
        return {};
    struct stat st {};
    if (::lstat(runtimeDir.toLocal8Bit().constData(), &st) != 0
        || !S_ISDIR(st.st_mode) || (st.st_mode & 0077) || st.st_uid != geteuid())
        return {};
    return QDir(runtimeDir).filePath(QStringLiteral("qlinuxdevicemanager-web.port"));
}

bool readLiveInstance(const QString &path, quint16 &port)
{
    pid_t pid = 0;
    if (!WebReport::readPortRecord(path, pid, port) || ::kill(pid, 0) != 0) return false;
    QTcpSocket probe;
    probe.connectToHost(QHostAddress::LocalHost, port);
    if (!probe.waitForConnected(200))
        return false;
    probe.abort();
    return true;
}

bool hasDesktopDisplay()
{
    return !qEnvironmentVariable("DISPLAY").isEmpty()
        || !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty();
}

void openInBrowser(const QString &url)
{
    // Never launch a desktop web browser as root or without a graphical session.
    if (geteuid() == 0 || !hasDesktopDisplay())
        return;
    QProcess::startDetached(QStringLiteral("xdg-open"), {url});
}
} // namespace

namespace WebReport {

int runWebCli(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QLDM_NAME);
    QCoreApplication::setApplicationName(QStringLiteral(QLDM_NAME "-web"));
    QCoreApplication::setApplicationVersion(QLDM_VERSION);

    QTranslator translator;
    if (geteuid() != 0) installReportTranslations(app, translator);
    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "WebServer",
        "Read-only loopback HTTP hardware browser for QLinuxDeviceManager. "
        "Binds only to 127.0.0.1. Access-code authentication is optional for normal "
        "users (--require-auth) and mandatory when running as root."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption webOpt(
        QStringLiteral("web"),
        QCoreApplication::translate("WebServer", "Run the read-only local HTTP hardware browser."));
    const QCommandLineOption portOpt(
        QStringLiteral("port"),
        QCoreApplication::translate("WebServer", "Loopback TCP port to listen on (0 selects an ephemeral port)."),
        QStringLiteral("port"), QStringLiteral("0"));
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
    const QCommandLineOption noOpenOpt(
        QStringLiteral("no-open"),
        QCoreApplication::translate("WebServer", "Do not automatically open the URL in the default web browser."));
    parser.addOptions({webOpt, portOpt, acpiOpt, iconThemeOpt, requireAuthOpt, noOpenOpt});
    parser.process(app);

    bool portOk = false;
    const uint requestedPort = parser.value(portOpt).toUInt(&portOk);
    if (!portOk || requestedPort > 65535U) {
        std::fprintf(stderr, "Invalid --port value: expected 0..65535\n");
        return 1;
    }

    const QString portFile = (geteuid() != 0) ? runtimePortFilePath() : QString();
    // Serialize discovery and publication only. A separate instance may still run.
    std::unique_ptr<QLockFile> lock;
    if (!portFile.isEmpty())
        lock = std::make_unique<QLockFile>(portFile + QStringLiteral(".lock"));
    const bool locked = lock && lock->tryLock(1000);
    quint16 existingPort = 0;
    const bool hasLiveInstance = locked && readLiveInstance(portFile, existingPort);
    // Reuse any already-running instance unless the user explicitly requested a
    // specific port or different privacy/auth/visibility settings.
    const bool wantsSeparateInstance = parser.isSet(portOpt)
        || parser.isSet(requireAuthOpt) || parser.isSet(iconThemeOpt);
    if (hasLiveInstance && !wantsSeparateInstance) {
        const QString existingUrl = QStringLiteral("http://127.0.0.1:%1/").arg(existingPort);
        std::printf("QLinuxDeviceManager local hardware browser is already running: %s\n",
                    qPrintable(existingUrl));
        std::fflush(stdout);
        if (!parser.isSet(noOpenOpt))
            openInBrowser(existingUrl);
        return 0;
    }

    loadAcpiDatabase(parser.isSet(acpiOpt) ? parser.value(acpiOpt) : QString());

    WebServerConfig config;
    config.port = static_cast<quint16>(requestedPort);
    config.redact = false; // Live local browser starts unredacted; toggleable in the web UI.
    config.showAll = false; // Toggleable in the web UI.
    config.requireAuth = parser.isSet(requireAuthOpt);
    if (parser.isSet(iconThemeOpt)) {
        config.iconTheme = parser.value(iconThemeOpt).trimmed();
    } else if (geteuid() != 0) {
        // Reuse the desktop GUI's saved icon theme choice when set; otherwise
        // auto-detect an installed external icon theme or fall back to line SVGs.
        config.iconTheme = QSettings(QStringLiteral(QLDM_NAME), QStringLiteral(QLDM_NAME))
            .value(QStringLiteral("icons/theme")).toString().trimmed();
    }

    WebServer server(std::move(config));
    QString startError;
    if (!server.start(&startError)) {
        std::fprintf(stderr, "Failed to start loopback server: %s\n", qPrintable(startError));
        return 1;
    }

    const bool ownsPortFile = locked && !hasLiveInstance && writeRuntimePortFile(portFile, server.port());
    if (locked) lock->unlock();

    std::unique_ptr<QSocketNotifier> notifier;
    if (::pipe2(gSignalPipe, O_CLOEXEC | O_NONBLOCK) == 0) {
        notifier = std::make_unique<QSocketNotifier>(gSignalPipe[0], QSocketNotifier::Read);
        QObject::connect(notifier.get(), &QSocketNotifier::activated, &app, [&server, &app] {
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
    std::printf("Privacy:     Toggle \"Redact private info\" and \"Show all devices\" in the browser\n");
    std::printf("Press Ctrl+C to stop.\n");
    std::fflush(stdout);

    if (!parser.isSet(noOpenOpt))
        openInBrowser(server.url());

    const int exitCode = app.exec();
    server.shutdown();
    if (ownsPortFile && lock->tryLock(1000)) {
        pid_t pid = 0;
        quint16 port = 0;
        if (readPortRecord(portFile, pid, port) && pid == getpid())
            QFile::remove(portFile);
        lock->unlock();
    }
    if (notifier) {
        std::signal(SIGINT, SIG_DFL);
        std::signal(SIGTERM, SIG_DFL);
        notifier.reset();
    }
    if (gSignalPipe[0] >= 0) ::close(gSignalPipe[0]);
    if (gSignalPipe[1] >= 0) ::close(gSignalPipe[1]);
    return exitCode;
}

} // namespace WebReport
