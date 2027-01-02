#pragma once

#include <QMainWindow>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QComboBox>
#include <QSpinBox>
#include <QProgressBar>
#include <QCheckBox>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QTimer>
#include <QCloseEvent>
#include <QFuture>
#include <QFutureWatcher>
#include <QIcon>
#include <QColor>
#include <QFormLayout>
#include <QHash>
#include <QJsonObject>
#include <array>
#include <vector>

#include "versus/app/versus_app.h"
#include "versus/ui/window_list_widget.h"
#include "versus/ui/stats_panel.h"

namespace versus::ui {

class MainWindowTestAccess;

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    struct RuntimeOptions {
        bool persistedSettingsEnabled = true;
        bool systemIntegrationsEnabled = true;
        QString settingsDirectory;
        bool allowLiveTuning = false;
    };

    struct ParsedStreamTarget {
        QString streamId;
        QString room;
        QString password;
        QString label;
        QString groups;
        QString passwordCheck;
        QString error;
        bool valid = false;
        bool isUrl = false;
    };

    explicit MainWindow(versus::app::VersusApp *core, QWidget *parent = nullptr);
    MainWindow(
        versus::app::VersusApp *core,
        const RuntimeOptions &runtimeOptions,
        QWidget *parent = nullptr);
    ~MainWindow() override;
    QJsonObject controlUi(const QJsonObject &action);
    static ParsedStreamTarget parseStreamTargetInput(const QString &input);
    static versus::webrtc::IceMode iceModeFromUiValue(const QString &value);

  public slots:
    void updateStats(const StreamStats &stats);
    void requestStop();
    void requestQuit();

  private slots:
    void onWindowSelected(const QString &windowId);
    void onRefreshWindows();
    void onAutoRefreshWindows();
    void onGoLiveClicked();
    void onTrayIconActivated(QSystemTrayIcon::ActivationReason reason);
    void onStatsTimer();
    void onBitratePresetChanged(int index);
    void onAdvancedToggleChanged(bool checked);
    void onResetToDefaults();

  private:
    friend class MainWindowTestAccess;

    void setupUI();
    void setupMenuBar();
    void setupTrayIcon();
    void applyDarkTheme();
    void updateStatus(const QString &text, const QString &statusClass);
    void updateSourceStatus();
    void showInputError(QWidget *field, const QString &message);
    void updateGoLiveButton();
    void updateShareLink();
    void applySourceAudioPreference(const QString &sourceMode);
    QString chunkcastAudioForSource(const QString &sourceMode) const;
    void switchChunkcastSource();
    bool chunkcastSelected() const;
    void copyShareLink();
#ifdef __linux__
    void finishPendingShareLinkCopy();
    QString pendingShareLinkCopy_;
    void onWindowPreviewClicked();
    void stopWindowPreview();
    QPushButton *windowPreviewButton_ = nullptr;
    bool previewStartInProgress_ = false;
    bool previewStopInProgress_ = false;
#endif
    void refreshWindowList();
    void refreshMicrophoneDevices(const QString &preferredDeviceId = QString());
#ifdef __linux__
    void refreshAudioApplications();
    void refreshCommunicationsOutputs(const QString &preferredId = QString());
    QComboBox *communicationsOutputSelect_ = nullptr;
    QPushButton *communicationsOutputRefresh_ = nullptr;
    QComboBox *audioApplicationSelect_ = nullptr;
    QPushButton *audioApplicationRefresh_ = nullptr;
#endif
    void refreshSelectedWindowPreview();
    void refreshPublisherPreview();
    QString effectiveCodecValue() const;
    bool alphaWorkflowEffectiveForSelectedCodec() const;
    QString textureAlphaPreviewText() const;
    bool browserAlphaEffectiveForSelectedCodec() const;
    void syncCodecUiState();
    void syncRoomModeLqUiState();
    void updateAlphaBackgroundColorButton();
    void chooseAlphaBackgroundColor();
    void refreshFfmpegStatus();
    void startFfmpegStatusProbe();
    void showFfmpegStatus(const versus::video::FfmpegProbeInfo &info);
    bool hasPendingAsyncOperation() const;
    void loadPersistedSettings();
#ifdef __APPLE__
    void syncAudioSourceChoices();
    void refreshMicrophoneWarning();
#endif
    bool resetPersistedSettingsToDefaults();
    void showFirewallWarningIfNeeded();
    void maybeQuitAfterPendingOperations();
    void savePersistedSettings();
    void connectSettingSignals();
    int selectedBitrateKbps() const;
    versus::video::EncoderConfig buildEncoderConfigFromUi(
        int width,
        int height,
        int fps,
        int bitrate,
        const QString &encoderOverride = {}) const;
    versus::app::StartOptions buildStartOptionsFromUi() const;
    void syncInvitationFields();
    void finishInvitation();
    QString audioSourceSummaryText() const;
    QString microphoneSourceSummaryText() const;
    void resetOperatorHealthUi();
    void updateOperatorHealthUi(const versus::app::ConnectionHealth &health);
    void updateAudioMeter(QProgressBar *meter, QLabel *label, float rms, float peak);
    void updateTrayLiveIndicator(bool live);
    void setConfigControlsEnabled(bool enabled);
    void closeEvent(QCloseEvent *event) override;

