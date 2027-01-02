#include <QtTest/QtTest>
#if __has_include(<QtTest/qtestwheel.h>)
#include <QtTest/qtestwheel.h>
#define GC_QT_WHEEL_HELPER 1
#endif
#include <QAccessible>
#include "versus/platform/capabilities.h"
#include "versus/media_defaults.h"
#include <QAction>
#include <QApplication>
#include <QTemporaryDir>
#include <QAbstractItemView>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QComboBox>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QCheckBox>
#include <QDir>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QStringList>
#include <QSystemTrayIcon>

#include <algorithm>

#include "versus/ui/main_window.h"
#include "versus/ui/window_list_widget.h"
#include "versus/ui/stats_panel.h"

namespace versus::ui {

class MainWindowTestAccess {
  public:
    static versus::video::EncoderConfig buildEncoderConfigFromUi(
        const MainWindow &window,
        int width,
        int height,
        int fps,
        int bitrate) {
        return window.buildEncoderConfigFromUi(width, height, fps, bitrate);
    }

    static versus::app::StartOptions buildStartOptionsFromUi(
        const MainWindow &window) {
        return window.buildStartOptionsFromUi();
    }

    static void setConfigControlsEnabled(MainWindow &window, bool enabled) {
        window.setConfigControlsEnabled(enabled);
    }

#ifdef _WIN32
    static void setChunkcastLive(MainWindow &window, bool live) {
        if (live) {
            window.initialAudioMode_ = window.audioSourceSelect_->currentData().toString();
            window.publishedSourceMode_ = window.sourceModeSelect_->currentData().toString();
            window.publishedWithAudio_ = window.initialAudioMode_ != "none";
            window.publishedWithMic_ = window.includeMicrophoneCheck_->isChecked();
        }
        window.isLive_ = live;
        window.setConfigControlsEnabled(!live);
    }

    static QString chunkcastAudio(const MainWindow &window, const QString &mode) {
        return window.chunkcastAudioForSource(mode);
    }
#endif

    static void syncCodecUiState(MainWindow &window) {
        window.syncCodecUiState();
    }

    static void spoutList(MainWindow &window, std::initializer_list<std::string> names) {
        std::vector<versus::video::WindowInfo> senders;
        for (const auto &name : names) senders.push_back({name, name, "Spout2 sender", 0, 1280, 720});
        window.showSpoutSenders(std::move(senders));
    }

    static bool resetPersistedSettingsToDefaults(MainWindow &window) {
        return window.resetPersistedSettingsToDefaults();
    }

    static QCheckBox *advancedToggle(MainWindow &window) {
        return window.advancedToggle_;
    }

    static QSpinBox *wheelContractSpinBox(
        MainWindow &window,
        const QString &objectName) {
        if (objectName == QStringLiteral("customBitrateSpin")) {
            return window.customBitrateSpin_;
        }
        return window.findChild<QSpinBox *>(objectName);
    }
};

}  // namespace versus::ui

namespace {
#ifdef __APPLE__
constexpr auto textureSourceMode = "syphon";
constexpr auto textureSourceLabel = "Syphon";
constexpr bool macBackend = true;
#else
constexpr auto textureSourceMode = "spout";
constexpr auto textureSourceLabel = "Spout2";
constexpr bool macBackend = false;
#endif


const QString kRoomQualityUnavailableText = QStringLiteral(
    "Room Quality is unavailable with this codec. Select H.264 to use it.");
const QString kRoomQualityUnavailableAccessibleName = QStringLiteral(
    "Room Quality unavailable. H.264 is required.");
const QString kRoomQualityUnavailableAccessibleDescription = QStringLiteral(
    "Your saved Room Quality preference will be restored when H.264 is selected.");

void addSpinBoxWheelContractRows() {
    QTest::addColumn<QString>("objectName");
    QTest::addColumn<int>("initialValue");

    QTest::newRow("custom-bitrate")
        << QStringLiteral("customBitrateSpin") << 4000;
    QTest::newRow("max-viewers")
        << QStringLiteral("viewerLimitSpin") << 10;
    QTest::newRow("game-audio-gain")
        << QStringLiteral("primaryAudioGainSpin") << 100;
    QTest::newRow("microphone-gain")
        << QStringLiteral("microphoneAudioGainSpin") << 100;
}

bool sendWheelEvent(QWidget *target, int angleDeltaY) {
    QWindow *targetWindow = target->window()->windowHandle();
    if (!targetWindow) {
        return false;
    }

    const QPoint localCenter = target->rect().center();
    const QPoint windowPosition = target->mapTo(target->window(), localCenter);
#ifdef GC_QT_WHEEL_HELPER
    QTest::wheelEvent(targetWindow, QPointF(windowPosition), QPoint(0, angleDeltaY));
#else
    // Qt 6.2/6.4 do not ship qtestwheel.h. Mark simulated platform input
    // spontaneous so QApplication propagates ignored wheel events to parents.
    QWheelEvent event(QPointF(localCenter), QPointF(target->mapToGlobal(localCenter)),
                      QPoint(), QPoint(0, angleDeltaY), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QSpontaneKeyEvent::setSpontaneous(&event);
    qApp->notify(target, &event); // sendEvent would clear the spontaneous flag.

    QCoreApplication::processEvents();
#endif
    return true;
}

bool sendFocusedSpinWheelEvent(QSpinBox *target, int angleDeltaY) {
    if (!target || !target->hasFocus()) {
        return false;
    }

    const QPoint localCenter = target->rect().center();
    QWheelEvent event(
        QPointF(localCenter),
        QPointF(target->mapToGlobal(localCenter)),
        QPoint(),
        QPoint(0, angleDeltaY),
        Qt::NoButton,
        Qt::NoModifier,
        Qt::NoScrollPhase,
        false);
    const bool delivered = QApplication::sendEvent(target, &event);
    QCoreApplication::processEvents();
    return delivered;
}

bool probeUnfocusedSpinWheelGuard(
    QSpinBox *target,
    int angleDeltaY,
    bool *eventAcceptedOut) {
    if (!target || target->hasFocus() || !eventAcceptedOut) {
        return false;
    }

    const QPoint localCenter = target->rect().center();
    QWheelEvent event(
        QPointF(localCenter),
        QPointF(target->mapToGlobal(localCenter)),
        QPoint(),
        QPoint(0, angleDeltaY),
        Qt::NoButton,
        Qt::NoModifier,
        Qt::NoScrollPhase,
        false);
    const bool delivered = QApplication::sendEvent(target, &event);
    *eventAcceptedOut = event.isAccepted();
    QCoreApplication::processEvents();
    return delivered;
}

bool widgetIsOrDescendsFrom(const QWidget *widget, const QWidget *ancestor) {
    for (auto *current = widget; current; current = current->parentWidget()) {
        if (current == ancestor) {
            return true;
        }
    }
    return false;
}

bool positionWheelTarget(QScrollArea *scrollArea, QWidget *target) {
    if (!scrollArea || !target || !scrollArea->widget() || !scrollArea->viewport()) {
        return false;
    }

    auto *scrollBar = scrollArea->verticalScrollBar();
    if (!scrollBar || scrollBar->maximum() <= scrollBar->minimum()) {
        return false;
    }

    const int movementMargin = std::max(24, scrollBar->pageStep() / 8);
    const int lower = scrollBar->minimum() + movementMargin;
    const int upper = scrollBar->maximum() - movementMargin;
    if (lower >= upper) {
        return false;
    }

    const QPoint targetInContent = target->mapTo(
        scrollArea->widget(),
        target->rect().center());
    const int desired = std::clamp(
        targetInContent.y() - (scrollArea->viewport()->height() / 2),
        lower,
        upper);
    scrollBar->setValue(desired);
    QCoreApplication::processEvents();

    const QPoint globalCenter = target->mapToGlobal(target->rect().center());
    const QRect viewportGlobalRect(
        scrollArea->viewport()->mapToGlobal(QPoint(0, 0)),
        scrollArea->viewport()->size());
    return viewportGlobalRect.adjusted(2, 2, -2, -2).contains(globalCenter) &&
        widgetIsOrDescendsFrom(QApplication::widgetAt(globalCenter), target);
}

}  // namespace

class TestMainWindow : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void testInitialState();
    void testCustomResolutionPersistence();
    void testDarkThemeApplied();
    void testGoLiveButtonDisabledInitially();
    void testGoLiveButtonEnabledAfterSelection();
    void testResetDefaultsRestoresFreshInstallState();
    void testStatusLabelUpdates();
    void testSystemTrayExists();
    void testStatsPanelHiddenInitially();
    void testInputFieldsExist();
    void testPasswordInputDefaults();
    void testClosedComboBoxesIgnoreWheel();
    void testClosedSpinBoxesIgnoreWheel_data();
    void testClosedSpinBoxesIgnoreWheel();
    void testSpinBoxWheelTargetsHaveStableNames_data();
    void testSpinBoxWheelTargetsHaveStableNames();
    void testFocusedSpinBoxesUseNativeWheel_data();
    void testFocusedSpinBoxesUseNativeWheel();
    void testDisabledSpinBoxesPassWheelToPage_data();
    void testDisabledSpinBoxesPassWheelToPage();
    void testParseStreamTargetInput();
    void testInvitationReplacesDestination();
    void testAdvancedPanelAndViewerLimit();
    void testAdvancedPanelResizesWindowWhenClosed();
    void testRemoteControlControls();
    void testResolutionOptions();
    void testVideoSourceModeControl();
    void testCameraBasicOptions();
    void testPersistedCameraOptions();
    void testPersistedTextureSourceUsesNoAudio();
    void testPersistedCameraModeLeavesMicrophoneOff();
    void testLegacyChunkcastMicGain();
    void testChunkcastSourceBrowsing();
    void testMissingSavedMicrophoneDisablesCapture();
    void testExactSpoutSelection();
    void testTextureSourceSelectionPreviewMessaging();
    void testCameraSelectionPreviewMessaging();
    void testIceModeOptions();
    void testIceModeMapping_data();
    void testIceModeMapping();
    void testPersistedIceModePreserved_data();
    void testPersistedIceModePreserved();
    void testInvalidPersistedIceModeDefaultsToAuto();
    void testAudioSourceOptions();
    void testAudioMixControls();
    void testAudioEncodingPersistenceAndReset();
    void testSixChannelModeRequiresOpus();
    void testRoomModeQualityToggle();
    void testRoomQualityAvailabilityExplanationInitialState();
    void testRoomQualityUnavailableUi_data();
    void testRoomQualityUnavailableUi();
    void testRoomQualityLatentPreferenceSurvivesRestart();
    void testRoomQualityFalsePreferenceRemainsFalse();
    void testRoomQualityCodecSyncDoesNotToggleAlpha();
    void testRoomQualityStartUsesLatentPreference_data();
    void testRoomQualityStartUsesLatentPreference();
    void testRoomQualityConfigLockWinsCodecSync();
    void testRoomQualityUnavailableStartupPersistence_data();
    void testRoomQualityUnavailableStartupPersistence();
    void testRoomQualityCodecSyncPreservesAlphaAndEncoder_data();
    void testRoomQualityCodecSyncPreservesAlphaAndEncoder();
    void testRoomQualityH265LatentAlphaEffectiveUi_data();
    void testRoomQualityH265LatentAlphaEffectiveUi();
    void testBitrateOptions();
    void testStreamingDefaultsAndSavedChoices();
    void testCustomBitrateControl();
    void testAudioMeterExists();
    void testAudioSourceMetersExist();
    void testConnectionHealthPanelExists();
    void testEncoderStatusLabelExists();
    void testShareLinkButtonsExist();
    void testFfmpegAdvancedControls();
    void testCodecControls();
    void testAlphaBackgroundControls();
    void testFfmpegAlphaStatusMessaging();
    void testAlphaWorkflowMessaging();
    void testBrowserAlphaSelection();

private:
    QTemporaryDir settingsDir_;
    versus::ui::MainWindow *window_ = nullptr;
};

void TestMainWindow::initTestCase() {
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QVERIFY(settingsDir_.isValid());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir_.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settingsDir_.path());
}

void TestMainWindow::cleanupTestCase() {
    // Called once after all tests
}

void TestMainWindow::init() {
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.clear();
    settings.sync();

    // Pass nullptr for core since we're just testing UI
    window_ = new versus::ui::MainWindow(nullptr);
}

void TestMainWindow::cleanup() {
    delete window_;
    window_ = nullptr;
}

void TestMainWindow::testInitialState() {
    QVERIFY(window_ != nullptr);
    QCOMPARE(window_->windowTitle(), QString("Game Capture - Powered by VDO.Ninja"));
    QVERIFY(window_->width() >= 900);
    QVERIFY(window_->height() <= 760);
}

void TestMainWindow::testCustomResolutionPersistence() {
    auto *resolution = window_->findChild<QComboBox *>("resolutionSelect");
    QVERIFY(resolution && resolution->isEditable());
    QVERIFY(resolution->findData("3840x2160") >= 0);
    QCOMPARE(resolution->currentText(), QString("1280x720"));
    resolution->setEditText(" 3440 X 1440 ");
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    QCOMPARE(settings.value("video/resolution").toString(), QString("3440x1440"));
    for (const auto &invalid : {"", "1921x1080", "8192x8192", "0x0", "-1920x1080", "1920x", "160x89"}) {
        resolution->setEditText(QString::fromLatin1(invalid));
        QCOMPARE(settings.value("video/resolution").toString(), QString("3440x1440"));
    }
    delete window_; window_ = new versus::ui::MainWindow(nullptr);
    resolution = window_->findChild<QComboBox *>("resolutionSelect");
    QCOMPARE(resolution->currentText(), QString("3440x1440"));
    QVERIFY(versus::ui::MainWindowTestAccess::resetPersistedSettingsToDefaults(*window_));
    QCOMPARE(resolution->currentText(), QString("1280x720"));
}

void TestMainWindow::testDarkThemeApplied() {
    // Check that the application has a stylesheet applied
    QString stylesheet = qApp->styleSheet();
    QVERIFY(!stylesheet.isEmpty());

    // Check for dark theme colors
    QVERIFY(stylesheet.contains("#0b1016"));  // Background color
    QVERIFY(stylesheet.contains("#00c2ff"));  // Accent color
    QVERIFY(stylesheet.contains("#06131a"));  // High-contrast text on bright controls
    QVERIFY(stylesheet.contains("QPushButton:disabled"));
    QVERIFY(stylesheet.contains("QPushButton:focus"));
    QVERIFY(stylesheet.contains("selection-color: #06131a"));
    QVERIFY(stylesheet.contains("QWidget#itemWidget[selectedSource=\"true\"]"));
}

void TestMainWindow::testGoLiveButtonDisabledInitially() {
    auto *goLiveButton = window_->findChild<QPushButton *>("goLiveButton");
    QVERIFY(goLiveButton != nullptr);
    QVERIFY(!goLiveButton->isEnabled());  // Should be disabled initially
    QCOMPARE(goLiveButton->text(), QString("SELECT A SOURCE"));
    QCOMPARE(goLiveButton->accessibleName(), QString("Go live unavailable"));
    QVERIFY(goLiveButton->accessibleDescription().contains("Select a video source"));
    QVERIFY(goLiveButton->toolTip().contains("Select a video source"));
    QVERIFY(goLiveButton->styleSheet().isEmpty());
}

void TestMainWindow::testGoLiveButtonEnabledAfterSelection() {
    // Find the WindowListWidget
    auto *windowList = window_->findChild<versus::ui::WindowListWidget*>();
    QVERIFY(windowList != nullptr);

    // Create a fake window list
    std::vector<versus::video::WindowInfo> windows;
    versus::video::WindowInfo win;
    win.id = "test_hwnd";
    win.name = "Test Window";
    win.executableName = "test.exe";
    windows.push_back(win);

    windowList->setWindowList(windows);

    // Simulate window selection
    auto *listWidget = windowList->findChild<QListWidget*>();
    QVERIFY(listWidget != nullptr);
    QCOMPARE(listWidget->accessibleName(), QString("Available capture sources"));
    QVERIFY(listWidget->item(0)->data(Qt::AccessibleTextRole).toString().contains("Test Window"));
    listWidget->setCurrentRow(0);
    QCoreApplication::processEvents();

    // Find GO LIVE button and check if enabled
    auto *goLiveButton = window_->findChild<QPushButton *>("goLiveButton");
    QVERIFY(goLiveButton != nullptr);
    QVERIFY(goLiveButton->isEnabled());  // Should be enabled after selection
    QCOMPARE(goLiveButton->text(), QString("GO LIVE"));
    QCOMPARE(goLiveButton->accessibleName(), QString("Go live"));
    QCOMPARE(
        listWidget->itemWidget(listWidget->item(0))->property("selectedSource").toBool(),
        true);
}

