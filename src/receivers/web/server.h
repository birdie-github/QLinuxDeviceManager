#pragma once

#include "collectors/collectionsession.h"
#include "collectors/inventory/inventory.h"
#include "http.h"
#include "package.h"
#include "receivers/treesnapshot.h"
#include "serialize.h"
#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <variant>

namespace WebReport {

// Builds a headless Devices-by-type Collection::Selection from a collected
// inventory without GUI widgets. Sets includeSystem = true.
Collection::Selection buildWebSelection(const Inventory &inventory, bool showAll, quint64 revision = 1);

struct WebServerConfig {
    quint16 port = 0; // Ephemeral loopback port by default.
    bool redact = false; // Live local loopback view defaults to unredacted; toggleable in UI.
    bool showAll = false; // Toggleable in UI.
    bool requireAuth = false; // Always forced true when running as root (geteuid() == 0).
    QString iconTheme;    // Empty = auto-detect external theme; "none" = built-in SVG line icons only.
    QString iconThemeDir; // Optional directory containing icon theme folders (for custom paths/tests).
    QByteArray accessCode; // Generated via QRandomGenerator::system() when empty.
    int maxConnections = 16;
    int maxPendingDeviceRequests = 16;
    int requestTimeoutMs = 5000;
    int cacheTtlMs = 60000;
    int maxCachedDevices = 256;
    qsizetype maxCacheBytes = 16 * 1024 * 1024;
    int exportTtlMs = 300000;
    int scopeTimeoutMs = 300000;
    int authFailureLimit = 5;
    int authCooldownMs = 5000;
    // Optional dependency injection for deterministic headless tests.
    std::function<Inventory(const std::function<bool()> &)> inventoryLoader;
    std::function<SystemProperties()> systemLoader;
    Collection::Reader deviceReader;
};

class WebServer final : public QObject {
    Q_OBJECT
public:
    explicit WebServer(WebServerConfig config = {}, QObject *parent = nullptr);
    ~WebServer() override;

    // Binds strictly to QHostAddress::LocalHost (127.0.0.1). Never binds remotely.
    bool start(QString *errorOut = nullptr);
    void shutdown();

    quint16 port() const;
    QString url() const;
    bool requiresAuth() const { return requireAuth_; }
    QByteArray accessCode() const { return requireAuth_ ? accessCode_ : QByteArray(); }
    QString currentRevision() const { return snapshot_ ? snapshot_->revision : QString(); }
    bool isRunning() const { return server_.isListening(); }

private:
    struct DeviceCacheEntry {
        QByteArray json;
        qint64 storedAtMs = 0;
    };
    struct PendingSocketReply {
        QPointer<QTcpSocket> socket;
        bool headOnly = false;
        QString revision;
        int deviceIndex = -1;
    };
    struct WebSnapshot {
        QVector<Device> devices;
        SystemProperties system;
        Collection::Selection selection;
        TreeExportSnapshot visuals;
        std::unique_ptr<Serializer> serializer;
        QString revision;
        QByteArray inventoryJson, systemJson;
        quint64 generation = 0;
        bool exportTree(const QString &query, bool icons, Collection::Selection *selected,
                        TreeExportSnapshot &out) const;
    };
    struct JobProgress {
        QMutex mutex;
        int completed = 0, failed = 0, total = 0;
        QString current;
        bool hideNames = true;
        std::atomic<bool> cancelled{false};
        bool update(int step, int count, const Device *device);
    };
    using Progress = std::shared_ptr<JobProgress>;
    struct JobState {
        QString jobId, revision, status, message;
        int deviceTotal = 0;
        Progress progress;
        QByteArray payload;
        bool running() const { return status == QLatin1String("running"); }
        QByteArray json(const QString &filename = {}) const;
        void stop(const QString &reason);
        bool finish(const Progress &source, const Collection::Result &result, QByteArray &&data);
    };
    struct ExportJobState : JobState {
        QString filename;
        QByteArray contentType;
    };