    versus::app::VersusApp *core_ = nullptr;
    RuntimeOptions runtimeOptions_;

    // UI Components
    WindowListWidget *windowListWidget_ = nullptr;
    QLineEdit *streamIdInput_ = nullptr;
    QLineEdit *roomInput_ = nullptr;
    QLineEdit *passwordInput_ = nullptr;
    QPushButton *passwordRevealButton_ = nullptr;
    QLineEdit *labelInput_ = nullptr;
    QLineEdit *groupsInput_ = nullptr;
    QString invitationStreamId_;
    QString invitationPasswordCheck_;
    QComboBox *sourceModeSelect_ = nullptr;
#ifdef _WIN32
    QWidget *gameOptions_ = nullptr;
    QComboBox *followGameSelect_ = nullptr;
    QStringList approvedGames_;
    video::GameWindow selectedGame_;
    QTimer *gameWait_ = nullptr;
    bool gamePickerEnabled() const;
    void waitForGame(const video::GameSelection &game);
    void cancelGameWait();
#endif
#ifdef __APPLE__
    QComboBox *syphonAlphaSelect_ = nullptr;
#endif
    QWidget *cameraOptionsPanel_ = nullptr;
    QComboBox *cameraResolutionSelect_ = nullptr;
    QComboBox *cameraFpsSelect_ = nullptr;
    QCheckBox *advancedToggle_ = nullptr;
    QWidget *advancedPanel_ = nullptr;
    QComboBox *resolutionSelect_ = nullptr;
    QComboBox *fpsSelect_ = nullptr;
    QComboBox *bitrateSelect_ = nullptr;
    QSpinBox *customBitrateSpin_ = nullptr;
    QSpinBox *viewerLimitSpin_ = nullptr;
    QCheckBox *roomModeLqCheck_ = nullptr;
    QCheckBox *freshFramesCheck_ = nullptr;
    QCheckBox *protectAudioCheck_ = nullptr;
    QCheckBox *adaptiveBitrateCheck_ = nullptr;
    QCheckBox *viewerFallbackCheck_ = nullptr;
    QCheckBox *videoFecCheck_ = nullptr;
    QCheckBox *videoPacingCheck_ = nullptr;
    QLabel *roomModeLqAvailabilityLabel_ = nullptr;
    QComboBox *iceModeSelect_ = nullptr;
    QCheckBox *remoteControlCheck_ = nullptr;
    QLineEdit *remoteControlTokenInput_ = nullptr;
    QPushButton *remoteControlTokenRevealButton_ = nullptr;
    QComboBox *encoderSelect_ = nullptr;
    QComboBox *codecSelect_ = nullptr;
    QCheckBox *alphaWorkflowCheck_ = nullptr;
    QComboBox *alphaTransportSelect_ = nullptr;
    QCheckBox *spoutPremultipliedCheck_ = nullptr;
    QComboBox *alphaBackgroundModeSelect_ = nullptr;
    QPushButton *alphaBackgroundColorButton_ = nullptr;
    QLabel *ffmpegStatusLabel_ = nullptr;
    QComboBox *audioSourceSelect_ = nullptr;
    QSpinBox *audioBitrateSpin_ = nullptr;
    QCheckBox *audioEncodingToggle_ = nullptr;
    QWidget *audioEncodingPanel_ = nullptr;
    QComboBox *audioCodecSelect_ = nullptr;
    QCheckBox *audioRedCheck_ = nullptr;
    QLabel *audioEncodingNote_ = nullptr;
    void updateAudioEncodingControls();
    int effectiveAudioChannels() const;
    void editInputRouting();
    output::Config outputConfigFromUi() const;
    void switchOutputProtocol();
    void updateOutputControls();
    void updateVideoFormatControls();
    QComboBox *outputSelect_ = nullptr;
    QWidget *outputPanel_ = nullptr;
    QFormLayout *outputForm_ = nullptr;
    QFormLayout *advancedForm_ = nullptr;
    QFormLayout *audioEncodingForm_ = nullptr;
    QWidget *vdoTargetPanel_ = nullptr;
    QLabel *heroSubtitle_ = nullptr;
    QLabel *outputSummaryLabel_ = nullptr;
    QCheckBox *audioOnlyCheck_ = nullptr;
    QCheckBox *chunkcastRecoveryCheck_ = nullptr;
    QCheckBox *chunkcastFreshFramesCheck_ = nullptr;
    QPushButton *switchSourceButton_ = nullptr;
    QPushButton *muteBroadcastButton_ = nullptr;
    QString publishedSourceId_, publishedSourceMode_, initialAudioMode_;
    bool publishedWithAudio_ = false;
    bool publishedWithMic_ = false;
    QString displayedLink_;
    QLabel *outputHelp_ = nullptr;
    QLabel *outputSecretLabel_ = nullptr;
    QLineEdit *outputUrlInput_ = nullptr;
    QLineEdit *outputSecretInput_ = nullptr;
    QPushButton *outputSecretRevealButton_ = nullptr;
    QLineEdit *outputStreamIdInput_ = nullptr;
    QSpinBox *outputLatencySpin_ = nullptr;
    QSpinBox *aacBitrateSpin_ = nullptr;
    QString previousOutput_ = QStringLiteral("vdo");
#ifdef _WIN32
    bool pendingChunkcastMicGainMigration_ = false;
#endif
    bool switchingOutput_ = false;
    QHash<QString, output::Config> outputProfiles_;
#if defined(__APPLE__) || defined(__linux__)
    bool outputProfilesReadable_ = true;
    QByteArray lastSavedOutputProfiles_;
#endif
#ifdef __linux__
    QLabel *outputProfileStatus_ = nullptr;
#endif
    QComboBox *audioChannelsSelect_ = nullptr;
    QPushButton *inputRoutingButton_ = nullptr;
    QPushButton *chunkcastRoutingButton_ = nullptr;
    QVariantMap inputRoutes_;
    QCheckBox *includeMicrophoneCheck_ = nullptr;
    QComboBox *microphoneDeviceSelect_ = nullptr;
    QPushButton *microphoneMuteButton_ = nullptr;
#ifdef __APPLE__
    QLabel *microphoneWarningLabel_ = nullptr;
#endif
    QSpinBox *primaryAudioGainSpin_ = nullptr;
    QSpinBox *microphoneAudioGainSpin_ = nullptr;
    QCheckBox *audioLimiterCheck_ = nullptr;
    QLineEdit *ffmpegPathInput_ = nullptr;
    QLineEdit *ffmpegOptionsInput_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QString lastSupportError_;
    QString supportReport() const;
    QWidget *invalidField_ = nullptr;
#ifdef __linux__
    bool statusIsError_ = false;
#endif
#if defined(__linux__) || defined(_WIN32)
    QLabel *audioCaptureWarningLabel_ = nullptr;
    void refreshAudioCaptureWarning();
#endif
    QLabel *shareLabel_ = nullptr;
    QPushButton *copyShareLinkButton_ = nullptr;
    QPushButton *openShareLinkButton_ = nullptr;
    QLabel *previewLabel_ = nullptr;
    QLabel *audioLevelLabel_ = nullptr;
    QProgressBar *audioMeter_ = nullptr;
    QWidget *channelMeterRow_ = nullptr;
    std::array<QProgressBar *, 6> channelMeters_{};
    QLabel *primaryAudioSourceLabel_ = nullptr;
    QProgressBar *primaryAudioMeter_ = nullptr;
    QLabel *primaryAudioLevelLabel_ = nullptr;
    QLabel *microphoneAudioSourceLabel_ = nullptr;
    QProgressBar *microphoneAudioMeter_ = nullptr;
    QLabel *microphoneAudioLevelLabel_ = nullptr;
    QLabel *connectionHealthLabel_ = nullptr;
    QLabel *connectionMediaLabel_ = nullptr;
    QLabel *systemResourceLabel_ = nullptr;
    QLabel *connectionIssueLabel_ = nullptr;
    QLabel *encoderStatusLabel_ = nullptr;
    struct StreamTrial {
        int width, height, fps;
        QString encoder;
        QString activeEncoder;
        double decodedFps = 0, encodeMs = 0, delayMs = 0;
        bool sustainable = false;
    };
    std::vector<StreamTrial> trials_;
    size_t trialIndex_ = 0;
    QAction *compareAction_ = nullptr;
    void prepareComparison(int width, int height, int fps, const QString &encoder, bool camera);
    void showComparisonResults();
#ifdef _WIN32
    void togglePublishing(bool localTest, bool compare = false, video::GameSelection game = {});
#else
    void togglePublishing(bool localTest, bool compare = false);
#endif
    void rebuildProfilesMenu();
    void showLivePanel(bool details);
    QMenu *profilesMenu_ = nullptr;
    QAction *compactAction_ = nullptr;
    QAction *viewersAction_ = nullptr;
    QPushButton *testStreamButton_ = nullptr;
    QString localTestReport_;
    bool testingLocally_ = false;
    QPushButton *goLiveButton_ = nullptr;
    StatsPanel *statsPanel_ = nullptr;