void TestMainWindow::testResetDefaultsRestoresFreshInstallState() {
    auto *resetAction = window_->findChild<QAction *>("resetDefaultsAction");
    auto *streamInput = window_->findChild<QLineEdit *>("streamIdInput");
    auto *passwordInput = window_->findChild<QLineEdit *>("passwordInput");
    auto *roomInput = window_->findChild<QLineEdit *>("roomInput");
    auto *labelInput = window_->findChild<QLineEdit *>("streamLabelInput");
    auto *advancedToggle = window_->findChild<QCheckBox *>("advancedToggle");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    auto *resolution = window_->findChild<QComboBox *>("resolutionSelect");
    auto *fps = window_->findChild<QComboBox *>("fpsSelect");
    auto *viewerLimit = window_->findChild<QSpinBox *>("viewerLimitSpin");
    auto *remoteControl = window_->findChild<QCheckBox *>("remoteControlCheck");
    auto *remoteToken = window_->findChild<QLineEdit *>("remoteControlTokenInput");
    auto *goLiveButton = window_->findChild<QPushButton *>("goLiveButton");
    auto *windowList = window_->findChild<versus::ui::WindowListWidget *>();

    QVERIFY(resetAction != nullptr);
    QVERIFY(resetAction->isEnabled());
    QVERIFY(streamInput != nullptr);
    QVERIFY(passwordInput != nullptr);
    QVERIFY(roomInput != nullptr);
    QVERIFY(labelInput != nullptr);
    QVERIFY(advancedToggle != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(encoder != nullptr);
    QVERIFY(resolution != nullptr);
    QVERIFY(fps != nullptr);
    QVERIFY(viewerLimit != nullptr);
    QVERIFY(remoteControl != nullptr);
    QVERIFY(remoteToken != nullptr);
    QVERIFY(goLiveButton != nullptr);
    QVERIFY(windowList != nullptr);

    streamInput->setText("https://vdo.ninja/?view=custom-stream");
    passwordInput->setText("secret");
    roomInput->setText("custom-room");
    labelInput->setText("custom-label");
    advancedToggle->setChecked(true);
    codec->setCurrentIndex(codec->findData("av1"));
    encoder->setCurrentIndex(encoder->findData("software"));
    resolution->setCurrentIndex(resolution->findData("1280x720"));
    fps->setCurrentIndex(fps->findData(30));
    viewerLimit->setValue(25);
    remoteControl->setChecked(true);
    remoteToken->setText("custom-token");

    std::vector<versus::video::WindowInfo> windows;
    versus::video::WindowInfo source;
    source.id = "reset-test-source";
    source.name = "Reset Test Source";
    source.executableName = "reset-test.exe";
    windows.push_back(source);
    windowList->setWindowList(windows);
    auto *listWidget = windowList->findChild<QListWidget *>("sourceList");
    QVERIFY(listWidget != nullptr);
    listWidget->setCurrentRow(0);
    QCoreApplication::processEvents();
    QVERIFY(goLiveButton->isEnabled());

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("test/obsoleteValue", "remove-me");
    settings.sync();

    QVERIFY(versus::ui::MainWindowTestAccess::resetPersistedSettingsToDefaults(*window_));

    QCOMPARE(streamInput->text(), QString());
    QCOMPARE(passwordInput->text(), QString());
    QCOMPARE(roomInput->text(), QString());
    QCOMPARE(labelInput->text(), QString());
    QVERIFY(!advancedToggle->isChecked());
    QCOMPARE(codec->currentData().toString(), QString("h264"));
    QCOMPARE(encoder->currentData().toString(), QString("auto"));
    QCOMPARE(resolution->currentData().toString(), QString("1280x720"));
    QCOMPARE(fps->currentData().toInt(), versus::defaults::VideoFps);
    QCOMPARE(viewerLimit->value(), 10);
    QVERIFY(!remoteControl->isChecked());
    QCOMPARE(remoteToken->text(), QString());
    QCOMPARE(windowList->selectedWindowId(), QString());
    QVERIFY(!goLiveButton->isEnabled());
    QCOMPARE(goLiveButton->text(), QString("SELECT A SOURCE"));
    QCOMPARE(window_->size(), QSize(980, 720));
    QVERIFY(resetAction->isEnabled());

    settings.sync();
    QVERIFY(!settings.contains("test/obsoleteValue"));
    QCOMPARE(settings.value("video/codec").toString(), QString("h264"));
    QCOMPARE(settings.value("video/encoderMode").toString(), QString("auto"));
}

void TestMainWindow::testStatusLabelUpdates() {
    auto *statusLabel = window_->findChild<QLabel*>("statusLabel");
    QVERIFY(statusLabel != nullptr);
    QCOMPARE(statusLabel->text(), QString("Select a window to capture"));
    QVERIFY(statusLabel->wordWrap());
}

void TestMainWindow::testSystemTrayExists() {
    // System tray might not be available in test environment
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        QSKIP("System tray not available");
    }

    auto *trayIcon = window_->findChild<QSystemTrayIcon*>();
    QVERIFY(trayIcon != nullptr);
    QVERIFY(trayIcon->isVisible());
    QCOMPARE(trayIcon->toolTip(), QString("Game Capture - Idle"));
}

void TestMainWindow::testStatsPanelHiddenInitially() {
    auto *statsPanel = window_->findChild<versus::ui::StatsPanel*>();
    QVERIFY(statsPanel != nullptr);
    QVERIFY(!statsPanel->isVisible());
}

void TestMainWindow::testInputFieldsExist() {
    auto lineEdits = window_->findChildren<QLineEdit*>();

    // Should have room, password, and label inputs
    QVERIFY(lineEdits.size() >= 3);

    bool hasRoomPlaceholder = false;
    bool hasPasswordPlaceholder = false;
    bool hasLabelPlaceholder = false;

    for (auto *lineEdit : lineEdits) {
        QString placeholder = lineEdit->placeholderText();
        if (placeholder.contains("Room")) hasRoomPlaceholder = true;
        if (placeholder.contains("Password")) hasPasswordPlaceholder = true;
        if (placeholder.contains("label", Qt::CaseInsensitive)) hasLabelPlaceholder = true;
    }

    QVERIFY2(hasRoomPlaceholder, "Room input not found");
    QVERIFY2(hasPasswordPlaceholder, "Password input not found");
    QVERIFY2(hasLabelPlaceholder, "Label input not found");
}

void TestMainWindow::testResolutionOptions() {
    auto comboBoxes = window_->findChildren<QComboBox*>();

    QComboBox *resolutionCombo = nullptr;
    for (auto *combo : comboBoxes) {
        for (int i = 0; i < combo->count(); i++) {
            if (combo->itemText(i).contains("1920x1080")) {
                resolutionCombo = combo;
                break;
            }
        }
        if (resolutionCombo) break;
    }

    QVERIFY(resolutionCombo != nullptr);
    QVERIFY(resolutionCombo->count() >= 3);  // Should have at least 3 options

    // Check for expected resolutions
    QStringList expectedResolutions = {"1920x1080", "1280x720", "960x540"};
    for (const QString &res : expectedResolutions) {
        bool found = false;
        for (int i = 0; i < resolutionCombo->count(); i++) {
            if (resolutionCombo->itemText(i).contains(res)) {
                found = true;
                break;
            }
        }
        QVERIFY2(found, qPrintable(QString("Resolution %1 not found").arg(res)));
    }
}

void TestMainWindow::testStreamingDefaultsAndSavedChoices() {
    auto *fps = window_->findChild<QComboBox *>("fpsSelect");
    auto *bitrate = window_->findChild<QComboBox *>("bitrateSelect");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    auto *audio = window_->findChild<QSpinBox *>("audioBitrateSpin");
    auto *aac = window_->findChild<QSpinBox *>("aacBitrateSpin");
    QVERIFY(fps && bitrate && encoder && audio && aac);
    QCOMPARE(fps->currentData().toInt(), versus::defaults::VideoFps);
    QCOMPARE(bitrate->currentData().toInt(), 4000);
    QCOMPARE(encoder->currentData().toString(), QString("auto"));
    QCOMPARE(audio->value(), 128);
    QCOMPARE(aac->value(), 128);
    // GUI construction and CLI/core construction share the same policy.
    const auto ui = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(
        *window_, 1280, 720, 0, 0);
    const versus::video::EncoderConfig core;
    QCOMPARE(ui.frameRate, core.frameRate);
    QCOMPARE(ui.bitrate, core.bitrate);
    QCOMPARE(ui.maxBitrate, core.maxBitrate);
    QCOMPARE(ui.gopSize, core.gopSize);
    QCOMPARE(ui.bFrames, 0);
    QVERIFY(!ui.explicitEncoderSelection);
    const auto portrait = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(
        *window_, 720, 1280, 30, 2500);
    QCOMPARE(portrait.gopSize, 30);
    QCOMPARE(portrait.bitrate, 2500);
    // Upgrading must preserve explicit choices, including the old audio default.
    fps->setCurrentIndex(fps->findData(60));
    bitrate->setCurrentIndex(bitrate->findData(6000));
    encoder->setCurrentIndex(encoder->findData("software"));
    audio->setValue(192);
    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    QCOMPARE(window_->findChild<QComboBox *>("fpsSelect")->currentData().toInt(), 60);
    QCOMPARE(window_->findChild<QComboBox *>("bitrateSelect")->currentData().toInt(), 6000);
    QCOMPARE(window_->findChild<QComboBox *>("encoderSelect")->currentData().toString(), QString("software"));
    QCOMPARE(window_->findChild<QSpinBox *>("audioBitrateSpin")->value(), 192);
}

void TestMainWindow::testBitrateOptions() {
    auto comboBoxes = window_->findChildren<QComboBox*>();

    QComboBox *bitrateCombo = nullptr;
    for (auto *combo : comboBoxes) {
        for (int i = 0; i < combo->count(); i++) {
            if (combo->itemText(i).contains("kbps")) {
                bitrateCombo = combo;
                break;
            }
        }
        if (bitrateCombo) break;
    }

    QVERIFY(bitrateCombo != nullptr);
    QVERIFY(bitrateCombo->count() >= 4);  // Should have at least 4 options

    // Check for expected bitrate values
    QStringList expectedBitrates = {"20000", "12000", "6000", "3000"};
    for (const QString &bitrate : expectedBitrates) {
        bool found = false;
        for (int i = 0; i < bitrateCombo->count(); i++) {
            if (bitrateCombo->itemText(i).contains(bitrate)) {
                found = true;
                break;
            }
        }
        QVERIFY2(found, qPrintable(QString("Bitrate %1 not found").arg(bitrate)));
    }

    // New sessions use the conservative streaming default.
    QCOMPARE(bitrateCombo->currentData().toInt(), 4000);
}

void TestMainWindow::testVideoSourceModeControl() {
    auto *sourceCombo = window_->findChild<QComboBox*>("sourceModeSelect");
    auto *audioCombo = window_->findChild<QComboBox*>("audioSourceSelect");
    QVERIFY(sourceCombo != nullptr);
    QVERIFY(audioCombo != nullptr);
    QVERIFY(sourceCombo->findData("window") >= 0);
    QVERIFY(sourceCombo->findData("camera") >= 0);
    const bool hasTexture = macBackend || versus::platform::capabilities().spoutCapture;
    QCOMPARE(sourceCombo->findData(textureSourceMode) >= 0, hasTexture);
    QCOMPARE(sourceCombo->currentData().toString(), QString("window"));

    const int selectedWindowAudioIndex = audioCombo->findData("selected-window");
    QVERIFY(selectedWindowAudioIndex >= 0);
    audioCombo->setCurrentIndex(selectedWindowAudioIndex);
    QCOMPARE(audioCombo->currentData().toString(), QString("selected-window"));

    if (hasTexture) {
        const int textureIndex = sourceCombo->findData(textureSourceMode);
        QVERIFY(textureIndex >= 0);
        if (macBackend) {
            QVERIFY(sourceCombo->itemText(textureIndex).contains("Syphon"));
        } else {
            QVERIFY(sourceCombo->itemText(textureIndex).contains("avatar", Qt::CaseInsensitive));
            QVERIFY(sourceCombo->toolTip().contains("VTube Studio"));
            QVERIFY(sourceCombo->toolTip().contains("Warudo"));
            QVERIFY(sourceCombo->toolTip().contains("same GPU", Qt::CaseInsensitive));
        }
        sourceCombo->setCurrentIndex(textureIndex);
        QCOMPARE(sourceCombo->currentData().toString(), QString(textureSourceMode));
        QCOMPARE(audioCombo->currentData().toString(), QString("none"));
    }

    const int cameraIndex = sourceCombo->findData("camera");
    QVERIFY(cameraIndex >= 0);
    QVERIFY(sourceCombo->itemText(cameraIndex).contains("webcam", Qt::CaseInsensitive));
    sourceCombo->setCurrentIndex(cameraIndex);
    QCOMPARE(sourceCombo->currentData().toString(), QString("camera"));
    QCOMPARE(audioCombo->currentData().toString(), QString("none"));

    const int windowIndex = sourceCombo->findData("window");
    QVERIFY(windowIndex >= 0);
    sourceCombo->setCurrentIndex(windowIndex);
    QCOMPARE(sourceCombo->currentData().toString(), QString("window"));
    QCOMPARE(audioCombo->currentData().toString(), QString("selected-window"));

    const int defaultOutputIndex = audioCombo->findData("default-output");
    QVERIFY(defaultOutputIndex >= 0);
    audioCombo->setCurrentIndex(defaultOutputIndex);
    sourceCombo->setCurrentIndex(cameraIndex);
    sourceCombo->setCurrentIndex(windowIndex);
    QCOMPARE(audioCombo->currentData().toString(), QString("default-output"));
}

void TestMainWindow::testCameraBasicOptions() {
    auto *sourceCombo = window_->findChild<QComboBox*>("sourceModeSelect");
    auto *cameraPanel = window_->findChild<QWidget*>("cameraOptionsPanel");
    auto *resolution = window_->findChild<QComboBox*>("cameraResolutionSelect");
    auto *frameRate = window_->findChild<QComboBox*>("cameraFpsSelect");
    QVERIFY(sourceCombo != nullptr);
    QVERIFY(cameraPanel != nullptr);
    QVERIFY(resolution != nullptr);
    QVERIFY(frameRate != nullptr);
    QVERIFY(cameraPanel->isHidden());

    sourceCombo->setCurrentIndex(sourceCombo->findData("camera"));
    QVERIFY(!cameraPanel->isHidden());
    QVERIFY(resolution->findData("1920x1080") >= 0);
    QVERIFY(resolution->findData("1280x720") >= 0);
    QVERIFY(resolution->findData("640x480") >= 0);
    QVERIFY(frameRate->findData(60) >= 0);
    QVERIFY(frameRate->findData(30) >= 0);
    QVERIFY(frameRate->findData(24) >= 0);
    QCOMPARE(frameRate->currentData().toInt(), 30);
    QVERIFY(resolution->toolTip().contains("closest supported", Qt::CaseInsensitive));

    sourceCombo->setCurrentIndex(sourceCombo->findData("window"));
    QVERIFY(cameraPanel->isHidden());
}

void TestMainWindow::testPersistedCameraOptions() {
    delete window_;
    window_ = nullptr;

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("video/sourceMode", "camera");
    settings.setValue("camera/resolution", "1280x720");
    settings.setValue("camera/fps", 24);
    settings.sync();

    window_ = new versus::ui::MainWindow(nullptr);
    auto *cameraPanel = window_->findChild<QWidget*>("cameraOptionsPanel");
    auto *resolution = window_->findChild<QComboBox*>("cameraResolutionSelect");
    auto *frameRate = window_->findChild<QComboBox*>("cameraFpsSelect");
    QVERIFY(cameraPanel != nullptr);
    QVERIFY(resolution != nullptr);
    QVERIFY(frameRate != nullptr);
    QVERIFY(!cameraPanel->isHidden());
    QCOMPARE(resolution->currentData().toString(), QString("1280x720"));
    QCOMPARE(frameRate->currentData().toInt(), 24);
}