    using Snapshot = std::shared_ptr<const WebSnapshot>;
    struct RefreshRequest {
        QVector<Device> previous;
        quint64 generation;
        bool showAll, redact;
    };
    struct DeviceRequest { Snapshot snapshot; int index; };
    struct ScopeRequest { Snapshot snapshot; QString jobId; Progress progress; };
    struct ExportRequest {
        Collection::Selection selection;
        TreeExportSnapshot visuals;
        ReportFormat format;
        bool redact;
        Progress progress;
        Snapshot snapshot;
    };
    struct RefreshResult { Snapshot snapshot; QString error; };
    struct DeviceResult { QByteArray json; bool available = false; };
    struct ScopeResult {
        Collection::Result collection;
        QByteArray json;
        QHash<int, QByteArray> cache;
    };
    using WorkRequest = std::variant<RefreshRequest, DeviceRequest, ScopeRequest, ExportRequest>;
    using WorkResult = std::variant<RefreshResult, DeviceResult, ScopeResult, StandaloneExportResult>;

    class Worker final : public QThread {
    public:
        explicit Worker(const WebServerConfig &config);
        void submit(WorkRequest work);
        bool refreshing() const { return request && std::holds_alternative<RefreshRequest>(*request); }
        // Main thread retains the request until queued completion joins the worker.
        std::optional<WorkRequest> request;
        std::optional<WorkResult> result;

    private:
        void run() override;
        RefreshResult execute(const RefreshRequest &work);
        DeviceResult execute(const DeviceRequest &work);
        ScopeResult execute(const ScopeRequest &work);
        StandaloneExportResult execute(const ExportRequest &work);
        const WebServerConfig &config_; // Only immutable loaders, limits and icon settings.
        Collection::Reader reader_;
    };

    static QByteArray randomHex(int numBytes);
    static HttpResponse jsonResponse(int status, const QByteArray &reason, const QByteArray &body);
    static HttpResponse plainResponse(int status, const QByteArray &reason, const QByteArray &message);
    void onNewConnection();
    void handleRequest(QTcpSocket *socket, const HttpRequest &req);
    static void sendResponse(QTcpSocket *socket, const HttpResponse &response, bool headOnly = false);
    bool isAuthenticated(const HttpRequest &req) const;
    bool hasValidCsrf(const HttpRequest &req) const;
    QByteArray renderUnlockHtml(bool failed, bool rateLimited) const;

    void handleAuth(QTcpSocket *socket, const HttpRequest &req);
    void clearSessionJobs();
    void handleLogout(QTcpSocket *socket, const HttpRequest &req);
    void handleInventory(QTcpSocket *socket, const HttpRequest &req);
    void handleSystem(QTcpSocket *socket, const HttpRequest &req);
    void handleDevice(QTcpSocket *socket, const HttpRequest &req);
    void handleRefresh(QTcpSocket *socket, const HttpRequest &req);
    void handleJobStart(QTcpSocket *socket, const HttpRequest &req);
    void handleJob(QTcpSocket *socket, const HttpRequest &req, bool scope);
    JobState newJob(int devices, bool system, bool redact) const;
    bool bulkBusy() const { return scopeJob_.running() || exportJob_.running(); }
    void handleExportFile(QTcpSocket *socket, const HttpRequest &req);

    void pumpWorker();
    void startNextDeviceJob();
    void onWorkerFinished();
    void evictExpiredCache();
    void storeCachedDevice(int index, const QByteArray &json);
    QByteArray staleJson(const QString &id) const;
    QByteArray errorJson(const QString &id, const QString &message) const;

    WebServerConfig config_;
    QTcpServer server_;
    QSet<QTcpSocket *> activeSockets_;
    QElapsedTimer clock_;

    bool requireAuth_ = false;
    QByteArray accessCode_;
    QByteArray sessionCookie_;
    QByteArray csrfToken_;
    int authFailures_ = 0;
    qint64 authBlockedUntilMs_ = 0;

    Snapshot snapshot_;
    // Retain identity across failed/superseded refreshes without retaining reports.
    QVector<Device> previousDevices_;
    quint64 generation_ = 0;

    QHash<int, DeviceCacheEntry> deviceCache_;
    qsizetype cacheBytes_ = 0;

    Worker worker_;
    bool shutdownRequested_ = false;
    bool refreshPending_ = false;
    QVector<PendingSocketReply> refreshWaiters_;
    QQueue<PendingSocketReply> deviceQueue_;
    PendingSocketReply activeDeviceReply_;
    std::optional<WorkRequest> pendingBulk_;
    JobState scopeJob_;
    ExportJobState exportJob_;
    QTimer exportExpiry_;
};

} // namespace WebReport