    // System tray
    QSystemTrayIcon *trayIcon_ = nullptr;
    QIcon trayBaseIcon_;
    QMenu *trayMenu_ = nullptr;
    QAction *showHideAction_ = nullptr;
    QAction *goLiveAction_ = nullptr;
    QAction *goLiveMenuAction_ = nullptr;
    QAction *copyShareLinkAction_ = nullptr;
    QAction *copyShareLinkTrayAction_ = nullptr;
    QAction *openShareLinkAction_ = nullptr;
    QAction *openShareLinkTrayAction_ = nullptr;
    QAction *resetDefaultsAction_ = nullptr;
    QAction *minimizeToTrayOnCloseAction_ = nullptr;

    // Stats timer
    QTimer *statsTimer_ = nullptr;
    QTimer *previewTimer_ = nullptr;
    QTimer *stopWatchdogTimer_ = nullptr;
    QTimer *ffmpegProbeTimer_ = nullptr;
    QFutureWatcher<versus::video::FfmpegProbeInfo> *ffmpegProbeWatcher_ = nullptr;
    quint64 ffmpegProbeRevision_ = 0;
    bool ffmpegProbeRequested_ = false;

    // State
    bool isLive_ = false;
    bool startInProgress_ = false;
    bool stopInProgress_ = false;
    bool reconnectNoticeActive_ = false;
    bool quitRequested_ = false;
    bool quitAfterPendingOps_ = false;
    bool stopAfterPendingStart_ = false;
    bool forceQuitEnabled_ = false;
    bool forceQuitRequested_ = false;
    bool minimizeToTrayOnClose_ = true;
    bool loadingPersistedSettings_ = false;
    bool savingPersistedSettings_ = false;
    bool saveAgain_ = false;
#ifdef __linux__
    void applyDesktopCaptureOptions();
    QCheckBox *globalShortcutsCheck_ = nullptr;
    QCheckBox *showCursorCheck_ = nullptr;
    QCheckBox *rememberSourceCheck_ = nullptr;
    QSpinBox *cropMargins_[4] = {};
    QPushButton *retryAudioButton_ = nullptr;
#endif
    bool roomModeLqPreference_ = true;
    bool configControlsEnabled_ = true;
    QString previousSourceMode_ = QStringLiteral("window");
    QString preferredWindowAudioSource_ = QStringLiteral("selected-window");
    quint64 startOpId_ = 0;
    quint64 stopOpId_ = 0;
    QFuture<void> startFuture_;
    QFuture<void> stopFuture_;
    QString selectedWindowId_;
    QString preferredSpoutSender_;
    bool restoreSpoutSelection_ = false;
    void showSpoutSenders(std::vector<versus::video::WindowInfo> senders);
    std::vector<versus::video::WindowInfo> spoutSenders_;
    QColor alphaBackgroundColor_ = QColor(0, 255, 0);
};

}  // namespace versus::ui