void TestMainWindow::testPersistedTextureSourceUsesNoAudio() {
    if (!macBackend && !versus::platform::capabilities().spoutCapture) QSKIP("No texture input backend on this platform.");
    delete window_;
    window_ = nullptr;

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("video/sourceMode", textureSourceMode);
    settings.setValue("audio/source", "selected-window");
    settings.sync();

    window_ = new versus::ui::MainWindow(nullptr);

    auto *sourceCombo = window_->findChild<QComboBox*>("sourceModeSelect");
    auto *audioCombo = window_->findChild<QComboBox*>("audioSourceSelect");
    QVERIFY(sourceCombo != nullptr);
    QVERIFY(audioCombo != nullptr);
    QCOMPARE(sourceCombo->currentData().toString(), QString(textureSourceMode));
    QCOMPARE(audioCombo->currentData().toString(), QString("none"));
}

void TestMainWindow::testChunkcastSourceBrowsing() {
#ifndef _WIN32
    QSKIP("Chunkcast source switching is Windows only");
#else
    using Access = versus::ui::MainWindowTestAccess;
    auto *output = window_->findChild<QComboBox *>("outputSelect");
    auto *mode = window_->findChild<QComboBox *>("sourceModeSelect");
    auto *audio = window_->findChild<QComboBox *>("audioSourceSelect");
    auto *mic = window_->findChild<QComboBox *>("microphoneDeviceSelect");
    auto *mute = window_->findChild<QPushButton *>("microphoneMuteButton");
    QVERIFY(output && mode && audio && mic && mute);
    output->setCurrentIndex(output->findData("chunkcast"));
    mode->setCurrentIndex(mode->findData("window"));
    audio->setCurrentIndex(audio->findData("none"));
    mode->setCurrentIndex(mode->findData("camera"));
    audio->setCurrentIndex(audio->findData("default-microphone"));
    Access::setChunkcastLive(*window_, true);
    mode->setCurrentIndex(mode->findData("window"));
    QCOMPARE(audio->currentData().toString(), QString("default-microphone"));
    QVERIFY(mic->currentData() != "none" && mute->isEnabled());
    QCOMPARE(Access::chunkcastAudio(*window_, "window"), QString("default-microphone"));
    Access::setChunkcastLive(*window_, false);
    QCOMPARE(audio->currentData().toString(), QString("none"));
    QCOMPARE(mic->currentData().toString(), QString("none"));

    audio->setCurrentIndex(audio->findData("selected-window"));
    Access::setChunkcastLive(*window_, true);
    mode->setCurrentIndex(mode->findData("camera"));
    QCOMPARE(audio->currentData().toString(), QString("selected-window"));
    QCOMPARE(Access::chunkcastAudio(*window_, "camera"), QString("none"));
    QCOMPARE(Access::chunkcastAudio(*window_, "window"), QString("selected-window"));
    Access::setChunkcastLive(*window_, false);
    QCOMPARE(audio->currentData().toString(), QString("none"));

    if (!versus::platform::capabilities().spoutCapture) return;
    auto *list = window_->findChild<versus::ui::WindowListWidget *>();
    QVERIFY(list);
    mode->setCurrentIndex(mode->findData("spout"));
    Access::spoutList(*window_, {"Original", "Proposed"});
    QVERIFY(list->selectWindowId("Original"));
    Access::setChunkcastLive(*window_, true);
    QVERIFY(list->selectWindowId("Proposed"));
    // Trigger a settings write while browsing, then lose the proposed sender.
    mode->setCurrentIndex(mode->findData("window"));
    mode->setCurrentIndex(mode->findData("spout"));
    Access::spoutList(*window_, {"Original"});
    Access::setChunkcastLive(*window_, false);
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    QCOMPARE(settings.value("video/spoutSender").toString(), QString("Original"));
#endif
}

void TestMainWindow::testLegacyChunkcastMicGain() {
#ifndef _WIN32
    QSKIP("Chunkcast microphone migration is Windows only");
#else
    delete window_;
    window_ = nullptr;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("output/protocol", "vdo");
    settings.setValue("audio/source", "default-microphone");
    settings.setValue("audio/includeMicrophone", true);
    settings.setValue("audio/microphoneDeviceId", "");
    settings.setValue("audio/primaryGainPercent", 0);
    settings.setValue("audio/microphoneGainPercent", 90);
    settings.remove("audio/chunkcastMicGain");
    settings.sync();
    window_ = new versus::ui::MainWindow(nullptr);
    auto *output = window_->findChild<QComboBox *>("outputSelect");
    auto *gain = window_->findChild<QSpinBox *>("microphoneAudioGainSpin");
    QVERIFY(output && gain);
    QCOMPARE(gain->value(), 90);
    output->setCurrentIndex(output->findData("chunkcast"));
    QCOMPARE(gain->value(), 0);
    gain->setValue(40);
    output->setCurrentIndex(output->findData("vdo"));
    output->setCurrentIndex(output->findData("chunkcast"));
    QCOMPARE(gain->value(), 40);
#endif
}

void TestMainWindow::testPersistedCameraModeLeavesMicrophoneOff() {
    delete window_;
    window_ = nullptr;

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("video/sourceMode", "camera");
    settings.setValue("audio/source", "selected-window");
    settings.sync();

    window_ = new versus::ui::MainWindow(nullptr);

    auto *sourceCombo = window_->findChild<QComboBox*>("sourceModeSelect");
    auto *audioCombo = window_->findChild<QComboBox*>("audioSourceSelect");
    auto *microphoneCombo = window_->findChild<QComboBox*>("microphoneDeviceSelect");
    QVERIFY(sourceCombo != nullptr);
    QVERIFY(audioCombo != nullptr);
    QVERIFY(microphoneCombo != nullptr);
    QCOMPARE(sourceCombo->currentData().toString(), QString("camera"));
    QCOMPARE(audioCombo->currentData().toString(), QString("none"));
    QVERIFY(microphoneCombo->toolTip().contains("No microphone", Qt::CaseInsensitive));
}

void TestMainWindow::testMissingSavedMicrophoneDisablesCapture() {
    delete window_;
    window_ = nullptr;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("audio/source", "default-microphone");
    settings.setValue("audio/includeMicrophone", true);
    settings.setValue("audio/microphoneDeviceId", "disconnected-fixture-device");
    settings.sync();
    window_ = new versus::ui::MainWindow(nullptr);
#ifdef __linux__
    // Linux preserves an unavailable explicit identity, preventing a later
    // automatic default-device substitution when it reappears.
    auto *input = window_->findChild<QComboBox*>("microphoneDeviceSelect");
    QCOMPARE(input->currentData().toString(), QString("disconnected-fixture-device"));
    QVERIFY(input->currentText().contains("unavailable"));
    return;
#endif
    QCOMPARE(window_->findChild<QComboBox*>("microphoneDeviceSelect")->currentData().toString(), QString("none"));
    QCOMPARE(window_->findChild<QComboBox*>("audioSourceSelect")->currentData().toString(), QString("none"));
    QVERIFY(!window_->findChild<QCheckBox*>("includeMicrophoneCheck")->isChecked());
    QVERIFY(!window_->findChild<QPushButton*>("microphoneMuteButton")->isEnabled());
}

void TestMainWindow::testExactSpoutSelection() {
    if (!versus::platform::capabilities().spoutCapture) QSKIP("Spout unavailable");
    using Access = versus::ui::MainWindowTestAccess;
    auto list = [this] { return window_->findChild<versus::ui::WindowListWidget *>(); };
    auto mode = [this](const QString &value) {
        auto *combo = window_->findChild<QComboBox *>("sourceModeSelect");
        combo->setCurrentIndex(combo->findData(value));
    };
    auto reopen = [this] {
        delete window_;
        window_ = new versus::ui::MainWindow(nullptr);
    };
    mode("spout");
    Access::spoutList(*window_, {"FixtureA", "FixtureB"});
    QVERIFY(list()->selectedWindowId().isEmpty());
    QVERIFY(list()->selectWindowId("FixtureB"));
    reopen();
    Access::spoutList(*window_, {"FixtureA", "FixtureB_2", "fixtureb"});
    QVERIFY(list()->selectedWindowId().isEmpty());
    Access::spoutList(*window_, {});
    Access::spoutList(*window_, {"FixtureB", "FixtureA"});
    QCOMPARE(list()->selectedWindowId(), QString("FixtureB"));
    mode("window");
    mode("spout");
    Access::spoutList(*window_, {"FixtureA"});
    QVERIFY(list()->selectWindowId("FixtureA"));
    Access::spoutList(*window_, {"FixtureB", "FixtureA"});
    QCOMPARE(list()->selectedWindowId(), QString("FixtureA"));
    reopen();
    Access::spoutList(*window_, {"FixtureA", "FixtureB"});
    QCOMPARE(list()->selectedWindowId(), QString("FixtureA"));
    QVERIFY(Access::resetPersistedSettingsToDefaults(*window_));
    mode("spout");
    Access::spoutList(*window_, {"FixtureA", "FixtureB"});
    QVERIFY(list()->selectedWindowId().isEmpty());
}

void TestMainWindow::testTextureSourceSelectionPreviewMessaging() {
    if (!macBackend && !versus::platform::capabilities().spoutCapture) QSKIP("No texture input backend on this platform.");
    auto *sourceCombo = window_->findChild<QComboBox*>("sourceModeSelect");
    auto *windowList = window_->findChild<versus::ui::WindowListWidget*>();
    auto *preview = window_->findChild<QLabel*>("selectedPreview");
    QVERIFY(sourceCombo != nullptr);
    QVERIFY(windowList != nullptr);
    QVERIFY(preview != nullptr);

    const int textureIndex = sourceCombo->findData(textureSourceMode);
    QVERIFY(textureIndex >= 0);
    sourceCombo->setCurrentIndex(textureIndex);

    std::vector<versus::video::WindowInfo> senders;
    versus::video::WindowInfo sender;
    sender.id = "VTubeStudioSpout";
    sender.name = "VTubeStudioSpout";
    sender.executableName = "Spout2 sender";
    sender.width = 1920;
    sender.height = 1080;
    senders.push_back(sender);
    windowList->setWindowList(senders);

    auto *listWidget = windowList->findChild<QListWidget*>();
    QVERIFY(listWidget != nullptr);
    QCOMPARE(listWidget->count(), 1);
    listWidget->setCurrentRow(0);

    QVERIFY(preview->text().contains(QString(textureSourceLabel) + " sender selected"));
    QVERIFY(preview->text().contains("VTubeStudioSpout"));
    QVERIFY(preview->text().contains("For transparency: enable alpha or a chroma background"));
    QVERIFY(preview->text().contains("Video only"));
    QVERIFY(preview->text().contains("selected stream resolution"));
}

void TestMainWindow::testCameraSelectionPreviewMessaging() {
    auto *sourceCombo = window_->findChild<QComboBox*>("sourceModeSelect");
    auto *audioCombo = window_->findChild<QComboBox*>("audioSourceSelect");
    auto *windowList = window_->findChild<versus::ui::WindowListWidget*>();
    auto *preview = window_->findChild<QLabel*>("selectedPreview");
    QVERIFY(sourceCombo != nullptr);
    QVERIFY(audioCombo != nullptr);
    QVERIFY(windowList != nullptr);
    QVERIFY(preview != nullptr);

    const int cameraIndex = sourceCombo->findData("camera");
    QVERIFY(cameraIndex >= 0);
    sourceCombo->setCurrentIndex(cameraIndex);
    QCOMPARE(audioCombo->currentData().toString(), QString("none"));

    std::vector<versus::video::WindowInfo> cameras;
    versus::video::WindowInfo camera;
    camera.id = "camera-device-id";
    camera.name = "Test Webcam";
    camera.executableName = "Video input device";
    cameras.push_back(camera);
    windowList->setWindowList(cameras);

    auto *listWidget = windowList->findChild<QListWidget*>();
    QVERIFY(listWidget != nullptr);
    QCOMPARE(listWidget->count(), 1);
    listWidget->setCurrentRow(0);

    QVERIFY(preview->text().contains("Camera selected"));
    QVERIFY(preview->text().contains("Test Webcam"));
    QVERIFY(preview->text().contains("Microphone:"));
    QVERIFY(preview->text().contains("Audio is disabled"));
    QVERIFY(preview->text().contains("opens when streaming starts"));
}

void TestMainWindow::testIceModeOptions() {
    auto *iceModeCombo = window_->findChild<QComboBox*>("iceModeSelect");
    QVERIFY(iceModeCombo != nullptr);
    QCOMPARE(iceModeCombo->count(), 4);
    QCOMPARE(iceModeCombo->currentData().toString(), QString("all"));
    QVERIFY(iceModeCombo->findData("all") >= 0);
    QVERIFY(iceModeCombo->findData("relay") >= 0);
}

void TestMainWindow::testIceModeMapping_data() {
    QTest::addColumn<QString>("uiValue");
    QTest::addColumn<int>("expectedMode");

    QTest::newRow("auto-with-turn-fallback") << QString("all")
                                                << static_cast<int>(versus::webrtc::IceMode::All);
    QTest::newRow("direct-stun") << QString("stun-only")
                                  << static_cast<int>(versus::webrtc::IceMode::StunOnly);
    QTest::newRow("relay-only") << QString("relay")
                                 << static_cast<int>(versus::webrtc::IceMode::Relay);
    QTest::newRow("host-only") << QString("host-only")
                                << static_cast<int>(versus::webrtc::IceMode::HostOnly);
    QTest::newRow("invalid-defaults-to-auto") << QString("invalid")
                                               << static_cast<int>(versus::webrtc::IceMode::All);
}

void TestMainWindow::testIceModeMapping() {
    QFETCH(QString, uiValue);
    QFETCH(int, expectedMode);

    QCOMPARE(static_cast<int>(versus::ui::MainWindow::iceModeFromUiValue(uiValue)), expectedMode);
}

void TestMainWindow::testPersistedIceModePreserved_data() {
    QTest::addColumn<QString>("savedMode");
    QTest::newRow("auto") << QStringLiteral("all");
    QTest::newRow("direct-stun") << QStringLiteral("stun-only");
    QTest::newRow("relay") << QStringLiteral("relay");
    QTest::newRow("host") << QStringLiteral("host-only");
}

void TestMainWindow::testPersistedIceModePreserved() {
    QFETCH(QString, savedMode);
    delete window_;
    window_ = nullptr;

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("network/iceMode", savedMode);
    settings.sync();

    window_ = new versus::ui::MainWindow(nullptr);
    auto *iceModeCombo = window_->findChild<QComboBox *>("iceModeSelect");
    QVERIFY(iceModeCombo != nullptr);
    QCOMPARE(iceModeCombo->currentData().toString(), savedMode);
}

void TestMainWindow::testInvalidPersistedIceModeDefaultsToAuto() {
    delete window_;
    window_ = nullptr;

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.setValue("network/iceMode", "invalid-mode");
    settings.sync();

    window_ = new versus::ui::MainWindow(nullptr);
    auto *iceModeCombo = window_->findChild<QComboBox *>("iceModeSelect");
    QVERIFY(iceModeCombo != nullptr);
    QCOMPARE(iceModeCombo->currentData().toString(), QStringLiteral("all"));
}

void TestMainWindow::testAudioSourceOptions() {
    auto *audioSourceCombo = window_->findChild<QComboBox*>("audioSourceSelect");
    QVERIFY(audioSourceCombo != nullptr);
    QCOMPARE(audioSourceCombo->currentData().toString(), QString("selected-window"));
    QCOMPARE(audioSourceCombo->findData("communications-output") >= 0, !macBackend);
    QVERIFY(audioSourceCombo->findData("default-output") >= 0);
    QVERIFY(audioSourceCombo->findData("default-microphone") >= 0);

    auto *includeMicCheck = window_->findChild<QCheckBox*>("includeMicrophoneCheck");
    QVERIFY(includeMicCheck != nullptr);
    QVERIFY(!includeMicCheck->isChecked());
    auto *microphoneCombo = window_->findChild<QComboBox*>("microphoneDeviceSelect");
    QVERIFY(microphoneCombo != nullptr);
    QVERIFY(microphoneCombo->count() >= 1);
    QCOMPARE(microphoneCombo->itemData(0).toString(), QString("none"));
    auto *mute = window_->findChild<QPushButton*>("microphoneMuteButton");
    QVERIFY(mute && !mute->isEnabled());
    microphoneCombo->setCurrentIndex(microphoneCombo->findData(QString()));
    QVERIFY(includeMicCheck->isChecked());
    QVERIFY(mute->isEnabled());
    mute->click();
    QVERIFY(mute->isChecked());
    microphoneCombo->setCurrentIndex(0);
    QVERIFY(!includeMicCheck->isChecked());
    QVERIFY(!mute->isEnabled());
}

