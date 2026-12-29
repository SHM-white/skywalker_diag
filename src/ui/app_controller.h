#pragma once

#include "model/catalog_model.h"
#include "model/parameter_model.h"
#include "model/view_config.h"
#include "transport/replay_transport.h"
#include "transport/session.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <array>
#include <functional>

class McpServer;

class AppController : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Backend)
    QML_SINGLETON
    Q_PROPERTY(CatalogModel *catalog READ catalog CONSTANT)
    Q_PROPERTY(CatalogModel *replayCatalog READ replayCatalog CONSTANT)
    Q_PROPERTY(ParameterModel *parameters READ parameters CONSTANT)
    Q_PROPERTY(bool serialAvailable READ serialAvailable CONSTANT)
    Q_PROPERTY(QStringList ports READ ports NOTIFY portsChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY connectionChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY connectionChanged)
    Q_PROPERTY(QString endpoint READ endpoint NOTIFY connectionChanged)
    Q_PROPERTY(int serialBaud READ serialBaud NOTIFY connectionChanged)
    Q_PROPERTY(bool online READ online NOTIFY connectionChanged)
    Q_PROPERTY(bool connectedOrTrying READ connectedOrTrying NOTIFY connectionChanged)
    Q_PROPERTY(bool readOnlySource READ readOnlySource NOTIFY connectionChanged)
    Q_PROPERTY(int reconnects READ reconnects NOTIFY connectionChanged)
    Q_PROPERTY(bool ratesBusy READ ratesBusy NOTIFY busyChanged)
    Q_PROPERTY(bool paramsBusy READ paramsBusy NOTIFY busyChanged)
    Q_PROPERTY(QString paramResult READ paramResult NOTIFY busyChanged)
    Q_PROPERTY(bool paramError READ paramError NOTIFY busyChanged)
    Q_PROPERTY(QVariantMap device READ device NOTIFY deviceChanged)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY statsChanged)
    Q_PROPERTY(QVariantMap view READ view NOTIFY viewChanged)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(int recordMinutes READ recordMinutes WRITE setRecordMinutes NOTIFY recordLimitsChanged)
    Q_PROPERTY(int recordMiB READ recordMiB WRITE setRecordMiB NOTIFY recordLimitsChanged)
    Q_PROPERTY(QVariantMap recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(QVariantMap replay READ replay NOTIFY replayChanged)
    Q_PROPERTY(QStringList journal READ journal NOTIFY journalChanged)
    Q_PROPERTY(QString configPath READ configPath CONSTANT)
    Q_PROPERTY(bool mcpRunning READ mcpRunning NOTIFY mcpChanged)
    Q_PROPERTY(QString mcpUrl READ mcpUrl NOTIFY mcpChanged)
    Q_PROPERTY(QString mcpStatus READ mcpStatus NOTIFY mcpChanged)
    Q_PROPERTY(int mcpRequests READ mcpRequests NOTIFY mcpChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    struct McpStartupOptions {
        bool hasEnabled = false;
        bool enabled = false;
        bool hasPort = false;
        int port = 19870;
        bool hasAllowWrite = false;
        bool allowWrite = false;
    };
    static void setStartupMcpOptions(const McpStartupOptions &options);
    bool mcpRunning() const;
    QString mcpUrl() const;
    QString mcpStatus() const;
    int mcpRequests() const;
    bool mcpAllowWrite() const { return m_mcpAllowWrite; }
    int mcpPort() const { return m_mcpPort; }
    bool chassisVisible() const { return m_chassisVisible; }
    bool hasPackedMotorStatus() const { return m_vehicleMotorStatus.index >= 0; }
    bool hasSubscribedMotorChannel(int slot) const;

    Q_INVOKABLE void setMcpEnabled(bool enabled);
    Q_INVOKABLE void setMcpPort(int port);
    Q_INVOKABLE void setMcpAllowWrite(bool allow);
    Q_INVOKABLE void copyMcpUrl();

    CatalogModel *catalog() const { return m_catalog; }
    CatalogModel *replayCatalog() const { return m_replayCatalog; }
    ParameterModel *parameters() const { return m_parameters; }
    bool serialAvailable() const;
    QStringList ports() const { return m_ports; }
    QString phase() const { return m_phase; }
    QString detail() const { return m_detail; }
    QString endpoint() const { return m_endpoint; }
    int serialBaud() const { return connectedOrTrying() ? m_serialBaud : 0; }
    bool online() const { return m_phase == QStringLiteral("live"); }
    bool connectedOrTrying() const { return m_phase != QStringLiteral("idle"); }
    bool readOnlySource() const { return m_udpActive; }
    int reconnects() const { return m_reconnects; }
    bool ratesBusy() const { return m_ratesBusy; }
    bool paramsBusy() const { return m_paramsBusy; }
    QString paramResult() const { return m_paramResult; }
    bool paramError() const { return m_paramError; }
    QVariantMap device() const { return m_device; }
    QVariantMap stats() const { return m_stats; }
    QVariantMap view() const;
    QVariantList presets() const;
    int recordMinutes() const { return m_recordMinutes; }
    int recordMiB() const { return m_recordMiB; }
    QVariantMap recording() const { return m_recording; }
    QVariantMap replay() const { return m_replay; }
    QStringList journal() const { return m_journal; }
    QString configPath() const;

    Q_INVOKABLE void refreshPorts();
    Q_INVOKABLE void setMock(bool mock);
    Q_INVOKABLE void setSource(const QString &source);
    Q_INVOKABLE void setPort(const QString &port);
    Q_INVOKABLE void setBaud(int baud);
    Q_INVOKABLE void setUdpPort(int port);
    Q_INVOKABLE void connectDevice();
    Q_INVOKABLE void disconnectDevice();
    Q_INVOKABLE void applyRates();
    Q_INVOKABLE void cancelAll();
    Q_INVOKABLE void readParameters();
    void readParameters(bool preserveEdits);
    Q_INVOKABLE void writeParameters();
    Q_INVOKABLE void echo(const QString &message);
    Q_INVOKABLE void resetQos();

    Q_INVOKABLE void setPage(int page);
    Q_INVOKABLE void setChassisVisible(bool visible);
    Q_INVOKABLE QVariantList chassisStatus() const;
    Q_INVOKABLE bool chassisDetailCandidate() const;
    Q_INVOKABLE void setSeconds(int seconds);
    Q_INVOKABLE void setUseDeviceTime(bool enabled);
    Q_INVOKABLE void setGapFactor(double factor);
    Q_INVOKABLE void setStacked(bool stacked);
    Q_INVOKABLE void showCatalog(bool visible);
    Q_INVOKABLE void setCatalogWidth(int width);
    Q_INVOKABLE void rememberWindow(int width, int height, bool maximized);
    Q_INVOKABLE void saveView(const QUrl &file);
    Q_INVOKABLE void loadView(const QUrl &file);
    Q_INVOKABLE void exampleView();
    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE void applyPreset(const QString &name);
    Q_INVOKABLE void deletePreset(const QString &name);
    Q_INVOKABLE void exportPreset(const QString &name, const QUrl &file);
    Q_INVOKABLE void importPresets(const QUrl &file);

    Q_INVOKABLE QUrl recordFolder() const;
    Q_INVOKABLE bool openRecordDirectory(const QString &path = QString());
    Q_INVOKABLE QVariantList localRecordings() const;
    Q_INVOKABLE void chooseRecordFolder(const QUrl &folder);
    Q_INVOKABLE void setRecordMinutes(int minutes);
    Q_INVOKABLE void setRecordMiB(int mebibytes);
    Q_INVOKABLE void startRecording(int minutes, int mebibytes);
    Q_INVOKABLE void startQuickRecording();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void openLastRecording();
    Q_INVOKABLE void loadReplay(const QUrl &file);
    Q_INVOKABLE QVariantMap analyzeCurrentReplay() const;
    Q_INVOKABLE void closeReplay();
    Q_INVOKABLE void play(bool enabled);
    Q_INVOKABLE void seek(double milliseconds);
    Q_INVOKABLE void speed(double factor);

signals:
    void mcpChanged();
    void ratesApplied(bool ok, const QString &message);
    void parametersFinished(bool ok, const QString &message);
    void portsChanged();
    void connectionChanged();
    void busyChanged();
    void deviceChanged();
    void statsChanged();
    void viewChanged();
    void viewRestored();
    void presetsChanged();
    void recordLimitsChanged();
    void recordingChanged();
    void replayChanged();
    void journalChanged();
    void notification(const QString &message, bool error);

private:
    McpServer *m_mcp = nullptr;
    bool m_mcpEnabled = false;
    int m_mcpPort = 19870;
    bool m_mcpAllowWrite = false;
    void syncMcp();
    void shutdown();
    void wireLive();
    void wireFiles();
    void post(const std::function<void(sl::Client *)> &fn);
    void resetSession(quint64 epoch, const QString &phase, const QString &detail, int reconnects);
    void announce(const QString &message, bool error = false);
    void log(const QString &message);
    void remember(bool notify = true);
    void persist();
    void restore(const QString &path, bool startup);
    int presetIndex(const QString &name) const;
    bool persistPresets(const QList<ViewPreset> &previous);
    void defaultFolder();
    void resetPlayback();
    void syncRates(bool userAction = false);
    void setChassisChannels(const sl::Channels &entries);
    void updateChassisSamples(const sl::Samples &samples);
    void startUdp();
    void stopUdp(const QString &detail);
    void drainUdp();

    struct ChassisChannel {
        int index = -1;
        sl::Sample latest;
        bool received = false;
    };
    ChassisChannel m_vehicleMotorStatus{};
    std::array<ChassisChannel, 14> m_chassisChannels{};
    sl::Rates m_baseRates;
    sl::Rates m_actualRates;
    bool m_chassisVisible = false;
    bool m_rateSyncPending = false;
    bool m_manualRateChange = false;

    QUdpSocket m_udpSocket;
    QTimer m_udpTimer;
    QElapsedTimer m_udpClock;
    QHash<QString, quint16> m_udpChannels;
    sl::Channels m_udpDefs;
    quint32 m_udpSequence = 0;
    quint64 m_udpPackets = 0;
    quint64 m_udpBadPayloads = 0;
    bool m_udpActive = false;

    QThread m_io;
    QThread m_disk;
    QThread m_playerThread;
    Recorder *m_recorder;
    Session *m_session;
    ReplayTransport *m_player;
    CatalogModel *m_catalog;
    CatalogModel *m_replayCatalog;
    ParameterModel *m_parameters;
    QTimer *m_saveTimer;
    ViewConfig m_view;
    QList<ViewPreset> m_presets;
    int m_recordMinutes = 0;
    int m_recordMiB = 0;
    QStringList m_ports;
    QStringList m_journal;
    QString m_phase = QStringLiteral("idle");
    QString m_detail = QStringLiteral("未连接");
    QString m_endpoint;
    int m_serialBaud = 0;
    int m_reconnects = 0;
    quint64 m_epoch = 0;
    bool m_ratesBusy = false;
    bool m_paramsBusy = false;
    bool m_preserveParameterEdits = false;
    bool m_paramError = false;
    bool m_exiting = false;
    bool m_saveAllowed = true;
    QString m_paramResult;
    QVariantMap m_device;
    QVariantMap m_stats;
    QVariantMap m_recording;
    QVariantMap m_replay;
    QString m_playbackPath;
    double m_speed = 1;
};
