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
#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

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
    QString currentRevision() const { return currentRevision_; }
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
    struct ScopeJobState {
        QString jobId;
        QString revision;
        QString status; // "running", "complete", "cancelled", "failed", "stale"
        QString message;
        QString current;
        int completed = 0;
        int failed = 0;
        int total = 0;
        int deviceTotal = 0;
        QByteArray completedPayload; // Pre-encoded JSON response once complete.
    };
    struct ExportJobState {
        QString jobId;
        QString revision;
        QString status; // "running", "complete", "cancelled", "failed", "stale"
        QString message;
        QString current;
        QString filename;
        QByteArray contentType;
        int completed = 0;
        int failed = 0;
        int total = 0;
        int deviceTotal = 0;
        QByteArray payload; // Freed immediately on download, refresh, or shutdown.
    };

    enum class WorkerKind { None, Refresh, SingleDevice, FullScope, ExportDetailed };

    class Worker final : public QThread {
    public:
        explicit Worker(WebServer *owner) : QThread(owner), owner_(owner) {}
        WorkerKind kind = WorkerKind::None;
        quint64 runId = 0;
        Collection::Selection selection;
        TreeExportSnapshot visuals;
        std::optional<Serializer> serializer;
        QByteArray systemJson;
        QString revision;
        int deviceIndex = -1;
        bool redact = true;
        bool showAll = false;
        QString iconTheme;
        QString iconThemeDir;
        int scopeTimeoutMs = 300000;
        qsizetype maxPayloadBytes = 16 * 1024 * 1024;
        QVector<Device> previousDevices;
        quint64 generationCounter = 0;
        QString jobId;
        std::atomic<bool> cancelFlag{false};

        // Outputs consumed on main thread after finished().
        Inventory refreshedInventory;
        SystemProperties refreshedSystem;
        Collection::Selection refreshedSelection;
        TreeExportSnapshot refreshedVisuals;
        std::unique_ptr<Serializer> refreshedSerializer;
        QByteArray refreshedInventoryJson;
        QByteArray refreshedSystemJson;
        QString refreshedRevision;
        QString refreshedCapturedAt;
        QString refreshError;
        quint64 nextGenerationCounter = 0;

        QByteArray deviceJson;
        bool deviceAvailable = false;

        Collection::Result scopeResult;
        QByteArray scopeCompleteJson;
        QHash<int, QByteArray> scopeDeviceCache;

        StandaloneExportResult exportResult;

    protected:
        void run() override;

    private:
        WebServer *owner_ = nullptr;
    };

    void onNewConnection();
    void handleRequest(QTcpSocket *socket, const HttpRequest &req);
    void sendResponse(QTcpSocket *socket, const HttpResponse &response, bool headOnly = false);
    bool isAuthenticated(const HttpRequest &req) const;
    bool hasValidCsrf(const HttpRequest &req) const;
    QByteArray renderLiveIndexHtml() const;
    QByteArray renderUnlockHtml(bool failed, bool rateLimited) const;

    void handleAuth(QTcpSocket *socket, const HttpRequest &req);
    void handleLogout(QTcpSocket *socket, const HttpRequest &req);
    void handleInventory(QTcpSocket *socket, const HttpRequest &req);
    void handleSystem(QTcpSocket *socket, const HttpRequest &req);
    void handleDevice(QTcpSocket *socket, const HttpRequest &req);
    void handleRefresh(QTcpSocket *socket, const HttpRequest &req);
    void handleOptions(QTcpSocket *socket, const HttpRequest &req);
    void handleScopeStart(QTcpSocket *socket, const HttpRequest &req);
    void handleScopePoll(QTcpSocket *socket, const HttpRequest &req);
    void handleScopeCancel(QTcpSocket *socket, const HttpRequest &req);
    void handleExportStart(QTcpSocket *socket, const HttpRequest &req);
    void handleExportPoll(QTcpSocket *socket, const HttpRequest &req);
    void handleExportFile(QTcpSocket *socket, const HttpRequest &req);
    void handleExportCancel(QTcpSocket *socket, const HttpRequest &req);

    void pumpWorker();
    void startRefreshJob();
    void startNextDeviceJob();
    void startScopeJob();
    void startExportJob();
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

    // Current snapshot state (main thread only).
    bool hasSnapshot_ = false;
    QVector<Device> currentDevices_;
    SystemProperties currentSystem_;
    quint64 generationCounter_ = 0;
    Collection::Selection currentSelection_;
    TreeExportSnapshot currentVisuals_;
    QString currentCapturedAt_;
    std::unique_ptr<Serializer> currentSerializer_;
    QString currentRevision_;
    QByteArray inventoryJson_;
    QByteArray systemJson_;

    QHash<int, DeviceCacheEntry> deviceCache_;
    qsizetype cacheBytes_ = 0;

    Worker worker_;
    quint64 nextRunId_ = 0;
    bool shutdownRequested_ = false;
    bool refreshPending_ = false;
    QVector<PendingSocketReply> refreshWaiters_;
    QQueue<PendingSocketReply> deviceQueue_;
    PendingSocketReply activeDeviceReply_;
    bool scopePending_ = false;
    bool exportPending_ = false;
    Collection::Selection pendingExportSelection_;
    TreeExportSnapshot pendingExportVisuals_;
    bool pendingExportRedact_ = true;

    mutable QMutex scopeMutex_;
    std::optional<ScopeJobState> scopeJob_;
    std::optional<ExportJobState> exportJob_;
};

} // namespace WebReport