void TestMainWindow::testAudioEncodingPersistenceAndReset() {
    auto *bitrate = window_->findChild<QSpinBox *>("audioBitrateSpin");
    auto *channels = window_->findChild<QComboBox *>("audioChannelsSelect");
    auto *codec = window_->findChild<QComboBox *>("audioCodecSelect");
    auto *red = window_->findChild<QCheckBox *>("audioRedCheck");
    auto *toggle = window_->findChild<QCheckBox *>("audioEncodingToggle");
    QVERIFY(codec && red && toggle);
    QVERIFY(!toggle->isChecked());
    QVERIFY(bitrate && channels);
    QCOMPARE(bitrate->value(), 128);
    QCOMPARE(channels->currentData().toInt(), 2);
    QVERIFY(red->isChecked());
    bitrate->setValue(320);
    channels->setCurrentIndex(channels->findData(1));
    red->setChecked(false);
    codec->setCurrentIndex(codec->findData("pcm"));
    QVERIFY(!bitrate->isEnabled() && !red->isEnabled());
    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    bitrate = window_->findChild<QSpinBox *>("audioBitrateSpin");
    channels = window_->findChild<QComboBox *>("audioChannelsSelect");
    codec = window_->findChild<QComboBox *>("audioCodecSelect");
    red = window_->findChild<QCheckBox *>("audioRedCheck");
    QCOMPARE(codec->currentData().toString(), QString("pcm"));
    QVERIFY(!red->isChecked() && !red->isEnabled());
    QVERIFY(!window_->findChild<QCheckBox *>("audioEncodingToggle")->isChecked());
    codec->setCurrentIndex(codec->findData("opus"));
    QCOMPARE(bitrate->value(), 320);
    QCOMPARE(channels->currentData().toInt(), 1);
    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, false);
    QVERIFY(!bitrate->isEnabled() && !channels->isEnabled());
    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, true);
    QVERIFY(bitrate->isEnabled() && channels->isEnabled());
    QVERIFY(versus::ui::MainWindowTestAccess::resetPersistedSettingsToDefaults(*window_));
    QCOMPARE(bitrate->value(), 128);
    QCOMPARE(channels->currentData().toInt(), 2);
    QCOMPARE(codec->currentData().toString(), QString("opus"));
    QVERIFY(red->isChecked());
}

void TestMainWindow::testSixChannelModeRequiresOpus() {
    auto *bitrate = window_->findChild<QSpinBox *>("audioBitrateSpin");
    auto *channels = window_->findChild<QComboBox *>("audioChannelsSelect");
    auto *codec = window_->findChild<QComboBox *>("audioCodecSelect");
    auto *red = window_->findChild<QCheckBox *>("audioRedCheck");
    QVERIFY(bitrate && channels && codec && red);
    QVERIFY(channels->findData(6) >= 0);
    auto *codecModel = qobject_cast<QStandardItemModel *>(codec->model());
    QVERIFY(codecModel);
    auto *pcmItem = codecModel->item(codec->findData("pcm"));
    QVERIFY(pcmItem && pcmItem->isEnabled());

    // Stereo PCM is a valid saved state; six channels must fall back to Opus.
    codec->setCurrentIndex(codec->findData("pcm"));
    QVERIFY(!bitrate->isEnabled() && !red->isEnabled());
    channels->setCurrentIndex(channels->findData(6));
    QCOMPARE(codec->currentData().toString(), QString("opus"));
    QVERIFY(!pcmItem->isEnabled());
    QVERIFY(bitrate->isEnabled());
    QVERIFY(!red->isEnabled());

    // Selecting PCM again is not possible while six channels are active.
    codec->setCurrentIndex(codec->findData("pcm"));
    QCOMPARE(codec->currentData().toString(), QString("opus"));

    // Six-channel Opus survives a restart with PCM still unavailable.
    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    bitrate = window_->findChild<QSpinBox *>("audioBitrateSpin");
    channels = window_->findChild<QComboBox *>("audioChannelsSelect");
    codec = window_->findChild<QComboBox *>("audioCodecSelect");
    red = window_->findChild<QCheckBox *>("audioRedCheck");
    QVERIFY(bitrate && channels && codec && red);
    QCOMPARE(channels->currentData().toInt(), 6);
    QCOMPARE(codec->currentData().toString(), QString("opus"));
    codecModel = qobject_cast<QStandardItemModel *>(codec->model());
    QVERIFY(codecModel);
    pcmItem = codecModel->item(codec->findData("pcm"));
    QVERIFY(pcmItem && !pcmItem->isEnabled());
    QVERIFY(!red->isEnabled());

    // Returning to stereo restores PCM and RED.
    channels->setCurrentIndex(channels->findData(2));
    QVERIFY(pcmItem->isEnabled());
    QVERIFY(red->isEnabled());
    codec->setCurrentIndex(codec->findData("pcm"));
    QCOMPARE(codec->currentData().toString(), QString("pcm"));
}

void TestMainWindow::testAudioMixControls() {
    auto *primaryGain = window_->findChild<QSpinBox*>("primaryAudioGainSpin");
    auto *micGain = window_->findChild<QSpinBox*>("microphoneAudioGainSpin");
    auto *limiter = window_->findChild<QCheckBox*>("audioLimiterCheck");

    QVERIFY(primaryGain != nullptr);
    QVERIFY(micGain != nullptr);
    QVERIFY(limiter != nullptr);
    QCOMPARE(primaryGain->minimum(), 0);
    QCOMPARE(primaryGain->maximum(), 200);
    QCOMPARE(primaryGain->value(), 100);
    QCOMPARE(micGain->minimum(), 0);
    QCOMPARE(micGain->maximum(), 200);
    QCOMPARE(micGain->value(), 100);
    QVERIFY(limiter->isChecked());
}

void TestMainWindow::testRoomModeQualityToggle() {
    auto *roomModeLqCheck = window_->findChild<QCheckBox*>("roomModeLqCheck");
    QVERIFY(roomModeLqCheck != nullptr);
    QVERIFY(roomModeLqCheck->isChecked());
    QVERIFY(roomModeLqCheck->text().contains("640x360"));
}

void TestMainWindow::testRoomQualityAvailabilityExplanationInitialState() {
    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *explanation =
        window_->findChild<QLabel *>("roomModeLqAvailabilityLabel");

    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QCOMPARE(codec->currentData().toString(), QStringLiteral("h264"));
    QVERIFY(roomQuality->isEnabled());
    QVERIFY(roomQuality->isChecked());
    QVERIFY2(explanation != nullptr,
             "Room Quality needs a dedicated inline availability explanation");
    QVERIFY2(explanation->isHidden(),
             "The H.264 availability explanation must be explicitly hidden so its layout row collapses");
    QVERIFY(!explanation->isVisible());
    QCOMPARE(explanation->buddy(), roomQuality);
    QCOMPARE(explanation->text(), kRoomQualityUnavailableText);
    QCOMPARE(explanation->accessibleName(), kRoomQualityUnavailableAccessibleName);
    QCOMPARE(explanation->accessibleDescription(),
             kRoomQualityUnavailableAccessibleDescription);

    QAccessibleInterface *accessible =
        QAccessible::queryAccessibleInterface(explanation);
    QVERIFY(accessible != nullptr);
    QCOMPARE(accessible->text(QAccessible::Name),
             kRoomQualityUnavailableAccessibleName);
    QCOMPARE(accessible->text(QAccessible::Description),
             kRoomQualityUnavailableAccessibleDescription);
}

void TestMainWindow::testRoomQualityUnavailableUi_data() {
    QTest::addColumn<QString>("codecValue");

    QTest::newRow("vp9") << QStringLiteral("vp9");
    QTest::newRow("h265") << QStringLiteral("h265");
    QTest::newRow("av1") << QStringLiteral("av1");
}

void TestMainWindow::testRoomQualityUnavailableUi() {
    QFETCH(QString, codecValue);

    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(roomQuality->isEnabled());
    QVERIFY(roomQuality->isChecked());

    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    const int codecIndex = codec->findData(codecValue);
    QVERIFY(codecIndex >= 0);
    codec->setCurrentIndex(codecIndex);
    QCoreApplication::processEvents();

    QVERIFY2(!roomQuality->isEnabled(),
             "Room Quality must be disabled for a selected non-H.264 codec");
    QVERIFY2(!roomQuality->isChecked(),
             "Unavailable Room Quality must be visually unchecked");
    QCOMPARE(roomQualityToggles.count(), 0);

    auto *explanation =
        window_->findChild<QLabel *>("roomModeLqAvailabilityLabel");
    QVERIFY2(explanation != nullptr,
             "Room Quality needs a dedicated inline availability explanation");
    QVERIFY2(!explanation->isHidden(),
             "The inline Room Quality explanation must be shown while unavailable");
    QCOMPARE(explanation->buddy(), roomQuality);
    QCOMPARE(explanation->text(), kRoomQualityUnavailableText);
    QCOMPARE(explanation->accessibleName(), kRoomQualityUnavailableAccessibleName);
    QCOMPARE(explanation->accessibleDescription(),
             kRoomQualityUnavailableAccessibleDescription);

    QAccessibleInterface *accessible =
        QAccessible::queryAccessibleInterface(explanation);
    QVERIFY(accessible != nullptr);
    QCOMPARE(accessible->text(QAccessible::Name),
             kRoomQualityUnavailableAccessibleName);
    QCOMPARE(accessible->text(QAccessible::Description),
             kRoomQualityUnavailableAccessibleDescription);

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), true);

    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    QVERIFY(roomQuality->isEnabled());
    QVERIFY(roomQuality->isChecked());
    QCOMPARE(roomQualityToggles.count(), 0);
    QVERIFY(explanation->isHidden());
}

void TestMainWindow::testRoomQualityLatentPreferenceSurvivesRestart() {
    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(roomQuality->isChecked());

    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    codec->setCurrentIndex(codec->findData(QStringLiteral("vp9")));
    QCoreApplication::processEvents();
    QCOMPARE(roomQualityToggles.count(), 0);

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.sync();
    QCOMPARE(settings.value("video/codec").toString(), QStringLiteral("vp9"));
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), true);

    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    codec = window_->findChild<QComboBox *>("codecSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QCOMPARE(codec->currentData().toString(), QStringLiteral("vp9"));
    QVERIFY(!roomQuality->isEnabled());
    QVERIFY(!roomQuality->isChecked());

    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), true);
    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    QVERIFY(roomQuality->isEnabled());
    QVERIFY(roomQuality->isChecked());
}

void TestMainWindow::testRoomQualityFalsePreferenceRemainsFalse() {
    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);

    roomQuality->setChecked(false);
    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    codec->setCurrentIndex(codec->findData(QStringLiteral("vp9")));
    QCoreApplication::processEvents();
    QVERIFY(!roomQuality->isEnabled());
    QVERIFY(!roomQuality->isChecked());
    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    QVERIFY(roomQuality->isEnabled());
    QVERIFY(!roomQuality->isChecked());
    QCOMPARE(roomQualityToggles.count(), 0);

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), false);
}

void TestMainWindow::testRoomQualityCodecSyncDoesNotToggleAlpha() {
    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);

    alpha->setChecked(true);
    QVERIFY(alpha->isChecked());
    QSignalSpy alphaToggles(alpha, &QCheckBox::toggled);
    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    codec->setCurrentIndex(codec->findData(QStringLiteral("vp9")));
    QCoreApplication::processEvents();

    QVERIFY(alpha->isChecked());
    QCOMPARE(alphaToggles.count(), 0);
    QVERIFY(!roomQuality->isEnabled());
    QVERIFY(!roomQuality->isChecked());
    QCOMPARE(roomQualityToggles.count(), 0);
}

void TestMainWindow::testRoomQualityStartUsesLatentPreference_data() {
    QTest::addColumn<bool>("requested");

    QTest::newRow("latent-true") << true;
    QTest::newRow("latent-false") << false;
}

void TestMainWindow::testRoomQualityStartUsesLatentPreference() {
    QFETCH(bool, requested);

    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(encoder != nullptr);

    if (roomQuality->isChecked() != requested) {
        roomQuality->click();
    }
    alpha->setChecked(true);
    encoder->setCurrentIndex(encoder->findData(QStringLiteral("software")));
    QCoreApplication::processEvents();

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), requested);

    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    QSignalSpy alphaToggles(alpha, &QCheckBox::toggled);
    codec->setCurrentIndex(codec->findData(QStringLiteral("vp9")));
    QCoreApplication::processEvents();

    // Model the required unavailable visual projection while this test isolates
    // the production StartOptions path from the separate availability renderer.
    if (roomQuality->isChecked()) {
        QSignalBlocker blocker(roomQuality);
        roomQuality->setChecked(false);
    }
    QVERIFY(!roomQuality->isChecked());
    QVERIFY(!roomQuality->signalsBlocked());
    QCOMPARE(roomQualityToggles.count(), 0);
    QVERIFY(alpha->isChecked());
    QCOMPARE(alphaToggles.count(), 0);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));

    const versus::app::StartOptions options =
        versus::ui::MainWindowTestAccess::buildStartOptionsFromUi(*window_);
    QCOMPARE(options.roomModeLqEnabled, requested);

    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    QVERIFY(roomQuality->isEnabled());
    QCOMPARE(roomQuality->isChecked(), requested);
    QCOMPARE(roomQualityToggles.count(), 0);
    QVERIFY(!roomQuality->signalsBlocked());
    QVERIFY(alpha->isChecked());
    QCOMPARE(alphaToggles.count(), 0);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));

    roomQuality->click();
    QCoreApplication::processEvents();
    QCOMPARE(roomQualityToggles.count(), 1);
    QCOMPARE(roomQuality->isChecked(), !requested);
    QVERIFY(!roomQuality->signalsBlocked());
    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), !requested);
}

void TestMainWindow::testRoomQualityConfigLockWinsCodecSync() {
    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    auto *explanation =
        window_->findChild<QLabel *>("roomModeLqAvailabilityLabel");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(encoder != nullptr);

    alpha->setChecked(true);
    encoder->setCurrentIndex(encoder->findData(QStringLiteral("software")));
    QCoreApplication::processEvents();
    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    QSignalSpy alphaToggles(alpha, &QCheckBox::toggled);

    const bool initialH264ExplanationHidden = explanation && explanation->isHidden();
    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, false);
    codec->setCurrentIndex(codec->findData(QStringLiteral("vp9")));
    QCoreApplication::processEvents();
    const bool lockedNonH264Disabled = !roomQuality->isEnabled();
    const bool lockedNonH264ExplanationVisible = explanation && !explanation->isHidden();

    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    const bool lockedH264Disabled = !roomQuality->isEnabled();
    const bool lockedH264ExplanationHidden = explanation && explanation->isHidden();

    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, true);
    const bool unlockedH264Enabled = roomQuality->isEnabled();
    codec->setCurrentIndex(codec->findData(QStringLiteral("vp9")));
    QCoreApplication::processEvents();
    const bool unlockedNonH264Disabled = !roomQuality->isEnabled();
    const bool unlockedNonH264ExplanationVisible = explanation && !explanation->isHidden();

    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, false);
    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, true);
    const bool relockedThenUnlockedNonH264Disabled = !roomQuality->isEnabled();
    const bool relockedNonH264ExplanationVisible = explanation && !explanation->isHidden();

    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    const bool finalH264Enabled = roomQuality->isEnabled();
    const bool finalH264ExplanationHidden = explanation && explanation->isHidden();

    QVERIFY(lockedNonH264Disabled);
    QVERIFY(lockedH264Disabled);
    QVERIFY(unlockedH264Enabled);
    QVERIFY2(unlockedNonH264Disabled,
             "Unlocking config controls must not enable Room Quality for a non-H.264 codec");
    QVERIFY2(relockedThenUnlockedNonH264Disabled,
             "Repeated global lock rendering must keep unavailable Room Quality disabled");
    QVERIFY(finalH264Enabled);
    QVERIFY2(explanation != nullptr,
             "Room Quality needs a dedicated inline availability explanation");
    QVERIFY(initialH264ExplanationHidden);
    QVERIFY(lockedNonH264ExplanationVisible);
    QVERIFY(lockedH264ExplanationHidden);
    QVERIFY(unlockedNonH264ExplanationVisible);
    QVERIFY(relockedNonH264ExplanationVisible);
    QVERIFY(finalH264ExplanationHidden);
    QCOMPARE(roomQualityToggles.count(), 0);
    QVERIFY(!roomQuality->signalsBlocked());
    QVERIFY(alpha->isChecked());
    QCOMPARE(alphaToggles.count(), 0);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
}

