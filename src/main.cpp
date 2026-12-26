#include "receivers/translations.h"
#include "receivers/gui/mainwindow.h"
#include "receivers/gui/gpulinktest.h"
#include "receivers/queryhelpers.h"
#include "collectors/devices/display/displaybackend.h"
#include "collectors/inventory/functionnames.h"
#ifdef QLDM_HAVE_WEB
#include "receivers/web/cli.h"
#endif
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <climits>
#include <cerrno>
#include "projectmetadata.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (const auto status = dispatchHardwareQuery(argc, argv))
        return *status;
    // Private desktop query: QCoreApplication only, without GUI or settings.
    if (argc == 5 && std::strcmp(argv[1], "--x11-query") == 0) {
        char *end = nullptr;
        errno = 0;
        const long parentPid = std::strtol(argv[4], &end, 10);
        if (errno || end == argv[4] || !end || *end || parentPid <= 1 || parentPid > INT_MAX) return 1;
        QCoreApplication app(argc, argv);
        return DisplayBackend::runX11QueryHelper(QString::fromUtf8(argv[2]), QString::fromLocal8Bit(argv[3]), parentPid);
    }
    // Dispatch --web or symlinked qlinuxdevicemanager-web before constructing
    // QApplication so headless sessions without X11/Wayland work cleanly, while
    // keeping private child commands above handled first.
    {
        bool webMode = false;
        if (argc >= 1 && argv[0]) {
            const char *slash = std::strrchr(argv[0], '/');
            const char *base = slash ? slash + 1 : argv[0];
            if (std::strcmp(base, "qlinuxdevicemanager-web") == 0)
                webMode = true;
        }
        for (int i = 1; !webMode && i < argc; ++i) {
            if (std::strcmp(argv[i], "--") == 0)
                break;
            if (std::strcmp(argv[i], "--web") == 0)
                webMode = true;
        }
        if (webMode) {
#ifdef QLDM_HAVE_WEB
            return WebReport::runWebCli(argc, argv);
#else
            std::fputs("This build lacks web support. Reconfigure with -DWEB=ON and rebuild.\n", stderr);
            return EXIT_FAILURE;
#endif
        }
    }
    // Never write root settings into the sudo caller's XDG directories.
    // This does not modify display/session authorization.
    if (geteuid() == 0) {
        qputenv("XDG_CONFIG_HOME", "/root/.config");
        qputenv("XDG_DATA_HOME", "/root/.local/share");
        qputenv("XDG_CACHE_HOME", "/root/.cache");
    }
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QLDM_NAME);
    QCoreApplication::setApplicationName(QLDM_NAME);
    QCoreApplication::setApplicationVersion(QLDM_VERSION);
    app.setDesktopFileName(QStringLiteral(QLDM_DESKTOP_ID));
    QIcon applicationIcon;
    for (const int size : {16, 32, 48, 64, 128, 256, 512})
        applicationIcon.addFile(QStringLiteral(":/icons/%1x%1/" QLDM_NAME ".png").arg(size));
    app.setWindowIcon(applicationIcon);
    QTranslator qtTranslator;
    if (qtTranslator.load(QLocale(), "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&qtTranslator);
    QTranslator translator;
    installReportTranslations(app, translator);
    if (argc == 4 && (std::strcmp(argv[1], "--gpu-link-test") == 0 || std::strcmp(argv[1], "--gpu-shader-test") == 0))
        return runGpuLinkTest(QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]),
                              std::strcmp(argv[1], "--gpu-shader-test") == 0);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption acpiIds(QStringLiteral("acpi-ids"),
        QCoreApplication::translate("main", "Use an external ACPI/PNP device-name file (ID, tab, description)."),
        QStringLiteral("path"));
    parser.addOption(acpiIds);
#ifdef QLDM_HAVE_WEB
    const QCommandLineOption webOpt(QStringLiteral("web"),
        QCoreApplication::translate("main", "Run the read-only local HTTP hardware browser (use --web --help for server options)."));
    parser.addOption(webOpt);
#endif
    parser.process(app);
    if (parser.isSet(acpiIds)) {
        QString error;
        if (!loadAcpiFunctionNames(parser.value(acpiIds), error)) {
            qCritical("%s", qPrintable(error));
            return 1;
        }
    } else {
        loadDefaultAcpiFunctionNames();
    }
    MainWindow window;
    window.show();
    return app.exec();
}
