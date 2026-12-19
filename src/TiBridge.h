#pragma once

#include "CalcFileModel.h"
#include "LocalFileModel.h"

#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <memory>

/**
 * QML-facing wrapper around libticables / libticalcs.
 * Native USB path for real hardware; mock/dry-run without a calculator.
 */
class TiBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString calcName READ calcName NOTIFY calcNameChanged)
    Q_PROPERTY(QString osVersion READ osVersion NOTIFY osVersionChanged)
    Q_PROPERTY(QString deviceInfo READ deviceInfo NOTIFY deviceInfoChanged)
    Q_PROPERTY(QString calcClock READ calcClock NOTIFY calcClockChanged)
    Q_PROPERTY(QString backupGuide READ backupGuide NOTIFY backupGuideChanged)
    Q_PROPERTY(bool supportsFolders READ supportsFolders NOTIFY supportsFoldersChanged)
    Q_PROPERTY(bool supportsOsSend READ supportsOsSend NOTIFY supportsOsSendChanged)
    Q_PROPERTY(bool supportsOsReceive READ supportsOsReceive NOTIFY supportsOsReceiveChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool mockMode READ mockMode NOTIFY mockModeChanged)
    Q_PROPERTY(bool usbAvailable READ usbAvailable NOTIFY usbAvailableChanged)
    Q_PROPERTY(bool needsReconnect READ needsReconnect NOTIFY needsReconnectChanged)
    Q_PROPERTY(bool screenStreaming READ screenStreaming NOTIFY screenStreamingChanged)
    Q_PROPERTY(bool hasScreenFrame READ hasScreenFrame NOTIFY screenFrameChanged)
    Q_PROPERTY(int screenFrameId READ screenFrameId NOTIFY screenFrameChanged)
    Q_PROPERTY(int lastRemoteKey READ lastRemoteKey NOTIFY lastRemoteKeyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressTextChanged)
    Q_PROPERTY(QString transferFolder READ transferFolder WRITE setTransferFolder NOTIFY transferFolderChanged)
    Q_PROPERTY(QString lastReceivedPath READ lastReceivedPath NOTIFY lastReceivedPathChanged)
    Q_PROPERTY(CalcFileModel *files READ files CONSTANT)
    Q_PROPERTY(LocalFileModel *localFiles READ localFiles CONSTANT)
    Q_PROPERTY(QString backendSummary READ backendSummary CONSTANT)

public:
    explicit TiBridge(QObject *parent = nullptr);
    ~TiBridge() override;

    QString status() const { return m_status; }
    QString detail() const { return m_detail; }
    QString lastError() const { return m_lastError; }
    QString calcName() const { return m_calcName; }
    QString osVersion() const { return m_osVersion; }
    QString deviceInfo() const { return m_deviceInfo; }
    QString calcClock() const { return m_calcClock; }
    QString backupGuide() const { return m_backupGuide; }
    bool supportsFolders() const { return m_supportsFolders; }
    bool supportsOsSend() const { return m_supportsOsSend; }
    bool supportsOsReceive() const { return m_supportsOsReceive; }
    bool connected() const { return m_connected; }
    bool busy() const { return m_busy; }
    bool mockMode() const { return m_mockMode; }
    bool usbAvailable() const { return m_usbAvailable; }
    bool needsReconnect() const { return m_needsReconnect; }
    bool screenStreaming() const { return m_screenStreaming; }
    bool hasScreenFrame() const { return !m_screenFrame.isNull(); }
    int screenFrameId() const { return m_screenFrameId; }
    int lastRemoteKey() const { return m_lastRemoteKey; }
    QImage screenFrame() const { return m_screenFrame; }
    double progress() const { return m_progress; }
    QString progressText() const { return m_progressText; }
    QString transferFolder() const { return m_transferFolder; }
    QString lastReceivedPath() const { return m_lastReceivedPath; }
    void setTransferFolder(const QString &folder);
    CalcFileModel *files() { return &m_files; }
    LocalFileModel *localFiles() { return &m_localFiles; }
    QString backendSummary() const;

    // Called from tilibs CalcUpdate callbacks (may be any thread context).
    void reportProgressFromCallback();
    void requestCancelFromCallback();

    Q_INVOKABLE QString selectedCalcLabel() const;
    Q_INVOKABLE bool localPathIsOs(const QString &path) const;
    Q_INVOKABLE bool localPathIsBackup(const QString &path) const;
    Q_INVOKABLE QString backupListFromPath(const QString &path) const;
    Q_INVOKABLE bool openLocalFile(int row);
    Q_INVOKABLE bool setLocalFolder(const QString &path);
    Q_INVOKABLE bool goUpLocalFolder();

public slots:
    void refreshUsb();
    void connectCalculator();
    void disconnectCalculator();
    void reconnectCalculator();
    void refreshDirectory();
    void refreshDeviceInfo();
    void enableMockPreview();
    void sendSelectedLocalFile();
    void sendLocalPath(const QString &path);
    void sendOsPath(const QString &path);
    void receiveSelectedCalcFile();
    void deleteSelectedCalcFile();
    void receiveBackup();
    void restoreBackupPath(const QString &path);
    void dumpRom();
    void syncClock();
    void leaveExamMode();
    void sendRemoteKey(int key, bool autoRepeat = false);
    void receiveOs();
    void createFolder(const QString &name);
    void listBackupFile(const QString &path);
    void cancelTransfer();
    void takeScreenshot();
    void startScreenStream();
    void stopScreenStream();
    void clearError();