void TestMainWindow::testRoomQualityUnavailableStartupPersistence_data() {
    QTest::addColumn<QString>("codecValue");
    QTest::addColumn<bool>("requested");

    QTest::newRow("vp9-latent-true") << QStringLiteral("vp9") << true;
    QTest::newRow("vp9-latent-false") << QStringLiteral("vp9") << false;
    QTest::newRow("h265-latent-true") << QStringLiteral("h265") << true;
    QTest::newRow("h265-latent-false") << QStringLiteral("h265") << false;
    QTest::newRow("av1-latent-true") << QStringLiteral("av1") << true;
    QTest::newRow("av1-latent-false") << QStringLiteral("av1") << false;
}

void TestMainWindow::testRoomQualityUnavailableStartupPersistence() {
    QFETCH(QString, codecValue);
    QFETCH(bool, requested);

    delete window_;
    window_ = nullptr;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.clear();
    settings.setValue("video/codec", codecValue);
    settings.setValue("video/encoderMode", QStringLiteral("software"));
    settings.setValue("video/alphaWorkflow", false);
    settings.setValue("stream/roomModeLqEnabled", requested);
    settings.setValue("stream/label", QStringLiteral("before-unrelated-save"));
    settings.sync();

    window_ = new versus::ui::MainWindow(nullptr);
    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    QLineEdit *label = nullptr;
    for (auto *candidate : window_->findChildren<QLineEdit *>()) {
        if (candidate->placeholderText() == QStringLiteral("Stream label (optional)")) {
            label = candidate;
            break;
        }
    }
    auto *explanation =
        window_->findChild<QLabel *>("roomModeLqAvailabilityLabel");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(encoder != nullptr);
    QVERIFY(label != nullptr);
    QCOMPARE(codec->currentData().toString(), codecValue);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QVERIFY(!alpha->isChecked());

    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    QSignalSpy alphaToggles(alpha, &QCheckBox::toggled);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    QCoreApplication::processEvents();
    const bool unavailableAtStartup =
        !roomQuality->isEnabled() && !roomQuality->isChecked();
    const bool explanationVisibleAtStartup = explanation && !explanation->isHidden();

    // Keep the unavailable visual projection fixed so this row isolates whether
    // an unrelated save overwrites the latent preference.
    if (roomQuality->isChecked()) {
        QSignalBlocker blocker(roomQuality);
        roomQuality->setChecked(false);
    }
    QVERIFY(!roomQuality->signalsBlocked());
    QCOMPARE(roomQualityToggles.count(), 0);
    QCOMPARE(alphaToggles.count(), 0);

    label->setText(QStringLiteral("unrelated-save-%1-%2")
                       .arg(codecValue, requested ? QStringLiteral("true")
                                                  : QStringLiteral("false")));
    QCoreApplication::processEvents();
    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), requested);
    QCOMPARE(settings.value("video/codec").toString(), codecValue);
    QCOMPARE(settings.value("video/encoderMode").toString(), QStringLiteral("software"));
    QCOMPARE(settings.value("video/alphaWorkflow").toBool(), false);

    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    codec = window_->findChild<QComboBox *>("codecSelect");
    alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    encoder = window_->findChild<QComboBox *>("encoderSelect");
    explanation = window_->findChild<QLabel *>("roomModeLqAvailabilityLabel");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(encoder != nullptr);
    QCOMPARE(codec->currentData().toString(), codecValue);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QVERIFY(!alpha->isChecked());
    const bool unavailableAfterRestart =
        !roomQuality->isEnabled() && !roomQuality->isChecked();
    const bool explanationVisibleAfterRestart = explanation && !explanation->isHidden();

    QSignalSpy restartRoomQualityToggles(roomQuality, &QCheckBox::toggled);
    QSignalSpy restartAlphaToggles(alpha, &QCheckBox::toggled);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    QCoreApplication::processEvents();
    QCOMPARE(restartRoomQualityToggles.count(), 0);
    QCOMPARE(restartAlphaToggles.count(), 0);

    if (roomQuality->isChecked()) {
        QSignalBlocker blocker(roomQuality);
        roomQuality->setChecked(false);
    }
    QVERIFY(!roomQuality->signalsBlocked());
    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    QCoreApplication::processEvents();
    QVERIFY(roomQuality->isEnabled());
    QCOMPARE(roomQuality->isChecked(), requested);
    QCOMPARE(restartRoomQualityToggles.count(), 0);
    QVERIFY(!roomQuality->signalsBlocked());
    QVERIFY(!alpha->isChecked());
    QCOMPARE(restartAlphaToggles.count(), 0);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QVERIFY(!explanation || explanation->isHidden());

    const versus::app::StartOptions options =
        versus::ui::MainWindowTestAccess::buildStartOptionsFromUi(*window_);
    QCOMPARE(options.roomModeLqEnabled, requested);
    settings.sync();
    QCOMPARE(settings.value("stream/roomModeLqEnabled").toBool(), requested);

    QVERIFY2(unavailableAtStartup,
             "A persisted non-H.264 codec must project Room Quality as unavailable during initial load");
    QVERIFY2(unavailableAfterRestart,
             "A persisted non-H.264 codec must project Room Quality as unavailable after restart");
    QVERIFY(explanation != nullptr);
    QVERIFY(explanationVisibleAtStartup);
    QVERIFY(explanationVisibleAfterRestart);
}

void TestMainWindow::testRoomQualityCodecSyncPreservesAlphaAndEncoder_data() {
    QTest::addColumn<QString>("codecValue");
    QTest::addColumn<bool>("alphaEnabled");

    QTest::newRow("vp9-alpha-true") << QStringLiteral("vp9") << true;
    QTest::newRow("vp9-alpha-false") << QStringLiteral("vp9") << false;
    QTest::newRow("h265-alpha-true") << QStringLiteral("h265") << true;
    QTest::newRow("h265-alpha-false") << QStringLiteral("h265") << false;
    QTest::newRow("av1-alpha-true") << QStringLiteral("av1") << true;
    QTest::newRow("av1-alpha-false") << QStringLiteral("av1") << false;
}

void TestMainWindow::testRoomQualityCodecSyncPreservesAlphaAndEncoder() {
    QFETCH(QString, codecValue);
    QFETCH(bool, alphaEnabled);

    auto *roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(encoder != nullptr);

    encoder->setCurrentIndex(encoder->findData(QStringLiteral("software")));
    alpha->setChecked(alphaEnabled);
    QCoreApplication::processEvents();
    QCOMPARE(alpha->isChecked(), alphaEnabled);

    QSignalSpy roomQualityToggles(roomQuality, &QCheckBox::toggled);
    QSignalSpy alphaToggles(alpha, &QCheckBox::toggled);
    codec->setCurrentIndex(codec->findData(codecValue));
    QCoreApplication::processEvents();
    QCOMPARE(codec->currentData().toString(), codecValue);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QCOMPARE(alpha->isChecked(), alphaEnabled);
    QCOMPARE(alphaToggles.count(), 0);
    QCOMPARE(roomQualityToggles.count(), 0);
    QVERIFY(!roomQuality->signalsBlocked());
    QVERIFY(!alpha->signalsBlocked());

    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    QCoreApplication::processEvents();
    QCOMPARE(codec->currentData().toString(), codecValue);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QCOMPARE(alpha->isChecked(), alphaEnabled);
    QCOMPARE(alphaToggles.count(), 0);
    QCOMPARE(roomQualityToggles.count(), 0);
    const bool unavailableBeforeRestart =
        !roomQuality->isEnabled() && !roomQuality->isChecked();

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.sync();
    QCOMPARE(settings.value("video/codec").toString(), codecValue);
    QCOMPARE(settings.value("video/encoderMode").toString(), QStringLiteral("software"));
    QCOMPARE(settings.value("video/alphaWorkflow").toBool(), alphaEnabled);

    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    roomQuality = window_->findChild<QCheckBox *>("roomModeLqCheck");
    codec = window_->findChild<QComboBox *>("codecSelect");
    alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    encoder = window_->findChild<QComboBox *>("encoderSelect");
    QVERIFY(roomQuality != nullptr);
    QVERIFY(codec != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(encoder != nullptr);
    QCOMPARE(codec->currentData().toString(), codecValue);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QCOMPARE(alpha->isChecked(), alphaEnabled);

    QSignalSpy restartRoomQualityToggles(roomQuality, &QCheckBox::toggled);
    QSignalSpy restartAlphaToggles(alpha, &QCheckBox::toggled);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    QCoreApplication::processEvents();
    QCOMPARE(codec->currentData().toString(), codecValue);
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QCOMPARE(alpha->isChecked(), alphaEnabled);
    QCOMPARE(restartAlphaToggles.count(), 0);
    QCOMPARE(restartRoomQualityToggles.count(), 0);
    QVERIFY(!roomQuality->signalsBlocked());
    QVERIFY(!alpha->signalsBlocked());
    const bool unavailableAfterRestart =
        !roomQuality->isEnabled() && !roomQuality->isChecked();

    QVERIFY2(unavailableBeforeRestart,
             "Every selected non-H.264 codec must project Room Quality as unavailable");
    QVERIFY2(unavailableAfterRestart,
             "Every persisted non-H.264 codec must keep Room Quality unavailable after restart");
}

void TestMainWindow::testRoomQualityH265LatentAlphaEffectiveUi_data() {
    QTest::addColumn<QString>("backgroundValue");
    QTest::addColumn<bool>("expectedColorEnabled");
    QTest::addColumn<int>("expectedBackgroundMode");

    QTest::newRow("none")
        << QStringLiteral("none")
        << false
        << static_cast<int>(versus::video::AlphaBackgroundMode::None);
    QTest::newRow("chroma")
        << QStringLiteral("chroma")
        << true
        << static_cast<int>(versus::video::AlphaBackgroundMode::Chroma);
    QTest::newRow("opaque")
        << QStringLiteral("opaque")
        << true
        << static_cast<int>(versus::video::AlphaBackgroundMode::Opaque);
}

void TestMainWindow::testRoomQualityH265LatentAlphaEffectiveUi() {
    if (!versus::platform::capabilities().spoutCapture) QSKIP("Spout2 is a Windows capture backend; Linux transparent-producer parity remains unqualified.");
    QFETCH(QString, backgroundValue);
    QFETCH(bool, expectedColorEnabled);
    QFETCH(int, expectedBackgroundMode);

    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    auto *backgroundMode =
        window_->findChild<QComboBox *>("alphaBackgroundModeSelect");
    auto *backgroundColor =
        window_->findChild<QPushButton *>("alphaBackgroundColorButton");
    auto *ffmpegPath = window_->findChild<QLineEdit *>("ffmpegPathInput");
    auto *ffmpegOptions = window_->findChild<QLineEdit *>("ffmpegOptionsInput");
    auto *ffmpegStatus = window_->findChild<QLabel *>("ffmpegStatusLabel");
    auto *sourceMode = window_->findChild<QComboBox *>("sourceModeSelect");
    auto *windowList = window_->findChild<versus::ui::WindowListWidget *>();
    auto *preview = window_->findChild<QLabel *>("selectedPreview");
    QVERIFY(codec != nullptr);
    QVERIFY(encoder != nullptr);
    QVERIFY(alpha != nullptr);
    QVERIFY(backgroundMode != nullptr);
    QVERIFY(backgroundColor != nullptr);
    QVERIFY(ffmpegPath != nullptr);
    QVERIFY(ffmpegOptions != nullptr);
    QVERIFY(ffmpegStatus != nullptr);
    QVERIFY(sourceMode != nullptr);
    QVERIFY(windowList != nullptr);
    QVERIFY(preview != nullptr);

    const int backgroundIndex = backgroundMode->findData(backgroundValue);
    const int softwareIndex = encoder->findData(QStringLiteral("software"));
    const int h265Index = codec->findData(QStringLiteral("h265"));
    QVERIFY(backgroundIndex >= 0);
    QVERIFY(softwareIndex >= 0);
    QVERIFY(h265Index >= 0);
    backgroundMode->setCurrentIndex(backgroundIndex);
    encoder->setCurrentIndex(softwareIndex);
    alpha->setChecked(true);
    QCoreApplication::processEvents();

    QSignalSpy alphaToggles(alpha, &QCheckBox::toggled);
    codec->setCurrentIndex(h265Index);
    QCoreApplication::processEvents();
    QCOMPARE(codec->currentData().toString(), QStringLiteral("h265"));
    QCOMPARE(encoder->currentData().toString(), QStringLiteral("software"));
    QVERIFY(alpha->isChecked());
    QVERIFY(!alpha->isEnabled());
    QCOMPARE(alphaToggles.count(), 0);
    QVERIFY(!alpha->signalsBlocked());

    const versus::video::EncoderConfig config =
        versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(
            *window_, 1920, 1080, 60, 12000);
    QCOMPARE(static_cast<int>(config.codec),
             static_cast<int>(versus::video::VideoCodec::H265));
    QVERIFY(!config.enableAlpha);
    QCOMPARE(static_cast<int>(config.alphaBackgroundMode), expectedBackgroundMode);
    QCOMPARE(static_cast<int>(config.preferredHardware),
             static_cast<int>(versus::video::HardwareEncoder::None));
    QVERIFY(!config.forceFfmpegNvenc);

    const bool unlockedBackgroundEnabled = backgroundMode->isEnabled();
    const bool unlockedColorEnabled = backgroundColor->isEnabled();
    const QString unlockedBackgroundTooltip = backgroundMode->toolTip();
    const bool unlockedFfmpegPathEnabled = ffmpegPath->isEnabled();
    const bool unlockedFfmpegOptionsEnabled = ffmpegOptions->isEnabled();
    const QString unlockedFfmpegStatus = ffmpegStatus->text();

    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, false);
    const bool lockDisablesBackground = !backgroundMode->isEnabled();
    const bool lockDisablesColor = !backgroundColor->isEnabled();
    const bool lockDisablesFfmpegPath = !ffmpegPath->isEnabled();
    const bool lockDisablesFfmpegOptions = !ffmpegOptions->isEnabled();
    codec->setCurrentIndex(codec->findData(QStringLiteral("h264")));
    codec->setCurrentIndex(h265Index);
    versus::ui::MainWindowTestAccess::syncCodecUiState(*window_);
    QCoreApplication::processEvents();
    const bool lockedSyncKeepsBackgroundDisabled = !backgroundMode->isEnabled();
    const bool lockedSyncKeepsColorDisabled = !backgroundColor->isEnabled();
    const bool lockedSyncKeepsFfmpegPathDisabled = !ffmpegPath->isEnabled();
    const bool lockedSyncKeepsFfmpegOptionsDisabled = !ffmpegOptions->isEnabled();

    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, true);
    QCoreApplication::processEvents();
    const bool restoredBackgroundEnabled = backgroundMode->isEnabled();
    const bool restoredColorEnabled = backgroundColor->isEnabled();
    const QString restoredBackgroundTooltip = backgroundMode->toolTip();
    const bool restoredFfmpegPathEnabled = ffmpegPath->isEnabled();
    const bool restoredFfmpegOptionsEnabled = ffmpegOptions->isEnabled();

    const int textureIndex = sourceMode->findData(QString(textureSourceMode));
    QVERIFY(textureIndex >= 0);
    sourceMode->setCurrentIndex(textureIndex);
    std::vector<versus::video::WindowInfo> senders;
    versus::video::WindowInfo sender;
    sender.id = "H265LatentAlphaSpout";
    sender.name = "H265LatentAlphaSpout";
    sender.executableName = "Spout2 sender";
    sender.width = 1920;
    sender.height = 1080;
    senders.push_back(sender);
    windowList->setWindowList(senders);
    auto *listWidget = windowList->findChild<QListWidget *>();
    QVERIFY(listWidget != nullptr);
    QCOMPARE(listWidget->count(), 1);
    listWidget->setCurrentRow(0);
    QCoreApplication::processEvents();
    const QString previewText = preview->text();

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    settings.sync();
    QCOMPARE(settings.value("video/codec").toString(), QStringLiteral("h265"));
    QCOMPARE(settings.value("video/encoderMode").toString(), QStringLiteral("software"));
    QCOMPARE(settings.value("video/alphaWorkflow").toBool(), true);
    QCOMPARE(settings.value("video/alphaBackgroundMode").toString(), backgroundValue);
    QCOMPARE(alphaToggles.count(), 0);
    QVERIFY(alpha->isChecked());
    QVERIFY(!alpha->isEnabled());
    QVERIFY(!alpha->signalsBlocked());

    QVERIFY2(unlockedBackgroundEnabled,
             "Latent H.265 alpha preference must not disable effective background compositing controls");
    QCOMPARE(unlockedColorEnabled, expectedColorEnabled);
    QVERIFY(unlockedBackgroundTooltip.contains("Composites transparent", Qt::CaseInsensitive));
    QVERIFY(!unlockedBackgroundTooltip.contains("Alpha-preserving encode is enabled", Qt::CaseInsensitive));
    QCOMPARE(unlockedFfmpegPathEnabled, !macBackend);
    QCOMPARE(unlockedFfmpegOptionsEnabled, !macBackend);
    QVERIFY(!unlockedFfmpegStatus.contains("libvpx", Qt::CaseInsensitive));
    QVERIFY(!unlockedFfmpegStatus.contains("VP9 alpha", Qt::CaseInsensitive));
    QVERIFY(!unlockedFfmpegStatus.contains("alpha mask", Qt::CaseInsensitive));

    QVERIFY(lockDisablesBackground);
    QVERIFY(lockDisablesColor);
    QVERIFY(lockDisablesFfmpegPath);
    QVERIFY(lockDisablesFfmpegOptions);
    QVERIFY(lockedSyncKeepsBackgroundDisabled);
    QVERIFY(lockedSyncKeepsColorDisabled);
    QVERIFY(lockedSyncKeepsFfmpegPathDisabled);
    QVERIFY(lockedSyncKeepsFfmpegOptionsDisabled);
    QVERIFY(restoredBackgroundEnabled);
    QCOMPARE(restoredColorEnabled, expectedColorEnabled);
    QVERIFY(restoredBackgroundTooltip.contains("Composites transparent", Qt::CaseInsensitive));
    QVERIFY(!restoredBackgroundTooltip.contains("Alpha-preserving encode is enabled", Qt::CaseInsensitive));
    QCOMPARE(restoredFfmpegPathEnabled, !macBackend);
    QCOMPARE(restoredFfmpegOptionsEnabled, !macBackend);
    QVERIFY(!previewText.contains("True alpha", Qt::CaseInsensitive));
    if (backgroundValue == QStringLiteral("chroma")) {
        QVERIFY(previewText.contains("Chroma output over #00FF00", Qt::CaseInsensitive));
    } else {
        QVERIFY(previewText.contains("For transparency: enable alpha or a chroma background",
                                     Qt::CaseInsensitive));
    }
}

