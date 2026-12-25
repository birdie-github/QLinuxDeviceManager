#include "cli.h"
#include "collectors/inventory/functionnames.h"
#include "projectmetadata.h"
#include "server.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QProcess>
#include <QSettings>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTcpSocket>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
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

QString runtimePortFilePath()
{
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtimeDir.isEmpty())
        return {};
    struct stat st {};
    if (::stat(runtimeDir.toLocal8Bit().constData(), &st) != 0
        || !S_ISDIR(st.st_mode) || st.st_uid != geteuid())
        return {};
    return QDir(runtimeDir).filePath(QStringLiteral("qlinuxdevicemanager-web.port"));
}

bool readLiveInstance(const QString &path, pid_t &pidOut, quint16 &portOut)
{
    if (path.isEmpty())
        return false;
    const int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_size <= 0 || st.st_size > 128) {
        ::close(fd);
        return false;
    }
    char buf[129];
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0)
        return false;
    buf[n] = '\0';
    const QList<QByteArray> lines = QByteArray(buf, n).trimmed().split('\n');
    if (lines.size() != 2)
        return false;
    bool pidOk = false, portOk = false;
    const qint64 pid = lines.at(0).trimmed().toLongLong(&pidOk);
    const uint port = lines.at(1).trimmed().toUInt(&portOk);
    if (!pidOk || !portOk || pid <= 1 || port == 0 || port > 65535U)
        return false;
    if (::kill(static_cast<pid_t>(pid), 0) != 0)
        return false;
    QTcpSocket probe;
    probe.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port));
    if (!probe.waitForConnected(200))
        return false;
    probe.abort();
    pidOut = static_cast<pid_t>(pid);
    portOut = static_cast<quint16>(port);
    return true;
}

void writeRuntimePortFile(const QString &path, quint16 port)
{
    if (path.isEmpty() || port == 0)
        return;
    const QByteArray native = path.toLocal8Bit();
    ::unlink(native.constData());
    const int fd = ::open(native.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    const QByteArray content = QByteArray::number(static_cast<qint64>(getpid())) + '\n'
        + QByteArray::number(port) + '\n';
    const ssize_t ignored = ::write(fd, content.constData(), static_cast<size_t>(content.size()));
    (void)ignored;
    ::close(fd);
}

void removeOwnedRuntimePortFile(const QString &path)
{
    if (path.isEmpty())
        return;
    const int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return;
    char buf[129];
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0)
        return;
    buf[n] = '\0';
    const QList<QByteArray> lines = QByteArray(buf, n).trimmed().split('\n');
    bool pidOk = false;
    pid_t pid = 0;
    if (lines.size() >= 1)
        pid = static_cast<pid_t>(lines.at(0).trimmed().toLongLong(&pidOk));
    if (pidOk && pid == getpid())
        ::unlink(path.toLocal8Bit().constData());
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
    const QCommandLineOption noOpenOpt(
        QStringLiteral("no-open"),
        QCoreApplication::translate("WebServer", "Do not automatically open the URL in the default web browser."));
    parser.addOptions({webOpt, portOpt, unredactedOpt, showAllOpt, acpiOpt, iconThemeOpt, requireAuthOpt, noOpenOpt});
    parser.process(app);

    bool portOk = false;
    const uint requestedPort = parser.value(portOpt).toUInt(&portOk);
    if (!portOk || requestedPort > 65535U) {
        std::fprintf(stderr, "Invalid --port value: expected 0..65535\n");
        return 1;
    }

    const QString portFile = (geteuid() != 0) ? runtimePortFilePath() : QString();
    pid_t existingPid = 0;
    quint16 existingPort = 0;
    const bool hasLiveInstance = !portFile.isEmpty() && readLiveInstance(portFile, existingPid, existingPort);
    // Reuse any already-running instance unless the user explicitly requested a
    // specific port or different privacy/auth/visibility settings.
    const bool wantsSeparateInstance = parser.isSet(portOpt) || parser.isSet(unredactedOpt)
        || parser.isSet(showAllOpt) || parser.isSet(requireAuthOpt) || parser.isSet(iconThemeOpt);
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
    config.redact = !parser.isSet(unredactedOpt);
    config.showAll = parser.isSet(showAllOpt);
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

    const bool ownsPortFile = !hasLiveInstance && !portFile.isEmpty();
    if (ownsPortFile)
        writeRuntimePortFile(portFile, server.port());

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

    if (!parser.isSet(noOpenOpt))
        openInBrowser(server.url());

    const int exitCode = app.exec();
    server.shutdown();
    if (ownsPortFile)
        removeOwnedRuntimePortFile(portFile);
    if (gSignalPipe[0] >= 0) ::close(gSignalPipe[0]);
    if (gSignalPipe[1] >= 0) ::close(gSignalPipe[1]);
    return exitCode;
}

} // namespace WebReport