signals:
    void statusChanged();
    void detailChanged();
    void lastErrorChanged();
    void calcNameChanged();
    void osVersionChanged();
    void deviceInfoChanged();
    void calcClockChanged();
    void backupGuideChanged();
    void supportsFoldersChanged();
    void supportsOsSendChanged();
    void supportsOsReceiveChanged();
    void connectedChanged();
    void busyChanged();
    void mockModeChanged();
    void usbAvailableChanged();
    void needsReconnectChanged();
    void screenStreamingChanged();
    void screenFrameChanged();
    void lastRemoteKeyChanged();
    void progressChanged();
    void progressTextChanged();
    void transferFolderChanged();
    void lastReceivedPathChanged();
    void transferFinished(bool ok, const QString &message);

private:
    struct NativeState;

    void setStatus(const QString &status);
    void setDetail(const QString &detail);
    void setLastError(const QString &error);
    void setCalcName(const QString &name);
    void setOsVersion(const QString &version);
    void setDeviceInfo(const QString &info);
    void setCalcClock(const QString &clock);
    void setBackupGuide(const QString &guide);
    void setSupportsFolders(bool supported);
    void setSupportsOsSend(bool supported);
    void setSupportsOsReceive(bool supported);
    void setConnected(bool connected);
    void setBusy(bool busy);
    void setMockMode(bool mock);
    void setUsbAvailable(bool available);
    void setNeedsReconnect(bool needed);
    void setProgress(double value);
    void setProgressText(const QString &text);
    void resetProgress();

    bool ensureLibraries();
    void releaseNative();
    bool connectNative();
    bool refreshDirectoryNative();
    bool refreshDeviceInfoNative();
    void connectMock(const QString &reason);
    void installUpdateHooks();
    void setCableTimeout(int units);
    void recoverCableAfterFailure();
    bool sendNative(const QString &path);
    bool receiveNative(const CalcFileEntry &entry, QString *outPath);
    bool screenshotNative(QString *outPath);
    bool captureScreenImage(QImage *image);
    void scheduleScreenFrame();
    void captureScreenFrame();
    bool screenCaptureBlocked() const;
    int streamDelayMs() const;
    void setScreenStreaming(bool streaming);
    void publishScreenFrame(const QImage &frame);
    bool deleteNative(const CalcFileEntry &entry);
    bool backupNative(QString *outPath);
    bool restoreBackupNative(const QString &path);
    bool dumpRomNative(QString *outPath);
    bool syncClockNative();
    bool leaveExamModeNative();
    bool sendRemoteKeyNative(int key);
    void dispatchRemoteKey(int key);
    void finishRemoteKeyGap();
    void clearRemoteKeyQueue();
    void queueRemoteKey(int key, bool autoRepeat);
    bool keyQueueBusy() const;
    void dispatchNextQueuedKey();
    bool receiveOsNative(QString *outPath);
    bool createFolderNative(const QString &name);
    bool syncClockTimezoneNative();
    int readExamModeState();
    bool isCeFamily() const;
    bool needsGuidedBackup() const;
    void refreshCapabilityFlags();
    bool sendMock(const QString &path);
    bool receiveMock(const CalcFileEntry &entry, QString *outPath);

    CalcFileModel m_files;
    LocalFileModel m_localFiles;
    QString m_status;
    QString m_detail;
    QString m_lastError;
    QString m_calcName;
    QString m_osVersion;
    QString m_deviceInfo;
    QString m_calcClock;
    QString m_backupGuide;
    QString m_progressText;
    QString m_transferFolder;
    QString m_lastReceivedPath;
    double m_progress = 0.0;
    bool m_connected = false;
    bool m_busy = false;
    bool m_mockMode = false;
    bool m_usbAvailable = false;
    bool m_needsReconnect = false;
    bool m_libsReady = false;
    bool m_forceMock = false;
    bool m_cancelRequested = false;
    bool m_recovering = false;
    bool m_supportsFolders = false;
    bool m_supportsOsSend = false;
    bool m_supportsOsReceive = false;
    int m_calcModel = 0; // CalcModel, stored as int to avoid header leak
    QTimer m_keyGapTimer;
    QTimer m_streamTimer;
    QElapsedTimer m_streamClock;
    QElapsedTimer m_keyClock;
    bool m_keySending = false;
    bool m_keyGapActive = false;
    QList<int> m_pendingKeys;
    bool m_pendingRepeat = false;
    int m_lastRemoteKey = 0;
    bool m_screenStreaming = false;
    bool m_frameBusy = false;
    bool m_streamGapArmed = false;
    bool m_keyQuietArmed = false;
    int m_screenFrameId = 0;
    QImage m_screenFrame;

    std::unique_ptr<NativeState> m_native;
};