void TestMainWindow::testPasswordInputDefaults() {
    auto *passwordInput = window_->findChild<QLineEdit*>("passwordInput");
    QVERIFY(passwordInput != nullptr);
    QVERIFY(passwordInput->text().isEmpty());
    QVERIFY(passwordInput->placeholderText().contains("leave blank", Qt::CaseInsensitive));
    QVERIFY(passwordInput->placeholderText().contains("false", Qt::CaseInsensitive));
    QCOMPARE(passwordInput->echoMode(), QLineEdit::Password);

    auto *passwordReveal = window_->findChild<QPushButton*>("passwordRevealButton");
    QVERIFY(passwordReveal != nullptr);
    QVERIFY(passwordReveal->isEnabled());
    QCOMPARE(passwordReveal->text(), QString("Show"));

    passwordReveal->setChecked(true);
    QCOMPARE(passwordInput->echoMode(), QLineEdit::Normal);
    QCOMPARE(passwordReveal->text(), QString("Hide"));

    passwordReveal->setChecked(false);
    QCOMPARE(passwordInput->echoMode(), QLineEdit::Password);
    QCOMPARE(passwordReveal->text(), QString("Show"));

    auto *tokenInput = window_->findChild<QLineEdit*>("remoteControlTokenInput");
    auto *tokenReveal = window_->findChild<QPushButton*>("remoteControlTokenRevealButton");
    QVERIFY(tokenInput != nullptr);
    QVERIFY(tokenReveal != nullptr);
    QCOMPARE(tokenInput->echoMode(), QLineEdit::Password);
    QVERIFY(!tokenReveal->isEnabled());
}

void TestMainWindow::testClosedComboBoxesIgnoreWheel() {
    auto *iceModeCombo = window_->findChild<QComboBox*>("iceModeSelect");
    auto *focusAnchor = window_->findChild<QLineEdit *>("passwordInput");
    auto *advancedToggle = versus::ui::MainWindowTestAccess::advancedToggle(*window_);
    QVERIFY(iceModeCombo != nullptr);
    QVERIFY(focusAnchor != nullptr);
    QVERIFY(advancedToggle != nullptr);
    QVERIFY(iceModeCombo->count() > 1);

    advancedToggle->setChecked(true);
    window_->resize(window_->minimumSize());
    window_->show();
    QCoreApplication::processEvents();

    auto *scrollArea = window_->findChild<QScrollArea *>();
    QVERIFY(scrollArea != nullptr);
    auto *scrollBar = scrollArea->verticalScrollBar();
    QVERIFY(scrollBar != nullptr);
    QVERIFY2(scrollBar->maximum() > scrollBar->minimum(),
             "The advanced form must overflow so closed-combo wheel propagation is observable");

    iceModeCombo->setCurrentIndex(1);
    const int expectedIndex = iceModeCombo->currentIndex();
    QVERIFY(iceModeCombo->view() != nullptr);
    QVERIFY(!iceModeCombo->view()->isVisible());

    const int middleScrollPosition =
        scrollBar->minimum() + ((scrollBar->maximum() - scrollBar->minimum()) / 2);
    QVERIFY(middleScrollPosition > scrollBar->minimum());
    QVERIFY(middleScrollPosition < scrollBar->maximum());

    QStringList contractFailures;
    const auto observeDirection = [&](int angleDeltaY, const QString &direction) {
        iceModeCombo->setCurrentIndex(expectedIndex);
        iceModeCombo->clearFocus();
        focusAnchor->setFocus(Qt::MouseFocusReason);
        scrollBar->setValue(middleScrollPosition);
        QCoreApplication::processEvents();

        if (!focusAnchor->hasFocus() || iceModeCombo->hasFocus()) {
            contractFailures.append(
                QString("%1 setup could not place focus on the prior input").arg(direction));
        }

        for (int eventIndex = 0; eventIndex < 2; ++eventIndex) {
            const int previousScrollPosition = scrollBar->value();
            if (!sendWheelEvent(iceModeCombo, angleDeltaY)) {
                contractFailures.append(
                    QString("%1 event %2 could not be delivered")
                        .arg(direction)
                        .arg(eventIndex + 1));
                continue;
            }

            if (iceModeCombo->currentIndex() != expectedIndex) {
                contractFailures.append(
                    QString("%1 event %2 changed selection from %3 to %4")
                        .arg(direction)
                        .arg(eventIndex + 1)
                        .arg(expectedIndex)
                        .arg(iceModeCombo->currentIndex()));
            }
            if (!focusAnchor->hasFocus() || iceModeCombo->hasFocus()) {
                contractFailures.append(
                    QString("%1 event %2 stole prior input focus")
                        .arg(direction)
                        .arg(eventIndex + 1));
            }

            const bool pageMoved = angleDeltaY < 0
                ? scrollBar->value() > previousScrollPosition
                : scrollBar->value() < previousScrollPosition;
            if (!pageMoved) {
                contractFailures.append(
                    QString("%1 event %2 did not scroll the containing page")
                        .arg(direction)
                        .arg(eventIndex + 1));
            }
        }
    };

    observeDirection(-120, QStringLiteral("down-wheel"));
    observeDirection(120, QStringLiteral("up-wheel"));

    QVERIFY2(contractFailures.isEmpty(),
             qPrintable(QString("Closed ICE Mode combo wheel contract failures: %1")
                            .arg(contractFailures.join("; "))));
}

void TestMainWindow::testClosedSpinBoxesIgnoreWheel_data() {
    addSpinBoxWheelContractRows();
}

void TestMainWindow::testClosedSpinBoxesIgnoreWheel() {
    QFETCH(QString, objectName);
    QFETCH(int, initialValue);

    auto *advancedToggle = versus::ui::MainWindowTestAccess::advancedToggle(*window_);
    auto *focusAnchor = window_->findChild<QLineEdit *>("passwordInput");
    QVERIFY(advancedToggle != nullptr);
    QVERIFY(focusAnchor != nullptr);
    advancedToggle->setChecked(true);

    window_->resize(window_->minimumSize());
    window_->show();
    QCoreApplication::processEvents();

    auto *scrollArea = window_->findChild<QScrollArea *>();
    QVERIFY(scrollArea != nullptr);
    auto *scrollBar = scrollArea->verticalScrollBar();
    QVERIFY(scrollBar != nullptr);
    QVERIFY2(scrollBar->maximum() > scrollBar->minimum(),
             "The advanced form must overflow so wheel propagation is observable");

    auto *spin = versus::ui::MainWindowTestAccess::wheelContractSpinBox(
        *window_, objectName);
    QVERIFY2(spin != nullptr,
             qPrintable(QString("Missing spin box %1").arg(objectName)));

    // Custom Bitrate is disabled for a preset bitrate. Enable the control so
    // this exercises the same user-facing wheel path as the Custom preset.
    spin->setEnabled(true);

    QStringList contractFailures;
    const auto observeDirection = [&](int angleDeltaY, const QString &direction) {
        spin->setValue(initialValue);
        spin->clearFocus();
        focusAnchor->setFocus(Qt::MouseFocusReason);
        if (!positionWheelTarget(scrollArea, spin)) {
            contractFailures.append(
                QString("%1 setup could not position %2 under the wheel coordinate")
                    .arg(direction, objectName));
            return;
        }

        if (!focusAnchor->hasFocus() || spin->hasFocus()) {
            contractFailures.append(
                QString("%1 setup could not place focus on the prior input").arg(direction));
        }

        const int branchValueBefore = spin->value();
        const QWidget *branchFocusBefore = QApplication::focusWidget();
        bool branchEventAccepted = true;
        const bool branchEventDelivered = probeUnfocusedSpinWheelGuard(
            spin,
            angleDeltaY,
            &branchEventAccepted);
        const bool guardBranchObserved = branchEventDelivered &&
            !branchEventAccepted &&
            spin->value() == branchValueBefore &&
            QApplication::focusWidget() == branchFocusBefore &&
            focusAnchor->hasFocus() &&
            !spin->hasFocus();
        if (!guardBranchObserved) {
            contractFailures.append(
                QString("%1 unfocused SpinWheelGuard branch was not observed")
                    .arg(direction));
        }

        spin->setValue(initialValue);
        spin->clearFocus();
        focusAnchor->setFocus(Qt::MouseFocusReason);
        if (!positionWheelTarget(scrollArea, spin)) {
            contractFailures.append(
                QString("%1 setup could not restore %2 under the wheel coordinate")
                    .arg(direction, objectName));
            return;
        }

        for (int eventIndex = 0; eventIndex < 2; ++eventIndex) {
            const int previousScrollPosition = scrollBar->value();
            if (!sendWheelEvent(spin, angleDeltaY)) {
                contractFailures.append(
                    QString("%1 event %2 could not be delivered")
                        .arg(direction)
                        .arg(eventIndex + 1));
                continue;
            }

            if (spin->value() != initialValue) {
                contractFailures.append(
                    QString("%1 event %2 changed value from %3 to %4")
                        .arg(direction)
                        .arg(eventIndex + 1)
                        .arg(initialValue)
                        .arg(spin->value()));
            }
            if (!focusAnchor->hasFocus() || spin->hasFocus()) {
                contractFailures.append(
                    QString("%1 event %2 stole prior input focus")
                        .arg(direction)
                        .arg(eventIndex + 1));
            }

            const bool pageMoved = angleDeltaY < 0
                ? scrollBar->value() > previousScrollPosition
                : scrollBar->value() < previousScrollPosition;
            if (!pageMoved) {
                contractFailures.append(
                    QString("%1 event %2 did not scroll the containing page")
                        .arg(direction)
                        .arg(eventIndex + 1));
            }
        }
    };

    observeDirection(-120, QStringLiteral("down-wheel"));
    observeDirection(120, QStringLiteral("up-wheel"));

    QVERIFY2(contractFailures.isEmpty(),
             qPrintable(QString("Unfocused wheel contract failures for %1: %2")
                            .arg(objectName, contractFailures.join("; "))));
}

void TestMainWindow::testSpinBoxWheelTargetsHaveStableNames_data() {
    addSpinBoxWheelContractRows();
}

void TestMainWindow::testSpinBoxWheelTargetsHaveStableNames() {
    QFETCH(QString, objectName);
    QFETCH(int, initialValue);
    Q_UNUSED(initialValue);

    auto *spin = versus::ui::MainWindowTestAccess::wheelContractSpinBox(
        *window_, objectName);
    QVERIFY2(spin != nullptr,
             qPrintable(QString("Missing spin box %1").arg(objectName)));
    QCOMPARE(spin->objectName(), objectName);
}

void TestMainWindow::testFocusedSpinBoxesUseNativeWheel_data() {
    addSpinBoxWheelContractRows();
}

void TestMainWindow::testFocusedSpinBoxesUseNativeWheel() {
    QFETCH(QString, objectName);
    QFETCH(int, initialValue);

    auto *advancedToggle = versus::ui::MainWindowTestAccess::advancedToggle(*window_);
    QVERIFY(advancedToggle != nullptr);
    advancedToggle->setChecked(true);

    window_->resize(window_->minimumSize());
    window_->show();
    QCoreApplication::processEvents();

    auto *scrollArea = window_->findChild<QScrollArea *>();
    QVERIFY(scrollArea != nullptr);
    auto *scrollBar = scrollArea->verticalScrollBar();
    QVERIFY(scrollBar != nullptr);
    QVERIFY2(scrollBar->maximum() > scrollBar->minimum(),
             "The advanced form must overflow so wheel ownership is observable");

    auto *spin = versus::ui::MainWindowTestAccess::wheelContractSpinBox(
        *window_, objectName);
    QVERIFY2(spin != nullptr,
             qPrintable(QString("Missing spin box %1").arg(objectName)));

    spin->setEnabled(true);
    spin->setValue(initialValue);
    spin->setFocus(Qt::MouseFocusReason);
    QCoreApplication::processEvents();
    QVERIFY2(spin->hasFocus(),
             qPrintable(QString("Could not deliberately focus %1").arg(objectName)));

    QVERIFY2(positionWheelTarget(scrollArea, spin),
             qPrintable(QString("Could not position focused %1 under the wheel coordinate")
                            .arg(objectName)));
    const int initialScrollPosition = scrollBar->value();
    QVERIFY(initialScrollPosition > scrollBar->minimum());
    QVERIFY(initialScrollPosition < scrollBar->maximum());

    QVERIFY(sendFocusedSpinWheelEvent(spin, 120));
    const int valueAfterUpWheel = spin->value();
    QVERIFY2(valueAfterUpWheel > initialValue,
             qPrintable(QString("Focused %1 did not preserve native up-wheel editing")
                            .arg(objectName)));
    QCOMPARE(scrollBar->value(), initialScrollPosition);

    QVERIFY(sendFocusedSpinWheelEvent(spin, -120));
    QVERIFY2(spin->value() < valueAfterUpWheel,
             qPrintable(QString("Focused %1 did not preserve native down-wheel editing")
                            .arg(objectName)));
    QCOMPARE(scrollBar->value(), initialScrollPosition);
}

void TestMainWindow::testDisabledSpinBoxesPassWheelToPage_data() {
    addSpinBoxWheelContractRows();
}

void TestMainWindow::testDisabledSpinBoxesPassWheelToPage() {
    QFETCH(QString, objectName);
    QFETCH(int, initialValue);

    auto *advancedToggle = versus::ui::MainWindowTestAccess::advancedToggle(*window_);
    QVERIFY(advancedToggle != nullptr);
    advancedToggle->setChecked(true);

    window_->resize(window_->minimumSize());
    window_->show();
    QCoreApplication::processEvents();

    auto *scrollArea = window_->findChild<QScrollArea *>();
    QVERIFY(scrollArea != nullptr);
    auto *scrollBar = scrollArea->verticalScrollBar();
    QVERIFY(scrollBar != nullptr);
    QVERIFY2(scrollBar->maximum() > scrollBar->minimum(),
             "The advanced form must overflow so disabled-control propagation is observable");

    auto *spin = versus::ui::MainWindowTestAccess::wheelContractSpinBox(
        *window_, objectName);
    QVERIFY2(spin != nullptr,
             qPrintable(QString("Missing spin box %1").arg(objectName)));

    spin->setEnabled(true);
    spin->setValue(initialValue);
    QVERIFY2(positionWheelTarget(scrollArea, spin),
             qPrintable(QString("Could not position disabled %1 under the wheel coordinate")
                            .arg(objectName)));
    spin->clearFocus();
    spin->setEnabled(false);
    window_->setFocus();
    QVERIFY(!spin->isEnabled());

    const int middleScrollPosition = scrollBar->value();
    QVERIFY(middleScrollPosition > scrollBar->minimum());
    QVERIFY(middleScrollPosition < scrollBar->maximum());
    for (int eventIndex = 0; eventIndex < 2; ++eventIndex) {
        const int previousScrollPosition = scrollBar->value();
        QVERIFY(sendWheelEvent(spin, -120));
        QCOMPARE(spin->value(), initialValue);
        QVERIFY2(scrollBar->value() > previousScrollPosition,
                 qPrintable(QString("Down-wheel event %1 over disabled %2 did not scroll the containing page")
                                .arg(eventIndex + 1)
                                .arg(objectName)));
    }

    scrollBar->setValue(middleScrollPosition);
    for (int eventIndex = 0; eventIndex < 2; ++eventIndex) {
        const int previousScrollPosition = scrollBar->value();
        QVERIFY(sendWheelEvent(spin, 120));
        QCOMPARE(spin->value(), initialValue);
        QVERIFY2(scrollBar->value() < previousScrollPosition,
                 qPrintable(QString("Up-wheel event %1 over disabled %2 did not scroll the containing page")
                                .arg(eventIndex + 1)
                                .arg(objectName)));
    }
}

void TestMainWindow::testParseStreamTargetInput() {
    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?push=teamOne&group=game%2Cteam1&label=T1%20Alex+Screen%2B");
        QCOMPARE(parsed.groups, QString("game,team1"));
        QCOMPARE(parsed.label, QString("T1 Alex Screen+"));
    }
    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?push=teamOne&groups=game,%20Blue+Team,,%2B&l=%E6%9D%8E_%C3%89%252B");
        QCOMPARE(parsed.groups, QString("game,Blue Team,+"));
        QCOMPARE(parsed.label, QString::fromUtf8("\xE6\x9D\x8E \xC3\x89%2B"));
    }
    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?push=a&l=Alt&label=Main&groups=voice&group=game");
        QCOMPARE(parsed.groups, QString("game"));
        QCOMPARE(parsed.label, QString("Main"));
        const auto aliases = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?view=a&group=&groups=game&label=&l=Guest");
        QCOMPARE(aliases.groups, QString("game"));
        QCOMPARE(aliases.label, QString("Guest"));
    }
    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?push=alpha%2526&room=room%2Bname&password=a%26b%2Bc%2520");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.streamId, QString("alpha%26"));
        QCOMPARE(parsed.room, QString("room+name"));
        QCOMPARE(parsed.password, QString("a&b+c%20"));
    }
    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?view=alpha%2Bbeta&password=a+b%2Bc");
        QCOMPARE(parsed.streamId, QString("alpha+beta"));
        QCOMPARE(parsed.password, QString("a b+c"));
        const auto alias = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?streamid=alpha%25beta&password=false");
        QCOMPARE(alias.streamId, QString("alpha%beta"));
        QCOMPARE(alias.password, QString("false"));
    }
    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput("my_stream_123");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.streamId, QString("my_stream_123"));
        QVERIFY(parsed.room.isEmpty());
        QVERIFY(parsed.password.isEmpty());
        QVERIFY(!parsed.isUrl);
    }

    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?push=abc123&room=room9&password=secret");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.streamId, QString("abc123"));
        QCOMPARE(parsed.room, QString("room9"));
        QCOMPARE(parsed.password, QString("secret"));
        QVERIFY(parsed.isUrl);
    }

    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput("https://vdo.ninja/?view=xyz456");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.streamId, QString("xyz456"));
        QVERIFY(parsed.isUrl);
    }

    {
        const auto parsed = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?room=Team&group=game&view&screenshare&label=Alex+Screen&hash=a123");
        QVERIFY(parsed.valid && parsed.isUrl && parsed.streamId.isEmpty());
        QCOMPARE(parsed.room, QString("Team"));
        QCOMPARE(parsed.label, QString("Alex Screen"));
        QCOMPARE(parsed.groups, QString("game"));
        QCOMPARE(parsed.passwordCheck, QString("a123"));
        const auto screen = versus::ui::MainWindow::parseStreamTargetInput(
            "https://vdo.ninja/?room=Team&novideo&screenshare&pw=other&hash=705505");
        QVERIFY(screen.valid && screen.passwordCheck.isEmpty());
        QCOMPARE(screen.password, QString("other"));
        for (const auto query : {"room=", "view", "room=r&scene=main", "director=r&push=Alex",
                                 "room=r&view=Alex&scene=0", "room=r&group=voice&miconly&novideo",
                                 "room=r&hash=invalid"}) {
            const auto rejected = versus::ui::MainWindow::parseStreamTargetInput(
                QString("https://vdo.ninja/?") + query);
            QVERIFY(!rejected.valid && rejected.isUrl);
        }
    }
}

void TestMainWindow::testInvitationReplacesDestination() {
    using Access = versus::ui::MainWindowTestAccess;
    auto *target = window_->findChild<QLineEdit *>("streamIdInput");
    auto *room = window_->findChild<QLineEdit *>("roomInput");
    auto *password = window_->findChild<QLineEdit *>("passwordInput");
    auto *label = window_->findChild<QLineEdit *>("streamLabelInput");
    auto *groups = window_->findChild<QLineEdit *>("streamGroupsInput");
    QVERIFY(target && room && password && label && groups);
    room->setText("oldRoom");
    password->setText("oldPassword");
    label->setText("oldLabel");
    groups->setText("voice");
    target->setText("https://vdo.ninja/?push=Alex&room=TeamOne&password=shared%2Bkey&group=game,team1&label=Alex+Screen");
    QCOMPARE(room->text(), QString("TeamOne"));
    QCOMPARE(password->text(), QString("shared+key"));
    QCOMPARE(label->text(), QString("Alex Screen"));
    QCOMPARE(groups->text(), QString("game,team1"));
    auto options = Access::buildStartOptionsFromUi(*window_);
    QCOMPARE(options.streamId, std::string("Alex"));
    QCOMPARE(options.room, std::string("TeamOne"));
    QCOMPARE(options.password, std::string("shared+key"));
    QCOMPARE(options.label, std::string("Alex Screen"));
    QCOMPARE(options.groups, std::string("game,team1"));
    target->editingFinished();
    QCOMPARE(target->text(), QString("Alex"));
    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    target = window_->findChild<QLineEdit *>("streamIdInput");
    options = Access::buildStartOptionsFromUi(*window_);
    QCOMPARE(options.groups, std::string("game,team1"));
    QCOMPARE(options.label, std::string("Alex Screen"));
    auto *output = window_->findChild<QComboBox *>("outputSelect");
    output->setCurrentIndex(output->findData("srt"));
    QVERIFY(Access::buildStartOptionsFromUi(*window_).groups.empty());
    output->setCurrentIndex(output->findData("vdo"));
    target->setText("https://vdo.ninja/?push=Alex&room=Different");
    options = Access::buildStartOptionsFromUi(*window_);
    QCOMPARE(options.room, std::string("Different"));
    QVERIFY(options.password.empty() && options.label.empty() && options.groups.empty());
    target->setText("https://vdo.ninja/?push=Alex&group=game");
    options = Access::buildStartOptionsFromUi(*window_);
    QVERIFY(options.room.empty());
    QCOMPARE(options.groups, std::string("game"));
    target->setText("another");
    QVERIFY(Access::buildStartOptionsFromUi(*window_).groups.empty());
    window_->findChild<QLineEdit *>("streamGroupsInput")->setText("game, team2");
    target->setText("manual");
    QCOMPARE(Access::buildStartOptionsFromUi(*window_).groups, std::string("game,team2"));
    target->setText("https://vdo.ninja/?push=Alex&group=game&room=TeamOne&password=secret");
    target->setText("https://vdo.ninja/?room=TeamTwo&password=other");
    const auto generated = Access::buildStartOptionsFromUi(*window_).streamId;
    QVERIFY(!generated.empty() && generated != "Alex");
    target->editingFinished();
    QCOMPARE(target->text().toStdString(), generated);
    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    options = Access::buildStartOptionsFromUi(*window_);
    QCOMPARE(options.streamId, generated);
    QCOMPARE(options.room, std::string("TeamTwo"));
    QCOMPARE(options.password, std::string("other"));
    QVERIFY(options.groups.empty() && options.label.empty());
    target = window_->findChild<QLineEdit *>("streamIdInput");
    target->setText("https://vdo.ninja/?room=TeamTwo&view&screenshare&group=game");
    options = Access::buildStartOptionsFromUi(*window_);
    QVERIFY(!options.streamId.empty() && options.streamId != generated);
    QVERIFY(options.password.empty());
    QCOMPARE(options.groups, std::string("game"));
    target->setText("https://vdo.ninja/?room=TeamTwo&hash=7055");
    target->editingFinished();
    password = window_->findChild<QLineEdit *>("passwordInput");
    room = window_->findChild<QLineEdit *>("roomInput");
    password->setText("other");
    QSettings saved(QSettings::IniFormat, QSettings::UserScope, "VDO.Ninja", "Game Capture");
    QVERIFY(saved.value("stream/password").toString().isEmpty());
    QCOMPARE(saved.value("stream/invitationPasswordCheck").toString(), QString("7055"));
    room->selectAll();
    QTest::keyClicks(room, "AnotherRoom");
    QVERIFY(password->text().isEmpty());
    QVERIFY(saved.value("stream/invitationPasswordCheck").toString().isEmpty());
    target->setText("https://vdo.ninja/?room=TeamTwo&password=other&scene=main");
    delete window_;
    window_ = new versus::ui::MainWindow(nullptr);
    options = Access::buildStartOptionsFromUi(*window_);
    QVERIFY(options.streamId.empty() && options.room.empty() && options.password.empty());
    QVERIFY(options.groups.empty() && options.label.empty());
}

void TestMainWindow::testAdvancedPanelAndViewerLimit() {
    auto *viewerLimit = window_->findChild<QSpinBox*>("viewerLimitSpin");
    QVERIFY(viewerLimit != nullptr);
    QCOMPARE(viewerLimit->value(), 10);

    auto toggles = window_->findChildren<QCheckBox*>();
    QCheckBox *advancedToggle = nullptr;
    for (auto *toggle : toggles) {
        if (toggle->text().contains("advanced", Qt::CaseInsensitive)) {
            advancedToggle = toggle;
            break;
        }
    }
    QVERIFY(advancedToggle != nullptr);
    QVERIFY(!advancedToggle->isChecked());

    advancedToggle->setChecked(true);
    QVERIFY(advancedToggle->isChecked());
}

void TestMainWindow::testAdvancedPanelResizesWindowWhenClosed() {
    auto toggles = window_->findChildren<QCheckBox*>();
    QCheckBox *advancedToggle = nullptr;
    for (auto *toggle : toggles) {
        if (toggle->text().contains("advanced", Qt::CaseInsensitive)) {
            advancedToggle = toggle;
            break;
        }
    }
    QVERIFY(advancedToggle != nullptr);

    auto *viewerLimit = window_->findChild<QSpinBox*>("viewerLimitSpin");
    QVERIFY(viewerLimit != nullptr);

    window_->show();
    QTRY_VERIFY_WITH_TIMEOUT(window_->isVisible(), 1000);
    QCoreApplication::processEvents();

    // Advanced controls are hidden by default.
    QVERIFY(!advancedToggle->isChecked());
    QVERIFY(!viewerLimit->isVisible());

    // Toggling advanced settings should show/hide advanced controls.
    advancedToggle->setChecked(true);
    QTRY_VERIFY_WITH_TIMEOUT(advancedToggle->isChecked(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(viewerLimit->isVisible(), 1000);

    advancedToggle->setChecked(false);
    QTRY_VERIFY_WITH_TIMEOUT(!advancedToggle->isChecked(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(!viewerLimit->isVisible(), 1000);
}

void TestMainWindow::testRemoteControlControls() {
    auto *remoteCheck = window_->findChild<QCheckBox*>("remoteControlCheck");
    QVERIFY(remoteCheck != nullptr);
    QVERIFY(!remoteCheck->isChecked());

    auto *tokenInput = window_->findChild<QLineEdit*>("remoteControlTokenInput");
    QVERIFY(tokenInput != nullptr);
    QVERIFY(!tokenInput->isEnabled());

    auto *tokenReveal = window_->findChild<QPushButton*>("remoteControlTokenRevealButton");
    QVERIFY(tokenReveal != nullptr);
    QVERIFY(!tokenReveal->isEnabled());

    remoteCheck->setChecked(true);
    QVERIFY(tokenInput->isEnabled());
    QVERIFY(tokenReveal->isEnabled());

    tokenReveal->setChecked(true);
    QCOMPARE(tokenInput->echoMode(), QLineEdit::Normal);
}

void TestMainWindow::testCustomBitrateControl() {
    auto comboBoxes = window_->findChildren<QComboBox*>();
    QComboBox *bitrateCombo = nullptr;
    for (auto *combo : comboBoxes) {
        if (combo->findText("Custom", Qt::MatchContains) >= 0) {
            bitrateCombo = combo;
            break;
        }
    }
    QVERIFY(bitrateCombo != nullptr);

    auto spinBoxes = window_->findChildren<QSpinBox*>();
    QSpinBox *customBitrate = nullptr;
    for (auto *spin : spinBoxes) {
        if (spin->suffix().contains("kbps", Qt::CaseInsensitive)) {
            customBitrate = spin;
            break;
        }
    }
    QVERIFY(customBitrate != nullptr);

    // Custom bitrate control should be disabled for default preset.
    QVERIFY(!customBitrate->isEnabled());

    const int customIndex = bitrateCombo->findText("Custom", Qt::MatchContains);
    QVERIFY(customIndex >= 0);
    bitrateCombo->setCurrentIndex(customIndex);

    QVERIFY(customBitrate->isEnabled());
    QVERIFY(customBitrate->value() >= 500);
}

void TestMainWindow::testAudioMeterExists() {
    auto *meter = window_->findChild<QProgressBar*>("audioMeter");
    QVERIFY(meter != nullptr);
    QCOMPARE(meter->minimum(), 0);
    QCOMPARE(meter->maximum(), 100);
}

void TestMainWindow::testAudioSourceMetersExist() {
    auto *primarySource = window_->findChild<QLabel*>("primaryAudioSourceLabel");
    auto *primaryMeter = window_->findChild<QProgressBar*>("primaryAudioMeter");
    auto *primaryLevel = window_->findChild<QLabel*>("primaryAudioLevelLabel");
    auto *micSource = window_->findChild<QLabel*>("microphoneAudioSourceLabel");
    auto *micMeter = window_->findChild<QProgressBar*>("microphoneAudioMeter");
    auto *micLevel = window_->findChild<QLabel*>("microphoneAudioLevelLabel");

    QVERIFY(primarySource != nullptr);
    QVERIFY(primaryMeter != nullptr);
    QVERIFY(primaryLevel != nullptr);
    QVERIFY(micSource != nullptr);
    QVERIFY(micMeter != nullptr);
    QVERIFY(micLevel != nullptr);
    QCOMPARE(primaryMeter->minimum(), 0);
    QCOMPARE(primaryMeter->maximum(), 100);
    QCOMPARE(micMeter->minimum(), 0);
    QCOMPARE(micMeter->maximum(), 100);
    QVERIFY(primarySource->text().contains("Primary"));
    QVERIFY(micSource->text().contains("Mic/input"));
}

void TestMainWindow::testConnectionHealthPanelExists() {
    auto *healthLabel = window_->findChild<QLabel*>("connectionHealthLabel");
    auto *mediaLabel = window_->findChild<QLabel*>("connectionMediaLabel");
    auto *systemLabel = window_->findChild<QLabel*>("systemResourceLabel");
    auto *issueLabel = window_->findChild<QLabel*>("connectionIssueLabel");

    QVERIFY(healthLabel != nullptr);
    QVERIFY(mediaLabel != nullptr);
    QVERIFY(systemLabel != nullptr);
    QVERIFY(issueLabel != nullptr);
    QVERIFY(healthLabel->text().contains("ICE"));
    QVERIFY(healthLabel->text().contains("Selected path"));
    QVERIFY(mediaLabel->text().contains("Codec"));
    QVERIFY(systemLabel->text().contains("System"));
    QVERIFY(systemLabel->text().contains("CPU"));
    QVERIFY(systemLabel->text().contains("RAM"));
    QVERIFY(issueLabel->text().contains("Drops/encode/video/audio send"));
}

void TestMainWindow::testEncoderStatusLabelExists() {
    auto *label = window_->findChild<QLabel*>("encoderStatusLabel");
    QVERIFY(label != nullptr);
    QVERIFY(label->text().contains("Active Encoder"));
}

void TestMainWindow::testShareLinkButtonsExist() {
    auto *copyButton = window_->findChild<QPushButton*>("shareCopyButton");
    auto *openButton = window_->findChild<QPushButton*>("shareOpenButton");
    QVERIFY(copyButton != nullptr);
    QVERIFY(openButton != nullptr);
    QVERIFY(!copyButton->isEnabled());
    QVERIFY(!openButton->isEnabled());
}

void TestMainWindow::testFfmpegAdvancedControls() {
    auto *pathInput = window_->findChild<QLineEdit*>("ffmpegPathInput");
    auto *optionsInput = window_->findChild<QLineEdit*>("ffmpegOptionsInput");
    QVERIFY(pathInput != nullptr);
    QVERIFY(optionsInput != nullptr);
    QVERIFY(!pathInput->isEnabled());
    QVERIFY(!optionsInput->isEnabled());

#ifdef __linux__
    auto *codec = window_->findChild<QComboBox*>("codecSelect");
    codec->setCurrentIndex(codec->findData("vp9"));
    QVERIFY(pathInput->isEnabled()); QVERIFY(optionsInput->isEnabled());
    codec->setCurrentIndex(codec->findData("h264"));
    QVERIFY(!optionsInput->isEnabled());
    return;
#else
    auto *control = window_->findChild<QComboBox*>(macBackend ? "codecSelect" : "encoderSelect");
    QVERIFY(control);
    const int index = control->findData(macBackend ? "vp9" : "ffmpeg_nvenc");
    QVERIFY(index >= 0);
    control->setCurrentIndex(index);
#endif
    QVERIFY(pathInput->isEnabled());
    QVERIFY(optionsInput->isEnabled());
}

void TestMainWindow::testCodecControls() {
    auto *codecCombo = window_->findChild<QComboBox*>("codecSelect");
    auto *encoderCombo = window_->findChild<QComboBox*>("encoderSelect");
    auto *ffmpegPathInput = window_->findChild<QLineEdit*>("ffmpegPathInput");
    QVERIFY(codecCombo != nullptr);
    QVERIFY(encoderCombo != nullptr);
    QVERIFY(ffmpegPathInput != nullptr);
    QVERIFY(codecCombo->count() >= 4);
    QCOMPARE(codecCombo->currentData().toString(), QString("h264"));

    auto *alphaCheck = window_->findChild<QCheckBox*>("alphaWorkflowCheck");
    QVERIFY(alphaCheck != nullptr);
    QVERIFY(alphaCheck->isEnabled());
    QVERIFY(alphaCheck->text().contains("H.264"));

#ifdef __linux__
    QVERIFY(encoderCombo->findData("vaapi") >= 0);
    QVERIFY(encoderCombo->findData("v4l2") >= 0);
    encoderCombo->setCurrentIndex(encoderCombo->findData("software"));
    codecCombo->setCurrentIndex(codecCombo->findData("av1"));
    QVERIFY(ffmpegPathInput->isEnabled());
    encoderCombo->setCurrentIndex(encoderCombo->findData("v4l2"));
    QCOMPARE(codecCombo->currentData().toString(), QString("h264"));
#else
    const QString hardware = macBackend ? "videotoolbox" : "qsv";
    const int hardwareIndex = encoderCombo->findData(hardware);
    QVERIFY(hardwareIndex >= 0);
    encoderCombo->setCurrentIndex(hardwareIndex);
    QCOMPARE(ffmpegPathInput->isEnabled(), !macBackend);

    const int av1Index = codecCombo->findData("av1");
    QVERIFY(av1Index >= 0);
    codecCombo->setCurrentIndex(av1Index);
    QCOMPARE(encoderCombo->currentData().toString(), hardware);
    QVERIFY(ffmpegPathInput->isEnabled());
    QCOMPARE(alphaCheck->isEnabled(), !macBackend);
#endif
}

void TestMainWindow::testAlphaBackgroundControls() {
    auto *codecCombo = window_->findChild<QComboBox*>("codecSelect");
    auto *alphaCheck = window_->findChild<QCheckBox*>("alphaWorkflowCheck");
    auto *modeCombo = window_->findChild<QComboBox*>("alphaBackgroundModeSelect");
    auto *colorButton = window_->findChild<QPushButton*>("alphaBackgroundColorButton");
    QVERIFY(codecCombo != nullptr);
    QVERIFY(alphaCheck != nullptr);
    QVERIFY(modeCombo != nullptr);
    QVERIFY(colorButton != nullptr);

    QVERIFY(modeCombo->findData("none") >= 0);
    QVERIFY(modeCombo->findData("chroma") >= 0);
    QVERIFY(modeCombo->findData("opaque") >= 0);
    QCOMPARE(modeCombo->currentData().toString(), QString("none"));
    QVERIFY(!colorButton->isEnabled());

    const int chromaIndex = modeCombo->findData("chroma");
    QVERIFY(chromaIndex >= 0);
    modeCombo->setCurrentIndex(chromaIndex);
    QVERIFY(colorButton->isEnabled());
    QVERIFY(colorButton->text().contains("#00FF00"));

    const int vp9Index = codecCombo->findData("vp9");
    QVERIFY(vp9Index >= 0);
    codecCombo->setCurrentIndex(vp9Index);
    alphaCheck->setChecked(true);
    QVERIFY(!modeCombo->isEnabled());
}

void TestMainWindow::testFfmpegAlphaStatusMessaging() {
    auto *codecCombo = window_->findChild<QComboBox*>("codecSelect");
    auto *alphaCheck = window_->findChild<QCheckBox*>("alphaWorkflowCheck");
    auto *statusLabel = window_->findChild<QLabel*>("ffmpegStatusLabel");
    QVERIFY(codecCombo != nullptr);
    QVERIFY(alphaCheck != nullptr);
    QVERIFY(statusLabel != nullptr);

    const int vp9Index = codecCombo->findData("vp9");
    QVERIFY(vp9Index >= 0);
    codecCombo->setCurrentIndex(vp9Index);
    alphaCheck->setChecked(true);

    QTRY_VERIFY_WITH_TIMEOUT(!statusLabel->text().startsWith("Checking"), 8000);
#ifdef __linux__
    QVERIFY(statusLabel->text().contains("Leave the path and options empty"));
    QVERIFY(statusLabel->text().contains("VP9/AV1"));
    // Default Linux encoding is in-process; no helper probe should start.
    QVERIFY(!window_->findChild<QLineEdit*>("ffmpegPathInput")->text().size());
    return;
#else
    QVERIFY(statusLabel->text().contains(macBackend ? "FFmpeg" : "ffmpeg.exe", Qt::CaseInsensitive));
#endif
    QVERIFY(statusLabel->text().contains("VP9 alpha", Qt::CaseInsensitive) ||
            statusLabel->text().contains("alpha mask", Qt::CaseInsensitive));
    QVERIFY(statusLabel->text().contains("FFmpeg/libvpx", Qt::CaseInsensitive) ||
            statusLabel->text().contains("using", Qt::CaseInsensitive));

    auto *output = window_->findChild<QComboBox*>("outputSelect");
    QVERIFY(output);
    output->setCurrentIndex(output->findData("udp"));
    QTRY_VERIFY_WITH_TIMEOUT(!statusLabel->text().startsWith("Checking"), 8000);
    QVERIFY(!statusLabel->text().contains("libvpx-vp9", Qt::CaseInsensitive));
    QVERIFY(!statusLabel->text().contains("alpha mask", Qt::CaseInsensitive));
    output->setCurrentIndex(output->findData("vdo"));

    const int h264Index = codecCombo->findData("h264");
    QVERIFY(h264Index >= 0);
    codecCombo->setCurrentIndex(h264Index);
    alphaCheck->setChecked(true);
    QTRY_VERIFY_WITH_TIMEOUT(!statusLabel->text().startsWith("Checking"), 8000);

    QVERIFY(!statusLabel->text().contains("Only needed", Qt::CaseInsensitive));
    QVERIFY(statusLabel->text().contains("VP9 alpha", Qt::CaseInsensitive) ||
            statusLabel->text().contains("libvpx-vp9", Qt::CaseInsensitive) ||
            statusLabel->text().contains("alpha mask", Qt::CaseInsensitive));

    const int av1Index = codecCombo->findData("av1");
    QVERIFY(av1Index >= 0);
    codecCombo->setCurrentIndex(av1Index);
    alphaCheck->setChecked(true);
    QTRY_VERIFY_WITH_TIMEOUT(!statusLabel->text().startsWith("Checking"), 8000);
    QVERIFY(!statusLabel->text().contains("libvpx-vp9", Qt::CaseInsensitive));
    QVERIFY(!statusLabel->text().contains("alpha mask", Qt::CaseInsensitive));
}

void TestMainWindow::testAlphaWorkflowMessaging() {
    auto *codecCombo = window_->findChild<QComboBox*>("codecSelect");
    auto *alphaCheck = window_->findChild<QCheckBox*>("alphaWorkflowCheck");
    QVERIFY(codecCombo != nullptr);
    QVERIFY(alphaCheck != nullptr);

    const int vp9Index = codecCombo->findData("vp9");
    QVERIFY(vp9Index >= 0);
    QVERIFY(codecCombo->itemText(vp9Index).contains(macBackend ? "Software" : "OBS Alpha"));

    codecCombo->setCurrentIndex(vp9Index);
    QVERIFY(alphaCheck->isEnabled());
    QVERIFY(alphaCheck->text().contains("OBS alpha"));
    QVERIFY(alphaCheck->toolTip().contains("VDO.Ninja OBS plugin"));
    QVERIFY(alphaCheck->toolTip().contains("Native Receiver"));
    QVERIFY(alphaCheck->toolTip().contains("Browser viewers", Qt::CaseInsensitive));
    QVERIFY(codecCombo->toolTip().contains("transparency", Qt::CaseInsensitive));

    const int h264Index = codecCombo->findData("h264");
    QVERIFY(h264Index >= 0);
    codecCombo->setCurrentIndex(h264Index);
    QVERIFY(alphaCheck->isEnabled());
    QVERIFY(alphaCheck->text().contains("H.264"));
    QVERIFY(alphaCheck->toolTip().contains("VP9 alpha mask"));

    const int av1Index = codecCombo->findData("av1");
    QVERIFY(av1Index >= 0);
    codecCombo->setCurrentIndex(av1Index);
    QVERIFY(alphaCheck->text().contains("alpha-preserving"));
    QVERIFY(alphaCheck->toolTip().contains("use VP9"));
}

void TestMainWindow::testBrowserAlphaSelection() {
    auto *alpha = window_->findChild<QCheckBox *>("alphaWorkflowCheck");
    auto *transport = window_->findChild<QComboBox *>("alphaTransportSelect");
    auto *codec = window_->findChild<QComboBox *>("codecSelect");
    auto *background = window_->findChild<QComboBox *>("alphaBackgroundModeSelect");
    QVERIFY(alpha && transport && codec && background);
    codec->setCurrentIndex(codec->findData("h264"));
    alpha->setChecked(true);
    auto config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(config.enableAlpha && !config.packedAlpha);
    transport->setCurrentIndex(transport->findData("browser"));
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(config.packedAlpha && !config.enableAlpha);
    QVERIFY(!background->isEnabled());
    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, false);
    QVERIFY(!transport->isEnabled());
    versus::ui::MainWindowTestAccess::setConfigControlsEnabled(*window_, true);
    codec->setCurrentIndex(codec->findData("vp9"));
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(!config.packedAlpha && !config.enableAlpha);
    QVERIFY(!alpha->isEnabled());
    // The greyed-out checkbox must say which setting unlocks it.
    QVERIFY(alpha->text().contains("requires H.264"));
    QVERIFY(alpha->toolTip().contains("Select H.264"));
    codec->setCurrentIndex(codec->findData("h264"));
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(config.packedAlpha);
    QVERIFY(alpha->isEnabled());
    QVERIFY(!alpha->text().contains("requires"));
    QVERIFY(alpha->toolTip().contains("receive no video"));

    // Browser alpha rejects custom FFmpeg options. Leftover text must stay reachable so it can
    // be cleared, even with an encoder mode that otherwise greys the field out.
    auto *encoder = window_->findChild<QComboBox *>("encoderSelect");
    auto *options = window_->findChild<QLineEdit *>("ffmpegOptionsInput");
    QVERIFY(encoder && options);
    encoder->setCurrentIndex(encoder->findData("qsv"));
    QVERIFY(!options->isEnabled());  // Nothing to clear, and new options would be rejected.
    QVERIFY(options->toolTip().contains("Browser alpha"));
    encoder->setCurrentIndex(encoder->findData("auto"));
    options->setText("-preset p4");
    alpha->setChecked(false);
    QVERIFY(!options->isEnabled());  // Ordinary H.264 with the automatic encoder never used this field.
    QVERIFY(options->toolTip().contains("Advanced FFmpeg output options"));
#ifdef _WIN32
    auto *helper = window_->findChild<QLineEdit *>("ffmpegPathInput");
    QVERIFY(helper);
    helper->setText("saved-advanced.exe");
    for (const auto *mode : {"auto", "nvenc", "ffmpeg_nvenc"}) {
        encoder->setCurrentIndex(encoder->findData(mode));
        config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
        const bool advanced = QString(mode) == "ffmpeg_nvenc";
        QCOMPARE(config.ffmpegOptions.empty(), !advanced);
        QCOMPARE(config.ffmpegPath.empty(), !advanced);
        if (QString(mode) == "nvenc")
            QVERIFY(!window_->findChild<QCheckBox *>("adaptiveBitrateCheck")->isEnabled());
    }
    helper->clear();
    encoder->setCurrentIndex(encoder->findData("auto"));
#endif
    alpha->setChecked(true);
    QVERIFY(options->isEnabled());
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QCOMPARE(QString::fromStdString(config.ffmpegOptions), QString("-preset p4"));
    options->setText("   ");
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(config.packedAlpha && config.ffmpegOptions.empty());
    options->clear();

    auto *output = window_->findChild<QComboBox *>("outputSelect");
    QVERIFY(output != nullptr);
    output->setCurrentIndex(output->findData("srt"));
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(!config.packedAlpha && !config.enableAlpha);
    QVERIFY(background->isEnabled());
    QVERIFY(!alpha->isEnabled());
    QVERIFY(alpha->toolTip().contains("VDO.Ninja output only"));

    // External outputs keep the user's VDO.Ninja choices for the return trip.
    // A hidden native mask must not discard a background selected here.
    background->setCurrentIndex(background->findData("chroma"));
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(config.alphaBackgroundMode == versus::video::AlphaBackgroundMode::Chroma);
    output->setCurrentIndex(output->findData("vdo"));
    transport->setCurrentIndex(transport->findData("native"));
    codec->setCurrentIndex(codec->findData("vp9"));
    using Mode = versus::video::AlphaBackgroundMode;
    const std::pair<const char *, Mode> modes[] = {
        {"chroma", Mode::Chroma}, {"opaque", Mode::Opaque}, {"none", Mode::None}
    };
    for (const auto &destination : {"whip", "srt", "rtmp", "rtsp", "rtsp-udp", "udp", "rist"}) {
        output->setCurrentIndex(output->findData(destination));
        QCOMPARE(output->currentData().toString(), QString::fromLatin1(destination));
        QVERIFY(background->isEnabled());
        for (const auto &[mode, expected] : modes) {
            background->setCurrentIndex(background->findData(mode));
            config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
            QVERIFY(config.codec == versus::video::VideoCodec::H264);
            QVERIFY(!config.packedAlpha && !config.enableAlpha);
            QCOMPARE(config.alphaBackgroundMode, expected);
        }
    }
    background->setCurrentIndex(background->findData("chroma"));
    output->setCurrentIndex(output->findData("vdo"));
    config = versus::ui::MainWindowTestAccess::buildEncoderConfigFromUi(*window_, 1280, 720, 60, 4000);
    QVERIFY(config.codec == versus::video::VideoCodec::VP9);
    QVERIFY(config.enableAlpha && !config.packedAlpha);
    QVERIFY(config.alphaBackgroundMode == versus::video::AlphaBackgroundMode::None);
    QVERIFY(!background->isEnabled());
    QCOMPARE(background->currentData().toString(), QString("chroma"));
}

QTEST_MAIN(TestMainWindow)
#include "test_main_window.moc"
