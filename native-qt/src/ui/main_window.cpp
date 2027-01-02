#include "versus/ui/main_window.h"

#include "versus/ui/update_checker.h"
#include "versus/diagnostics/crash_reporter.h"
#include "versus/video/ffmpeg_bundle_policy.h"
#include "versus/platform/capabilities.h"
#if defined(__APPLE__) || defined(__linux__)
#include "versus/platform/app_paths.h"
#include "versus/platform/output_profiles.h"
#endif
#ifdef __linux__
#include "versus/platform/linux_shortcuts.h"
#endif
#ifdef __APPLE__
#include "versus/platform/macos_capture.h"
#include "versus/platform/macos_audio_choices.h"
#include "versus/platform/macos_audio_input.h"
#include <QStandardItemModel>
#endif

#include <QAbstractItemView>
#include <QAccessible>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QPlainTextEdit>
#include <QSysInfo>
#include <QInputDialog>
#include <QTableWidget>
#include <QHeaderView>
#include <QColorDialog>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QCursor>
#include <QElapsedTimer>
#include <mutex>
#include <optional>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenuBar>
#include <QMetaObject>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QScopeGuard>
#include <QStandardItemModel>
#include <QToolTip>
#include <QScrollArea>
#include <QScrollBar>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QStyle>
#include <QStringList>
#include <QUrlQuery>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <exception>

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#include <tlhelp32.h>
#include "windows_thumbnail.h"
#endif

namespace versus::ui {

#ifndef APP_VERSION
#define APP_VERSION "dev"
#endif

// Dark theme colors
static const QString COLOR_BG = "#0b1016";
static const QString COLOR_INPUT = "#101b27";
static const QString COLOR_ACCENT = "#00c2ff";
static const QString COLOR_ACCENT_HOVER = "#3dd8ff";
static const QString COLOR_ACCENT_TEXT = "#06131a";
static const QString COLOR_TEXT = "#eaf4ff";
static const QString COLOR_TEXT_DIM = "#89a2ba";
static const QString COLOR_RED = "#ff4d5a";
static const QString COLOR_YELLOW = "#f0b84d";
static const QString APP_WINDOW_TITLE = "Game Capture - Powered by VDO.Ninja";
static const QString APP_BRAND = "Game Capture";
static const QString APP_TRAY_IDLE = "Game Capture - Idle";
static const QString APP_TRAY_LIVE = "Game Capture - LIVE";
static const QString APP_VERSION_TEXT = QStringLiteral(APP_VERSION);
static const QString APP_SETTINGS_ORG = "VDO.Ninja";
static const QString APP_SETTINGS_NAME = "Game Capture";
#ifdef __APPLE__
static const QString DEFAULT_MICROPHONE_LABEL = QStringLiteral("System default");
#else
static const QString DEFAULT_MICROPHONE_LABEL = QStringLiteral("Windows default");
#endif

static QString canonicalResolution(const QString &text) {
    static const QRegularExpression pattern(QStringLiteral("^\\s*([0-9]{1,4})\\s*[xX\\x{00d7}]\\s*([0-9]{1,4})\\s*$"));
    const auto match = pattern.match(text);
    if (!match.hasMatch()) return {};
    const int width = match.captured(1).toInt(), height = match.captured(2).toInt();
    if (width < 160 || width > 3840 || height < 90 || height > 2160 || width % 2 || height % 2) return {};
    return QString::number(width) + 'x' + QString::number(height);
}

// Output URLs can contain credentials too. Protect the whole profile with the
// current Windows user's key, rather than persisting just the token securely.
#if !defined(__APPLE__) && !defined(__linux__)
static QByteArray protectOutputProfiles(const QByteArray &input, bool decrypt) {
#ifdef _WIN32
    if (input.isEmpty()) return {};
    DATA_BLOB source{static_cast<DWORD>(input.size()), reinterpret_cast<BYTE *>(const_cast<char *>(input.constData()))};
    DATA_BLOB result{};
    const BOOL ok = decrypt
        ? CryptUnprotectData(&source, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)
        : CryptProtectData(&source, L"Game Capture outputs", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result);
    if (!ok) return {};
    QByteArray bytes(reinterpret_cast<const char *>(result.pbData), result.cbData);
    LocalFree(result.pbData);
    return bytes;
#else
    return {};
#endif
}
#endif

static void setFormRowVisible(QFormLayout *form, QWidget *field, bool visible) {
    if (!form || !field) return;
    for (int row = 0; row < form->rowCount(); ++row) {
        auto *item = form->itemAt(row, QFormLayout::FieldRole);
        if (!item) item = form->itemAt(row, QFormLayout::SpanningRole);
        auto *widget = item ? item->widget() : nullptr;
        if (widget && (widget == field || widget->isAncestorOf(field))) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
#if QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
            // Qt 6.4 retains stale vertical indices when skipping hidden
            // rows. Rewrap their layout items before heightForWidth uses
            // those indices with a shorter row array. Keep widgets and buddies.
            if (!visible && form->isRowVisible(row)) {
                // A spanning item is also returned for FieldRole in Qt 6.4.
                const auto fieldRole = form->itemAt(row, QFormLayout::SpanningRole)
                    ? QFormLayout::SpanningRole : QFormLayout::FieldRole;
                for (auto role : {QFormLayout::LabelRole, fieldRole}) {
                    auto *cell = form->itemAt(row, role);
                    if (!cell || !cell->widget()) continue;
                    const int index = form->indexOf(cell->widget());
                    if (index >= 0) form->setItem(row, role, form->takeAt(index));
                }
            }
#endif
            form->setRowVisible(row, visible);
#else
            // Qt 6.2 lacks setRowVisible. Compound fields use container widgets.
            widget->setVisible(visible);
            if (auto *label = form->labelForField(widget)) label->setVisible(visible);
            form->invalidate();
#endif
            return;
        }
    }
}

QString percentText(double value) {
    if (value < 0.0) {
        return QStringLiteral("-");
    }
    return QString("%1%").arg(std::clamp(value, 0.0, 100.0), 0, 'f', 0);
}

QString systemResourceColor(double cpuPercent, double memoryPercent) {
    const double highestUsage = std::max(cpuPercent, memoryPercent);
    if (highestUsage >= 90.0) {
        return COLOR_RED;
    }
    if (highestUsage >= 75.0) {
        return COLOR_YELLOW;
    }
    return COLOR_TEXT_DIM;
}

versus::video::VideoCodec codecFromUiValue(const QString &value) {
    if (value == "h265") {
        return versus::video::VideoCodec::H265;
    }
    if (value == "av1") {
        return versus::video::VideoCodec::AV1;
    }
    if (value == "vp9") {
        return versus::video::VideoCodec::VP9;
    }
    if (value == "vp8") {
        return versus::video::VideoCodec::VP8;
    }
    return versus::video::VideoCodec::H264;
}

bool codecUsesExternalFfmpeg(versus::video::VideoCodec codec) {
#ifdef __linux__
    (void)codec;
    return false; // Native libavcodec is the default; custom helpers are opt-in.
#endif
#ifdef __APPLE__
    if (codec == versus::video::VideoCodec::H265) return false;
#endif
    return codec != versus::video::VideoCodec::H264;
}

bool codecSupportsAlphaWorkflow(versus::video::VideoCodec codec) {
#ifdef __APPLE__
    return codec == versus::video::VideoCodec::H264 || codec == versus::video::VideoCodec::VP9;
#else
    return codec == versus::video::VideoCodec::H264 ||
           codec == versus::video::VideoCodec::AV1 ||
           codec == versus::video::VideoCodec::VP9;
#endif
}

QString codecTooltipFor(versus::video::VideoCodec codec) {
    if (codec == versus::video::VideoCodec::H265) {
#ifdef __APPLE__
        return "H.265 uses Apple VideoToolbox hardware and requires a viewer with HEVC support. "
               "x264 supports H.264 only. Auto mode may fall back to H.264 if the encoder cannot start; "
               "an explicit VideoToolbox selection does not change encoder category.";
#else
        return "H.265 is experimental and may not decode in Chromium-based viewers. Game Capture will fall back to "
               "H.264 if startup or encode stability fails.";
#endif
    }
    if (codec == versus::video::VideoCodec::AV1) {
#ifdef __APPLE__
        return "AV1 uses the bundled libaom software encoder and requires an AV1-capable viewer. "
               "It is experimental and CPU intensive; lower resolution or FPS if playback cannot keep up. "
               "Select Software or Auto. Paired alpha uses H.264 or VP9 instead.";
#else
        return "AV1 publish is experimental. Game Capture will try the selected encoder preference and fall back to "
               "H.264 if startup or encode stability fails. Alpha-preserving AV1 paths vary by viewer; the current "
               "OBS VDO.Ninja transparency workflow uses VP9 instead.";
#endif
    }
    if (codec == versus::video::VideoCodec::VP9) {
        return "VP9 publish is experimental and software-heavy. Game Capture will fall back to H.264 if startup or "
               "encode stability fails. Transparency in OBS requires the VDO.Ninja OBS plugin native receiver; "
               "browser viewers stay standard color video.";
    }
    if (codec == versus::video::VideoCodec::H264) {
        return "H.264 supports hardware encoding. With alpha workflow enabled, Game Capture sends H.264 color plus a "
               "separate CPU-encoded VP9 alpha mask for the OBS native receiver. With Alpha Playback set to Browser, "
               "color and transparency travel side by side in one H.264 stream instead.";
    }
    return QString();
}

// Shared by the Alpha checkbox and the Alpha Playback selector so both describe browser alpha identically.
const char *const kBrowserAlphaTooltip =
    "Browser alpha packs color and transparency into one H.264 frame. Requires an updated VDO.Ninja viewer; "
    "viewers without packed-alpha support receive no video. Up to 1920x1080 at 60 fps; stop streaming before "
    "changing modes.";

const char *const kFfmpegOptionsTooltip =
    "Advanced FFmpeg output options are preserved where safe. During dual-track transparency, Game Capture "
    "enforces the VP9 codec, zero encoder lag, and an all-keyframe GOP; conflicting options are ignored and logged.";

QString alphaWorkflowTextFor(versus::video::VideoCodec codec) {
    if (codec == versus::video::VideoCodec::H264) {
        return "Enable OBS alpha workflow (H.264 + VP9 mask)";
    }
    if (codec == versus::video::VideoCodec::VP9) {
        return "Enable OBS alpha workflow (preview)";
    }
    if (codec == versus::video::VideoCodec::AV1) {
        return "Enable alpha-preserving encode (experimental)";
    }
    return "Enable alpha workflow (experimental)";
}

QString alphaWorkflowTooltipFor(versus::video::VideoCodec codec) {
    if (codec == versus::video::VideoCodec::H264) {
        return "Requires the VDO.Ninja OBS plugin with Native Receiver enabled. Color uses the selected H.264 encoder "
               "and transparency uses a separate CPU-encoded VP9 alpha mask, so bundled FFmpeg/libvpx is still required.";
    }
    if (codec == versus::video::VideoCodec::VP9) {
        return "Requires the VDO.Ninja OBS plugin with Native Receiver enabled. Browser Sources and normal browser "
               "viewers do not composite this alpha track. VP9 alpha uses software libvpx in realtime mode with the "
               "fastest cpu-used setting; lower resolution/FPS if CPU load is high.";
    }
    if (codec == versus::video::VideoCodec::AV1) {
        return "AV1 alpha is experimental and viewer support varies. For the current OBS VDO.Ninja transparency "
               "workflow, use VP9 with alpha enabled.";
    }
    return "Alpha workflow is only available with codecs that preserve alpha data.";
}

versus::video::AlphaBackgroundMode alphaBackgroundModeFromUiValue(const QString &value) {
    if (value == "chroma") {
        return versus::video::AlphaBackgroundMode::Chroma;
    }
    if (value == "opaque") {
        return versus::video::AlphaBackgroundMode::Opaque;
    }
    return versus::video::AlphaBackgroundMode::None;
}

QString colorToHex(const QColor &color) {
    return color.isValid()
        ? color.name(QColor::HexRgb).toUpper()
        : QStringLiteral("#00FF00");
}

double relativeLuminance(const QColor &color) {
    const auto linearChannel = [](double channel) {
        return channel <= 0.04045
            ? channel / 12.92
            : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linearChannel(color.redF()) +
           0.7152 * linearChannel(color.greenF()) +
           0.0722 * linearChannel(color.blueF());
}

double contrastRatio(const QColor &first, const QColor &second) {
    const double firstLuminance = relativeLuminance(first);
    const double secondLuminance = relativeLuminance(second);
    const double lighter = std::max(firstLuminance, secondLuminance);
    const double darker = std::min(firstLuminance, secondLuminance);
    return (lighter + 0.05) / (darker + 0.05);
}

QString readableTextColor(const QColor &background) {
    const QColor darkText(COLOR_ACCENT_TEXT);
    const QColor lightText(COLOR_TEXT);
    return contrastRatio(background, darkText) >= contrastRatio(background, lightText)
        ? COLOR_ACCENT_TEXT
        : COLOR_TEXT;
}

versus::webrtc::IceMode MainWindow::iceModeFromUiValue(const QString &value) {
    if (value == "all") {
        return versus::webrtc::IceMode::All;
    }
    if (value == "host-only") {
        return versus::webrtc::IceMode::HostOnly;
    }
    if (value == "relay") {
        return versus::webrtc::IceMode::Relay;
    }
    if (value == "stun-only") {
        return versus::webrtc::IceMode::StunOnly;
    }
    return versus::webrtc::IceMode::All;
}

versus::app::AudioSourceMode audioSourceModeFromUiValue(const QString &value) {
    if (value == "default-output") {
        return versus::app::AudioSourceMode::DefaultOutput;
    }
    if (value == "communications-output") {
        return versus::app::AudioSourceMode::CommunicationsOutput;
    }
    if (value == "default-microphone") {
        return versus::app::AudioSourceMode::DefaultMicrophone;
    }
    if (value == "none") {
        return versus::app::AudioSourceMode::None;
    }
    return versus::app::AudioSourceMode::SelectedWindow;
}

versus::app::VideoSourceMode videoSourceModeFromUiValue(const QString &value) {
    if (value == "camera") {
        return versus::app::VideoSourceMode::Camera;
    }
#ifdef __APPLE__
    if (value == "syphon") return versus::app::VideoSourceMode::Syphon;
#endif
    if (value == "spout") {
        return versus::app::VideoSourceMode::Spout;
    }
    return versus::app::VideoSourceMode::Window;
}

QSettings makeUiSettings() {
    // The organization/application-only overload always uses NativeFormat.
    // Explicitly honor the default so UI gates can use isolated INI files.
    return QSettings(QSettings::defaultFormat(), QSettings::UserScope,
                     APP_SETTINGS_ORG, APP_SETTINGS_NAME);
}

class ComboWheelGuard final : public QObject {
  public:
    explicit ComboWheelGuard(QObject *parent) : QObject(parent) {}

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() != QEvent::Wheel) {
            return QObject::eventFilter(watched, event);
        }

        auto *combo = qobject_cast<QComboBox *>(watched);
        if (!combo) {
            return QObject::eventFilter(watched, event);
        }

        if (combo->view() && combo->view()->isVisible()) {
            return QObject::eventFilter(watched, event);
        }

        event->ignore();
        return true;
    }
};

class SpinWheelGuard final : public QObject {
  public:
    explicit SpinWheelGuard(QObject *parent) : QObject(parent) {}

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() != QEvent::Wheel) {
            return QObject::eventFilter(watched, event);
        }

        auto *spin = qobject_cast<QSpinBox *>(watched);
        if (!spin || spin->hasFocus()) {
            return QObject::eventFilter(watched, event);
        }

        event->ignore();
        return true;
    }
};

void restoreComboByData(QComboBox *combo, const QVariant &data) {
    if (!combo || !data.isValid()) {
        return;
    }
    const int index = combo->findData(data);
    if (index >= 0) {
        combo->setCurrentIndex(index);
    }
}

void installComboWheelGuard(QComboBox *combo) {
    if (!combo) {
        return;
    }
    combo->setFocusPolicy(Qt::StrongFocus);
    combo->installEventFilter(new ComboWheelGuard(combo));
#ifdef __APPLE__
    // Every app dropdown needs stable accessible rows: Qt's generic cell
    // selection action can crash during repeated selection after relaunch.
    platform::configureMacComboChoices(combo);
#endif
}

void installSpinWheelGuard(QSpinBox *spin) {
    if (!spin) {
        return;
    }
    spin->setFocusPolicy(Qt::StrongFocus);
    spin->installEventFilter(new SpinWheelGuard(spin));
}

void setSensitiveFieldVisible(QLineEdit *input, QPushButton *toggle, bool visible, const QString &label) {
    if (!input || !toggle) {
        return;
    }

    input->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
    toggle->setText(visible ? "Hide" : "Show");
    toggle->setToolTip(QString("%1 %2").arg(visible ? "Hide" : "Show", label));
}

void setSensitiveRevealEnabled(QLineEdit *input, QPushButton *toggle, bool enabled, const QString &label) {
    if (!input || !toggle) {
        return;
    }

    toggle->setEnabled(enabled);
    if (!enabled && toggle->isChecked()) {
        QSignalBlocker blocker(toggle);
        toggle->setChecked(false);
        setSensitiveFieldVisible(input, toggle, false, label);
    }
}

QWidget *wrapSensitiveLineEdit(QLineEdit *input,
                               QPushButton **toggleOut,
                               const QString &label,
                               QWidget *parent) {
    if (!input) {
        return nullptr;
    }

    input->setEchoMode(QLineEdit::Password);

    auto *wrapper = new QWidget(parent);
    auto *layout = new QHBoxLayout(wrapper);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(input, 1);

    auto *toggle = new QPushButton("Show", wrapper);
    toggle->setCheckable(true);
    toggle->setFixedWidth(58);
    toggle->setStyleSheet("QPushButton { padding: 6px; } QPushButton:focus { padding: 5px; }");
    toggle->setCursor(Qt::PointingHandCursor);
    toggle->setToolTip(QString("Show %1").arg(label));
    QObject::connect(toggle, &QPushButton::toggled, input, [input, toggle, label](bool checked) {
        setSensitiveFieldVisible(input, toggle, checked, label);
    });

    layout->addWidget(toggle);
    if (toggleOut) {
        *toggleOut = toggle;
    }
    return wrapper;
}

QString audioDeviceLabel(const versus::audio::AudioDeviceInfo &device) {
    QString label = QString::fromStdString(device.name.empty() ? std::string("Microphone/input device") : device.name);
    if (device.isDefault) {
        label += " (Default)";
    }
    if (device.sampleRate > 0 && device.channels > 0) {
        label += QString(" - %1 kHz, %2 ch")
            .arg(device.sampleRate / 1000.0, 0, 'f', device.sampleRate % 1000 == 0 ? 0 : 1)
            .arg(device.channels);
        if (device.bitsPerSample > 0) {
            label += QString(", %1-bit").arg(device.validBitsPerSample > 0
                ? device.validBitsPerSample
                : device.bitsPerSample);
        }
    }
    return label;
}

QIcon makeTrayLiveIcon(const QIcon &baseIcon, bool live) {
    if (baseIcon.isNull() || !live) {
        return baseIcon;
    }

    const QSize iconSize(32, 32);
    QPixmap pixmap = baseIcon.pixmap(iconSize);
    if (pixmap.isNull()) {
        return baseIcon;
    }

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const int diameter = std::max(8, iconSize.width() / 3);
    const int margin = 2;
    const QRect dotRect(iconSize.width() - diameter - margin, margin, diameter, diameter);

    painter.setPen(QPen(QColor("#ffffff"), 1));
    painter.setBrush(QColor("#ff3b30"));
    painter.drawEllipse(dotRect);
    painter.end();

    return QIcon(pixmap);
}

QIcon makeBrandTrayFallbackIcon() {
    const QSize iconSize(64, 64);
    QPixmap pixmap(iconSize);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#ff2f5d"));
    painter.drawRoundedRect(QRectF(2.0, 2.0, 60.0, 60.0), 14.0, 14.0);

    QFont markFont("Bahnschrift SemiBold", 34);
    if (!QFontDatabase().families().contains(markFont.family())) {
        markFont = QFont("Segoe UI", 32, QFont::Bold);
    }
    painter.setFont(markFont);
    painter.setPen(Qt::white);
    painter.drawText(pixmap.rect(), Qt::AlignCenter, "N");
    painter.end();

    return QIcon(pixmap);
}

QString defaultLogFolderPath() {
#if defined(__APPLE__) || defined(__linux__)
    return platform::logDirectory();
#else
    QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (localAppData.isEmpty()) {
        localAppData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    } else {
        localAppData = QDir(localAppData).filePath("GameCapture/logs");
    }
    if (localAppData.isEmpty()) {
        localAppData = QDir::currentPath();
    }
    QDir().mkpath(localAppData);
    return QDir(localAppData).absolutePath();
#endif
}

#ifdef _WIN32
struct FirewallRuleState {
    bool present = false;
    bool programMatchesCurrentExe = false;
    QString programPath;
    QString details;
};

QString normalizedAbsolutePath(const QString &path) {
    const QFileInfo info(path);
    const QString resolved = info.canonicalFilePath().isEmpty()
        ? info.absoluteFilePath()
        : info.canonicalFilePath();
    return QDir::toNativeSeparators(resolved).toLower();
}

bool currentExecutableLooksInstalled(const QString &exePath) {
    const QString normalizedExe = normalizedAbsolutePath(exePath);
    const QStringList roots = {
        qEnvironmentVariable("ProgramFiles"),
        qEnvironmentVariable("ProgramFiles(x86)")
    };

    for (const QString &root : roots) {
        if (root.isEmpty()) {
            continue;
        }
        const QString installedRoot = normalizedAbsolutePath(QDir(root).filePath("Game Capture"));
        if (!installedRoot.isEmpty() && normalizedExe.startsWith(installedRoot + "\\")) {
            return true;
        }
    }
    return false;
}

bool envFlagEnabled(const char *name) {
    const QString value = qEnvironmentVariable(name).trimmed().toLower();
    return value == "1" || value == "true" || value == "yes" || value == "on";
}

bool suppressFirewallWarningUi(const QString &exePath) {
    if (envFlagEnabled("GAME_CAPTURE_SUPPRESS_FIREWALL_WARNING")) {
        return true;
    }
    return QFileInfo(exePath).baseName().startsWith("test_", Qt::CaseInsensitive);
}

FirewallRuleState queryFirewallRuleForCurrentExe() {
    FirewallRuleState state;
    const QString currentExe = normalizedAbsolutePath(QCoreApplication::applicationFilePath());

    QProcess netsh;
    netsh.start(
        "netsh",
        QStringList{
            "advfirewall",
            "firewall",
            "show",
            "rule",
            "name=Game Capture WebRTC UDP",
            "verbose"
        });
    if (!netsh.waitForFinished(2500)) {
        netsh.kill();
        netsh.waitForFinished(500);
        state.details = "netsh timed out";
        return state;
    }

    const QString output = QString::fromLocal8Bit(netsh.readAllStandardOutput()) +
                           QString::fromLocal8Bit(netsh.readAllStandardError());
    state.details = output.trimmed();
    state.present = netsh.exitStatus() == QProcess::NormalExit && netsh.exitCode() == 0 &&
                    output.contains("Rule Name:", Qt::CaseInsensitive);

    const QStringList lines = output.split('\n');
    for (QString line : lines) {
        line = line.trimmed();
        if (!line.startsWith("Program:", Qt::CaseInsensitive)) {
            continue;
        }
        const int separator = line.indexOf(':');
        if (separator >= 0) {
            state.programPath = line.mid(separator + 1).trimmed();
            state.programMatchesCurrentExe = normalizedAbsolutePath(state.programPath) == currentExe;
        }
        break;
    }

    return state;
}
#endif

static QString normalizedGroups(const QString &input) {
    QStringList groups;
    for (const auto &part : input.split(',')) {
        const auto group = part.trimmed();
        if (!group.isEmpty()) groups.append(group);
    }
    return groups.join(',');
}

static QString passwordHint(const QString &check) {
    return check.isEmpty() ? "Password (leave blank for default, 'false' to disable)" : "Enter the room password";
}

static bool matchesInvitationPassword(const QString &password, const QString &prefix) {
    if (password.isEmpty() || password == "false" || password == "off" || password == "0") return false;
    const auto encoded = QUrl::toPercentEncoding(password, "!~*'()");
    const auto check = QCryptographicHash::hash(encoded + "vdo.ninja", QCryptographicHash::Sha256).toHex().left(6);
    return check.startsWith(prefix.toLatin1());
}

MainWindow::ParsedStreamTarget MainWindow::parseStreamTargetInput(const QString &input) {
    ParsedStreamTarget parsed;
    const QString trimmed = input.trimmed();
    if (trimmed.isEmpty()) {
        return parsed;
    }

    const bool looksLikeUrl = trimmed.startsWith("http://", Qt::CaseInsensitive) ||
                              trimmed.startsWith("https://", Qt::CaseInsensitive) ||
                              trimmed.contains("vdo.ninja/", Qt::CaseInsensitive);
    if (!looksLikeUrl) {
        parsed.streamId = trimmed;
        parsed.valid = true;
        return parsed;
    }

    parsed.isUrl = true;
    QUrl url(trimmed);
    if (!url.isValid()) {
        return parsed;
    }

    // Match the browser's URLSearchParams: raw '+' means a space, while
    // percent-encoded values must be decoded exactly once before signaling.
    QUrlQuery query(url.query(QUrl::FullyEncoded).replace('+', QStringLiteral("%20")));
    if (query.hasQueryItem("director") || query.hasQueryItem("scene")) {
        parsed.error = "This link is for the director or OBS. Paste your guest or Game Capture link.";
        return parsed;
    }
    parsed.streamId = query.queryItemValue("push", QUrl::FullyDecoded).trimmed();
    if (parsed.streamId.isEmpty()) {
        parsed.streamId = query.queryItemValue("view", QUrl::FullyDecoded).trimmed();
    }
    if (parsed.streamId.isEmpty()) {
        parsed.streamId = query.queryItemValue("streamid", QUrl::FullyDecoded).trimmed();
    }
    parsed.room = query.queryItemValue("room", QUrl::FullyDecoded).trimmed();
    if (parsed.streamId.isEmpty()) {
        if (parsed.room.isEmpty()) return parsed;
        // &novideo only controls playback in the browser. A screen share
        // invitation can include it and still publish video.
        if (query.hasQueryItem("miconly")) {
            parsed.error = "This is a voice link. Paste your game or screen link.";
            parsed.room.clear();
            return parsed;
        }
    }
    for (const auto key : {"password", "pass", "pw", "p"}) {
        parsed.password = query.queryItemValue(key, QUrl::FullyDecoded).trimmed();
        if (!parsed.password.isEmpty()) break;
    }
    if (parsed.password.isEmpty() && (query.hasQueryItem("nopassword") || query.hasQueryItem("nopass") ||
        query.hasQueryItem("nopw") || query.hasQueryItem("p0"))) parsed.password = "false";
    for (const auto key : {"hash", "crc", "check"}) {
        parsed.passwordCheck = query.queryItemValue(key, QUrl::FullyDecoded).trimmed();
        if (!parsed.passwordCheck.isEmpty()) break;
    }
    if (!parsed.passwordCheck.isEmpty()) {
        static const QRegularExpression prefix("^[a-f0-9]{1,6}$");
        if (!prefix.match(parsed.passwordCheck).hasMatch()) {
            parsed = {};
            parsed.isUrl = true;
            parsed.error = "Invalid password check. Ask your host for a new guest link.";
            return parsed;
        }
        // Only a password supplied by the invitation itself can be saved.
        if (matchesInvitationPassword(parsed.password, parsed.passwordCheck)) parsed.passwordCheck.clear();
    }
    parsed.label = query.queryItemValue("label", QUrl::FullyDecoded);
    if (parsed.label.isEmpty()) parsed.label = query.queryItemValue("l", QUrl::FullyDecoded);
    parsed.label = parsed.label.replace('_', ' ').trimmed();
    QString groups = query.queryItemValue("group", QUrl::FullyDecoded);
    if (groups.isEmpty()) groups = query.queryItemValue("groups", QUrl::FullyDecoded);
    parsed.groups = normalizedGroups(groups);
    parsed.valid = true;
    return parsed;
}

void MainWindow::syncInvitationFields() {
    const auto target = parseStreamTargetInput(streamIdInput_->text());
    // A new invitation replaces the entire destination, including omitted
    // fields. Plain IDs keep manual settings unless leaving an invitation.
    if (!target.isUrl && (invitationStreamId_.isEmpty() || invitationStreamId_ == target.streamId)) return;
    invitationStreamId_ = target.isUrl ? target.streamId : QString();
    // Browser room invites often have only &view (no ID). Allocate once on
    // import, never while building options or saving unrelated settings.
    if (target.isUrl && target.valid && invitationStreamId_.isEmpty())
        invitationStreamId_ = "GC_" + QUuid::createUuid().toString(QUuid::Id128).left(16);
    invitationPasswordCheck_ = target.passwordCheck;
    const QSignalBlocker room(roomInput_), password(passwordInput_), label(labelInput_), groups(groupsInput_);
    roomInput_->setText(target.room);
    if (passwordRevealButton_) passwordRevealButton_->setChecked(false);
    passwordInput_->setText(target.password);
    passwordInput_->setPlaceholderText(passwordHint(invitationPasswordCheck_));
    labelInput_->setText(target.label);
    groupsInput_->setText(target.groups);
    syncCodecUiState();
}

void MainWindow::finishInvitation() {
    const auto target = parseStreamTargetInput(streamIdInput_->text());
    if (target.isUrl && target.valid) streamIdInput_->setText(invitationStreamId_);
}

MainWindow::MainWindow(versus::app::VersusApp *core, QWidget *parent)
    : MainWindow(core, RuntimeOptions{}, parent) {}

MainWindow::MainWindow(
    versus::app::VersusApp *core,
    const RuntimeOptions &runtimeOptions,
    QWidget *parent)
    : QMainWindow(parent)
    , core_(core)
    , runtimeOptions_(runtimeOptions) {
    setWindowTitle(APP_WINDOW_TITLE);

    setupMenuBar();
    applyDarkTheme();
    setupUI();
    if (runtimeOptions_.persistedSettingsEnabled) {
        loadPersistedSettings();
    }
    // Offscreen sessions need the same UI updates. savePersistedSettings()
    // already skips writes when persistence is disabled.
    connectSettingSignals();
    if (!platform::capabilities().canPublish() || !platform::capabilities().microphoneCapture) {
        setConfigControlsEnabled(true);
    }
    if (runtimeOptions_.systemIntegrationsEnabled) {
        setupTrayIcon();
        QTimer::singleShot(0, this, &MainWindow::showFirewallWarningIfNeeded);
#ifdef __APPLE__
        // Cocoa delivers activation again for a Dock/Finder reopen, even if
        // the process is already active. Closing to the menu bar hides the
        // QWidget, so native application activation alone cannot restore it.
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive || isVisible() || quitRequested_) {
                    return;
                }
                showNormal();
                raise();
                activateWindow();
                if (showHideAction_) showHideAction_->setText("Hide");
                spdlog::info("[UI] Restored hidden window after macOS activation");
            });
#endif
    }

#ifdef __linux__
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive)
            QTimer::singleShot(0, this, &MainWindow::finishPendingShareLinkCopy);
    });
#endif

    // Stats timer (update every second when live)
    statsTimer_ = new QTimer(this);
    statsTimer_->setInterval(1000);
    connect(statsTimer_, &QTimer::timeout, this, &MainWindow::onStatsTimer);

    // Preview timer for selected window thumbnail
    previewTimer_ = new QTimer(this);
    previewTimer_->setInterval(1500);
    connect(previewTimer_, &QTimer::timeout, this, &MainWindow::refreshSelectedWindowPreview);
    previewTimer_->start();

    stopWatchdogTimer_ = new QTimer(this);
    stopWatchdogTimer_->setSingleShot(true);
    stopWatchdogTimer_->setInterval(12000);
    connect(stopWatchdogTimer_, &QTimer::timeout, this, [this]() {
        const bool stopPending = stopFuture_.isValid() && !stopFuture_.isFinished();
        if (!stopPending) {
            return;
        }
        forceQuitEnabled_ = true;
        updateStatus("Stop is taking longer than expected. Choose Quit to force close the app.", "error");
        updateGoLiveButton();
    });

    // Initial window list
    refreshWindowList();
    refreshSelectedWindowPreview();

    if (core_) {
        core_->onRuntimeEvent([this](const std::string &message, bool fatal) {
            const QString status = QString::fromStdString(message);
            QMetaObject::invokeMethod(this, [this, status, fatal]() {
                if (status.isEmpty()) {
                    return;
                }

                const QString lower = status.toLower();
                const bool reconnectingMsg = lower.contains("attempting to reconnect") ||
                                             lower.contains("still reconnecting");
                const bool reconnectedMsg = lower.contains("reconnected to signaling server");
                const bool disconnectedMsg = lower.contains("connection dropped");
                const bool remoteHangupMsg = lower.contains("remote vdo.ninja hangup");

                QString statusClass = "ready";
                if (fatal && remoteHangupMsg) {
                    statusClass = "idle";
                } else if (fatal) {
                    statusClass = "error";
                } else if (reconnectingMsg || disconnectedMsg) {
                    statusClass = "connecting";
                } else if (isLive_) {
                    statusClass = "live";
                }
                updateStatus(status, statusClass);

                // Shell notification balloons can play a Windows sound even
                // when the app never calls a sound API. Keep capture silent.
                if (trayIcon_) trayIcon_->setToolTip(APP_BRAND + " - " + status.left(100));

                if (!fatal) {
                    return;
                }

                reconnectNoticeActive_ = false;

                if (core_ && isLive_) {
                    core_->stopLive();
                    core_->stopCapture();
                }
                isLive_ = false;
#if defined(__linux__) || defined(_WIN32)
                // Fatal cleanup clears the core's audio warnings after the
                // status update above. Refresh before stopping the stats timer.
                refreshAudioCaptureWarning();
#endif
                if (statsTimer_) {
                    statsTimer_->stop();
                }
                if (previewTimer_) {
                    previewTimer_->start();
                }

                displayedLink_.clear();
                muteBroadcastButton_->setChecked(false);
                shareLabel_->clear();
                if (copyShareLinkButton_) {
                    copyShareLinkButton_->setEnabled(false);
                }
                if (openShareLinkButton_) {
                    openShareLinkButton_->setEnabled(false);
                }
                if (statsPanel_) {
                    statsPanel_->setVisible(false);
                    statsPanel_->clear();
                }
                resetOperatorHealthUi();
                if (encoderStatusLabel_) {
                    encoderStatusLabel_->setText("Active Encoder: (not streaming)");
                    encoderStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
                }

                if (trayIcon_) {
                    updateTrayLiveIndicator(false);
                }
                if (copyShareLinkAction_) {
                    copyShareLinkAction_->setEnabled(false);
                }
                if (copyShareLinkTrayAction_) {
                    copyShareLinkTrayAction_->setEnabled(false);
                }
                if (openShareLinkAction_) {
                    openShareLinkAction_->setEnabled(false);
                }
                if (openShareLinkTrayAction_) {
                    openShareLinkTrayAction_->setEnabled(false);
                }

                if (windowListWidget_) {
                    windowListWidget_->setAutoRefreshEnabled(true);
                }
                setConfigControlsEnabled(true);
                refreshSelectedWindowPreview();
                updateGoLiveButton();
            }, Qt::QueuedConnection);
        });
    }
}

void MainWindow::showFirewallWarningIfNeeded() {
#ifndef _WIN32
    return;
#else
    const QString currentExe = QCoreApplication::applicationFilePath();
    if (suppressFirewallWarningUi(currentExe)) {
        return;
    }

    const FirewallRuleState firewall = queryFirewallRuleForCurrentExe();
    if (firewall.present && firewall.programMatchesCurrentExe) {
        return;
    }

    QSettings settings = makeUiSettings();
    const QString dismissedPath = settings.value("network/firewallWarningDismissedForPath").toString();
    if (normalizedAbsolutePath(dismissedPath) == normalizedAbsolutePath(currentExe)) {
        return;
    }

    const bool installedPath = currentExecutableLooksInstalled(currentExe);
    const QString issue = firewall.present
        ? QString("The existing Windows Firewall rule points to:\n%1").arg(firewall.programPath)
        : QString("Windows Firewall does not have the Game Capture WebRTC UDP rule.");
    const QString guidance = installedPath
        ? "Re-run the Game Capture setup installer or add an inbound UDP allow rule for this executable."
        : "Portable and ZIP copies cannot add this rule automatically. Use the Game Capture setup installer or add an inbound UDP allow rule for this executable.";

    spdlog::warn("[UI] Windows Firewall rule is missing or does not match current executable: exe='{}' rulePresent={} ruleProgram='{}'",
                 currentExe.toStdString(),
                 firewall.present,
                 firewall.programPath.toStdString());

    settings.setValue("network/firewallWarningDismissedForPath", currentExe);
    QMessageBox::warning(
        this,
        "Windows Firewall May Block Direct Connections",
        QString("%1\n\n%2\n\nWithout this rule, WebRTC may fall back to relay servers or fail to connect directly.")
            .arg(issue, guidance));
#endif
}

MainWindow::~MainWindow() {
    if (core_) {
        core_->onRuntimeEvent(nullptr);
    }
    if (!forceQuitRequested_ && startFuture_.isValid()) {
        startFuture_.waitForFinished();
    }
    if (!forceQuitRequested_ && stopFuture_.isValid()) {
        stopFuture_.waitForFinished();
    }
}

bool MainWindow::hasPendingAsyncOperation() const {
    const bool startPending = startFuture_.isValid() && !startFuture_.isFinished();
    const bool stopPending = stopFuture_.isValid() && !stopFuture_.isFinished();
    return startPending || stopPending || savingPersistedSettings_;
}

void MainWindow::maybeQuitAfterPendingOperations() {
    if (!quitRequested_ || !quitAfterPendingOps_ || hasPendingAsyncOperation()) {
        return;
    }

    quitAfterPendingOps_ = false;
    QMetaObject::invokeMethod(qApp, []() { QApplication::quit(); }, Qt::QueuedConnection);
}

void MainWindow::requestQuit() {
    quitRequested_ = true;
#ifdef _WIN32
    cancelGameWait();
#endif
#ifdef __linux__
    if (core_ && (startInProgress_ || (startFuture_.isValid() && !startFuture_.isFinished()))) {
        core_->cancelCaptureStart();
    }
#endif
    if (hasPendingAsyncOperation()) {
        if (forceQuitEnabled_ || quitAfterPendingOps_) {
            forceQuitRequested_ = true;
            qApp->setProperty("force_exit_without_shutdown", true);
            qApp->quit();
            return;
        }
        quitAfterPendingOps_ = true;
        updateStatus("Waiting for the current stream operation to finish. Choose Quit again to force close.", "connecting");
        return;
    }

    quitAfterPendingOps_ = false;
    qApp->quit();
}

void MainWindow::requestStop() {
#ifdef _WIN32
    if (gameWait_) { cancelGameWait(); return; }
#endif
    if (!core_) {
        return;
    }

    const bool startPending = startFuture_.isValid() && !startFuture_.isFinished();
    if (startInProgress_ || startPending) {
        stopAfterPendingStart_ = true;
#ifdef __linux__
        core_->cancelCaptureStart();
#endif
        updateStatus("Stop requested; waiting for startup to finish...", "connecting");
        return;
    }

    const bool stopPending = stopFuture_.isValid() && !stopFuture_.isFinished();
#ifdef __linux__
    if (!stopPending && !stopInProgress_ && core_->hasWindowPreview()) {
        stopWindowPreview();
        return;
    }
#endif
    if (stopInProgress_ || stopPending || !isLive_) {
        return;
    }
    onGoLiveClicked();
}

#ifdef __APPLE__
void MainWindow::syncAudioSourceChoices() {
    if (!audioSourceSelect_ || !sourceModeSelect_) return;
    const bool windowSource = sourceModeSelect_->currentData().toString() == "window";
    // Keep stable rows so source changes preserve keyboard/accessibility focus.
    // Non-window sources have no selected application identity for process audio.
    auto *model = qobject_cast<QStandardItemModel *>(audioSourceSelect_->model());
    const int appAudioIndex = audioSourceSelect_->findData("selected-window");
    if (model && appAudioIndex >= 0) {
        if (auto *item = model->item(appAudioIndex)) item->setEnabled(windowSource);
    }
    audioSourceSelect_->setToolTip(windowSource
        ? "Selected app audio includes its child processes and other windows. System audio shares audio from all apps."
        : "Choose system audio, a microphone/input, or no audio. Selected app audio requires Window capture.");
}
#endif

void MainWindow::loadPersistedSettings() {
    if (!runtimeOptions_.persistedSettingsEnabled) {
        return;
    }

    loadingPersistedSettings_ = true;

    QSettings settings = makeUiSettings();
#ifdef _WIN32
    if (auto *previews = windowListWidget_->previewsCheck(); previews->isEnabled()) {
        previews->setChecked(settings.value("capture/windowPreviews", true).toBool());
    }
#endif
    preferredWindowAudioSource_ =
        settings.value("audio/windowSource", "selected-window").toString();
    const QByteArray geometry = settings.value("window/geometry").toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }

    if (streamIdInput_) {
        streamIdInput_->setText(settings.value("stream/target").toString());
    }
    if (roomInput_) {
        roomInput_->setText(settings.value("stream/room").toString());
    }
    if (passwordInput_) {
        passwordInput_->setText(settings.value("stream/password").toString());
    }
    if (labelInput_) {
        labelInput_->setText(settings.value("stream/label").toString());
    }
    groupsInput_->setText(settings.value("stream/groups").toString());
    invitationStreamId_ = settings.value("stream/invitationId").toString();
    invitationPasswordCheck_ = settings.value("stream/invitationPasswordCheck").toString();
    passwordInput_->setPlaceholderText(passwordHint(invitationPasswordCheck_));
    if (advancedToggle_) {
        advancedToggle_->setChecked(settings.value("ui/advancedVisible", false).toBool());
    }
    if (customBitrateSpin_) {
        customBitrateSpin_->setValue(settings.value("video/customBitrateKbps", versus::defaults::VideoBitrateKbps).toInt());
    }
    if (viewerLimitSpin_) {
        viewerLimitSpin_->setValue(settings.value("stream/maxViewers", 10).toInt());
    }
    roomModeLqPreference_ =
        settings.value("stream/roomModeLqEnabled", true).toBool();
    freshFramesCheck_->setChecked(settings.value("stream/freshFrames", false).toBool());
    protectAudioCheck_->setChecked(settings.value("stream/protectAudio", false).toBool());
    adaptiveBitrateCheck_->setChecked(settings.value("stream/adaptiveBitrate", false).toBool());
    viewerFallbackCheck_->setChecked(settings.value("stream/viewerFallback", false).toBool());
    videoFecCheck_->setChecked(settings.value("stream/videoFec", false).toBool());
    videoPacingCheck_->setChecked(settings.value("stream/videoPacing", false).toBool());
    if (remoteControlTokenInput_) {
        remoteControlTokenInput_->setText(settings.value("control/token").toString());
    }
    if (ffmpegPathInput_) {
        ffmpegPathInput_->setText(settings.value("video/ffmpegPath").toString());
    }
    if (ffmpegOptionsInput_) {
        ffmpegOptionsInput_->setText(settings.value("video/ffmpegOptions").toString());
    }
    if (includeMicrophoneCheck_) {
        includeMicrophoneCheck_->setChecked(settings.value("audio/includeMicrophone", false).toBool());
    }
    if (primaryAudioGainSpin_) {
        primaryAudioGainSpin_->setValue(settings.value("audio/primaryGainPercent", 100).toInt());
    }
    if (microphoneAudioGainSpin_) {
        microphoneAudioGainSpin_->setValue(settings.value("audio/microphoneGainPercent", 100).toInt());
    }
    if (audioLimiterCheck_) {
        audioLimiterCheck_->setChecked(settings.value("audio/limiterEnabled", true).toBool());
    }
    if (audioBitrateSpin_) {
        bool valid = false;
        const int bitrate = settings.value("audio/bitrateKbps", versus::defaults::AudioBitrateKbps).toInt(&valid);
        audioBitrateSpin_->setValue(valid && bitrate >= 6 && bitrate <= 510 ? bitrate : versus::defaults::AudioBitrateKbps);
    }
    inputRoutes_ = settings.value("audio/inputRoutes").toMap();
    restoreComboByData(audioChannelsSelect_, settings.value("audio/channels", 2));
    restoreComboByData(audioCodecSelect_, settings.value("audio/codec", "opus"));
    if (audioRedCheck_) audioRedCheck_->setChecked(settings.value("audio/red", true).toBool());
    if (audioEncodingToggle_) audioEncodingToggle_->setChecked(false);
    updateAudioEncodingControls();

    const auto savedResolution = canonicalResolution(settings.value("video/resolution", "1280x720").toString());
    restoreComboByData(resolutionSelect_, savedResolution.isEmpty() ? QString("1280x720") : savedResolution);
    if (resolutionSelect_)
        resolutionSelect_->setEditText(savedResolution.isEmpty() ? QString("1280x720") : savedResolution);
    restoreComboByData(fpsSelect_, settings.value("video/fps", versus::defaults::VideoFps));
    restoreComboByData(
        cameraResolutionSelect_,
        settings.value("camera/resolution", "1920x1080"));
    restoreComboByData(cameraFpsSelect_, settings.value("camera/fps", 30));
    restoreComboByData(bitrateSelect_, settings.value("video/bitratePresetKbps", versus::defaults::VideoBitrateKbps));
    const bool hasStoredIceMode = settings.contains("network/iceMode");
    const QString storedIceMode = settings.value("network/iceMode", "all").toString();
    restoreComboByData(iceModeSelect_, storedIceMode);
    const QString storedIceModeStatus = !hasStoredIceMode
        ? QString("missing")
        : ((iceModeSelect_ && iceModeSelect_->findData(storedIceMode) >= 0)
            ? storedIceMode
            : QString("invalid"));
    spdlog::info(
        "[UI] ICE setting loaded source={} active={}",
        storedIceModeStatus.toStdString(),
        iceModeSelect_ ? iceModeSelect_->currentData().toString().toStdString() : "all");
    restoreComboByData(encoderSelect_, settings.value("video/encoderMode", "auto"));
    restoreComboByData(codecSelect_, settings.value("video/codec", "h264"));
    preferredSpoutSender_ = settings.value("video/spoutSender").toString();
    if (preferredSpoutSender_.trimmed().isEmpty() || preferredSpoutSender_.contains(QChar::Null) ||
        preferredSpoutSender_.toUtf8().size() > 255)
        preferredSpoutSender_.clear();
    restoreSpoutSelection_ = !preferredSpoutSender_.isEmpty();
    restoreComboByData(sourceModeSelect_, settings.value("video/sourceMode", "window"));
#ifdef __APPLE__
    restoreComboByData(syphonAlphaSelect_, settings.value("syphon/alpha", "straight"));
#endif
    restoreComboByData(audioSourceSelect_, settings.value("audio/source", "selected-window"));
#ifdef __linux__
    refreshCommunicationsOutputs(settings.value("audio/communicationsOutputDeviceId", "").toString());
#endif
    if (sourceModeSelect_ && audioSourceSelect_) {
        const QString sourceMode = sourceModeSelect_->currentData().toString();
        const QString audioMode = audioSourceSelect_->currentData().toString();
        if ((sourceMode == "spout"
#ifdef __APPLE__
             || sourceMode == "syphon"
#endif
            ) && audioMode == "selected-window") {
            restoreComboByData(audioSourceSelect_, QString("none"));
        } else if (sourceMode == "camera" && audioMode == "selected-window") {
            restoreComboByData(audioSourceSelect_, QString("none"));
        }
        previousSourceMode_ = sourceMode;
        if (sourceMode == "window") {
            preferredWindowAudioSource_ =
                audioSourceSelect_->currentData().toString();
        }
    }
#ifdef _WIN32
    // Preserve an older mic-only configuration, but show its real source.
    if (includeMicrophoneCheck_->isChecked() && audioSourceSelect_->currentData() == "none") {
        restoreComboByData(audioSourceSelect_, QString("default-microphone"));
    }
    pendingChunkcastMicGainMigration_ = settings.value("audio/source") == "default-microphone" &&
        !settings.value("audio/chunkcastMicGain", false).toBool();
#endif
    const bool microphoneSelected = includeMicrophoneCheck_->isChecked() || audioSourceSelect_->currentData().toString() == "default-microphone";
    refreshMicrophoneDevices(microphoneSelected ? settings.value("audio/microphoneDeviceId", "").toString() : QString("none"));
#ifdef _WIN32
    // Legacy primary-mic profiles can have the old additional-mic flag off.
    includeMicrophoneCheck_->setChecked(microphoneDeviceSelect_->currentData() != "none");
#endif
    microphoneMuteButton_->setChecked(settings.value("audio/microphoneMuted", false).toBool());
    microphoneMuteButton_->setEnabled(microphoneDeviceSelect_->currentData().toString() != "none");

    if (remoteControlCheck_) {
        remoteControlCheck_->setChecked(settings.value("control/enabled", false).toBool());
    }
    if (alphaWorkflowCheck_) {
        alphaWorkflowCheck_->setChecked(settings.value("video/alphaWorkflow", false).toBool());
    }
    spoutPremultipliedCheck_->setChecked(settings.value("video/spoutPremultiplied", false).toBool());
    if (alphaTransportSelect_) {
        restoreComboByData(alphaTransportSelect_, settings.value("video/alphaTransport", "native"));
    }
    if (alphaBackgroundModeSelect_) {
        restoreComboByData(alphaBackgroundModeSelect_, settings.value("video/alphaBackgroundMode", "none"));
    }
    alphaBackgroundColor_ = QColor(settings.value("video/alphaBackgroundColor", "#00FF00").toString());
    if (!alphaBackgroundColor_.isValid()) {
        alphaBackgroundColor_ = QColor(0, 255, 0);
    }
    updateAlphaBackgroundColorButton();

    minimizeToTrayOnClose_ = settings.value("ui/minimizeToTrayOnClose", true).toBool();
    if (minimizeToTrayOnCloseAction_) {
        minimizeToTrayOnCloseAction_->setChecked(minimizeToTrayOnClose_);
    }

    onBitratePresetChanged(bitrateSelect_ ? bitrateSelect_->currentIndex() : 0);
    outputProfiles_.clear();
#if defined(__APPLE__) || defined(__linux__)
    const auto storedProfiles = platform::loadOutputProfiles(
        QByteArray::fromBase64(settings.value("output/profilesEncrypted").toByteArray()));
    outputProfilesReadable_ = storedProfiles.ok();
    lastSavedOutputProfiles_ = storedProfiles.value;
#ifdef __linux__
    outputProfileStatus_->setText(storedProfiles.error);
    setFormRowVisible(advancedForm_, outputProfileStatus_, !storedProfiles.ok());
#endif
    if (!storedProfiles.ok()) {
        spdlog::warn("[UI] {}", storedProfiles.error.toStdString());
        QTimer::singleShot(0, this, [this, message = storedProfiles.error] { updateStatus(message, "error"); });
    }
    const auto profiles = QJsonDocument::fromJson(storedProfiles.value).object();
#else
    const auto profiles = QJsonDocument::fromJson(protectOutputProfiles(
        QByteArray::fromBase64(settings.value("output/profilesEncrypted").toByteArray()), true)).object();
#endif
    for (const auto &name : {QString("whip"), QString("srt"), QString("rtmp"), QString("rtsp"), QString("rtsp-udp"), QString("udp"), QString("rist")}) {
        const auto stored = profiles.value(name).toObject();
        output::Config config; config.protocol = output::parseProtocol(name.toStdString());
        config.url = stored.value("url").toString().toStdString();
        config.bearerToken = stored.value("token").toString().toStdString();
        config.streamKey = stored.value("key").toString().toStdString();
        config.streamId = stored.value("streamId").toString().toStdString();
        config.passphrase = stored.value("passphrase").toString().toStdString();
        config.latencyMs = stored.value("latencyMs").toInt(200);
        config.aacBitrateKbps = stored.value("aacBitrateKbps").toInt(versus::defaults::AudioBitrateKbps);
        outputProfiles_.insert(name, config);
    }
    previousOutput_ = "vdo";
    audioOnlyCheck_->setChecked(settings.value("output/chunkcastAudioOnly", false).toBool());
    chunkcastRecoveryCheck_->setChecked(settings.value("output/chunkcastExtendedRecovery", false).toBool());
    chunkcastFreshFramesCheck_->setChecked(settings.value("output/chunkcastFreshFrames", false).toBool());
    { QSignalBlocker block(outputSelect_); restoreComboByData(outputSelect_, settings.value("output/protocol", "vdo")); }
    switchOutputProtocol();
    syncInvitationFields();
    finishInvitation();
    syncCodecUiState();
#ifdef __linux__
    globalShortcutsCheck_->setChecked(runtimeOptions_.systemIntegrationsEnabled && settings.value("shortcuts/enabled", false).toBool());
    showCursorCheck_->setChecked(settings.value("capture/showCursor", false).toBool());
    rememberSourceCheck_->setChecked(settings.value("capture/rememberSource", false).toBool());
    for (int i = 0; i < 4; ++i) cropMargins_[i]->setValue(settings.value(QString("capture/crop%1").arg(i), 0).toInt());
#endif
    loadingPersistedSettings_ = false;
    resetOperatorHealthUi();
}

void MainWindow::savePersistedSettings() {
    if (!runtimeOptions_.persistedSettingsEnabled || loadingPersistedSettings_ || switchingOutput_) {
        return;
    }

    // Secret Service may dispatch UI events while its synchronous operation
    // runs. A nested first save must not create a second item or overwrite a
    // newer reference with the outer call's older snapshot.
    if (savingPersistedSettings_) { saveAgain_ = true; return; }
    savingPersistedSettings_ = true;
    const auto finishSave = qScopeGuard([this] {
        savingPersistedSettings_ = false;
        if (std::exchange(saveAgain_, false))
            QTimer::singleShot(0, this, &MainWindow::savePersistedSettings);
        if (quitRequested_) QTimer::singleShot(0, this, &MainWindow::maybeQuitAfterPendingOperations);
    });
    QSettings settings = makeUiSettings();
#ifdef _WIN32
    // The command-line override only applies to this launch.
    if (auto *previews = windowListWidget_->previewsCheck(); previews->isEnabled()) {
        settings.setValue("capture/windowPreviews", previews->isChecked());
    }
#endif
#ifdef __linux__
    settings.setValue("shortcuts/enabled", globalShortcutsCheck_->isChecked());
    settings.setValue("capture/showCursor", showCursorCheck_->isChecked());
    settings.setValue("capture/rememberSource", rememberSourceCheck_->isChecked());
    if (!rememberSourceCheck_->isChecked()) settings.remove("capture/portalRestore");
    for (int i = 0; i < 4; ++i) settings.setValue(QString("capture/crop%1").arg(i), cropMargins_[i]->value());
#endif
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("stream/target", invitationStreamId_.isEmpty()
        ? parseStreamTargetInput(streamIdInput_->text()).streamId : invitationStreamId_);
    settings.setValue("stream/invitationId", invitationStreamId_);
    settings.setValue("stream/invitationPasswordCheck", invitationPasswordCheck_);
    settings.setValue("stream/groups", groupsInput_->text());
    settings.setValue("stream/room", roomInput_ ? roomInput_->text().trimmed() : QString());
    // A host who shared only a password check did not include the password
    // in the invitation. Keep the guest's answer for this session only.
    settings.setValue("stream/password", invitationPasswordCheck_.isEmpty() ? passwordInput_->text() : QString());
    settings.setValue("stream/label", labelInput_ ? labelInput_->text() : QString());
    settings.setValue("stream/maxViewers", viewerLimitSpin_ ? viewerLimitSpin_->value() : 10);
    settings.setValue("stream/roomModeLqEnabled", roomModeLqPreference_);
    settings.setValue("stream/freshFrames", freshFramesCheck_->isChecked());
    settings.setValue("stream/protectAudio", protectAudioCheck_->isChecked());
    settings.setValue("stream/adaptiveBitrate", adaptiveBitrateCheck_->isChecked());
    settings.setValue("stream/viewerFallback", viewerFallbackCheck_->isChecked());
    settings.setValue("stream/videoFec", videoFecCheck_->isChecked());
    settings.setValue("stream/videoPacing", videoPacingCheck_->isChecked());
    settings.setValue("ui/advancedVisible", advancedToggle_ ? advancedToggle_->isChecked() : false);
    settings.setValue("ui/minimizeToTrayOnClose", minimizeToTrayOnClose_);
    const auto resolution = canonicalResolution(resolutionSelect_ ? resolutionSelect_->currentText() : QString("1280x720"));
    // Do not replace the last valid setting while a custom value is incomplete.
    if (!resolution.isEmpty()) settings.setValue("video/resolution", resolution);
    settings.setValue("video/fps", fpsSelect_ ? fpsSelect_->currentData().toInt() : versus::defaults::VideoFps);
    settings.setValue("camera/resolution", cameraResolutionSelect_ ? cameraResolutionSelect_->currentData().toString() : QString("1920x1080"));
    settings.setValue("camera/fps", cameraFpsSelect_ ? cameraFpsSelect_->currentData().toInt() : 30);
    settings.setValue("video/bitratePresetKbps", bitrateSelect_ ? bitrateSelect_->currentData().toInt() : versus::defaults::VideoBitrateKbps);
    settings.setValue("video/customBitrateKbps", customBitrateSpin_ ? customBitrateSpin_->value() : versus::defaults::VideoBitrateKbps);
    settings.setValue("video/sourceMode", isLive_ && chunkcastSelected() ? publishedSourceMode_ :
        sourceModeSelect_ ? sourceModeSelect_->currentData().toString() : QString("window"));
#ifdef __APPLE__
    settings.setValue("syphon/alpha", syphonAlphaSelect_->currentData().toString());
#endif
    settings.setValue("video/encoderMode", encoderSelect_ ? encoderSelect_->currentData().toString() : QString("auto"));
    settings.setValue("video/codec", codecSelect_ ? codecSelect_->currentData().toString() : QString("h264"));
    settings.setValue("video/alphaWorkflow", alphaWorkflowCheck_ ? alphaWorkflowCheck_->isChecked() : false);
    if (!preferredSpoutSender_.isEmpty()) settings.setValue("video/spoutSender", preferredSpoutSender_);
    if (spoutPremultipliedCheck_) settings.setValue("video/spoutPremultiplied", spoutPremultipliedCheck_->isChecked());
    settings.setValue("video/alphaTransport", alphaTransportSelect_ ? alphaTransportSelect_->currentData().toString() : QString("native"));
    settings.setValue("video/alphaBackgroundMode", alphaBackgroundModeSelect_ ? alphaBackgroundModeSelect_->currentData().toString() : QString("none"));
    settings.setValue("video/alphaBackgroundColor", colorToHex(alphaBackgroundColor_));
    settings.setValue("video/ffmpegPath", ffmpegPathInput_ ? ffmpegPathInput_->text().trimmed() : QString());
    settings.setValue("video/ffmpegOptions", ffmpegOptionsInput_ ? ffmpegOptionsInput_->text() : QString());
    settings.setValue("network/iceMode", iceModeSelect_ ? iceModeSelect_->currentData().toString() : QString("all"));
    settings.setValue("audio/source", audioSourceSelect_ ? audioSourceSelect_->currentData().toString() : QString("selected-window"));
    settings.setValue("audio/windowSource", preferredWindowAudioSource_);
#ifdef __linux__
    settings.setValue("audio/communicationsOutputDeviceId", communicationsOutputSelect_ ? communicationsOutputSelect_->currentData().toString() : QString());
#endif
    settings.setValue("audio/microphoneMuted", microphoneMuteButton_ && microphoneMuteButton_->isChecked());
    settings.setValue("audio/includeMicrophone", includeMicrophoneCheck_ ? includeMicrophoneCheck_->isChecked() : false);
    settings.setValue("audio/microphoneDeviceId", microphoneDeviceSelect_ ? microphoneDeviceSelect_->currentData().toString() : QString());
#ifdef _WIN32
    settings.setValue("audio/chunkcastMicGain", !pendingChunkcastMicGainMigration_);
#endif
    settings.setValue("audio/primaryGainPercent", primaryAudioGainSpin_ ? primaryAudioGainSpin_->value() : 100);
    settings.setValue("audio/microphoneGainPercent", microphoneAudioGainSpin_ ? microphoneAudioGainSpin_->value() : 100);
    settings.setValue("audio/limiterEnabled", audioLimiterCheck_ ? audioLimiterCheck_->isChecked() : true);
    settings.setValue("audio/bitrateKbps", audioBitrateSpin_ ? audioBitrateSpin_->value() : versus::defaults::AudioBitrateKbps);
    settings.setValue("audio/channels", audioChannelsSelect_ ? audioChannelsSelect_->currentData().toInt() : 2);
    settings.setValue("audio/inputRoutes", inputRoutes_);
    settings.setValue("audio/codec", audioCodecSelect_ ? audioCodecSelect_->currentData().toString() : "opus");
    settings.setValue("audio/red", audioRedCheck_ && audioRedCheck_->isChecked());
    settings.setValue("control/enabled", remoteControlCheck_ ? remoteControlCheck_->isChecked() : false);
    settings.setValue("control/token", remoteControlTokenInput_ ? remoteControlTokenInput_->text().trimmed() : QString());
    if (outputSelect_) {
        const auto name = outputSelect_->currentData().toString();
        if (name == "chunkcast") {
            settings.setValue("output/chunkcastAudioOnly", audioOnlyCheck_->isChecked());
            settings.setValue("output/chunkcastExtendedRecovery", chunkcastRecoveryCheck_->isChecked());
            settings.setValue("output/chunkcastFreshFrames", chunkcastFreshFramesCheck_->isChecked());
        } else if (name != "vdo") outputProfiles_.insert(name, outputConfigFromUi());
        QJsonObject profiles;
        for (auto it = outputProfiles_.cbegin(); it != outputProfiles_.cend(); ++it) {
            const auto &config = it.value();
            profiles.insert(it.key(), QJsonObject{
                {"url", QString::fromStdString(config.url)}, {"token", QString::fromStdString(config.bearerToken)},
                {"key", QString::fromStdString(config.streamKey)}, {"streamId", QString::fromStdString(config.streamId)},
                {"passphrase", QString::fromStdString(config.passphrase)}, {"latencyMs", config.latencyMs},
                {"aacBitrateKbps", config.aacBitrateKbps}});
        }
#if defined(__APPLE__) || defined(__linux__)
        if (outputProfilesReadable_) {
            const auto reference = QByteArray::fromBase64(settings.value("output/profilesEncrypted").toByteArray());
            const auto data = QJsonDocument(profiles).toJson(QJsonDocument::Compact);
            const bool hasDestination = std::any_of(outputProfiles_.cbegin(), outputProfiles_.cend(), [](const auto &profile) {
                return !profile.url.empty() || !profile.bearerToken.empty() || !profile.streamKey.empty() ||
                    !profile.passphrase.empty() || !profile.streamId.empty();
            });
            // Normal window/VDO use needs no secret-store item. Avoid repeated
            // secret-store writes when unrelated UI settings are saved.
            if ((hasDestination || !reference.isEmpty()) && data != lastSavedOutputProfiles_) {
                const auto saved = platform::saveOutputProfiles(data, reference);
                if (saved.ok()) {
                    settings.setValue("output/profilesEncrypted", saved.value.toBase64());
                    lastSavedOutputProfiles_ = data;
                    settings.setValue("output/protocol", name);
                } else {
#ifdef __linux__
                    // Do not retry a failed autosave on every keystroke. The
                    // session may still publish; restart after repairing storage.
                    outputProfilesReadable_ = false;
                    outputProfileStatus_->setText(saved.error);
                    setFormRowVisible(advancedForm_, outputProfileStatus_, true);
#endif
                    spdlog::warn("[UI] {}", saved.error.toStdString());
                    updateStatus(saved.error, "error");
                }
            } else {
                settings.setValue("output/protocol", name);
            }
        }
#else
        const auto encrypted = protectOutputProfiles(QJsonDocument(profiles).toJson(QJsonDocument::Compact), false);
        if (!encrypted.isEmpty()) {
            settings.setValue("output/profilesEncrypted", encrypted.toBase64());
            settings.setValue("output/protocol", name);
        }
#endif
    }
    settings.sync();
}

bool MainWindow::resetPersistedSettingsToDefaults() {
    if (!runtimeOptions_.persistedSettingsEnabled ||
        !configControlsEnabled_ ||
        isLive_ ||
        startInProgress_ ||
        stopInProgress_) {
        return false;
    }

    QSettings settings = makeUiSettings();
#if defined(__APPLE__) || defined(__linux__)
    const auto deleted = platform::deleteOutputProfiles(
        QByteArray::fromBase64(settings.value("output/profilesEncrypted").toByteArray()));
    if (!deleted.ok()) {
#ifdef __linux__
        outputProfileStatus_->setText(deleted.error);
        setFormRowVisible(advancedForm_, outputProfileStatus_, true);
#endif
        spdlog::warn("[UI] {}", deleted.error.toStdString());
        return false;
    }
#endif
    settings.clear();
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        return false;
    }

    loadPersistedSettings();
    selectedWindowId_.clear();
#ifdef _WIN32
    followGameSelect_->setCurrentIndex(0);
#endif
    if (windowListWidget_) {
        windowListWidget_->clearSelection();
        windowListWidget_->requestThumbnailRefresh();
    }
    resize(980, 720);
    refreshWindowList();
    refreshSelectedWindowPreview();
    updateGoLiveButton();
    savePersistedSettings();
    updateStatus("Settings reset to defaults. Select a source to continue.", "ready");
    return true;
}

void MainWindow::onResetToDefaults() {
    if (!runtimeOptions_.persistedSettingsEnabled) {
        QMessageBox::information(
            this,
            "Reset Unavailable",
            "Persistent settings are disabled for this session.");
        return;
    }

    const auto answer = QMessageBox::question(
        this,
        "Reset Game Capture to Defaults?",
        "This clears saved stream details, room and password values, video, audio, remote-control settings, "
        "and the saved window layout.\n\n"
#ifdef __APPLE__
        "It does not uninstall Game Capture, change macOS privacy permissions, or delete logs.",
#elif defined(__linux__)
        "Saved output destinations are removed from your desktop password store. It does not uninstall Game Capture, change system permissions, or delete logs.",
#else
        "It does not uninstall Game Capture, change Windows Firewall rules, or delete logs.",
#endif
        QMessageBox::Reset | QMessageBox::Cancel,
        QMessageBox::Cancel);
    if (answer != QMessageBox::Reset) {
        return;
    }

    if (!resetPersistedSettingsToDefaults()) {
        QMessageBox::warning(
            this,
            "Reset Failed",
            "Game Capture could not reset its saved settings. Stop streaming and try again.");
    }
}

void MainWindow::connectSettingSignals() {
    // Clear only validation feedback for the setting being edited. Capture
    // and connection failures remain visible when the user edits settings.
    auto edited = [this](QWidget *field) {
        if (invalidField_ && (!field || invalidField_ == field)) updateSourceStatus();
    };
    connect(outputSelect_, &QComboBox::currentIndexChanged, this, [edited] { edited(nullptr); });
    connect(audioOnlyCheck_, &QCheckBox::toggled, this, [edited] { edited(nullptr); });
    connect(outputUrlInput_, &QLineEdit::textChanged, this, [this, edited] { edited(outputUrlInput_); });
    connect(resolutionSelect_, &QComboBox::editTextChanged, this, [this, edited] { edited(resolutionSelect_); });
    for (auto *source : {audioSourceSelect_, microphoneDeviceSelect_}) {
        connect(source, &QComboBox::currentIndexChanged, this, [this, edited] { edited(audioSourceSelect_); });
    }

    auto saveNow = [this]() {
        savePersistedSettings();
        if (!isLive_) resetOperatorHealthUi();
    };
    connect(streamIdInput_, &QLineEdit::textChanged, this, [this, edited] { edited(streamIdInput_); });
    connect(passwordInput_, &QLineEdit::textChanged, this, [this, edited] { edited(passwordInput_); });
#ifdef __linux__
    connect(globalShortcutsCheck_, &QCheckBox::toggled, this, saveNow);
    connect(showCursorCheck_, &QCheckBox::toggled, this, saveNow);
    connect(rememberSourceCheck_, &QCheckBox::toggled, this, saveNow);
    for (auto *margin : cropMargins_) connect(margin, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);
#endif
    for (auto *field : {outputUrlInput_, outputSecretInput_, outputStreamIdInput_})
        connect(field, &QLineEdit::textChanged, this, saveNow);
    for (auto *field : {outputLatencySpin_, aacBitrateSpin_})
        connect(field, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);

    if (streamIdInput_) {
        connect(streamIdInput_, &QLineEdit::textChanged, this, [this, saveNow] {
            if (loadingPersistedSettings_) return;
            syncInvitationFields();
            saveNow();
        });
        connect(streamIdInput_, &QLineEdit::editingFinished, this, &MainWindow::finishInvitation);
    }
    connect(groupsInput_, &QLineEdit::textChanged, this, saveNow);
    if (roomInput_) {
        connect(roomInput_, &QLineEdit::textEdited, this, [this] {
            if (invitationPasswordCheck_.isEmpty()) return;
            invitationPasswordCheck_.clear();
            passwordInput_->clear();
            passwordInput_->setPlaceholderText(passwordHint({}));
        });
        connect(roomInput_, &QLineEdit::textChanged, this, saveNow);
        connect(roomInput_, &QLineEdit::textChanged, this, &MainWindow::syncCodecUiState);
    }
    if (passwordInput_) {
        connect(passwordInput_, &QLineEdit::textChanged, this, saveNow);
    }
    if (labelInput_) {
        connect(labelInput_, &QLineEdit::textChanged, this, saveNow);
    }
    if (advancedToggle_) {
        connect(advancedToggle_, &QCheckBox::toggled, this, saveNow);
    }
    if (resolutionSelect_) {
        connect(resolutionSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
        connect(resolutionSelect_, &QComboBox::editTextChanged, this, saveNow);
    }
    if (fpsSelect_) {
        connect(fpsSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (cameraResolutionSelect_) {
        connect(cameraResolutionSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (cameraFpsSelect_) {
        connect(cameraFpsSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (bitrateSelect_) {
        connect(bitrateSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (sourceModeSelect_) {
        connect(sourceModeSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (customBitrateSpin_) {
        connect(customBitrateSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);
    }
    if (viewerLimitSpin_) {
        connect(viewerLimitSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);
    }
    connect(freshFramesCheck_, &QCheckBox::toggled, this, saveNow);
    connect(protectAudioCheck_, &QCheckBox::toggled, this, saveNow);
    connect(adaptiveBitrateCheck_, &QCheckBox::toggled, this, saveNow);
    connect(viewerFallbackCheck_, &QCheckBox::toggled, this, saveNow);
    connect(videoFecCheck_, &QCheckBox::toggled, this, saveNow);
    connect(videoPacingCheck_, &QCheckBox::toggled, this, saveNow);
    connect(chunkcastRecoveryCheck_, &QCheckBox::toggled, this, saveNow);
    connect(chunkcastFreshFramesCheck_, &QCheckBox::toggled, this, saveNow);
    if (roomModeLqCheck_) {
        connect(roomModeLqCheck_, &QCheckBox::toggled, this, [this, saveNow](bool checked) {
            roomModeLqPreference_ = checked;
            saveNow();
        });
    }
    if (iceModeSelect_) {
        connect(iceModeSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (audioSourceSelect_) {
        connect(
            audioSourceSelect_,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            [this, saveNow](int) {
                if (sourceModeSelect_ &&
                    sourceModeSelect_->currentData().toString() == "window") {
                    preferredWindowAudioSource_ =
                        audioSourceSelect_->currentData().toString();
                }
                saveNow();
            });
    }
#ifdef __linux__
    connect(communicationsOutputSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
#endif
    if (includeMicrophoneCheck_) {
        connect(includeMicrophoneCheck_, &QCheckBox::toggled, this, saveNow);
    }
    if (microphoneDeviceSelect_) {
        connect(microphoneDeviceSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (primaryAudioGainSpin_) {
        connect(primaryAudioGainSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);
    }
    if (microphoneAudioGainSpin_) {
        connect(microphoneAudioGainSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);
    }
    if (audioLimiterCheck_) {
        connect(audioLimiterCheck_, &QCheckBox::toggled, this, saveNow);
    }
    if (audioBitrateSpin_) {
        connect(audioBitrateSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, saveNow);
    }
    if (audioChannelsSelect_) {
        connect(audioChannelsSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    connect(audioCodecSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    connect(audioRedCheck_, &QCheckBox::toggled, this, saveNow);
    if (remoteControlCheck_) {
        connect(remoteControlCheck_, &QCheckBox::toggled, this, saveNow);
    }
    if (remoteControlTokenInput_) {
        connect(remoteControlTokenInput_, &QLineEdit::textChanged, this, saveNow);
    }
    if (encoderSelect_) {
        connect(encoderSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (codecSelect_) {
        connect(codecSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (alphaWorkflowCheck_) {
        connect(alphaWorkflowCheck_, &QCheckBox::toggled, this, saveNow);
    }
    connect(spoutPremultipliedCheck_, &QCheckBox::toggled, this, saveNow);
    if (alphaTransportSelect_) {
        connect(alphaTransportSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (alphaBackgroundModeSelect_) {
        connect(alphaBackgroundModeSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, saveNow);
    }
    if (ffmpegPathInput_) {
        connect(ffmpegPathInput_, &QLineEdit::textChanged, this, saveNow);
    }
    if (ffmpegOptionsInput_) {
        connect(ffmpegOptionsInput_, &QLineEdit::textChanged, this, saveNow);
    }
    if (minimizeToTrayOnCloseAction_) {
        connect(minimizeToTrayOnCloseAction_, &QAction::toggled, this, saveNow);
    }
}

void MainWindow::setupMenuBar() {
    auto *fileMenu = menuBar()->addMenu("&File");
    goLiveMenuAction_ = fileMenu->addAction("Go Live");
    goLiveMenuAction_->setEnabled(false);
    connect(goLiveMenuAction_, &QAction::triggered, this, &MainWindow::onGoLiveClicked);

    copyShareLinkAction_ = fileMenu->addAction("Copy Share Link");
    copyShareLinkAction_->setEnabled(false);
    connect(copyShareLinkAction_, &QAction::triggered, this, &MainWindow::copyShareLink);

    openShareLinkAction_ = fileMenu->addAction("Open Share Link");
    openShareLinkAction_->setEnabled(false);
    connect(openShareLinkAction_, &QAction::triggered, this, [this]() {
        if (!core_) {
            return;
        }
        const QString shareLink = QString::fromStdString(core_->getShareLink());
        if (shareLink.isEmpty()) {
            return;
        }
        QDesktopServices::openUrl(QUrl(shareLink));
    });

    compareAction_ = fileMenu->addAction("&Compare stream settings...");
    compareAction_->setObjectName("compareStreamSettingsAction");
    compareAction_->setStatusTip("Test local H.264 performance at several settings without publishing.");
    connect(compareAction_, &QAction::triggered, this, [this] { togglePublishing(true, true); });
    fileMenu->addSeparator();
    resetDefaultsAction_ = fileMenu->addAction("&Reset to Defaults...");
    resetDefaultsAction_->setObjectName("resetDefaultsAction");
    resetDefaultsAction_->setEnabled(runtimeOptions_.persistedSettingsEnabled);
    resetDefaultsAction_->setStatusTip(
        runtimeOptions_.persistedSettingsEnabled
            ? QStringLiteral("Clear saved settings and restore factory defaults")
            : QStringLiteral("Persistent settings are disabled for this session"));
    connect(resetDefaultsAction_, &QAction::triggered, this, &MainWindow::onResetToDefaults);

    fileMenu->addSeparator();
    auto *quitAction = fileMenu->addAction("Quit");
    connect(quitAction, &QAction::triggered, this, [this]() {
        requestQuit();
    });

    profilesMenu_ = menuBar()->addMenu("&Profiles");
    profilesMenu_->setEnabled(runtimeOptions_.persistedSettingsEnabled);
    connect(profilesMenu_, &QMenu::aboutToShow, this, &MainWindow::rebuildProfilesMenu);

    auto *viewMenu = menuBar()->addMenu("&View");
    compactAction_ = viewMenu->addAction("Compact live view");
    viewersAction_ = viewMenu->addAction("Viewer statistics");
    compactAction_->setEnabled(false);
    viewersAction_->setEnabled(false);
    connect(compactAction_, &QAction::triggered, this, [this] { showLivePanel(false); });
    connect(viewersAction_, &QAction::triggered, this, [this] { showLivePanel(true); });
    viewMenu->addSeparator();
    auto *refreshAction = viewMenu->addAction("Refresh Windows");
    connect(refreshAction, &QAction::triggered, this, [this]() {
        onRefreshWindows();
    });

    minimizeToTrayOnCloseAction_ = viewMenu->addAction("Minimize To Tray On Close");
    minimizeToTrayOnCloseAction_->setCheckable(true);
    minimizeToTrayOnCloseAction_->setChecked(minimizeToTrayOnClose_);
    connect(minimizeToTrayOnCloseAction_, &QAction::toggled, this, [this](bool checked) {
        minimizeToTrayOnClose_ = checked;
    });

    auto *helpMenu = menuBar()->addMenu("&Help");
    auto *aboutAction = helpMenu->addAction("About Game Capture");
    connect(aboutAction, &QAction::triggered, this, [this]() {
        QMessageBox::about(
            this,
            "About Game Capture",
            QString("%1\nVersion %2\nPowered by VDO.Ninja")
                .arg(APP_BRAND, APP_VERSION_TEXT));
    });
    helpMenu->addSeparator();
    auto *reportAction = helpMenu->addAction("Support Report...");
    connect(reportAction, &QAction::triggered, this, [this] {
        QDialog dialog(this);
        dialog.setWindowTitle("Support Report");
        auto *layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel("Review before sharing. Nothing is sent automatically.", &dialog));
        auto *report = new QPlainTextEdit(supportReport(), &dialog);
        report->setReadOnly(true);
        layout->addWidget(report);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        auto *copy = buttons->addButton("Copy report", QDialogButtonBox::ActionRole);
        connect(copy, &QPushButton::clicked, &dialog, [report, copy] {
            QApplication::clipboard()->setText(report->toPlainText());
            copy->setText("Copied");
        });
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.resize(530, 390);
        dialog.exec();
    });
    auto *openLogsAction = helpMenu->addAction("Open Log Folder");
    connect(openLogsAction, &QAction::triggered, this, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(defaultLogFolderPath()));
    });
    helpMenu->addSeparator();
    auto *openVdoAction = helpMenu->addAction("Open VDO.Ninja");
    connect(openVdoAction, &QAction::triggered, this, []() {
        QDesktopServices::openUrl(QUrl("https://vdo.ninja/"));
    });
}

QString MainWindow::supportReport() const {
    // Select technical fields explicitly. Diagnostics, raw error messages and
    // logs can include room names, source titles, paths and connection URLs.
    QStringList lines{
        QString("Game Capture %1 | Qt %2").arg(APP_VERSION_TEXT, qVersion()),
        QSysInfo::prettyProductName() + " " + QSysInfo::currentCpuArchitecture(),
        QDateTime::currentDateTimeUtc().toString(Qt::ISODate),
        QString("Activity %1 | Source %2 | Output %3").arg(diagnostics::activityName(),
            sourceModeSelect_->currentData().toString(), outputSelect_->currentData().toString())
    };
#ifdef _WIN32
    lines << (windowListWidget_->previewsCheck()->isChecked() ? "Window previews on" : "Window previews off");
#endif
    if (!lastSupportError_.isEmpty()) lines << "Last error " + lastSupportError_;
    if (core_ && !startInProgress_ && !stopInProgress_) {
        const auto health = core_->getConnectionHealth();
        lines << QString("Encoder %1 | %2 | %3x%4 | %5 fps")
            .arg(encoderSelect_->currentData().toString(), QString::fromStdString(health.encoderCategory))
            .arg(health.width).arg(health.height).arg(health.frameRate, 0, 'f', 1);
        lines << QString("Peers %1 | Captured %2 | Sent %3 | Dropped %4")
            .arg(health.peerCount).arg(health.videoFramesCaptured).arg(health.videoFramesSent).arg(health.videoFramesDropped);
        lines << QString("Encode failures %1 | Timeouts %2 | Video send failures %3 | Audio send failures %4")
            .arg(health.videoEncodeFailures).arg(health.videoEncodeTimeouts)
            .arg(health.videoSendFailures).arg(health.audioSendFailures);
    }
#ifdef _WIN32
    const QDir crashes(QString::fromStdString(diagnostics::defaultCrashDirectory()));
    const auto files = crashes.entryInfoList({"crash-*.json"}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto &file : files) {
        QFile input(file.absoluteFilePath());
        if (!input.open(QIODevice::ReadOnly)) continue;
        const auto info = QJsonDocument::fromJson(input.read(65536)).object();
        if (info["schema"] != "game-capture-crash-report-v1") continue;
        lines << "" << "Last Game Capture crash " + file.lastModified().toUTC().toString(Qt::ISODate);
        for (const auto key : {"app_version", "activity", "reason", "exception_code", "access", "module", "module_offset"}) {
            const auto value = info[key].toString();
            if (QRegularExpression("^[a-zA-Z0-9._ +()-]{1,100}$").match(value).hasMatch())
                lines << QString("%1 %2").arg(key, value);
        }
        lines << (info["dump_written"].toBool() ? "Dump written" : "No dump written");
        break;
    }
#endif
    return lines.join('\n');
}

void MainWindow::applySourceAudioPreference(const QString &sourceMode) {
    if (audioSourceSelect_) {
        QString audioMode = audioSourceSelect_->currentData().toString();
        if (!loadingPersistedSettings_) {
            if (previousSourceMode_ == "window" && sourceMode != "window") {
                preferredWindowAudioSource_ = audioMode;
            } else if (previousSourceMode_ != "window" && sourceMode == "window") {
#ifdef _WIN32
                // Restoring a capture mode must never turn a disabled input back on.
                if (preferredWindowAudioSource_ == "default-microphone" &&
                    microphoneDeviceSelect_ && microphoneDeviceSelect_->currentData() == "none")
                    preferredWindowAudioSource_ = "none";
#endif
                const int preferredIndex =
                    audioSourceSelect_->findData(preferredWindowAudioSource_);
                if (preferredIndex >= 0) {
                    audioSourceSelect_->setCurrentIndex(preferredIndex);
                    audioMode = audioSourceSelect_->currentData().toString();
                }
            }
        }
        if ((sourceMode == "spout" || sourceMode == "camera"
#ifdef __APPLE__
             || sourceMode == "syphon"
#endif
            ) && audioMode == "selected-window") {
            QString replacement = "none";
#ifdef _WIN32
            if (includeMicrophoneCheck_ && includeMicrophoneCheck_->isChecked())
                replacement = "default-microphone";
#endif
            const int index = audioSourceSelect_->findData(replacement);
            if (index >= 0) audioSourceSelect_->setCurrentIndex(index);
        }
    }
    previousSourceMode_ = sourceMode;
}

void MainWindow::setupUI() {
    auto *content = new QWidget(this);
    auto *layout = new QVBoxLayout(content);
    layout->setSpacing(12);
    layout->setContentsMargins(16, 16, 16, 16);

    auto *sourceLayout = new QHBoxLayout();
    auto *sourceLabel = new QLabel("Video Source", this);
    sourceLabel->setStyleSheet(QString("color: %1; font-weight: 600;").arg(COLOR_TEXT_DIM));
    sourceModeSelect_ = new QComboBox(this);
    sourceModeSelect_->setObjectName("sourceModeSelect");
    sourceModeSelect_->setAccessibleName("Video source type");
    if (platform::capabilities().canCapture()) {
#ifdef __linux__
        sourceModeSelect_->addItem("Window / Desktop", QVariant("window"));
#else
        sourceModeSelect_->addItem("Window", QVariant("window"));
#endif
        if (platform::capabilities().cameraCapture) sourceModeSelect_->addItem("Camera / Webcam", QVariant("camera"));
        if (platform::capabilities().spoutCapture) sourceModeSelect_->addItem("Spout2 (avatar apps)", QVariant("spout"));
#ifdef __APPLE__
        sourceModeSelect_->addItem("Syphon (texture sharing)", QVariant("syphon"));
        sourceModeSelect_->setToolTip(
            "Share an app/game window, a selected camera, or a Syphon sender. Enable Syphon output in the sending app first. Camera and microphone access starts only when you go live.");
#elif defined(__linux__)
        sourceModeSelect_->setToolTip(
            "Share a window, desktop/monitor or camera. On Wayland, select the source in the desktop permission dialog. "
            "Camera and microphone access starts only when you go live.");
#else
        sourceModeSelect_->setToolTip(
            "Window captures visible app/game windows. Camera / Webcam captures a Windows video input device. "
            "Spout2 is for local avatar/alpha senders such as VTube Studio, Warudo, VSeeFace, and VNyan. "
            "Start or enable Spout output in that app first. For transparency, enable alpha and select native or browser playback. "
            "If Spout frames are black, run both apps on the same GPU.");
#endif
    } else {
        sourceModeSelect_->addItem("Capture unavailable", QVariant("window"));
        sourceModeSelect_->setEnabled(false);
        sourceModeSelect_->setToolTip(platform::capabilities().unavailableReason);
    }
    installComboWheelGuard(sourceModeSelect_);
    sourceLabel->setBuddy(sourceModeSelect_);
    connect(sourceModeSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const QString sourceMode = sourceModeSelect_
            ? sourceModeSelect_->currentData().toString()
            : QStringLiteral("window");
        updateVideoFormatControls();
#ifdef __APPLE__
        if (syphonAlphaSelect_) syphonAlphaSelect_->setVisible(sourceMode == "syphon");
        // Restore this choice before the existing window-preference lookup.
        if (sourceMode == "window") syncAudioSourceChoices();
#endif
        // Browsing sources does not change the running Chunkcast capture.
        // Keep the displayed input and its mute button live until Switch succeeds.
        if (!(isLive_ && chunkcastSelected())) applySourceAudioPreference(sourceMode);
        if (spoutPremultipliedCheck_) setFormRowVisible(advancedForm_, spoutPremultipliedCheck_,
            sourceMode == "spout" && !chunkcastSelected());
#ifdef __APPLE__
        // Keep the previous window choice until the code above has saved it.
        syncAudioSourceChoices();
#endif
        restoreSpoutSelection_ = sourceMode == "spout" && !preferredSpoutSender_.isEmpty();
        selectedWindowId_.clear();
        if (windowListWidget_) {
            windowListWidget_->clearSelection();
            windowListWidget_->requestThumbnailRefresh();
        }
        updateStatus(
#ifdef __APPLE__
            sourceMode == "syphon" ? "Select a Syphon sender" :
#endif
            sourceMode == "spout"
                ? "Select a Spout2 sender"
                : (sourceMode == "camera"
                    ? "Select a camera"
                    : "Select a window to capture"),
            "idle");
        refreshWindowList();
        refreshSelectedWindowPreview();
        updateGoLiveButton();
#ifdef __APPLE__
        syncCodecUiState();
#endif
        savePersistedSettings();
    });
    sourceLayout->addWidget(sourceLabel);
    sourceLayout->addWidget(sourceModeSelect_, 1);
    switchSourceButton_ = new QPushButton("Switch source", this);
    switchSourceButton_->setObjectName("switchSourceButton");
    switchSourceButton_->hide();
    sourceLayout->addWidget(switchSourceButton_);
    connect(switchSourceButton_, &QPushButton::clicked, this, &MainWindow::switchChunkcastSource);
#ifdef __APPLE__
    syphonAlphaSelect_ = new QComboBox(this);
    syphonAlphaSelect_->setObjectName("syphonAlphaSelect");
    syphonAlphaSelect_->setAccessibleName("Syphon input alpha");
    syphonAlphaSelect_->addItem("Straight alpha", "straight");
    syphonAlphaSelect_->addItem("Premultiplied alpha", "premultiplied");
    syphonAlphaSelect_->setToolTip("Match the sending app's alpha format. Use premultiplied if translucent edges look dark with straight alpha. This describes the input; choose the OBS alpha workflow or a background separately.");
    installComboWheelGuard(syphonAlphaSelect_);
    syphonAlphaSelect_->setVisible(false);
    connect(syphonAlphaSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (core_) core_->setSyphonPremultiplied(syphonAlphaSelect_->currentData().toString() == "premultiplied");
        savePersistedSettings();
    });
    sourceLayout->addWidget(syphonAlphaSelect_);
    auto *permissionButton = new QPushButton("Screen Recording…", this);
    permissionButton->setObjectName("screenRecordingPermissionButton");
    permissionButton->setToolTip("Allow access to app windows in macOS Privacy & Security settings.");
    connect(permissionButton, &QPushButton::clicked, this, [this] {
        if (!platform::screenCapturePermissionGranted()) {
            platform::requestScreenCapturePermission();
            if (!platform::screenCapturePermissionGranted())
                QDesktopServices::openUrl(QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"));
        }
        onRefreshWindows();
    });
    sourceLayout->addWidget(permissionButton);
#endif
    layout->addLayout(sourceLayout);

    cameraOptionsPanel_ = new QWidget(this);
    cameraOptionsPanel_->setObjectName("cameraOptionsPanel");
    auto *cameraOptionsLayout = new QHBoxLayout(cameraOptionsPanel_);
    cameraOptionsLayout->setContentsMargins(0, 0, 0, 0);
    cameraOptionsLayout->setSpacing(8);

    auto *cameraResolutionLabel = new QLabel("Camera Resolution", this);
    cameraResolutionLabel->setStyleSheet(
        QString("color: %1; font-weight: 600;").arg(COLOR_TEXT_DIM));
    cameraResolutionSelect_ = new QComboBox(this);
    cameraResolutionSelect_->setObjectName("cameraResolutionSelect");
    cameraResolutionSelect_->setAccessibleName("Camera resolution");
    cameraResolutionSelect_->addItem("1920x1080", QVariant("1920x1080"));
    cameraResolutionSelect_->addItem("1280x720", QVariant("1280x720"));
    cameraResolutionSelect_->addItem("960x540", QVariant("960x540"));
    cameraResolutionSelect_->addItem("640x480", QVariant("640x480"));
    cameraResolutionSelect_->setToolTip(
        "Requested camera capture resolution. If unavailable, Game Capture uses the closest supported mode."
#ifdef _WIN32
        " DirectShow instead uses the camera default and fits the picture to the requested size."
#endif
    );
    installComboWheelGuard(cameraResolutionSelect_);
    cameraResolutionLabel->setBuddy(cameraResolutionSelect_);

    auto *cameraFpsLabel = new QLabel("Frame Rate", this);
    cameraFpsLabel->setStyleSheet(
        QString("color: %1; font-weight: 600;").arg(COLOR_TEXT_DIM));
    cameraFpsSelect_ = new QComboBox(this);
    cameraFpsSelect_->setObjectName("cameraFpsSelect");
    cameraFpsSelect_->setAccessibleName("Camera frame rate");
    cameraFpsSelect_->addItem("60 fps", QVariant(60));
    cameraFpsSelect_->addItem("30 fps", QVariant(30));
    cameraFpsSelect_->addItem("24 fps", QVariant(24));
    cameraFpsSelect_->setCurrentIndex(1);
    cameraFpsSelect_->setToolTip(
        "Requested camera frame rate. If unavailable, Game Capture uses the closest supported rate."
#ifdef _WIN32
        " DirectShow instead uses the camera default. Slower cameras can repeat frames."
#endif
    );
    installComboWheelGuard(cameraFpsSelect_);
    cameraFpsLabel->setBuddy(cameraFpsSelect_);

    cameraOptionsLayout->addWidget(cameraResolutionLabel);
    cameraOptionsLayout->addWidget(cameraResolutionSelect_, 1);
    cameraOptionsLayout->addWidget(cameraFpsLabel);
    cameraOptionsLayout->addWidget(cameraFpsSelect_, 1);
    cameraOptionsPanel_->setVisible(false);
    layout->addWidget(cameraOptionsPanel_);

    auto *microphoneLayout = new QHBoxLayout();
    auto *microphoneLabel = new QLabel("Microphone / Input", this);
    microphoneLabel->setStyleSheet(QString("color: %1; font-weight: 600;").arg(COLOR_TEXT_DIM));
    microphoneDeviceSelect_ = new QComboBox(this);
    microphoneDeviceSelect_->setObjectName("microphoneDeviceSelect");
    microphoneDeviceSelect_->setAccessibleName("Microphone or input device");
    microphoneDeviceSelect_->setToolTip(
        "No microphone is captured by default. Select an input to add it to your audio; mute it live with the adjacent button.");
    refreshMicrophoneDevices();
    installComboWheelGuard(microphoneDeviceSelect_);
    microphoneLabel->setBuddy(microphoneDeviceSelect_);
    microphoneLayout->addWidget(microphoneLabel);
    microphoneLayout->addWidget(microphoneDeviceSelect_, 1);
    microphoneMuteButton_ = new QPushButton("Mute", this);
    microphoneMuteButton_->setObjectName("microphoneMuteButton");
    microphoneMuteButton_->setAccessibleName("Mute microphone");
    microphoneMuteButton_->setCheckable(true);
    microphoneMuteButton_->setEnabled(false);
    microphoneMuteButton_->setToolTip("Mute or unmute only the microphone while live. Game/app audio continues.");
    microphoneLayout->addWidget(microphoneMuteButton_);
    connect(microphoneMuteButton_, &QPushButton::toggled, this, [this](bool muted) {
        microphoneMuteButton_->setText(muted ? "Unmute" : "Mute");
        microphoneMuteButton_->setAccessibleName(muted ? "Unmute microphone" : "Mute microphone");
        if (core_) core_->setMicrophoneMuted(muted);
        savePersistedSettings();
    });
    layout->addLayout(microphoneLayout);

    auto *captureSplitter = new QSplitter(Qt::Horizontal, this);
    captureSplitter->setChildrenCollapsible(false);

    // Window list widget
    windowListWidget_ = new WindowListWidget(this);
    windowListWidget_->setMinimumWidth(300);
    connect(windowListWidget_, &WindowListWidget::windowSelected, this, &MainWindow::onWindowSelected);
    connect(windowListWidget_, &WindowListWidget::refreshRequested, this, &MainWindow::onRefreshWindows);
    connect(windowListWidget_, &WindowListWidget::autoRefreshRequested, this, &MainWindow::onAutoRefreshWindows);
#ifdef _WIN32
    connect(windowListWidget_->previewsCheck(), &QCheckBox::toggled, this, [this] {
        refreshSelectedWindowPreview();
        savePersistedSettings();
    });
#endif
    captureSplitter->addWidget(windowListWidget_);

    // Selected window preview
    auto *previewFrame = new QFrame(this);
    previewFrame->setObjectName("previewFrame");
    previewFrame->setMinimumWidth(280);
    auto *previewLayout = new QVBoxLayout(previewFrame);
    previewLayout->setContentsMargins(8, 8, 8, 8);
    previewLayout->setSpacing(4);
    auto *previewTitle = new QLabel("Selected Source Preview", this);
    previewTitle->setStyleSheet(QString("color: %1; font-weight: bold;").arg(COLOR_TEXT_DIM));
    previewLayout->addWidget(previewTitle);

#ifdef _WIN32
    previewLabel_ = new WindowsThumbnail(windowListWidget_->previewsCheck(), this);
#else
    previewLabel_ = new QLabel("Select a window to see live preview", this);
#endif
    previewLabel_->setObjectName("selectedPreview");
    previewLabel_->setAccessibleName("Selected source preview");
    previewLabel_->setAlignment(Qt::AlignCenter);
    previewLabel_->setMinimumHeight(150);
    previewLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    previewLabel_->setStyleSheet("background-color: #0a141e; border: 1px solid #263443; border-radius: 6px;");
    previewLayout->addWidget(previewLabel_);
#ifdef __linux__
    windowPreviewButton_ = new QPushButton("Preview window", this);
    windowPreviewButton_->setObjectName("windowPreviewButton");
    windowPreviewButton_->setAccessibleName("Preview window");
    windowPreviewButton_->setToolTip("Choose a window for a local preview. Audio and publishing start only when you go live.");
    windowPreviewButton_->hide();
    connect(windowPreviewButton_, &QPushButton::clicked, this, &MainWindow::onWindowPreviewClicked);
    previewLayout->addWidget(windowPreviewButton_);
#endif
    captureSplitter->addWidget(previewFrame);

    captureSplitter->setStretchFactor(0, 5);
    captureSplitter->setStretchFactor(1, 4);
    captureSplitter->setSizes({540, 420});
    layout->addWidget(captureSplitter);

    // Separator
    auto *sep1 = new QFrame(this);
    sep1->setFrameShape(QFrame::HLine);
    sep1->setStyleSheet("background-color: #333;");
    layout->addWidget(sep1);

    auto *heroTitle = new QLabel("Game Capture Live", this);
    heroTitle->setStyleSheet(QString("color: %1; font-size: 18px; font-weight: 700;").arg(COLOR_TEXT));
    layout->addWidget(heroTitle);

    auto *heroSubTitle = heroSubtitle_ = new QLabel("Select a video source, paste a Stream ID or VDO URL, then go live.", this);
    heroSubTitle->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    heroSubTitle->setWordWrap(true);
    layout->addWidget(heroSubTitle);

    // Basic settings form
    vdoTargetPanel_ = new QWidget(this);
    auto *vdoTargetLayout = new QVBoxLayout(vdoTargetPanel_);
    vdoTargetLayout->setContentsMargins(0, 0, 0, 0);
    auto *basicForm = new QFormLayout();
    basicForm->setSpacing(8);

    streamIdInput_ = new QLineEdit(this);
    streamIdInput_->setObjectName("streamIdInput");
    streamIdInput_->setAccessibleName("Stream ID or VDO.Ninja URL");
    streamIdInput_->setPlaceholderText("Paste a guest link or enter a stream ID");
    basicForm->addRow("Stream / URL", streamIdInput_);

    passwordInput_ = new QLineEdit(this);
    passwordInput_->setObjectName("passwordInput");
    passwordInput_->setAccessibleName("Stream password");
    passwordInput_->setPlaceholderText(passwordHint({}));
    if (auto *passwordRow = wrapSensitiveLineEdit(passwordInput_, &passwordRevealButton_, "password", this)) {
        if (passwordRevealButton_) {
            passwordRevealButton_->setObjectName("passwordRevealButton");
        }
        basicForm->addRow("Password", passwordRow);
    } else {
        basicForm->addRow("Password", passwordInput_);
    }
    vdoTargetLayout->addLayout(basicForm);

    auto *urlHint = new QLabel("Need a viewer link? Click Copy Link after going live.", this);
    urlHint->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    urlHint->setWordWrap(true);
    vdoTargetLayout->addWidget(urlHint);
    layout->addWidget(vdoTargetPanel_);
    outputSummaryLabel_ = new QLabel(this);
    outputSummaryLabel_->setObjectName("outputSummaryLabel");
    outputSummaryLabel_->setTextFormat(Qt::PlainText);
    outputSummaryLabel_->setWordWrap(true);
    outputSummaryLabel_->hide();
    layout->addWidget(outputSummaryLabel_);

    advancedToggle_ = new QCheckBox("Show advanced settings", this);
    advancedToggle_->setObjectName("advancedToggle");
    advancedToggle_->setChecked(false);
    advancedToggle_->setProperty("locked", false);
    advancedToggle_->setCursor(Qt::PointingHandCursor);
    layout->addWidget(advancedToggle_);

    advancedPanel_ = new QWidget(this);
    auto *advancedForm = advancedForm_ = new QFormLayout(advancedPanel_);
    advancedForm->setSpacing(8);
#ifdef __linux__
    showCursorCheck_ = new QCheckBox("Show cursor", this);
    showCursorCheck_->setAccessibleName("Show cursor");
    showCursorCheck_->setToolTip("Include the pointer in window or desktop capture. Camera capture is unaffected.");
    advancedForm->addRow("Capture", showCursorCheck_);
    globalShortcutsCheck_ = new QCheckBox("Enable global shortcuts", this);
    globalShortcutsCheck_->setAccessibleName("Enable global shortcuts");
    globalShortcutsCheck_->setEnabled(runtimeOptions_.systemIntegrationsEnabled);
    auto *shortcutStatus = new QLabel(this); shortcutStatus->setWordWrap(true);
    auto *shortcuts = new platform::LinuxShortcuts(this);
    connect(shortcuts, &platform::LinuxShortcuts::statusChanged, shortcutStatus, &QLabel::setText);
    connect(globalShortcutsCheck_, &QCheckBox::toggled, shortcuts, &platform::LinuxShortcuts::setEnabled);
    connect(shortcuts, &platform::LinuxShortcuts::activated, this, [this](int action, bool pressed) {
        if (action == 0 && pressed && goLiveButton_->isEnabled()) onGoLiveClicked();
        if (action == 1 && pressed && microphoneMuteButton_->isEnabled()) microphoneMuteButton_->toggle();
        // Always honor release, including while Stop/start disables controls.
        // Otherwise a held shortcut could leave the next stream unmuted.
        if (action == 2 && (!pressed || microphoneMuteButton_->isEnabled()))
            microphoneMuteButton_->setChecked(!pressed);
    });
    advancedForm->addRow(globalShortcutsCheck_); advancedForm->addRow(shortcutStatus);
    rememberSourceCheck_ = new QCheckBox("Remember Wayland source", this);
    rememberSourceCheck_->setAccessibleName("Remember Wayland source");
    rememberSourceCheck_->setToolTip("Ask the desktop to remember your selection. Older desktops may still ask each time. Turning this off forgets the saved selection.");
    advancedForm->addRow(rememberSourceCheck_);
    auto *cropRow = new QWidget(this);
    auto *cropLayout = new QHBoxLayout(cropRow);
    cropLayout->setContentsMargins(0, 0, 0, 0);
    const QStringList edges{"Left", "Top", "Right", "Bottom"};
    for (int i = 0; i < 4; ++i) {
        auto *spin = cropMargins_[i] = new QSpinBox(this);
        spin->setRange(0, 8190); spin->setPrefix(edges[i] + " "); spin->setSuffix(" px");
        spin->setAccessibleName("Crop " + edges[i].toLower());
        spin->setToolTip("Remove source pixels from this edge before scaling. Applies to window/desktop capture only; zero keeps the full source.");
        installSpinWheelGuard(spin); cropLayout->addWidget(spin);
    }
    advancedForm->addRow("Crop", cropRow);
    retryAudioButton_ = new QPushButton("Reconnect selected audio", this);
    retryAudioButton_->setAccessibleName("Reconnect selected audio");
    retryAudioButton_->setToolTip("Reopen the selected audio sources while video stays live. If you selected a default device, the current desktop default is used.");
    connect(retryAudioButton_, &QPushButton::clicked, this, [this] {
        if (core_ && isLive_ && !stopInProgress_ && !startInProgress_) core_->requestAudioReconnect();
    });
    advancedForm->addRow(retryAudioButton_);
#endif
    layout->addWidget(advancedPanel_);
    advancedPanel_->setVisible(false);
    connect(advancedToggle_, &QCheckBox::toggled, this, &MainWindow::onAdvancedToggleChanged);
    connect(advancedToggle_, &QCheckBox::clicked, this, [this](bool) {
        if (!advancedToggle_ || !advancedToggle_->property("locked").toBool()) {
            return;
        }
        QToolTip::showText(
            QCursor::pos(),
            "Cannot change settings while live. Stop stream first.",
            advancedToggle_);
        updateStatus("Stop stream before changing advanced settings", "connecting");
    });

    outputSelect_ = new QComboBox(this);
    outputSelect_->setObjectName("outputSelect");
    outputSelect_->setAccessibleName("Output destination");
    outputSelect_->addItem("VDO.Ninja (default)", "vdo");
#ifdef _WIN32
    outputSelect_->addItem("Chunkcast", "chunkcast");
#endif
    outputSelect_->addItem("WHIP", "whip");
    outputSelect_->addItem("SRT (caller)", "srt");
    outputSelect_->addItem("RTMP / RTMPS", "rtmp");
    outputSelect_->addItem("RTSP / VRChat (TCP)", "rtsp");
    outputSelect_->addItem("RTSP (UDP)", "rtsp-udp");
    outputSelect_->addItem("UDP / MPEG-TS (LAN)", "udp");
    outputSelect_->addItem("RIST", "rist");
    installComboWheelGuard(outputSelect_);
    advancedForm->addRow("Output", outputSelect_);
    audioOnlyCheck_ = new QCheckBox("Audio only", this);
    audioOnlyCheck_->setObjectName("chunkcastAudioOnly");
    audioOnlyCheck_->setToolTip("Publish the selected audio mix without a video track.");
    advancedForm->addRow(audioOnlyCheck_);
    audioOnlyCheck_->hide();
    connect(audioOnlyCheck_, &QCheckBox::toggled, this, [this] {
        updateOutputControls();
        syncCodecUiState();
        savePersistedSettings();
    });
    chunkcastRecoveryCheck_ = new QCheckBox("Extended recovery", this);
    chunkcastRecoveryCheck_->setObjectName("chunkcastExtendedRecovery");
    chunkcastRecoveryCheck_->setToolTip("Keep unsent media during short interruptions. Viewers may pause longer "
                                        "but skip less of the broadcast.");
    advancedForm->addRow(chunkcastRecoveryCheck_);
    chunkcastRecoveryCheck_->hide();
    outputPanel_ = new QWidget(this);
    outputPanel_->setObjectName("outputPanel");
    outputForm_ = new QFormLayout(outputPanel_);
    outputForm_->setContentsMargins(12, 0, 0, 0);
    outputUrlInput_ = new QLineEdit(this);
    outputUrlInput_->setObjectName("outputUrlInput");
    outputUrlInput_->setAccessibleName("Output URL");
    outputForm_->addRow("Server URL", outputUrlInput_);
    outputSecretInput_ = new QLineEdit(this);
    outputSecretInput_->setObjectName("outputSecretInput");
    outputSecretInput_->setAccessibleName("Output credential");
    outputSecretLabel_ = new QLabel("Bearer token", this);
    auto *outputSecretRow = wrapSensitiveLineEdit(outputSecretInput_, &outputSecretRevealButton_, "output credential", this);
    outputForm_->addRow(outputSecretLabel_, outputSecretRow ? outputSecretRow : outputSecretInput_);
    outputStreamIdInput_ = new QLineEdit(this);
    outputStreamIdInput_->setObjectName("outputStreamIdInput");
    outputStreamIdInput_->setPlaceholderText("Optional, supplied by the receiver");
    outputForm_->addRow("Stream ID", outputStreamIdInput_);
    outputLatencySpin_ = new QSpinBox(this);
    outputLatencySpin_->setObjectName("outputLatencySpin");
    outputLatencySpin_->setRange(20, 8000); outputLatencySpin_->setValue(200); outputLatencySpin_->setSuffix(" ms");
    installSpinWheelGuard(outputLatencySpin_);
    outputForm_->addRow("SRT latency", outputLatencySpin_);
    outputHelp_ = new QLabel(this); outputHelp_->setWordWrap(true);
    outputForm_->addRow(outputHelp_);
    advancedForm->addRow(outputPanel_);
    outputPanel_->hide();
#ifdef __linux__
    outputProfileStatus_ = new QLabel(this);
    outputProfileStatus_->setObjectName("outputProfileStorageStatus");
    outputProfileStatus_->setWordWrap(true);
    outputProfileStatus_->setStyleSheet(QString("color: %1;").arg(COLOR_RED));
    advancedForm->addRow(outputProfileStatus_);
    outputProfileStatus_->hide();
#endif

    roomInput_ = new QLineEdit(this);
    roomInput_->setObjectName("roomInput");
    roomInput_->setPlaceholderText("Room ID (optional)");
    roomInput_->setToolTip(
        "Room mode can route non-scene viewers to a lower-quality tier for bandwidth compatibility. Use the room-quality toggle below to disable that behavior.");
    advancedForm->addRow("Room", roomInput_);

    labelInput_ = new QLineEdit(this);
    labelInput_->setObjectName("streamLabelInput");
    labelInput_->setPlaceholderText("Stream label (optional)");
    advancedForm->addRow("Label", labelInput_);

    groupsInput_ = new QLineEdit(this);
    groupsInput_->setObjectName("streamGroupsInput");
    groupsInput_->setPlaceholderText("Optional, comma-separated");
    groupsInput_->setToolTip("Use the group names from your director, for example game,team1.");
    advancedForm->addRow("Groups", groupsInput_);

#ifdef _WIN32
    gameOptions_ = new QWidget(this);
    auto *gameRow = new QHBoxLayout(gameOptions_);
    gameRow->setContentsMargins(0, 0, 0, 0);
    followGameSelect_ = new QComboBox(gameOptions_);
    followGameSelect_->setObjectName("followGameSelect");
    followGameSelect_->setAccessibleName("Follow game");
    followGameSelect_->addItem("Off", "off");
    followGameSelect_->addItem("After restart", "restart");
    followGameSelect_->addItem("Fullscreen only", "fullscreen");
    followGameSelect_->setToolTip("Keep streaming between rounds. Follow only the selected game and games you add. Fullscreen follows the active game.");
    installComboWheelGuard(followGameSelect_);
    gameRow->addWidget(followGameSelect_, 1);
    auto *games = new QPushButton("Add games...", gameOptions_);
    games->setToolTip("Choose additional game or replay .exe files for this session. Choose the game itself, not its launcher.");
    games->hide();
    gameRow->addWidget(games);
    auto *clearGames = new QPushButton("Clear", gameOptions_);
    clearGames->setToolTip("Remove all additional games.");
    clearGames->hide();
    gameRow->addWidget(clearGames);
    advancedForm->addRow("Follow game", gameOptions_);
    connect(followGameSelect_, &QComboBox::currentIndexChanged, this, [this, games, clearGames](int index) {
        games->setVisible(index > 0);
        if (!index) clearGames->click();
        updateGoLiveButton();
    });
    connect(games, &QPushButton::clicked, this, [this, games, clearGames] {
        const auto files = QFileDialog::getOpenFileNames(this, "Choose game or replay programs", {}, "Programs (*.exe)");
        for (const auto &file : files) {
            const auto path = QDir::toNativeSeparators(QFileInfo(file).canonicalFilePath());
            if (path.endsWith(".exe", Qt::CaseInsensitive) && !approvedGames_.contains(path, Qt::CaseInsensitive))
                approvedGames_.append(path);
        }
        if (approvedGames_.isEmpty()) return;
        games->setText(QString("Add games (%1)...").arg(approvedGames_.size()));
        games->setToolTip(approvedGames_.join('\n'));
        clearGames->show();
        updateGoLiveButton();
    });
    connect(clearGames, &QPushButton::clicked, this, [this, games, clearGames] {
        approvedGames_.clear();
        games->setText("Add games...");
        games->setToolTip("Choose additional game or replay .exe files for this session.");
        clearGames->hide();
        updateGoLiveButton();
    });
#endif

    resolutionSelect_ = new QComboBox(this);
    resolutionSelect_->setObjectName("resolutionSelect");
    resolutionSelect_->setAccessibleName("Stream resolution");
    resolutionSelect_->setEditable(true);
    resolutionSelect_->setInsertPolicy(QComboBox::NoInsert);
    resolutionSelect_->lineEdit()->setMaxLength(24);
    resolutionSelect_->lineEdit()->setAccessibleName("Custom stream resolution");
    resolutionSelect_->setToolTip("Choose a preset or type width x height, such as 2560x1440 or 3440x1440. Use even dimensions: width 160–3840, height 90–2160. Higher resolutions need more encoder capacity.");
    resolutionSelect_->addItem("3840x2160", QVariant("3840x2160"));
    resolutionSelect_->addItem("2560x1440", QVariant("2560x1440"));
    resolutionSelect_->addItem("1920x1080", QVariant("1920x1080"));
    resolutionSelect_->addItem("1280x720", QVariant("1280x720"));
    resolutionSelect_->addItem("960x540", QVariant("960x540"));
    resolutionSelect_->addItem("1080x1920", QVariant("1080x1920"));
    resolutionSelect_->addItem("720x1280", QVariant("720x1280"));
    resolutionSelect_->setCurrentIndex(resolutionSelect_->findData("1280x720"));
    installComboWheelGuard(resolutionSelect_);
    advancedForm->addRow("Resolution", resolutionSelect_);

    fpsSelect_ = new QComboBox(this);
    fpsSelect_->setObjectName("fpsSelect");
    fpsSelect_->addItem("60", QVariant(60));
    fpsSelect_->addItem("30", QVariant(30));
    fpsSelect_->setCurrentIndex(fpsSelect_->findData(versus::defaults::VideoFps));
    installComboWheelGuard(fpsSelect_);
    advancedForm->addRow("FPS", fpsSelect_);

    bitrateSelect_ = new QComboBox(this);
    bitrateSelect_->setObjectName("bitrateSelect");
    bitrateSelect_->addItem("Ultra (20000 kbps)", QVariant(20000));
    bitrateSelect_->addItem("High (12000 kbps)", QVariant(12000));
    bitrateSelect_->addItem("Medium (6000 kbps)", QVariant(6000));
    bitrateSelect_->addItem("Standard (4000 kbps)", QVariant(4000));
    bitrateSelect_->addItem("Low (3000 kbps)", QVariant(3000));
    bitrateSelect_->addItem("Economy (2500 kbps)", QVariant(2500));
    bitrateSelect_->addItem("Custom", QVariant(-1));
    bitrateSelect_->setCurrentIndex(bitrateSelect_->findData(versus::defaults::VideoBitrateKbps));
    installComboWheelGuard(bitrateSelect_);
    connect(bitrateSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onBitratePresetChanged);
    advancedForm->addRow("Bitrate Preset", bitrateSelect_);

    customBitrateSpin_ = new QSpinBox(this);
    customBitrateSpin_->setObjectName("customBitrateSpin");
    customBitrateSpin_->setRange(500, 50000);
    customBitrateSpin_->setValue(versus::defaults::VideoBitrateKbps);
    customBitrateSpin_->setSuffix(" kbps");
    customBitrateSpin_->setEnabled(false);
    installSpinWheelGuard(customBitrateSpin_);
    advancedForm->addRow("Custom Bitrate", customBitrateSpin_);

    viewerLimitSpin_ = new QSpinBox(this);
    viewerLimitSpin_->setObjectName("viewerLimitSpin");
    viewerLimitSpin_->setRange(1, 50);
    viewerLimitSpin_->setValue(10);
    viewerLimitSpin_->setSuffix(" viewers");
    installSpinWheelGuard(viewerLimitSpin_);
    advancedForm->addRow("Max Viewers", viewerLimitSpin_);

    auto *roomQualityField = new QWidget(this);
    auto *roomQualityLayout = new QVBoxLayout(roomQualityField);
    roomQualityLayout->setContentsMargins(0, 0, 0, 0);
    roomQualityLayout->setSpacing(2);

    roomModeLqCheck_ = new QCheckBox(
        "Use 640x360 for room guests/directors/viewers",
        roomQualityField);
    roomModeLqCheck_->setObjectName("roomModeLqCheck");
    roomModeLqCheck_->setChecked(true);
    roomModeLqCheck_->setToolTip(
        "Enabled: non-scene room peers use the low-quality 640x360 tier. Disabled: room peers stay on the full-resolution HQ path.");
    roomQualityLayout->addWidget(roomModeLqCheck_);

    roomModeLqAvailabilityLabel_ = new QLabel(
        "Room Quality is unavailable with this codec. Select H.264 to use it.",
        roomQualityField);
    roomModeLqAvailabilityLabel_->setObjectName("roomModeLqAvailabilityLabel");
    roomModeLqAvailabilityLabel_->setWordWrap(true);
    roomModeLqAvailabilityLabel_->setContentsMargins(0, 0, 0, 0);
    roomModeLqAvailabilityLabel_->setStyleSheet(
        QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    roomModeLqAvailabilityLabel_->setAccessibleName(
        "Room Quality unavailable. H.264 is required.");
    roomModeLqAvailabilityLabel_->setAccessibleDescription(
        "Your saved Room Quality preference will be restored when H.264 is selected.");
    roomModeLqAvailabilityLabel_->setBuddy(roomModeLqCheck_);
    roomModeLqAvailabilityLabel_->hide();
    roomQualityLayout->addWidget(roomModeLqAvailabilityLabel_);

    advancedForm->addRow("Room Quality", roomQualityField);

    iceModeSelect_ = new QComboBox(this);
    iceModeSelect_->setObjectName("iceModeSelect");
    iceModeSelect_->addItem("Auto with TURN fallback (Recommended)", QVariant("all"));
    iceModeSelect_->addItem("Direct STUN", QVariant("stun-only"));
    iceModeSelect_->addItem("Relay Only", QVariant("relay"));
    iceModeSelect_->addItem("Host Only (LAN)", QVariant("host-only"));
    iceModeSelect_->setToolTip(
        "Auto allows host, STUN/direct, and TURN relay candidates. ICE selects the working path automatically.");
    installComboWheelGuard(iceModeSelect_);
    advancedForm->addRow("ICE Mode", iceModeSelect_);

    audioSourceSelect_ = new QComboBox(this);
    audioSourceSelect_->setObjectName("audioSourceSelect");
    if (platform::capabilities().audioCapture) {
        audioSourceSelect_->addItem("Selected window/app audio", QVariant("selected-window"));
#ifdef __linux__
        audioSourceSelect_->addItem("System audio (all apps)", QVariant("default-output"));
        audioSourceSelect_->addItem("Communications output (selected device)", QVariant("communications-output"));
#else
        audioSourceSelect_->addItem(platform::capabilities().communicationsAudioCapture ? "Default output mix" : "System audio (all apps)", QVariant("default-output"));
        if (platform::capabilities().communicationsAudioCapture)
            audioSourceSelect_->addItem("Communications output (VOIP)", QVariant("communications-output"));
#endif
        if (platform::capabilities().microphoneCapture)
            audioSourceSelect_->addItem("Selected microphone/input", QVariant("default-microphone"));
    }
    audioSourceSelect_->addItem("No audio", QVariant("none"));
    audioSourceSelect_->setToolTip(platform::capabilities().communicationsAudioCapture
        ? "Use Communications output for VOIP-style games, or Selected microphone/input for the device chosen above."
        : "Selected app audio includes its child processes and other windows. Default output mix shares audio from all apps.");
    installComboWheelGuard(audioSourceSelect_);
    advancedForm->addRow("Audio Source", audioSourceSelect_);
#ifdef __linux__
    audioSourceSelect_->setToolTip("Selected app audio includes its playback streams and child processes. On Wayland, choose the Audio app explicitly. System audio shares all apps on the selected output.");
    auto *audioApplicationPanel = new QWidget(this);
    auto *audioApplicationLayout = new QHBoxLayout(audioApplicationPanel);
    audioApplicationLayout->setContentsMargins(0, 0, 0, 0);
    audioApplicationSelect_ = new QComboBox(audioApplicationPanel);
    audioApplicationSelect_->setAccessibleName("Audio app");
    audioApplicationSelect_->setToolTip("Choose a running audio app for this session. App choices are not restored after relaunch. Refresh after opening an app or starting its sound.");
    installComboWheelGuard(audioApplicationSelect_);
    audioApplicationRefresh_ = new QPushButton("Refresh audio apps", audioApplicationPanel);
    audioApplicationLayout->addWidget(audioApplicationSelect_, 1);
    audioApplicationLayout->addWidget(audioApplicationRefresh_);
    advancedForm->addRow("Audio app", audioApplicationPanel);
    connect(audioApplicationRefresh_, &QPushButton::clicked, this, &MainWindow::refreshAudioApplications);
    connect(audioSourceSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, audioApplicationPanel]() {
        setFormRowVisible(advancedForm_, audioApplicationPanel, audioSourceSelect_->currentData().toString() == "selected-window");
    });
    refreshAudioApplications();
    auto *communicationsPanel = new QWidget(this);
    auto *communicationsLayout = new QHBoxLayout(communicationsPanel);
    communicationsLayout->setContentsMargins(0, 0, 0, 0);
    communicationsOutputSelect_ = new QComboBox(communicationsPanel);
    communicationsOutputSelect_->setAccessibleName("Communications output device");
    communicationsOutputSelect_->setToolTip("Select the output used by your voice-chat apps. All sound playing through that output is shared. Configure your voice-chat app to play through the same output.");
    installComboWheelGuard(communicationsOutputSelect_);
    communicationsOutputRefresh_ = new QPushButton("Refresh outputs", communicationsPanel);
    communicationsLayout->addWidget(communicationsOutputSelect_, 1);
    communicationsLayout->addWidget(communicationsOutputRefresh_);
    auto *communicationsLabel = new QLabel("Communications device", this);
    communicationsLabel->setBuddy(communicationsOutputSelect_);
    advancedForm->addRow(communicationsLabel, communicationsPanel);
    connect(communicationsOutputRefresh_, &QPushButton::clicked, this, [this] { refreshCommunicationsOutputs(); });
    connect(audioSourceSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, communicationsPanel] {
        const bool visible = audioSourceSelect_->currentData().toString() == "communications-output";
        setFormRowVisible(advancedForm_, communicationsPanel, visible);
    });
    setFormRowVisible(advancedForm_, communicationsPanel, audioSourceSelect_->currentData().toString() == "communications-output");
    refreshCommunicationsOutputs();
#endif


    audioEncodingToggle_ = new QCheckBox("Audio encoding", this);
    audioEncodingToggle_->setObjectName("audioEncodingToggle");
    audioEncodingToggle_->setToolTip("Expand optional codec, bitrate and channel settings.");
    advancedForm->addRow(audioEncodingToggle_);
    audioEncodingPanel_ = new QWidget(this);
    audioEncodingPanel_->setObjectName("audioEncodingPanel");
    auto *audioEncodingForm = audioEncodingForm_ = new QFormLayout(audioEncodingPanel_);
    audioEncodingForm->setContentsMargins(12, 0, 0, 0);
    advancedForm->addRow(audioEncodingPanel_);
    audioEncodingPanel_->hide();
    connect(audioEncodingToggle_, &QCheckBox::toggled, this, [this](bool show) {
        setFormRowVisible(advancedForm_, audioEncodingPanel_, show);
    });
    audioCodecSelect_ = new QComboBox(this);
    audioCodecSelect_->setObjectName("audioCodecSelect");
    audioCodecSelect_->addItem("Opus (48 kHz)", "opus");
    audioCodecSelect_->addItem("PCM (experimental)", "pcm");
    installComboWheelGuard(audioCodecSelect_);
    audioEncodingForm->addRow("Codec", audioCodecSelect_);
    audioEncodingNote_ = new QLabel(this);
    audioEncodingNote_->setWordWrap(true);
    audioEncodingForm->addRow(audioEncodingNote_);

    audioBitrateSpin_ = new QSpinBox(this);
    audioBitrateSpin_->setObjectName("audioBitrateSpin");
    audioBitrateSpin_->setRange(6, 510);
    audioBitrateSpin_->setValue(versus::defaults::AudioBitrateKbps);
    audioBitrateSpin_->setSuffix(" kbps");
    audioBitrateSpin_->setToolTip(
        "Total Opus bitrate for all channels, excluding network overhead. Lower values save bandwidth; "
        "higher values preserve more detail. Applies to all viewers on the next stream.");
    installSpinWheelGuard(audioBitrateSpin_);
    audioEncodingForm->addRow("Opus bitrate", audioBitrateSpin_);
    aacBitrateSpin_ = new QSpinBox(this);
    aacBitrateSpin_->setObjectName("aacBitrateSpin");
    aacBitrateSpin_->setRange(32, 320); aacBitrateSpin_->setValue(versus::defaults::AudioBitrateKbps); aacBitrateSpin_->setSuffix(" kbps");
    installSpinWheelGuard(aacBitrateSpin_);
    audioEncodingForm->addRow("AAC bitrate", aacBitrateSpin_);
    setFormRowVisible(audioEncodingForm, aacBitrateSpin_, false);

    audioChannelsSelect_ = new QComboBox(this);
    audioChannelsSelect_->setObjectName("audioChannelsSelect");
    audioChannelsSelect_->addItem("Stereo (2 channels)", 2);
    audioChannelsSelect_->addItem("Mono (1 channel)", 1);
    audioChannelsSelect_->addItem("6 channels (experimental)", 6);
    audioChannelsSelect_->setToolTip(
#ifdef _WIN32
        "Device input defaults to 1 and 2 for stereo or 1 for mono. Use Route inputs to choose other channels. "
#else
        "Stereo preserves left/right separation. Mono combines both channels. "
#endif
        "Six-channel mode defaults to the first six device channels. Missing channels are silent. "
        "Compatible viewers receive six channels; other viewers receive a stereo mix. Changes apply on the next stream.");
    installComboWheelGuard(audioChannelsSelect_);
    audioEncodingForm->addRow("Channels", audioChannelsSelect_);
#ifdef _WIN32
    inputRoutingButton_ = new QPushButton("Route inputs and check levels...", this);
    inputRoutingButton_->setObjectName("inputRoutingButton");
    inputRoutingButton_->setToolTip("Select a microphone or ASIO interface above, then map its inputs to the selected output channels.");
    audioEncodingForm->addRow(inputRoutingButton_);
    connect(inputRoutingButton_, &QPushButton::clicked, this, &MainWindow::editInputRouting);
    // Chunkcast hides the codec panel but still uses the device's stereo map.
    chunkcastRoutingButton_ = new QPushButton(this);
    chunkcastRoutingButton_->setObjectName("chunkcastRoutingButton");
    advancedForm->addRow("Stereo inputs", chunkcastRoutingButton_);
    connect(chunkcastRoutingButton_, &QPushButton::clicked, this, &MainWindow::editInputRouting);
#endif
    audioRedCheck_ = new QCheckBox("Packet-loss protection (RED, experimental)", this);
    audioRedCheck_->setObjectName("audioRedCheck");
    audioRedCheck_->setToolTip("Repeats the previous Opus packet when it fits. Roughly doubles audio bandwidth. "
        "Receivers that do not select RED use plain Opus. Does not protect against clipping or capture glitches.");
    audioEncodingForm->addRow(audioRedCheck_);
    connect(audioCodecSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::updateAudioEncodingControls);
    connect(audioChannelsSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::updateAudioEncodingControls);
    connect(audioBitrateSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::updateAudioEncodingControls);
    updateAudioEncodingControls();

    includeMicrophoneCheck_ = new QCheckBox("Also add microphone/input", this);
    includeMicrophoneCheck_->setObjectName("includeMicrophoneCheck");
    includeMicrophoneCheck_->setChecked(false);
    includeMicrophoneCheck_->setToolTip(
        "Mixes the selected microphone/input into the selected audio source so game/app audio and the on-screen player's mic are sent together.");
    includeMicrophoneCheck_->hide();
    connect(microphoneDeviceSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        const bool enabled = microphoneDeviceSelect_->currentData().toString() != "none";
        includeMicrophoneCheck_->setChecked(enabled);
#ifdef _WIN32
        if (enabled && audioSourceSelect_->currentData() == "none")
            audioSourceSelect_->setCurrentIndex(audioSourceSelect_->findData("default-microphone"));
#endif
        if (!enabled && audioSourceSelect_->currentData().toString() == "default-microphone")
            audioSourceSelect_->setCurrentIndex(audioSourceSelect_->findData("none"));
        microphoneMuteButton_->setEnabled(enabled);
        updateAudioEncodingControls();
        refreshSelectedWindowPreview();
        savePersistedSettings();
    });
    connect(audioSourceSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
#ifdef _WIN32
        if (loadingPersistedSettings_) return;
        if (audioSourceSelect_->currentData() == "none") {
            microphoneDeviceSelect_->setCurrentIndex(microphoneDeviceSelect_->findData("none"));
            includeMicrophoneCheck_->setChecked(false);
            return;
        }
#endif
        if (audioSourceSelect_->currentData().toString() == "default-microphone" &&
            microphoneDeviceSelect_->currentData().toString() == "none")
            microphoneDeviceSelect_->setCurrentIndex(microphoneDeviceSelect_->findData(QString()));
    });

    primaryAudioGainSpin_ = new QSpinBox(this);
    primaryAudioGainSpin_->setObjectName("primaryAudioGainSpin");
    primaryAudioGainSpin_->setRange(0, 200);
    primaryAudioGainSpin_->setValue(100);
    primaryAudioGainSpin_->setSuffix("%");
    primaryAudioGainSpin_->setToolTip("Applies gain to the selected game/app audio before mixing.");
    installSpinWheelGuard(primaryAudioGainSpin_);
    advancedForm->addRow("Game Audio Gain", primaryAudioGainSpin_);

    microphoneAudioGainSpin_ = new QSpinBox(this);
    microphoneAudioGainSpin_->setObjectName("microphoneAudioGainSpin");
    microphoneAudioGainSpin_->setRange(0, 200);
    microphoneAudioGainSpin_->setValue(100);
    microphoneAudioGainSpin_->setSuffix("%");
    microphoneAudioGainSpin_->setToolTip("Applies gain to the added microphone/input before mixing.");
    installSpinWheelGuard(microphoneAudioGainSpin_);
    advancedForm->addRow("Mic Gain", microphoneAudioGainSpin_);

    audioLimiterCheck_ = new QCheckBox("Limit mixed output", this);
    audioLimiterCheck_->setObjectName("audioLimiterCheck");
    audioLimiterCheck_->setChecked(true);
    audioLimiterCheck_->setToolTip("Soft-limits combined game/app and microphone audio before Opus encoding.");
    advancedForm->addRow("Audio Limiter", audioLimiterCheck_);

    remoteControlCheck_ = new QCheckBox("Enable director control via data channel", this);
    remoteControlCheck_->setObjectName("remoteControlCheck");
    remoteControlCheck_->setChecked(false);
    remoteControlCheck_->setToolTip(
        "Allows a trusted VDO.Ninja director to request bitrate or resolution changes over the data channel while you are live.");
    advancedForm->addRow("Remote Control", remoteControlCheck_);

    remoteControlTokenInput_ = new QLineEdit(this);
    remoteControlTokenInput_->setObjectName("remoteControlTokenInput");
    remoteControlTokenInput_->setAccessibleName("Control token");
    remoteControlTokenInput_->setPlaceholderText("Optional token (defaults to password or stream ID)");
    remoteControlTokenInput_->setEnabled(false);
    if (auto *remoteTokenRow = wrapSensitiveLineEdit(remoteControlTokenInput_, &remoteControlTokenRevealButton_, "control token", this)) {
        if (remoteControlTokenRevealButton_) {
            remoteControlTokenRevealButton_->setObjectName("remoteControlTokenRevealButton");
            remoteControlTokenRevealButton_->setEnabled(false);
        }
        advancedForm->addRow("Control Token", remoteTokenRow);
    } else {
        advancedForm->addRow("Control Token", remoteControlTokenInput_);
    }

    connect(remoteControlCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        if (remoteControlTokenInput_) {
            remoteControlTokenInput_->setEnabled(checked);
        }
        setSensitiveRevealEnabled(remoteControlTokenInput_, remoteControlTokenRevealButton_, checked, "control token");
    });

    encoderSelect_ = new QComboBox(this);
    encoderSelect_->setObjectName("encoderSelect");
    if (platform::capabilities().videoEncoding) {
        encoderSelect_->addItem("Auto (Hardware, then Software)", QVariant("auto"));
#ifdef __APPLE__
        encoderSelect_->addItem("Apple VideoToolbox", QVariant("videotoolbox"));
        encoderSelect_->addItem("Software (x264 / VP9 / AV1)", QVariant("software"));
#elif defined(__linux__)
        // Additional devices are exposed when their runtime backend is usable.
        if (QFileInfo::exists("/dev/nvidiactl"))
            encoderSelect_->addItem("NVIDIA NVENC", QVariant("nvenc"));
        encoderSelect_->addItem("VAAPI (Intel/AMD, experimental)", QVariant("vaapi"));
        encoderSelect_->addItem("V4L2 M2M (supported devices, experimental)", QVariant("v4l2"));
        encoderSelect_->addItem("Software (x264 / VP9 / AV1 / HEVC)", QVariant("software"));
#else
        encoderSelect_->addItem("NVIDIA NVENC", QVariant("nvenc"));
        encoderSelect_->addItem("FFmpeg NVENC (Advanced)", QVariant("ffmpeg_nvenc"));
        encoderSelect_->addItem("Intel Quick Sync", QVariant("qsv"));
        encoderSelect_->addItem("AMD AMF", QVariant("amf"));
        encoderSelect_->addItem("Software", QVariant("software"));
#endif
    } else {
        encoderSelect_->addItem("No encoders available", QVariant("unavailable"));
        encoderSelect_->setEnabled(false);
        encoderSelect_->setToolTip(platform::capabilities().unavailableReason);
    }
    installComboWheelGuard(encoderSelect_);
    advancedForm->addRow("Encoder", encoderSelect_);

    codecSelect_ = new QComboBox(this);
    codecSelect_->setObjectName("codecSelect");
    if (platform::capabilities().videoEncoding) {
        codecSelect_->addItem("H.264 (Compatibility)", QVariant("h264"));
#ifdef __APPLE__
        codecSelect_->addItem("H.265 / HEVC (Apple VideoToolbox)", QVariant("h265"));
        codecSelect_->addItem("VP9 (Software, experimental)", QVariant("vp9"));
        codecSelect_->addItem("AV1 (Software, experimental)", QVariant("av1"));
#else
        codecSelect_->addItem("H.265 / HEVC (Experimental, auto fallback)", QVariant("h265"));
        codecSelect_->addItem("AV1 (Experimental, auto fallback)", QVariant("av1"));
        codecSelect_->addItem("VP9 (OBS Alpha Preview, auto fallback)", QVariant("vp9"));
#endif
    } else {
        codecSelect_->addItem("No codecs available", QVariant("unavailable"));
        codecSelect_->setEnabled(false);
    }
    installComboWheelGuard(codecSelect_);
    advancedForm->addRow("Video Codec", codecSelect_);

    alphaWorkflowCheck_ = new QCheckBox("Enable alpha workflow (experimental)", this);
    alphaWorkflowCheck_->setObjectName("alphaWorkflowCheck");
    alphaWorkflowCheck_->setChecked(false);
    alphaWorkflowCheck_->setEnabled(false);
    advancedForm->addRow("Alpha", alphaWorkflowCheck_);

    alphaTransportSelect_ = new QComboBox(this);
    alphaTransportSelect_->setObjectName("alphaTransportSelect");
    alphaTransportSelect_->addItem("OBS native receiver", QVariant("native"));
    alphaTransportSelect_->addItem("Browser / OBS Browser Source (H.264)", QVariant("browser"));
    alphaTransportSelect_->setItemData(
        0,
        "For the VDO.Ninja OBS plugin with Native Receiver enabled. Browser viewers receive ordinary color video.",
        Qt::ToolTipRole);
    alphaTransportSelect_->setItemData(1, kBrowserAlphaTooltip, Qt::ToolTipRole);
    alphaTransportSelect_->setToolTip(
        QString("Choose where the transparent stream is played. OBS native receiver is for the VDO.Ninja OBS plugin "
                "with Native Receiver enabled. ") + kBrowserAlphaTooltip);
    installComboWheelGuard(alphaTransportSelect_);
    advancedForm->addRow("Alpha Playback", alphaTransportSelect_);
    spoutPremultipliedCheck_ = new QCheckBox("Sender uses premultiplied alpha", this);
    spoutPremultipliedCheck_->setObjectName("spoutPremultipliedCheck");
    spoutPremultipliedCheck_->setToolTip("Enable when the Spout sender outputs premultiplied colors. Leave off for straight alpha.");
    advancedForm->addRow("Spout input", spoutPremultipliedCheck_);

    alphaBackgroundModeSelect_ = new QComboBox(this);
    alphaBackgroundModeSelect_->setObjectName("alphaBackgroundModeSelect");
    alphaBackgroundModeSelect_->addItem("No background fill", QVariant("none"));
    alphaBackgroundModeSelect_->addItem("Chroma background", QVariant("chroma"));
    alphaBackgroundModeSelect_->addItem("Opaque background", QVariant("opaque"));
    alphaBackgroundModeSelect_->setToolTip(
#ifdef __APPLE__
        "Composites transparent window or Syphon pixels over the chosen color before encoding. "
        "Use chroma background for green-screen output or opaque background for a solid fill.");
#else
        "Composites transparent BGRA/Spout2 pixels over a solid color before encoding. "
        "Use chroma background with H.264/NVENC when true VP9 alpha is too CPU-heavy.");
#endif
    installComboWheelGuard(alphaBackgroundModeSelect_);
    advancedForm->addRow("Alpha Background", alphaBackgroundModeSelect_);

    alphaBackgroundColorButton_ = new QPushButton(this);
    alphaBackgroundColorButton_->setObjectName("alphaBackgroundColorButton");
    alphaBackgroundColorButton_->setToolTip("Choose the solid background color used for chroma or opaque alpha background mode.");
    alphaBackgroundColorButton_->setMinimumHeight(34);
    updateAlphaBackgroundColorButton();
    connect(alphaBackgroundColorButton_, &QPushButton::clicked, this, &MainWindow::chooseAlphaBackgroundColor);
    advancedForm->addRow("Background Color", alphaBackgroundColorButton_);

    ffmpegPathInput_ = new QLineEdit(this);
    ffmpegPathInput_->setObjectName("ffmpegPathInput");
    ffmpegPathInput_->setPlaceholderText("Optional ffmpeg path (auto-discovered if empty)");
    ffmpegPathInput_->setEnabled(false);
    advancedForm->addRow("FFmpeg Path", ffmpegPathInput_);

    ffmpegStatusLabel_ = new QLabel(this);
    ffmpegStatusLabel_->setObjectName("ffmpegStatusLabel");
    ffmpegStatusLabel_->setTextFormat(Qt::PlainText);
    ffmpegStatusLabel_->setWordWrap(true);
    ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    advancedForm->addRow("FFmpeg Status", ffmpegStatusLabel_);

    ffmpegOptionsInput_ = new QLineEdit(this);
    ffmpegOptionsInput_->setObjectName("ffmpegOptionsInput");
    ffmpegOptionsInput_->setPlaceholderText("Optional FFmpeg options (for example: -threads 6 or -preset p4)");
    ffmpegOptionsInput_->setToolTip(kFfmpegOptionsTooltip);
    ffmpegOptionsInput_->setEnabled(false);
    advancedForm->addRow("FFmpeg Options", ffmpegOptionsInput_);

    freshFramesCheck_ = new QCheckBox("Prefer newest frame", this);
    freshFramesCheck_->setObjectName("freshFramesCheck");
    freshFramesCheck_->setToolTip("Skip older queued frames to reduce capture delay. Motion may be less smooth.");
    advancedForm->addRow(freshFramesCheck_);
    // Keep each destination opt-in independent, including existing VDO.Ninja profiles.
    chunkcastFreshFramesCheck_ = new QCheckBox(freshFramesCheck_->text(), this);
    chunkcastFreshFramesCheck_->setObjectName("chunkcastFreshFrames");
    chunkcastFreshFramesCheck_->setToolTip(freshFramesCheck_->toolTip());
    advancedForm->addRow(chunkcastFreshFramesCheck_);
    chunkcastFreshFramesCheck_->hide();
    protectAudioCheck_ = new QCheckBox("Protect audio", this);
    protectAudioCheck_->setObjectName("protectAudioCheck");
    protectAudioCheck_->setToolTip("Limit video repairs and combine repeated keyframe requests to leave more bandwidth for audio.");
    advancedForm->addRow(protectAudioCheck_);
    adaptiveBitrateCheck_ = new QCheckBox("Adaptive bitrate", this);
    adaptiveBitrateCheck_->setObjectName("adaptiveBitrateCheck");
    adaptiveBitrateCheck_->setToolTip("Reduce video bitrate when all high quality viewers have sustained congestion. Requires a Windows H.264 encoder with live rate control. Unavailable when Auto selects NVIDIA or another FFmpeg encoder.");
    advancedForm->addRow(adaptiveBitrateCheck_);
    viewerFallbackCheck_ = new QCheckBox("Per-viewer quality", this);
    viewerFallbackCheck_->setObjectName("viewerFallbackCheck");
    viewerFallbackCheck_->setToolTip("Switch a struggling H.264 viewer to 360p, even with a single viewer under severe loss. Uses extra CPU.");
    advancedForm->addRow(viewerFallbackCheck_);
    videoFecCheck_ = new QCheckBox("Video FEC", this);
    videoFecCheck_->setObjectName("videoFecCheck");
    videoFecCheck_->setToolTip("Add recovery packets for H.264 viewers with light packet loss. Uses extra upload bandwidth.");
    advancedForm->addRow(videoFecCheck_);
    videoPacingCheck_ = new QCheckBox("Video pacing", this);
    videoPacingCheck_->setObjectName("videoPacingCheck");
    videoPacingCheck_->setToolTip("Spread packets from large frames over a few milliseconds to reduce bursts "
                                  "on busy connections. May add a little video delay.");
    advancedForm->addRow(videoPacingCheck_);

    connect(encoderSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        syncCodecUiState();
    });
    connect(codecSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        syncCodecUiState();
    });
    connect(alphaBackgroundModeSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        syncCodecUiState();
    });
    connect(alphaWorkflowCheck_, &QCheckBox::toggled, this, [this](bool) {
        syncCodecUiState();
    });
    connect(alphaTransportSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        syncCodecUiState();
    });
#ifdef __linux__
    connect(ffmpegOptionsInput_, &QLineEdit::textChanged, this, [this]() { refreshFfmpegStatus(); });
#endif
    connect(ffmpegPathInput_, &QLineEdit::textChanged, this, [this]() {
        refreshFfmpegStatus();
    });
    connect(outputSelect_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::switchOutputProtocol);
    connect(outputUrlInput_, &QLineEdit::textChanged, this, &MainWindow::updateOutputControls);
    syncCodecUiState();
    updateOutputControls();

    encoderStatusLabel_ = new QLabel("Active Encoder: (not streaming)", this);
    encoderStatusLabel_->setObjectName("encoderStatusLabel");
    encoderStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    layout->addWidget(encoderStatusLabel_);

    // GO LIVE button
    auto *buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    testStreamButton_ = new QPushButton("Test stream", this);
    testStreamButton_->setObjectName("testStreamButton");
    testStreamButton_->setToolTip("Check video and audio locally for eight seconds without publishing.");
    connect(testStreamButton_, &QPushButton::clicked, this, [this] { togglePublishing(true); });
    buttonLayout->addWidget(testStreamButton_);

    goLiveButton_ = new QPushButton("GO LIVE", this);
    goLiveButton_->setObjectName("goLiveButton");
    goLiveButton_->setAccessibleName("Go live");
    goLiveButton_->setFixedSize(200, 50);
    goLiveButton_->setEnabled(false);
    updateGoLiveButton();
    connect(goLiveButton_, &QPushButton::clicked, this, &MainWindow::onGoLiveClicked);
    buttonLayout->addWidget(goLiveButton_);

    buttonLayout->addStretch();
    layout->addLayout(buttonLayout);

    // Status label
    statusLabel_ = new QLabel("Select a window to capture", this);
    statusLabel_->setTextFormat(Qt::PlainText);
    statusLabel_->setObjectName("statusLabel");
    statusLabel_->setAlignment(Qt::AlignCenter);
    statusLabel_->setWordWrap(true);
    statusLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    layout->addWidget(statusLabel_);
#if defined(__linux__) || defined(_WIN32)
    audioCaptureWarningLabel_ = new QLabel(this);
    audioCaptureWarningLabel_->setObjectName("audioCaptureWarningLabel");
    audioCaptureWarningLabel_->setTextFormat(Qt::PlainText);
    audioCaptureWarningLabel_->setWordWrap(true);
    audioCaptureWarningLabel_->setAlignment(Qt::AlignCenter);
    audioCaptureWarningLabel_->setStyleSheet(QString("color: %1; padding: 6px;").arg(COLOR_YELLOW));
    audioCaptureWarningLabel_->hide();

#endif
#ifdef __APPLE__
    microphoneWarningLabel_ = new QLabel(this);
    microphoneWarningLabel_->setObjectName("microphoneWarningLabel");
    microphoneWarningLabel_->setTextFormat(Qt::PlainText);
    microphoneWarningLabel_->setWordWrap(true);
    microphoneWarningLabel_->setAlignment(Qt::AlignCenter);
    microphoneWarningLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_YELLOW));
    microphoneWarningLabel_->hide();
    layout->addWidget(microphoneWarningLabel_);
#endif

    // Operator-facing connection health
    auto *healthLayout = new QGridLayout();
    healthLayout->setHorizontalSpacing(12);
    healthLayout->setVerticalSpacing(4);
    auto *healthTitle = new QLabel("Connection Health", this);
    healthTitle->setStyleSheet(QString("color: %1; font-weight: 600;").arg(COLOR_TEXT));
    healthLayout->addWidget(healthTitle, 0, 0, 1, 2);

    connectionHealthLabel_ = new QLabel("ICE: - | Selected path: - | Peers: 0", this);
    connectionHealthLabel_->setObjectName("connectionHealthLabel");
    connectionHealthLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    connectionHealthLabel_->setWordWrap(true);
    healthLayout->addWidget(connectionHealthLabel_, 1, 0, 1, 2);

    connectionMediaLabel_ = new QLabel("Codec: - | FPS: - | Resolution: - | Bitrate: -", this);
    connectionMediaLabel_->setObjectName("connectionMediaLabel");
    connectionMediaLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    connectionMediaLabel_->setWordWrap(true);
    healthLayout->addWidget(connectionMediaLabel_, 2, 0, 1, 2);

    systemResourceLabel_ = new QLabel("System: CPU - | RAM -", this);
    systemResourceLabel_->setObjectName("systemResourceLabel");
    systemResourceLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    systemResourceLabel_->setWordWrap(true);
    healthLayout->addWidget(systemResourceLabel_, 3, 0, 1, 2);

    connectionIssueLabel_ = new QLabel("Drops/encode/video/audio send: 0/0/0/0 | Last disconnect: none", this);
    connectionIssueLabel_->setObjectName("connectionIssueLabel");
    connectionIssueLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    connectionIssueLabel_->setWordWrap(true);
    healthLayout->addWidget(connectionIssueLabel_, 4, 0, 1, 2);
    layout->addLayout(healthLayout);

    // Audio source meters
    auto *audioGrid = new QGridLayout();
    audioGrid->setHorizontalSpacing(10);
    audioGrid->setVerticalSpacing(5);
    auto *audioTitle = new QLabel("Audio Sources", this);
    audioTitle->setStyleSheet(QString("color: %1; font-weight: 600;").arg(COLOR_TEXT));
    audioGrid->addWidget(audioTitle, 0, 0, 1, 3);

    auto makeAudioMeter = [this](const QString &objectName) {
        auto *meter = new QProgressBar(this);
        meter->setObjectName(objectName);
        const QString accessibleName = objectName == "audioMeter"
            ? QStringLiteral("Mixed output audio level")
            : (objectName == "primaryAudioMeter"
                ? QStringLiteral("Primary audio source level")
                : QStringLiteral("Microphone audio level"));
        meter->setAccessibleName(accessibleName);
        meter->setAccessibleDescription("Audio level from 0 to 100 percent.");
        meter->setRange(0, 100);
        meter->setValue(0);
        meter->setTextVisible(false);
        meter->setFixedHeight(10);
        meter->setStyleSheet(QString(
            "QProgressBar { border: 1px solid #2f4254; border-radius: 4px; background: #0d1620; }"
            "QProgressBar::chunk { background-color: %1; border-radius: 3px; }").arg(COLOR_ACCENT));
        return meter;
    };

    auto makeLevelLabel = [this](const QString &objectName) {
        auto *label = new QLabel("-inf dB", this);
        label->setObjectName(objectName);
        const QString accessibleName = objectName == "audioLevelLabel"
            ? QStringLiteral("Mixed output decibel level")
            : (objectName == "primaryAudioLevelLabel"
                ? QStringLiteral("Primary audio decibel level")
                : QStringLiteral("Microphone decibel level"));
        label->setAccessibleName(accessibleName);
        label->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
        label->setMinimumWidth(70);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return label;
    };

    auto *mixedAudioLabel = new QLabel("Mixed output", this);
    mixedAudioLabel->setObjectName("mixedAudioSourceLabel");
    mixedAudioLabel->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    audioGrid->addWidget(mixedAudioLabel, 1, 0);

    audioMeter_ = makeAudioMeter("audioMeter");
    audioGrid->addWidget(audioMeter_, 1, 1);

    audioLevelLabel_ = makeLevelLabel("audioLevelLabel");
    audioGrid->addWidget(audioLevelLabel_, 1, 2);

    primaryAudioSourceLabel_ = new QLabel("Primary: -", this);
    primaryAudioSourceLabel_->setObjectName("primaryAudioSourceLabel");
    primaryAudioSourceLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    audioGrid->addWidget(primaryAudioSourceLabel_, 2, 0);

    primaryAudioMeter_ = makeAudioMeter("primaryAudioMeter");
    audioGrid->addWidget(primaryAudioMeter_, 2, 1);

    primaryAudioLevelLabel_ = makeLevelLabel("primaryAudioLevelLabel");
    audioGrid->addWidget(primaryAudioLevelLabel_, 2, 2);

    microphoneAudioSourceLabel_ = new QLabel("Mic/input: Off", this);
    microphoneAudioSourceLabel_->setObjectName("microphoneAudioSourceLabel");
    microphoneAudioSourceLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    audioGrid->addWidget(microphoneAudioSourceLabel_, 3, 0);

    microphoneAudioMeter_ = makeAudioMeter("microphoneAudioMeter");
    audioGrid->addWidget(microphoneAudioMeter_, 3, 1);

    microphoneAudioLevelLabel_ = makeLevelLabel("microphoneAudioLevelLabel");
    audioGrid->addWidget(microphoneAudioLevelLabel_, 3, 2);

    channelMeterRow_ = new QWidget(this);
    auto *channels = new QHBoxLayout(channelMeterRow_);
    channels->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < 6; ++i) {
        channels->addWidget(new QLabel(QString::number(i + 1), channelMeterRow_));
        auto *meter = channelMeters_[i] = makeAudioMeter(QString("outputChannelMeter%1").arg(i + 1));
        meter->setAccessibleName(tr("Mixed output channel %1 peak").arg(i + 1));
        meter->setAccessibleDescription(tr("Peak level from -60 to 0 dBFS"));
        meter->setToolTip(tr("Channel %1 after routing, mixing and limiting").arg(i + 1));
        meter->setRange(0, 60);
        meter->setMinimumWidth(24);
        channels->addWidget(meter, 1);
    }
    channelMeterRow_->hide();
    audioGrid->addWidget(channelMeterRow_, 4, 0, 1, 3);
    audioGrid->setColumnStretch(1, 1);
    layout->addLayout(audioGrid);

    // Share link
    shareLabel_ = new QLabel("", this);
    shareLabel_->setObjectName("shareLinkLabel");
    shareLabel_->setAlignment(Qt::AlignCenter);
    shareLabel_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    shareLabel_->setWordWrap(true);
    shareLabel_->setOpenExternalLinks(true);
    shareLabel_->setCursor(Qt::PointingHandCursor);
    layout->addWidget(shareLabel_);

    auto *shareActionsLayout = new QHBoxLayout();
    shareActionsLayout->addStretch();

    copyShareLinkButton_ = new QPushButton("Copy Link", this);
    copyShareLinkButton_->setObjectName("shareCopyButton");
    copyShareLinkButton_->setAccessibleDescription(
        "Copies the viewer link after streaming starts.");
    copyShareLinkButton_->setToolTip("Available after streaming starts");
    copyShareLinkButton_->setEnabled(false);
    connect(copyShareLinkButton_, &QPushButton::clicked, this, [this]() {
        if (copyShareLinkAction_) {
            copyShareLinkAction_->trigger();
        }
    });
    shareActionsLayout->addWidget(copyShareLinkButton_);

    openShareLinkButton_ = new QPushButton("Open Link", this);
    openShareLinkButton_->setObjectName("shareOpenButton");
    openShareLinkButton_->setAccessibleDescription(
        "Opens the viewer link after streaming starts.");
    openShareLinkButton_->setToolTip("Available after streaming starts");
    openShareLinkButton_->setEnabled(false);
    connect(openShareLinkButton_, &QPushButton::clicked, this, [this]() {
        if (openShareLinkAction_) {
            openShareLinkAction_->trigger();
        }
    });
    shareActionsLayout->addWidget(openShareLinkButton_);
    muteBroadcastButton_ = new QPushButton("Mute broadcast", this);
    muteBroadcastButton_->setObjectName("muteBroadcastButton");
    muteBroadcastButton_->setCheckable(true);
    muteBroadcastButton_->hide();
    shareActionsLayout->addWidget(muteBroadcastButton_);
    connect(muteBroadcastButton_, &QPushButton::toggled, this, [this](bool muted) {
        muteBroadcastButton_->setText(muted ? "Unmute broadcast" : "Mute broadcast");
        if (core_) core_->muteBroadcast(muted);
    });
    shareActionsLayout->addStretch();
    layout->addLayout(shareActionsLayout);

    // Stats panel (hidden initially)
    statsPanel_ = new StatsPanel(this);
    statsPanel_->setVisible(false);
    layout->addWidget(statsPanel_);
    resetOperatorHealthUi();

    auto *footerLayout = new QHBoxLayout();
    auto *updateLabel = new QLabel(tr("Update check unavailable"), this);
    updateLabel->setObjectName("updateStatusLabel");
    updateLabel->setTextFormat(Qt::PlainText);
    updateLabel->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    footerLayout->addWidget(updateLabel);
    auto *releasesLink = new QLabel(this);
    releasesLink->setObjectName("releasesLink");
    releasesLink->setText(QString("<a href=\"%1\" style=\"color: %2;\">%3</a>")
                              .arg(QString::fromLatin1(ReleasesUrl), COLOR_ACCENT, tr("Releases")));
    releasesLink->setStyleSheet("font-size: 11px;");
    releasesLink->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    releasesLink->setVisible(false);
    connect(releasesLink, &QLabel::linkActivated, this, [] {
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(ReleasesUrl)));
    });
    footerLayout->addWidget(releasesLink);
    footerLayout->addStretch();
    auto *versionLabel = new QLabel(QString("Version %1").arg(APP_VERSION_TEXT), this);
    versionLabel->setObjectName("versionLabel");
    versionLabel->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    footerLayout->addWidget(versionLabel);
    layout->addLayout(footerLayout);

    if (runtimeOptions_.systemIntegrationsEnabled) {
        QString cachePath;
        if (runtimeOptions_.persistedSettingsEnabled) {
            cachePath = runtimeOptions_.settingsDirectory.isEmpty()
                ? QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/GameCapture/update-check.ini"
                : QDir(runtimeOptions_.settingsDirectory).filePath("update-check.ini");
        }
        auto *checker = new UpdateChecker(APP_VERSION_TEXT, cachePath, this);
        const auto refreshUpdateStatus = [checker, updateLabel, releasesLink] {
            const auto &result = checker->result();
            switch (result.status) {
            case UpdateStatus::UpToDate:
                updateLabel->setText(tr("You\u2019re up to date"));
                break;
            case UpdateStatus::Available:
                updateLabel->setText(tr("New version available: v%1").arg(result.version));
                break;
            case UpdateStatus::Checking:
                updateLabel->setText(tr("Checking for updates\u2026"));
                break;
            case UpdateStatus::Unavailable:
                updateLabel->setText(tr("Update check unavailable"));
                break;
            case UpdateStatus::NoCompatibleDownload:
#ifdef __linux__
                updateLabel->setText(tr("Latest release has no compatible Linux download"));
#else
                updateLabel->setText(tr("Latest release has no Apple Silicon download"));
#endif
                break;
            }
            releasesLink->setVisible(result.status == UpdateStatus::Available);
        };
        connect(checker, &UpdateChecker::statusChanged, this, refreshUpdateStatus);
        refreshUpdateStatus();
    }

    layout->addStretch();

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setObjectName("mainScrollArea");
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setWidget(content);
#if defined(__linux__) || defined(_WIN32)
    // Keep audio failures visible even while the operator scrolls settings or
    // connection status changes independently of capture health.
    auto *central = new QWidget(this);
    auto *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->addWidget(audioCaptureWarningLabel_);
    centralLayout->addWidget(scrollArea, 1);
    setCentralWidget(central);
#else
    setCentralWidget(scrollArea);
#endif
    resize(980, 720);
    setMinimumSize(760, 520);

}

void MainWindow::setupTrayIcon() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        spdlog::warn("[UI] System tray unavailable; disabling Minimize To Tray On Close");
        minimizeToTrayOnClose_ = false;
        if (minimizeToTrayOnCloseAction_) {
            QSignalBlocker blocker(minimizeToTrayOnCloseAction_);
            minimizeToTrayOnCloseAction_->setChecked(false);
            minimizeToTrayOnCloseAction_->setEnabled(false);
            minimizeToTrayOnCloseAction_->setToolTip("System tray is unavailable on this system");
        }
        return;
    }

    trayIcon_ = new QSystemTrayIcon(this);
    trayBaseIcon_ = QIcon(":/icons/logo.png");
    if (trayBaseIcon_.isNull()) {
        trayBaseIcon_ = QIcon(":/icons/vdoninja.ico");
    }
    if (trayBaseIcon_.isNull()) {
        trayBaseIcon_ = windowIcon();
    }
    if (trayBaseIcon_.isNull()) {
        trayBaseIcon_ = qApp->windowIcon();
    }
    if (trayBaseIcon_.isNull()) {
        trayBaseIcon_ = makeBrandTrayFallbackIcon();
    }
    trayIcon_->setIcon(trayBaseIcon_);
    trayIcon_->setToolTip(APP_TRAY_IDLE);

    trayMenu_ = new QMenu(this);

    showHideAction_ = trayMenu_->addAction("Hide");
    connect(showHideAction_, &QAction::triggered, this, [this]() {
        if (isVisible()) {
            hide();
            showHideAction_->setText("Show");
        } else {
            show();
            raise();
            activateWindow();
            showHideAction_->setText("Hide");
        }
    });

    trayMenu_->addSeparator();

    goLiveAction_ = trayMenu_->addAction("Go Live");
    goLiveAction_->setEnabled(false);
    connect(goLiveAction_, &QAction::triggered, this, &MainWindow::onGoLiveClicked);

    copyShareLinkTrayAction_ = trayMenu_->addAction("Copy Share Link");
    copyShareLinkTrayAction_->setEnabled(false);
    connect(copyShareLinkTrayAction_, &QAction::triggered, this, &MainWindow::copyShareLink);

    openShareLinkTrayAction_ = trayMenu_->addAction("Open Share Link");
    openShareLinkTrayAction_->setEnabled(false);
    connect(openShareLinkTrayAction_, &QAction::triggered, this, [this]() {
        if (!core_) {
            return;
        }
        const QString shareLink = QString::fromStdString(core_->getShareLink());
        if (shareLink.isEmpty()) {
            return;
        }
        QDesktopServices::openUrl(QUrl(shareLink));
    });

    trayMenu_->addSeparator();

    auto *quitAction = trayMenu_->addAction("Quit");
    connect(quitAction, &QAction::triggered, this, [this]() {
        requestQuit();
    });

    trayIcon_->setContextMenu(trayMenu_);
    connect(trayIcon_, &QSystemTrayIcon::activated, this, &MainWindow::onTrayIconActivated);
    trayIcon_->show();
    if (!trayIcon_->isVisible()) {
        spdlog::warn("[UI] Tray icon failed to become visible after setup");
    }
    updateTrayLiveIndicator(false);
}

void MainWindow::applyDarkTheme() {
    QString styleSheet = QString(R"(
        QMainWindow, QWidget {
            background-color: %1;
            color: %2;
        }
        QLineEdit, QComboBox, QSpinBox {
            background-color: %3;
            color: %2;
            border: 1px solid #50667b;
            border-radius: 4px;
            padding: 6px 8px;
            min-height: 20px;
        }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus {
            border-color: %4;
        }
        QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled {
            background-color: #0d141b;
            color: #667b8f;
            border-color: #2c3d4d;
        }
        QCheckBox {
            color: %2;
            spacing: 8px;
            border: 1px solid transparent;
            border-radius: 3px;
            padding: 2px;
        }
        QCheckBox:focus {
            border-color: %4;
        }
        QCheckBox:disabled {
            color: #5f7285;
        }
        QCheckBox[locked="true"] {
            color: #5f7285;
        }
        QCheckBox::indicator {
            width: 14px;
            height: 14px;
        }
        QCheckBox::indicator:unchecked {
            border: 1px solid #70859a;
            background-color: #0d1620;
        }
        QCheckBox::indicator:disabled,
        QCheckBox[locked="true"]::indicator {
            border: 1px solid #3b4f62;
            background-color: #0b1520;
        }
        QCheckBox::indicator:checked {
            border: 1px solid %4;
            background-color: %4;
            image: url(:/icons/checkmark.xpm);
        }
        QCheckBox[locked="true"]::indicator:checked {
            border: 1px solid #3b4f62;
            background-color: #1d2f42;
        }
        QComboBox::drop-down {
            border: none;
            width: 20px;
        }
        QComboBox::down-arrow {
            image: url(:/icons/chevron-down.xpm);
            width: 12px;
            height: 8px;
        }
        QSpinBox::up-button, QSpinBox::down-button {
            subcontrol-origin: border;
            width: 24px;
            border-left: 1px solid #50667b;
        }
        QSpinBox::up-button {
            subcontrol-position: top right;
        }
        QSpinBox::down-button {
            subcontrol-position: bottom right;
        }
        QSpinBox::up-arrow {
            image: url(:/icons/chevron-up.xpm);
            width: 12px;
            height: 8px;
        }
        QSpinBox::down-arrow {
            image: url(:/icons/chevron-down.xpm);
            width: 12px;
            height: 8px;
        }
        QComboBox QAbstractItemView {
            background-color: %3;
            color: %2;
            selection-background-color: %4;
            selection-color: %6;
        }
        QListWidget {
            background-color: %3;
            color: %2;
            border: 1px solid #50667b;
            border-radius: 4px;
        }
        QListWidget::item {
            padding: 4px;
            border-radius: 4px;
        }
        QListWidget::item:selected {
            background-color: #16435a;
            color: %2;
            border: 2px solid %4;
        }
        QListWidget::item:hover {
            background-color: #162634;
        }
        QWidget#itemWidget {
            background-color: transparent;
            border: 2px solid transparent;
            border-radius: 4px;
        }
        QWidget#itemWidget[selectedSource="true"] {
            background-color: #16435a;
            border-color: %4;
        }
        QWidget#itemWidget QLabel {
            background-color: transparent;
        }
        QPushButton {
            background-color: %4;
            color: %6;
            border: 1px solid #56dcff;
            border-radius: 4px;
            padding: 8px 16px;
            font-weight: bold;
        }
        QPushButton:hover:enabled {
            background-color: %5;
        }
        QPushButton:focus {
            border: 2px solid %6;
            padding: 7px 15px;
        }
        QPushButton:disabled {
            background-color: #1c2630;
            color: #708399;
            border: 1px solid #3c4c5b;
        }
        QPushButton#testStreamButton:enabled {
            background-color: %3;
            color: %2;
            border-color: #50667b;
        }
        QPushButton#testStreamButton:hover:enabled, QPushButton#testStreamButton:focus:enabled {
            border-color: %4;
        }
        QPushButton#goLiveButton {
            font-size: 14px;
        }
        QFrame#previewFrame {
            border: 1px solid #50667b;
            border-radius: 8px;
            background-color: #0e1822;
        }
        QLabel {
            color: %2;
        }
        QScrollBar:vertical {
            background-color: %3;
            width: 12px;
            border-radius: 6px;
        }
        QScrollBar::handle:vertical {
            background-color: #667d92;
            border-radius: 6px;
            min-height: 20px;
        }
        QScrollBar::handle:vertical:hover {
            background-color: #89a2ba;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
        QMenu {
            background-color: %3;
            color: %2;
            border: 1px solid #50667b;
        }
        QMenu::item:selected {
            background-color: %4;
            color: %6;
        }
        QMenu::item:disabled {
            color: #667b8f;
        }
        QMenuBar {
            background-color: #0d151f;
        }
        QMenuBar::item:selected {
            background-color: #162634;
        }
        QToolTip {
            background-color: #142332;
            color: %2;
            border: 1px solid #6e879e;
            padding: 4px;
        }
    )").arg(
        COLOR_BG,
        COLOR_TEXT,
        COLOR_INPUT,
        COLOR_ACCENT,
        COLOR_ACCENT_HOVER,
        COLOR_ACCENT_TEXT);

    qApp->setStyleSheet(styleSheet);
}

#ifdef _WIN32
bool MainWindow::gamePickerEnabled() const {
    return outputSelect_ && outputSelect_->currentData() == "vdo" &&
        sourceModeSelect_->currentData() == "window" && platform::capabilities().canPublish();
}

void MainWindow::cancelGameWait() {
    if (!gameWait_) return;
    gameWait_->stop();
    gameWait_->deleteLater();
    gameWait_ = nullptr;
    setConfigControlsEnabled(true);
    windowListWidget_->setAutoRefreshEnabled(true);
    updateGoLiveButton();
    updateSourceStatus();
}

void MainWindow::waitForGame(const video::GameSelection &game) {
    // No devices or signaling until the player returns to the game.
    gameWait_ = new QTimer(this);
    setConfigControlsEnabled(false);
    windowListWidget_->setAutoRefreshEnabled(false);
    updateGoLiveButton();
    updateStatus(game.fullscreenOnly ? "Waiting for an approved fullscreen game" :
        "Waiting for the game. Open or restore it to go live.", "connecting");
    connect(gameWait_, &QTimer::timeout, this, [this, game, prior = video::GameWindow{}]() mutable {
        auto current = video::identifyGameWindow(game.selected.id);
        if (!game.selected.sameInstance(current)) {
            if (!game.follow) {
                cancelGameWait();
                updateStatus("The game closed. Select the new window.", "error");
                return;
            }
            current = game.findReplacement();
        } else if (game.follow && (current.minimized || (game.fullscreenOnly && !current.fullscreen))) {
            current = game.findReplacement();
        }
        if (!current.pid || current.minimized || (game.fullscreenOnly && !current.fullscreen)) {
            prior = {};
            return;
        }
        if (!current.sameInstance(prior)) { prior = current; return; }
        cancelGameWait();
        refreshWindowList();
        if (!windowListWidget_->selectWindowId(QString::fromStdString(current.id)) ||
            !current.sameInstance(video::identifyGameWindow(current.id))) {
            updateStatus("Select the game again to go live.", "error");
            return;
        }
        auto ready = game;
        ready.firstWindow = current;
        togglePublishing(false, false, std::move(ready));
    });
    gameWait_->start(400);
}
#endif

void MainWindow::onWindowSelected(const QString &windowId) {
    selectedWindowId_ = windowId;
#ifdef _WIN32
    selectedGame_ = gamePickerEnabled() && !windowId.isEmpty()
        ? video::identifyGameWindow(windowId.toStdString()) : video::GameWindow{};
#endif
    if (!windowId.isEmpty() && sourceModeSelect_->currentData().toString() == "spout") {
        restoreSpoutSelection_ = false;
        // A live Chunkcast selection is a preview until Switch source succeeds.
        if (!(isLive_ && chunkcastSelected()) && windowId != preferredSpoutSender_) {
            preferredSpoutSender_ = windowId;
            savePersistedSettings();
        }
    }
    refreshSelectedWindowPreview();
    updateGoLiveButton();
#ifdef __linux__
    // A camera that becomes inaccessible disappears on automatic refresh.
    // Clear its selection and disable startup, but keep the actionable error
    // until the user selects a source or starts another explicit operation.
    if (selectedWindowId_.isEmpty() && statusIsError_ && sourceModeSelect_ &&
        sourceModeSelect_->currentData().toString() == "camera") {
        return;
    }
#endif
    if (isLive_ && chunkcastSelected()) return;
    updateSourceStatus();
}

void MainWindow::updateSourceStatus() {
#ifdef _WIN32
    if (gamePickerEnabled() && selectedGame_.minimized) {
        updateStatus("Click Go Live, then return to your game.", "ready");
        return;
    }
#endif
    if (!selectedWindowId_.isEmpty()) {
        const QString sourceMode = sourceModeSelect_ ? sourceModeSelect_->currentData().toString() : QString("window");
        updateStatus(
#ifdef __APPLE__
            sourceMode == "syphon" ? "Ready to capture Syphon sender" :
#endif
            sourceMode == "spout"
                ? "Ready to capture Spout2 sender"
                : (sourceMode == "camera"
                    ? "Ready to capture camera"
                    : "Ready to go live"),
            "ready");
    } else {
        const QString sourceMode = sourceModeSelect_ ? sourceModeSelect_->currentData().toString() : QString("window");
        updateStatus(
#ifdef __APPLE__
            sourceMode == "syphon" ? "Select a Syphon sender" :
#endif
            sourceMode == "spout"
                ? "Select a Spout2 sender"
                : (sourceMode == "camera"
                    ? "Select a camera"
                    : "Select a window to capture"),
            "idle");
    }
}

void MainWindow::onRefreshWindows() {
    if (windowListWidget_) {
        windowListWidget_->requestThumbnailRefresh();
    }
    refreshWindowList();
    // Refreshing video sources must not drop a live input or disable its mute control.
    if (configControlsEnabled_) refreshMicrophoneDevices();
#ifdef __linux__
    refreshAudioApplications();
#endif
    refreshSelectedWindowPreview();
}

void MainWindow::onAutoRefreshWindows() {
    refreshWindowList();
}

void MainWindow::showSpoutSenders(std::vector<versus::video::WindowInfo> senders) {
    spoutSenders_ = std::move(senders);
    windowListWidget_->setWindowList(spoutSenders_);
    // A missing sender can appear on a later refresh. Never substitute a
    // numbered neighbour, override a manual selection or start publishing.
    if (restoreSpoutSelection_ && selectedWindowId_.isEmpty() &&
        !isLive_ && !startInProgress_ && !stopInProgress_) {
        windowListWidget_->selectWindowId(preferredSpoutSender_);
    }
}

void MainWindow::refreshWindowList() {
#ifdef _WIN32
    if (gameWait_) return;
#endif
    if (!platform::capabilities().canCapture()) {
        windowListWidget_->setHeaderText("Capture unavailable");
        windowListWidget_->setEmptyText(platform::capabilities().unavailableReason);
        windowListWidget_->setWindowList({});
        selectedWindowId_.clear();
        updateStatus("Capture unavailable", "idle");
        return;
    }
    if (core_) {
        const QString sourceMode = sourceModeSelect_ ? sourceModeSelect_->currentData().toString() : QString("window");
#ifdef __APPLE__
        windowListWidget_->setSyphonModeEnabled(sourceMode == "syphon");
        if (sourceMode == "syphon") {
            windowListWidget_->setHeaderText("Select Syphon Sender:");
            windowListWidget_->setEmptyText("No Syphon senders detected. Enable Syphon output in the sending app, keep it running, then Refresh.");
            const auto senders = core_->listSyphonServers();
            windowListWidget_->setWindowList(senders);
            if (selectedWindowId_.isEmpty()) {
                updateStatus(senders.empty() ? "Waiting for Syphon sender" : "Select a Syphon sender", "idle");
            }
        } else
#endif
        if (sourceMode == "spout") {
            windowListWidget_->setSpoutModeEnabled(true);
            windowListWidget_->setCameraModeEnabled(false);
            windowListWidget_->setHeaderText("Select Spout2 Sender:");
            windowListWidget_->setEmptyText(
                "No Spout2 senders detected. Enable Spout output in the avatar app, keep it running, then Refresh.");
            showSpoutSenders(core_->listSpoutSenders());
            if (selectedWindowId_.isEmpty()) {
                updateStatus(spoutSenders_.empty() ? "Waiting for Spout2 sender" : "Select a Spout2 sender", "idle");
            }
        } else if (sourceMode == "camera") {
            windowListWidget_->setSpoutModeEnabled(false);
            windowListWidget_->setCameraModeEnabled(true);
            windowListWidget_->setHeaderText("Select Camera / Webcam:");
            windowListWidget_->setEmptyText(
#ifdef __APPLE__
                "No cameras detected. Connect a camera, check System Settings > Privacy & Security > Camera, then Refresh.");
#elif defined(__linux__)
                "No cameras found. Check connection and permissions, then Refresh.");
#else
                "No cameras detected. Connect a camera, allow desktop camera access in Windows Settings, then Refresh.");
#endif
            auto cameras = core_->listCameras();
            windowListWidget_->setWindowList(cameras);
            if (selectedWindowId_.isEmpty()
#ifdef __linux__
                && !statusIsError_
#endif
            ) {
                updateStatus(cameras.empty() ? "Waiting for camera" : "Select a camera", "idle");
            }
        } else {
            windowListWidget_->setSpoutModeEnabled(false);
            windowListWidget_->setCameraModeEnabled(false);
            windowListWidget_->setHeaderText("Select Game/Window:");
            windowListWidget_->setEmptyText("No windows detected. Launch a game and click Refresh.");
#ifdef _WIN32
            auto windows = gamePickerEnabled() ? video::WindowCapture::pickerWindows() : core_->listWindows();
#else
            auto windows = core_->listWindows();
#endif
#ifdef __APPLE__
            const auto captureStatus = platform::screenCaptureStatus();
            if (!captureStatus.empty()) windowListWidget_->setEmptyText(QString::fromStdString(captureStatus));
#endif
            windowListWidget_->setWindowList(windows);
#ifdef _WIN32
            if (gamePickerEnabled() && selectedGame_.pid && !isLive_ && !startInProgress_) {
                const auto current = video::identifyGameWindow(selectedGame_.id);
                if (current.sameInstance(selectedGame_) && current.minimized != selectedGame_.minimized) {
                    selectedGame_.minimized = current.minimized;
                    if (!invalidField_) updateSourceStatus();
                }
            }
#endif
            if (selectedWindowId_.isEmpty()) {
                updateStatus(windows.empty() ? "Waiting for window" : "Select a window to capture", "idle");
            }
        }
    }
}

#ifdef __linux__
void MainWindow::refreshCommunicationsOutputs(const QString &preferredId) {
    if (!communicationsOutputSelect_) return;
    const auto selected = preferredId.isNull() ? communicationsOutputSelect_->currentData().toString() : preferredId;
    QSignalBlocker blocker(communicationsOutputSelect_);
    communicationsOutputSelect_->clear();
    communicationsOutputSelect_->addItem("Choose a communications output", QString());
    if (core_) for (const auto &device : core_->listAudioOutputDevices())
        communicationsOutputSelect_->addItem(QString::fromStdString(device.name), QString::fromStdString(device.id));
    int index = communicationsOutputSelect_->findData(selected);
    if (index < 0 && !selected.isEmpty()) {
        communicationsOutputSelect_->addItem("Selected output unavailable; choose again", selected);
        index = communicationsOutputSelect_->count() - 1;
    }
    communicationsOutputSelect_->setCurrentIndex(index >= 0 ? index : 0);
}
void MainWindow::refreshAudioApplications() {
    if (!audioApplicationSelect_) return;
    const auto selected = audioApplicationSelect_->currentData().toUInt();
    const auto birth = audioApplicationSelect_->currentData(Qt::UserRole + 1).toULongLong();
    const auto label = audioApplicationSelect_->currentText();
    QSignalBlocker blocker(audioApplicationSelect_);
    audioApplicationSelect_->clear();
    const bool wayland = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") ||
        qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland";
    audioApplicationSelect_->addItem(wayland ? "Choose an audio app" : "Selected X11 window (automatic)", 0u);
    audio::WindowAudioCaptureCore capture;
    for (const auto &session : capture.GetAudioSessions()) {
        const auto name = session.displayName.empty() ? session.executableName : session.displayName;
        audioApplicationSelect_->addItem(QString::fromStdString(name) + " (PID " + QString::number(session.processId) + ")", session.processId);
        audioApplicationSelect_->setItemData(audioApplicationSelect_->count() - 1, QVariant::fromValue<qulonglong>(session.processStartTime), Qt::UserRole + 1);
    }
    int index = audioApplicationSelect_->findData(selected);
    if (selected && (index < 0 || audioApplicationSelect_->itemData(index, Qt::UserRole + 1).toULongLong() != birth)) {
        // Keep the obsolete identity explicit. Never replace a chosen app with
        // another process, even if its name or PID happens to match.
        audioApplicationSelect_->addItem(label + " [unavailable; select again]", selected);
        index = audioApplicationSelect_->count() - 1;
        audioApplicationSelect_->setItemData(index, QVariant::fromValue<qulonglong>(birth), Qt::UserRole + 1);
    }
    audioApplicationSelect_->setCurrentIndex(index >= 0 ? index : 0);
}
#endif

// Keep the original six-slot keys so existing routes survive upgrades.
static QString inputRouteKey(const QString &id, int channels) {
    return channels == 6 ? id : QString("channels:%1:").arg(channels) + id;
}

void MainWindow::refreshMicrophoneDevices(const QString &preferredDeviceId) {
    if (!microphoneDeviceSelect_) {
        return;
    }

    const QString preferred = preferredDeviceId.isNull()
        ? (microphoneDeviceSelect_->count() ? microphoneDeviceSelect_->currentData().toString() : QString("none"))
        : preferredDeviceId;
    QSignalBlocker blocker(microphoneDeviceSelect_);
    microphoneDeviceSelect_->clear();
    microphoneDeviceSelect_->addItem("No microphone", QVariant(QString("none")));
    if (!platform::capabilities().microphoneCapture) {
        microphoneDeviceSelect_->setEnabled(false);
        return;
    }
    microphoneDeviceSelect_->addItem(QString::fromUtf8(platform::capabilities().name) + " default microphone/input", QVariant(QString()));
    microphoneDeviceSelect_->setItemData(
        1,
        "Uses the current system default input device at the moment capture starts.",
        Qt::ToolTipRole);

    if (core_) {
        const auto devices = core_->listAudioInputDevices();
        for (const auto &device : devices) {
            const int index = microphoneDeviceSelect_->count();
            microphoneDeviceSelect_->addItem(audioDeviceLabel(device), QVariant(QString::fromStdString(device.id)));
            QString tooltip = QString::fromStdString(device.name);
            if (device.sampleRate > 0 && device.channels > 0) {
                tooltip += QString("\nNative format: %1 Hz, %2 channel(s)")
                    .arg(device.sampleRate)
                    .arg(device.channels);
                if (device.bitsPerSample > 0) {
                    tooltip += QString(", %1-bit %2")
                        .arg(device.validBitsPerSample > 0
                            ? device.validBitsPerSample
                            : device.bitsPerSample)
                        .arg(device.floatingPoint ? "float" : "PCM");
                    if (device.validBitsPerSample > 0 &&
                        device.validBitsPerSample != device.bitsPerSample) {
                        tooltip += QString(" in a %1-bit container")
                            .arg(device.bitsPerSample);
                    }
                }
                tooltip += ".";
                if (device.sampleRate != 48000 ||
                    device.channels != 2 ||
                    device.bitsPerSample != 32 ||
                    !device.floatingPoint) {
                    tooltip += "\nGame Capture will convert this input to 48 kHz for mixing and Opus encoding.";
                }
            }
            microphoneDeviceSelect_->setItemData(index, tooltip, Qt::ToolTipRole);
        }
    }

    int preferredIndex = microphoneDeviceSelect_->findData(preferred);
#ifdef __linux__
    // An unavailable audio service cannot enumerate even a still-connected
    // input. Retain the explicit ID so refresh/relaunch does not erase the
    // user's choice or route a later start to a different microphone.
    if (preferredIndex < 0 && !preferred.isEmpty() && preferred != "none") {
        preferredIndex = microphoneDeviceSelect_->count();
        microphoneDeviceSelect_->addItem("Selected input unavailable; choose again", preferred);
        microphoneDeviceSelect_->setItemData(preferredIndex,
            "The selected input is unavailable. Reconnect it or choose another input. "
            "No replacement microphone will be opened.", Qt::ToolTipRole);
    }
#endif
    microphoneDeviceSelect_->setCurrentIndex(preferredIndex >= 0 ? preferredIndex : 0);
    // Refresh blocks combo signals. A disconnected selected device can now
    // resolve to None, so also clear the routing state instead of accidentally
    // opening the Windows default mic behind a "No microphone" label.
    if (microphoneDeviceSelect_->currentData().toString() == "none") {
        if (includeMicrophoneCheck_) includeMicrophoneCheck_->setChecked(false);
        if (audioSourceSelect_ && audioSourceSelect_->currentData().toString() == "default-microphone")
            audioSourceSelect_->setCurrentIndex(audioSourceSelect_->findData("none"));
        if (microphoneMuteButton_) microphoneMuteButton_->setEnabled(false);
    }
    if (inputRoutingButton_) updateAudioEncodingControls();
}

QString MainWindow::effectiveCodecValue() const {
    // External destinations always use H.264. Keep the VDO.Ninja selection for switching back.
    if (!codecSelect_ || (outputSelect_ && outputSelect_->currentData().toString() != "vdo"))
        return QStringLiteral("h264");
    return codecSelect_->currentData().toString();
}

bool MainWindow::alphaWorkflowEffectiveForSelectedCodec() const {
    if (outputSelect_ && outputSelect_->currentData().toString() != "vdo") return false;
    if (alphaTransportSelect_ && alphaTransportSelect_->currentData().toString() == "browser") return false;
    if (!alphaWorkflowCheck_ || !alphaWorkflowCheck_->isChecked()) {
        return false;
    }
#ifdef __APPLE__
    if (sourceModeSelect_ && sourceModeSelect_->currentData().toString() != "window" &&
        sourceModeSelect_->currentData().toString() != "syphon") return false;
#endif
    return codecSupportsAlphaWorkflow(codecFromUiValue(effectiveCodecValue()));
}

QString MainWindow::textureAlphaPreviewText() const {
    if (browserAlphaEffectiveForSelectedCodec()) return "Browser alpha: use an updated VDO.Ninja viewer";
    if (alphaWorkflowEffectiveForSelectedCodec()) {
        if (codecSelect_->currentData().toString() == "av1") return "Experimental AV1 alpha";
        return "True alpha requires VDO.Ninja OBS plugin";
    }
    if (alphaBackgroundModeSelect_ && alphaBackgroundModeSelect_->currentData().toString() == "chroma")
        return QString("Chroma output over %1").arg(colorToHex(alphaBackgroundColor_));
    if (outputSelect_ && outputSelect_->currentData().toString() != "vdo") {
        if (alphaBackgroundModeSelect_ && alphaBackgroundModeSelect_->currentData().toString() == "opaque")
            return QString("Opaque background %1").arg(colorToHex(alphaBackgroundColor_));
        return "For transparency: use a chroma background";
    }
    return "For transparency: enable alpha or a chroma background";
}

bool MainWindow::browserAlphaEffectiveForSelectedCodec() const {
#ifdef __APPLE__
    if (sourceModeSelect_ && sourceModeSelect_->currentData().toString() != "window" &&
        sourceModeSelect_->currentData().toString() != "syphon") return false;
#endif
    if (outputSelect_ && outputSelect_->currentData().toString() != "vdo") return false;
    return alphaWorkflowCheck_ && alphaWorkflowCheck_->isChecked() && alphaTransportSelect_ &&
        alphaTransportSelect_->currentData().toString() == "browser" && codecSelect_ &&
        codecFromUiValue(codecSelect_->currentData().toString()) == versus::video::VideoCodec::H264;
}

versus::video::EncoderConfig MainWindow::buildEncoderConfigFromUi(
    int width,
    int height,
    int fps,
    int bitrate,
    const QString &encoderOverride) const {
    const QString encoderMode = encoderOverride.isEmpty() ? encoderSelect_->currentData().toString() : encoderOverride;
    versus::video::EncoderConfig config;
    config.codec = codecFromUiValue(effectiveCodecValue());
    config.enableAlpha = alphaWorkflowEffectiveForSelectedCodec();
    config.packedAlpha = browserAlphaEffectiveForSelectedCodec();
    config.spoutPremultiplied = spoutPremultipliedCheck_->isChecked();
    config.width = width;
    config.height = height;
    config.frameRate = fps > 0 ? fps : versus::defaults::VideoFps;
    config.bitrate = bitrate > 0 ? bitrate : versus::defaults::VideoBitrateKbps;
    config.minBitrate = std::max(500, config.bitrate / 2);
    config.maxBitrate = config.bitrate;
    config.gopSize = config.frameRate;
    config.ffmpegPath = ffmpegPathInput_
        ? ffmpegPathInput_->text().trimmed().toStdString()
        : std::string();
    // Trimmed so stray spaces do not count as custom options (browser alpha rejects any).
    config.ffmpegOptions = ffmpegOptionsInput_
        ? ffmpegOptionsInput_->text().trimmed().toStdString()
        : std::string();
    config.alphaBackgroundMode = alphaBackgroundModeFromUiValue(
        alphaBackgroundModeSelect_
            ? alphaBackgroundModeSelect_->currentData().toString()
            : QString("none"));
#ifdef __APPLE__
    if (sourceModeSelect_ && sourceModeSelect_->currentData().toString() != "window" &&
        sourceModeSelect_->currentData().toString() != "syphon") {
        config.alphaBackgroundMode = versus::video::AlphaBackgroundMode::None;
    }
#endif
    config.alphaBackgroundRed = static_cast<uint8_t>(
        std::clamp(alphaBackgroundColor_.red(), 0, 255));
    config.alphaBackgroundGreen = static_cast<uint8_t>(
        std::clamp(alphaBackgroundColor_.green(), 0, 255));
    config.alphaBackgroundBlue = static_cast<uint8_t>(
        std::clamp(alphaBackgroundColor_.blue(), 0, 255));

    if (config.enableAlpha || config.packedAlpha) {
        config.alphaBackgroundMode = versus::video::AlphaBackgroundMode::None;
    }

    if (encoderMode == "videotoolbox") {
        config.preferredHardware = versus::video::HardwareEncoder::VideoToolbox;
        config.explicitEncoderSelection = true;
    } else if (encoderMode == "nvenc") {
        config.preferredHardware = versus::video::HardwareEncoder::NVENC;
        config.explicitEncoderSelection = true;
    } else if (encoderMode == "ffmpeg_nvenc") {
        config.preferredHardware = versus::video::HardwareEncoder::NVENC;
        config.explicitEncoderSelection = true;
        config.forceFfmpegNvenc = true;
    } else if (encoderMode == "qsv") {
        config.preferredHardware = versus::video::HardwareEncoder::QuickSync;
        config.explicitEncoderSelection = true;
    } else if (encoderMode == "amf") {
        config.preferredHardware = versus::video::HardwareEncoder::AMF;
        config.explicitEncoderSelection = true;
#ifdef __linux__
    } else if (encoderMode == "vaapi" || encoderMode == "v4l2") {
        config.preferredHardware = encoderMode == "vaapi" ? video::HardwareEncoder::VAAPI : video::HardwareEncoder::V4L2;
        config.explicitEncoderSelection = true;
#endif
    } else if (encoderMode == "software") {
        config.preferredHardware = versus::video::HardwareEncoder::None;
        config.explicitEncoderSelection = true;
    } else {
        config.preferredHardware = versus::video::EncoderConfig{}.preferredHardware;
        config.explicitEncoderSelection = false;
    }
    if (outputSelect_ && outputSelect_->currentData().toString() != "vdo") {
        config.bFrames = 0;
    }
#ifdef _WIN32
    // Saved options for Advanced or muxed output do not apply when their
    // controls are disabled. Chunkcast still exposes its MP4 helper path.
    if ((outputSelect_->currentData() == "vdo" || outputSelect_->currentData() == "whip" || chunkcastSelected()) &&
        config.codec == video::VideoCodec::H264 && !config.enableAlpha && !config.packedAlpha &&
        (encoderMode == "auto" || encoderMode == "nvenc" || encoderMode == "software")) {
        config.ffmpegOptions.clear();
        if (!chunkcastSelected()) config.ffmpegPath.clear();
    }
#elif defined(__APPLE__) || defined(__linux__)
    // Keep saved software tuning without passing it to native H.264/HEVC encoders,
    // including destinations which select H.264 above.
    if (!config.packedAlpha && config.codec != versus::video::VideoCodec::VP9 &&
        config.codec != versus::video::VideoCodec::AV1)
        config.ffmpegOptions.clear();
#endif
    return config;
}

versus::app::StartOptions MainWindow::buildStartOptionsFromUi() const {
    const QString streamTargetRaw = streamIdInput_
        ? streamIdInput_->text().trimmed()
        : QString();
    const ParsedStreamTarget parsedTarget = parseStreamTargetInput(streamTargetRaw);

    versus::app::StartOptions options;
    options.output = outputConfigFromUi();
    if (options.output.protocol == output::Protocol::Chunkcast) options.server.clear();
    options.streamId = (parsedTarget.isUrl ? invitationStreamId_ : parsedTarget.streamId).toStdString();
    options.room = roomInput_->text().trimmed().toStdString();
    options.password = passwordInput_->text().trimmed().toStdString();
    options.label = labelInput_ ? labelInput_->text().toStdString() : std::string();
    if (options.output.protocol == output::Protocol::VdoNinja)
        options.groups = normalizedGroups(groupsInput_->text()).toStdString();
    options.maxViewers = viewerLimitSpin_ ? viewerLimitSpin_->value() : 10;
    options.roomModeLqEnabled = roomModeLqPreference_;
    options.freshFrames = options.output.protocol == output::Protocol::VdoNinja && freshFramesCheck_->isChecked();
    if (options.output.protocol == output::Protocol::Chunkcast && !options.output.audioOnly)
        options.freshFrames = chunkcastFreshFramesCheck_->isChecked();
    options.protectAudio = options.output.protocol == output::Protocol::VdoNinja && protectAudioCheck_->isChecked();
    options.adaptiveBitrate = options.output.protocol == output::Protocol::VdoNinja && adaptiveBitrateCheck_->isEnabled() && adaptiveBitrateCheck_->isChecked();
    options.viewerFallback = options.output.protocol == output::Protocol::VdoNinja && options.room.empty() &&
        viewerFallbackCheck_->isEnabled() && viewerFallbackCheck_->isChecked();
    options.allowLiveTuning = runtimeOptions_.allowLiveTuning;
    options.videoFec = options.output.protocol == output::Protocol::VdoNinja && videoFecCheck_->isEnabled() && videoFecCheck_->isChecked();
    options.videoPacing = options.output.protocol == output::Protocol::VdoNinja && videoPacingCheck_->isChecked();
    options.iceMode = iceModeFromUiValue(
        iceModeSelect_ ? iceModeSelect_->currentData().toString() : QString("all"));
    options.remoteControlEnabled = remoteControlCheck_ ? remoteControlCheck_->isChecked() : false;
    options.remoteControlToken = remoteControlTokenInput_
        ? remoteControlTokenInput_->text().trimmed().toStdString()
        : std::string();
    if (options.output.protocol != output::Protocol::VdoNinja) {
        options.room.clear(); options.streamId.clear(); options.password.clear();
        options.remoteControlEnabled = false; options.remoteControlToken.clear();
        options.roomModeLqEnabled = false;
    }
    return options;
}

void MainWindow::rebuildProfilesMenu() {
    profilesMenu_->clear();
    // Only media settings belong to a profile. Keep the selected source,
    // microphone, destination, credentials and local executable paths intact.
    const QList<QComboBox *> choices{fpsSelect_, cameraResolutionSelect_, cameraFpsSelect_,
        bitrateSelect_, encoderSelect_, codecSelect_, audioChannelsSelect_, audioCodecSelect_};
    const QList<QSpinBox *> numbers{customBitrateSpin_, audioBitrateSpin_, primaryAudioGainSpin_,
        microphoneAudioGainSpin_};
    const QList<QCheckBox *> switches{audioLimiterCheck_, audioRedCheck_, freshFramesCheck_,
        protectAudioCheck_, adaptiveBitrateCheck_, viewerFallbackCheck_, videoFecCheck_, videoPacingCheck_};
    auto profiles = makeUiSettings().value("streamProfiles").toMap();
    auto *save = profilesMenu_->addAction("Save current settings...");
    connect(save, &QAction::triggered, this, [this, choices, numbers, switches, profiles]() mutable {
        const auto resolution = canonicalResolution(resolutionSelect_->currentText());
        if (resolution.isEmpty()) { updateStatus("Enter a valid resolution first.", "error"); return; }
        const auto name = QInputDialog::getText(this, "Save stream profile", "Profile name").trimmed();
        if (name.isEmpty() || !configControlsEnabled_) return;
        if (profiles.contains(name) && QMessageBox::question(this, "Replace profile",
                "Replace the saved settings for this profile?", QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No) != QMessageBox::Yes) return;
        QVariantMap values;
        values.insert("resolution", resolution);
        for (auto *box : choices) values.insert(box->objectName(), box->currentData());
        for (auto *spin : numbers) values.insert(spin->objectName(), spin->value());
        for (auto *box : switches) values.insert(box->objectName(), box->isChecked());
        profiles.insert(name, values);
        makeUiSettings().setValue("streamProfiles", profiles);
        updateStatus("Stream profile saved", "ready");
    });
    if (profiles.isEmpty()) return;
    profilesMenu_->addSeparator();
    for (auto it = profiles.cbegin(); it != profiles.cend(); ++it) {
        const auto values = it.value().toMap();
        auto *action = profilesMenu_->addAction(QString(it.key()).replace("&", "&&"));
        connect(action, &QAction::triggered, this, [this, choices, numbers, switches, values] {
            if (!configControlsEnabled_) return;
            const auto resolution = canonicalResolution(values.value("resolution").toString());
            if (resolution.isEmpty()) return;
            loadingPersistedSettings_ = true;
            restoreComboByData(resolutionSelect_, resolution);
            resolutionSelect_->setEditText(resolution);
            for (auto *box : choices) restoreComboByData(box, values.value(box->objectName()));
            for (auto *spin : numbers)
                spin->setValue(values.value(spin->objectName(), spin->value()).toInt());
            for (auto *box : switches)
                box->setChecked(values.value(box->objectName(), box->isChecked()).toBool());
            syncCodecUiState();
            updateAudioEncodingControls();
            loadingPersistedSettings_ = false;
            savePersistedSettings();
            updateStatus("Stream profile loaded", "ready");
        });
    }
    profilesMenu_->addSeparator();
    auto *remove = profilesMenu_->addAction("Delete profile...");
    connect(remove, &QAction::triggered, this, [this, profiles]() mutable {
        const auto name = QInputDialog::getItem(this, "Delete stream profile", "Delete profile",
                                                profiles.keys(), 0, false);
        if (!name.isEmpty() && configControlsEnabled_) {
            profiles.remove(name);
            makeUiSettings().setValue("streamProfiles", profiles);
            updateStatus("Stream profile deleted", "ready");
        }
    });
}

void MainWindow::showLivePanel(bool details) {
    if (!isLive_ || stopInProgress_ || !core_ || testingLocally_) return;
    const auto name = details ? "viewerPanel" : "compactLivePanel";
    if (auto *existing = findChild<QDialog *>(name)) {
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *panel = new QDialog(this, Qt::Window | Qt::WindowCloseButtonHint | Qt::WindowTitleHint);
    panel->setObjectName(name);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle(details ? "Viewer statistics" : "Game Capture");
    auto *layout = new QVBoxLayout(panel);
    auto *label = new QLabel(panel);
    label->setTextFormat(Qt::PlainText);
    layout->addWidget(label);
    QTableWidget *table = nullptr;
    if (details) {
        table = new QTableWidget(0, 9, panel);
        table->setHorizontalHeaderLabels({"Viewer", "Path", "Tier", "kbps", "RTT ms", "Loss %", "Resent", "FEC", "Pace ms"});
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->verticalHeader()->hide();
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        layout->addWidget(table);
        panel->resize(760, 250);
    } else {
        auto *buttons = new QHBoxLayout;
        layout->addLayout(buttons);
        auto *full = new QPushButton("Full view", panel);
        buttons->addWidget(full);
        connect(full, &QPushButton::clicked, panel, &QDialog::close);
        if (copyShareLinkAction_->isEnabled()) {
            auto *copy = new QPushButton("Copy link", panel);
            buttons->addWidget(copy);
            connect(copy, &QPushButton::clicked, copyShareLinkAction_, &QAction::trigger);
        }
        if (microphoneMuteButton_->isEnabled()) {
            auto *mute = new QPushButton(microphoneMuteButton_->text(), panel);
            buttons->addWidget(mute);
            connect(mute, &QPushButton::clicked, microphoneMuteButton_, &QPushButton::click);
            connect(microphoneMuteButton_, &QPushButton::toggled, mute, [mute](bool muted) {
                mute->setText(muted ? "Unmute" : "Mute");
            });
        }
        auto *stop = new QPushButton("Stop", panel);
        stop->setStyleSheet(QString("background: %1; color: white;").arg(COLOR_RED));
        buttons->addWidget(stop);
        connect(stop, &QPushButton::clicked, this, [this, panel] { panel->close(); requestStop(); });
        connect(panel, &QDialog::finished, this, [this] { show(); raise(); });
    }
    auto refresh = [this, panel, label, table, session = startOpId_] {
        if (!isLive_ || stopInProgress_ || session != startOpId_) { panel->close(); return; }
        const auto metrics = core_->getStreamMetrics();
        const auto state = core_->isExternalOutput() ? QString::fromStdString(core_->getOutputStatus().message) :
            metrics.activeVideoPeers == 1 ? QString("1 video viewer") : QString("%1 video viewers").arg(metrics.activeVideoPeers);
        label->setText(QString("%1   |   %2 fps   |   %3 kbps")
            .arg(state).arg(metrics.frameRate, 0, 'f', 1).arg(metrics.videoBitrateKbps, 0, 'f', 0));
        if (!table) return;
        const auto data = QJsonDocument::fromJson(QByteArray::fromStdString(core_->buildDiagnosticsJson())).object();
        const auto peers = data["peers"].toArray();
        table->setRowCount(peers.size());
        int row = 0;
        for (const auto &value : peers) {
            const auto peer = value.toObject();
            const auto t = peer["transport"].toObject();
            auto number = [](QJsonValue v, int digits = 0) {
                return v.isDouble() ? QString::number(v.toDouble(), 'f', digits) : QString("-");
            };
            const auto id = peer["uuid"].toString();
            const auto viewer = peer["peer_label"].toString().trimmed();
            const QStringList fields{viewer.isEmpty() ? id.left(8) : viewer, t["selected_ice_path"].toString(),
                peer["room"].toObject()["assigned_tier"].toString().toUpper(), number(t["video_kbps"]), number(t["video_rtt_ms"], 1), number(t["video_loss_percent"], 1),
                number(t["video_retransmissions"]), t["fec_negotiated"].toBool() ? number(t["fec_packets"]) : "-",
                number(t["video_pacing"].toObject()["mean_delay_ms"], 1)};
            for (int col = 0; col < fields.size(); ++col) {
                if (!table->item(row, col)) table->setItem(row, col, new QTableWidgetItem());
                table->item(row, col)->setText(fields[col]);
                if (col >= 2) table->item(row, col)->setTextAlignment(Qt::AlignCenter);
            }
            table->item(row, 0)->setToolTip(id.toHtmlEscaped());
            ++row;
        }
    };
    auto *timer = new QTimer(panel);
    connect(timer, &QTimer::timeout, panel, refresh);
    timer->start(1000);
    refresh();
    panel->show();
    if (!details) hide();
}

void MainWindow::onGoLiveClicked() {
    togglePublishing(false);
}

void MainWindow::prepareComparison(int width, int height, int fps, const QString &encoder, bool camera) {
    trialIndex_ = 0;
    trials_ = {{width, height, fps, encoder},
               {width, height, fps, encoder == "auto" ? "software" : "auto"}};
    const int lowerFps = std::min(fps, 30);
    if (fps > lowerFps) trials_.push_back({width, height, lowerFps, "auto"});
    const double scale = std::min(0.75, 720.0 / std::min(width, height));
    const int w = int(width * scale) & ~1;
    const int h = int(height * scale) & ~1;
    if (w >= 160 && h >= 90 &&
        (!camera || cameraResolutionSelect_->findData(QString("%1x%2").arg(w).arg(h)) >= 0))
        trials_.push_back({w, h, lowerFps, "auto"});
}

void MainWindow::showComparisonResults() {
    std::vector<StreamTrial> results;
    results.swap(trials_);
    const StreamTrial *best = nullptr;
    QDialog panel(this);
    panel.setWindowTitle("Compare stream settings");
    QVBoxLayout layout(&panel);
    auto *table = new QTableWidget(int(results.size()), 5, &panel);
    table->setHorizontalHeaderLabels({"Resolution", "Encoder", "FPS / target", "Encode (ms)", "To decode (ms)"});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setFocusPolicy(Qt::NoFocus);
    int row = 0;
    for (const auto &trial : results) {
        // Candidates run in descending resolution and frame rate. Switch
        // encoders at equal quality only for a material reduction in work.
        if (trial.sustainable && (!best ||
            (trial.width == best->width && trial.height == best->height && trial.fps == best->fps &&
             trial.encodeMs < best->encodeMs * 0.85 && best->encodeMs - trial.encodeMs >= 0.5)))
            best = &trial;
        const QStringList values = {
            QString("%1x%2").arg(trial.width).arg(trial.height),
            trial.encoder == "auto" ? "Auto" : trial.encoder == "software" ? "Software" : trial.encoder.toUpper(),
            QString("%1 / %2").arg(trial.decodedFps, 0, 'f', 1).arg(trial.fps),
            QString::number(trial.encodeMs, 'f', 1), QString::number(trial.delayMs, 'f', 1)};
        for (int col = 0; col < values.size(); ++col) {
            auto *cell = new QTableWidgetItem(values[col]);
            cell->setTextAlignment(Qt::AlignCenter);
            if (col == 1) cell->setToolTip(trial.activeEncoder);
            table->setItem(row, col, cell);
        }
        ++row;
    }
    if (best) {
        const int recommended = int(best - results.data());
        QFont bold = table->font();
        bold.setBold(true);
        for (int col = 0; col < table->columnCount(); ++col)
            table->item(recommended, col)->setFont(bold);
    }
    layout.addWidget(table);
    const bool change = best && best != &results.front();
    const QString message = !best ? "No setting met the local playback target." :
        !change ? "Keep your current settings." :
        QString("Recommended locally: %1x%2 at %3 fps, %4").arg(best->width).arg(best->height)
            .arg(best->fps).arg(best->encoder);
    layout.addWidget(new QLabel(message, &panel));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &panel);
    if (change) {
        auto *apply = buttons->addButton("Apply settings", QDialogButtonBox::AcceptRole);
        apply->setObjectName("applyComparisonButton");
        apply->setAutoDefault(false);
    }
    buttons->button(QDialogButtonBox::Close)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, &panel, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &panel, &QDialog::reject);
    layout.addWidget(buttons);
    panel.resize(610, 145 + int(results.size()) * table->verticalHeader()->defaultSectionSize());
    updateStatus("Local comparison complete", "idle");
    if (panel.exec() != QDialog::Accepted || !change) return;

    const bool camera = sourceModeSelect_->currentData().toString() == "camera";
    const QString resolution = QString("%1x%2").arg(best->width).arg(best->height);
    loadingPersistedSettings_ = true;
    restoreComboByData(camera ? cameraResolutionSelect_ : resolutionSelect_, resolution);
    if (!camera) resolutionSelect_->setEditText(resolution);
    restoreComboByData(camera ? cameraFpsSelect_ : fpsSelect_, best->fps);
    restoreComboByData(encoderSelect_, best->encoder);
    syncCodecUiState();
    loadingPersistedSettings_ = false;
    savePersistedSettings();
    updateStatus("Stream settings applied", "idle");
}

#ifdef _WIN32
void MainWindow::togglePublishing(bool localTest, bool compare, video::GameSelection game) {
    if (gameWait_) { cancelGameWait(); return; }
#else
void MainWindow::togglePublishing(bool localTest, bool compare) {
#endif
    if (!core_) {
        return;
    }

    const bool startPending = startFuture_.isValid() && !startFuture_.isFinished();
    const bool stopPending = stopFuture_.isValid() && !stopFuture_.isFinished();
    if (startInProgress_ || stopInProgress_ || startPending || stopPending) {
        return;
    }

    if (isLive_) {
        stopInProgress_ = true;
        forceQuitEnabled_ = false;
        const quint64 stopOpId = ++stopOpId_;
        reconnectNoticeActive_ = false;
        updateStatus("Stopping...", "connecting");
        if (goLiveButton_) {
            goLiveButton_->setEnabled(false);
        }
        updateGoLiveButton();
        if (stopWatchdogTimer_) {
            stopWatchdogTimer_->start();
        }

        QPointer<MainWindow> self(this);
        auto *core = core_;
        stopFuture_ = QtConcurrent::run([self, core, stopOpId]() {
            core->stopLive();
            core->stopCapture();

            if (!self) {
                return;
            }
            QMetaObject::invokeMethod(self, [self, stopOpId]() {
                if (!self) {
                    return;
                }
                if (stopOpId != self->stopOpId_) {
                    return;
                }
                if (self->stopWatchdogTimer_) {
                    self->stopWatchdogTimer_->stop();
                }

                self->isLive_ = false;
                self->stopInProgress_ = false;
                self->forceQuitEnabled_ = false;
                if (self->statsTimer_) {
                    self->statsTimer_->stop();
                }
                if (self->previewTimer_) {
                    self->previewTimer_->start();
                }

                if (self->testingLocally_) {
                    self->testingLocally_ = false;
                    if (self->localTestReport_.isEmpty() || self->quitRequested_) self->trials_.clear();
                    if (!self->trials_.empty() && ++self->trialIndex_ < self->trials_.size()) {
                        self->stopFuture_.waitForFinished();
                        self->togglePublishing(true);
                        if (self->startInProgress_) return;
                        self->trials_.clear();
                    } else {
                        self->updateStatus(self->localTestReport_.isEmpty() ? "Local test cancelled" : self->localTestReport_, "idle");
                    }
                } else self->updateStatus("Stopped", "idle");
                self->displayedLink_.clear();
                self->muteBroadcastButton_->setChecked(false);
                if (self->shareLabel_) {
                    self->shareLabel_->clear();
                }
                if (self->copyShareLinkButton_) {
                    self->copyShareLinkButton_->setEnabled(false);
                }
                if (self->openShareLinkButton_) {
                    self->openShareLinkButton_->setEnabled(false);
                }
                if (self->statsPanel_) {
                    self->statsPanel_->setVisible(false);
                    self->statsPanel_->clear();
                }
                self->resetOperatorHealthUi();
                if (self->encoderStatusLabel_) {
                    self->encoderStatusLabel_->setText("Active Encoder: (not streaming)");
                    self->encoderStatusLabel_->setStyleSheet(
                        QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
                }

                if (self->trayIcon_) {
                    self->updateTrayLiveIndicator(false);
                }
                if (self->copyShareLinkAction_) {
                    self->copyShareLinkAction_->setEnabled(false);
                }
                if (self->copyShareLinkTrayAction_) {
                    self->copyShareLinkTrayAction_->setEnabled(false);
                }
                if (self->openShareLinkAction_) {
                    self->openShareLinkAction_->setEnabled(false);
                }
                if (self->openShareLinkTrayAction_) {
                    self->openShareLinkTrayAction_->setEnabled(false);
                }

                if (self->windowListWidget_) {
                    self->windowListWidget_->setAutoRefreshEnabled(true);
                }
                self->setConfigControlsEnabled(true);
                self->refreshSelectedWindowPreview();
                if (self->goLiveButton_) {
                    self->goLiveButton_->setEnabled(!self->selectedWindowId_.isEmpty());
                }
                self->updateGoLiveButton();
                if (!self->trials_.empty()) self->showComparisonResults();
                self->maybeQuitAfterPendingOperations();
            }, Qt::QueuedConnection);
        });
    } else {
        const QString sourceModeValue = sourceModeSelect_
            ? sourceModeSelect_->currentData().toString()
            : QString("window");
        const bool cameraMode = sourceModeValue == "camera";
        const QComboBox *activeResolutionSelect =
            cameraMode && cameraResolutionSelect_
                ? cameraResolutionSelect_
                : resolutionSelect_;
        const QComboBox *activeFpsSelect =
            cameraMode && cameraFpsSelect_
                ? cameraFpsSelect_
                : fpsSelect_;
        const bool audioOnly = chunkcastSelected() && audioOnlyCheck_->isChecked();
        const QString resolutionText = canonicalResolution(activeResolutionSelect
            ? (cameraMode ? activeResolutionSelect->currentData().toString() : activeResolutionSelect->currentText())
            : QString("1920x1080"));
        // A partially edited video size is hidden and unused in audio-only mode.
        if (!audioOnly && resolutionText.isEmpty()) {
            showInputError(resolutionSelect_, "Enter an even resolution from 160x90 to 3840x2160, such as 2560x1440.");
            return;
        }
        const QStringList parts = resolutionText.split('x');
        const int width = parts.size() == 2 ? parts[0].toInt() : defaults::VideoWidth;
        const int height = parts.size() == 2 ? parts[1].toInt() : defaults::VideoHeight;
        const int fps = activeFpsSelect
            ? activeFpsSelect->currentData().toInt()
            : (cameraMode ? 30 : 60);
        const int bitrate = selectedBitrateKbps();

        const auto *trial = localTest && !trials_.empty() ? &trials_[trialIndex_] : nullptr;
        const QString encoderMode = trial ? trial->encoder : audioOnly ? "auto" : encoderSelect_->currentData().toString();
        auto config = buildEncoderConfigFromUi(trial ? trial->width : width, trial ? trial->height : height,
                                               trial ? trial->fps : fps, bitrate, encoderMode);
        if (config.packedAlpha) {
            // Name the one setting that blocks browser alpha and take the user to it, the same
            // way other Go Live checks report through the status line instead of a modal.
            QString blocker;
            QWidget *blockerControl = nullptr;
            if (width > 1920 || height > 1080 || (width & 1) || (height & 1)) {
                blocker = QString("Browser alpha supports even sizes up to 1920 wide and 1080 high; %1x%2 is selected. "
                                  "Choose a resolution within that limit, or set Alpha Playback to OBS native receiver.")
                              .arg(width).arg(height);
                blockerControl = cameraMode && cameraResolutionSelect_ ? cameraResolutionSelect_ : resolutionSelect_;
            } else if (fps > 60) {
                blocker = QString("Browser alpha supports up to 60 fps; %1 fps is selected. Choose 60 fps or lower.").arg(fps);
                blockerControl = cameraMode && cameraFpsSelect_ ? cameraFpsSelect_ : fpsSelect_;
            } else if (!config.ffmpegOptions.empty()) {
                blocker = "Browser alpha uses default FFmpeg options. Clear the FFmpeg Options field to go live.";
                blockerControl = ffmpegOptionsInput_;
            }
            if (!blocker.isEmpty()) {
                updateStatus(blocker, "error");
                // Leftover options stay editable in this state; refresh in case they were just restored.
                syncCodecUiState();
                if (blockerControl) {
                    if (advancedToggle_ && advancedPanel_ && !advancedToggle_->isChecked() &&
                        advancedPanel_->isAncestorOf(blockerControl)) {
                        advancedToggle_->setChecked(true);
                    }
                    // Deferred so a just-expanded advanced panel is laid out before scrolling to the control.
                    QPointer<QWidget> target(blockerControl);
                    QTimer::singleShot(0, this, [this, target]() {
                        if (!target) return;
                        if (auto *scroll = findChild<QScrollArea *>("mainScrollArea")) scroll->ensureWidgetVisible(target);
                        target->setFocus(Qt::OtherFocusReason);
                    });
                }
                return;
            }
        }
        if (!config.enableAlpha &&
            config.alphaBackgroundMode != versus::video::AlphaBackgroundMode::None &&
            config.codec == versus::video::VideoCodec::VP9) {
            spdlog::info("[UI] VP9 selected with alpha background mode; true alpha track is disabled");
        }

        const QString codecValue = effectiveCodecValue();
        const QString audioSourceValue = audioSourceSelect_
            ? audioSourceSelect_->currentData().toString()
            : QString("selected-window");
        const bool includeMicrophone =
#ifdef _WIN32
            audioSourceValue != "none" &&
#endif
            includeMicrophoneCheck_ && includeMicrophoneCheck_->isChecked();
#ifdef __linux__
        const QString communicationsOutputDeviceId = communicationsOutputSelect_->currentData().toString();
        if (audioSourceValue == "communications-output" && communicationsOutputDeviceId.isEmpty()) {
            updateStatus("Choose a communications output before streaming", "error");
            return;
        }
        const uint32_t audioProcessId = audioApplicationSelect_ ? audioApplicationSelect_->currentData().toUInt() : 0;
        const uint64_t audioProcessStartTime = audioApplicationSelect_ ? audioApplicationSelect_->currentData(Qt::UserRole + 1).toULongLong() : 0;
#endif
        const QString microphoneDeviceId = microphoneDeviceSelect_
            ? microphoneDeviceSelect_->currentData().toString()
            : QString();
        const float primaryAudioGain =
            static_cast<float>(primaryAudioGainSpin_ ? primaryAudioGainSpin_->value() : 100) / 100.0f;
        const float microphoneAudioGain =
            static_cast<float>(microphoneAudioGainSpin_ ? microphoneAudioGainSpin_->value() : 100) / 100.0f;
        const bool audioLimiterEnabled = audioLimiterCheck_ ? audioLimiterCheck_->isChecked() : true;
        const int audioBitrateKbps = audioBitrateSpin_ ? audioBitrateSpin_->value() : versus::defaults::AudioBitrateKbps;
        const int audioChannels = effectiveAudioChannels();
        const auto microphoneMap = audio::parseInputMap(
            inputRoutes_.value(inputRouteKey(microphoneDeviceId, audioChannels)).toString().toStdString(), audioChannels);
        const bool externalOutput = outputSelect_->currentData().toString() != "vdo";
#ifdef __APPLE__
        if (!externalOutput && config.codec == versus::video::VideoCodec::H265 && encoderMode == "software") {
            updateStatus("H.265 requires Apple VideoToolbox. Select Apple VideoToolbox or use H.264 with x264.", "error");
            return;
        }
        if (!externalOutput && config.codec == versus::video::VideoCodec::VP9 && encoderMode == "videotoolbox") {
            updateStatus("VP9 requires software encoding. Select Software or Auto.", "error");
            return;
        }
        if (!externalOutput && config.codec == versus::video::VideoCodec::AV1 && encoderMode == "videotoolbox") {
            updateStatus("AV1 requires software encoding. Select Software or Auto.", "error");
            return;
        }
#endif
        const bool muxedOutput = (outputSelect_->currentData().toString() == "srt" || outputSelect_->currentData().toString() == "udp" || outputSelect_->currentData().toString() == "rist") || (outputSelect_->currentData().toString() == "rtmp" || outputSelect_->currentData().toString().startsWith("rtsp"));
        const bool pcmAudio = !externalOutput && audioCodecSelect_->currentData().toString() == "pcm";
        const bool audioRed = !externalOutput && audioRedCheck_->isChecked() && !pcmAudio;
        const std::string selectedWindowId = selectedWindowId_.toStdString();
        publishedSourceId_ = selectedWindowId_;
        publishedSourceMode_ = sourceModeValue;
        initialAudioMode_ = audioSourceValue;
        publishedWithAudio_ = audioSourceValue != "none" || includeMicrophone;
        publishedWithMic_ = includeMicrophone;
        spdlog::info("[UI] Applying encoder config: {}x{} @{}fps {}kbps mode={} codec={} alpha={} alphaBackground={} browserAlpha={}",
                     config.width,
                     config.height,
                     config.frameRate,
                     config.bitrate,
                     encoderMode.toStdString(),
                     codecValue.toStdString(),
                     config.enableAlpha,
                     static_cast<int>(config.alphaBackgroundMode),
                     config.packedAlpha);

#ifdef __linux__
        const bool requiresFfmpeg = muxedOutput ||
            ((config.codec == versus::video::VideoCodec::VP9 || config.codec == versus::video::VideoCodec::AV1 || config.enableAlpha) &&
             (!config.ffmpegPath.empty() || !config.ffmpegOptions.empty()));
#else
        const bool requiresFfmpeg =
            (chunkcastSelected() && !audioOnly) || muxedOutput || codecUsesExternalFfmpeg(config.codec) || config.forceFfmpegNvenc || config.enableAlpha ||
            (config.explicitEncoderSelection && (config.preferredHardware == versus::video::HardwareEncoder::QuickSync || config.preferredHardware == versus::video::HardwareEncoder::AMF));
#endif

        const QString streamTargetRaw = (externalOutput || localTest) ? QString() : streamIdInput_->text().trimmed();
        const ParsedStreamTarget parsedTarget = parseStreamTargetInput(streamTargetRaw);
        if (!streamTargetRaw.isEmpty() && !parsedTarget.valid) {
            showInputError(streamIdInput_, parsedTarget.error.isEmpty()
                ? "Paste a guest link with a room or stream ID." : parsedTarget.error);
            return;
        }
        if (!externalOutput && !localTest && !invitationPasswordCheck_.isEmpty()) {
            const auto password = passwordInput_->text().trimmed();
            if (!matchesInvitationPassword(password, invitationPasswordCheck_)) {
                showInputError(passwordInput_, password.isEmpty() ? "Enter the room password from your host."
                    : "The password doesn't match this invitation. Check it with your host.");
                return;
            }
        }

        if (localTest && (pcmAudio || config.enableAlpha || config.packedAlpha)) {
            updateStatus("For a local check, turn off alpha and select Opus.", "error");
            return;
        }
        versus::app::StartOptions options = localTest ? app::StartOptions{} : buildStartOptionsFromUi();
        if (options.output.audioOnly && audioSourceValue == "none" && !includeMicrophone) {
            showInputError(audioSourceSelect_, "Choose an audio source or microphone to broadcast audio only.");
            return;
        }
        options.testStream = localTest;
        if (localTest) options.freshFrames = !externalOutput && freshFramesCheck_->isChecked();
        const auto outputError = output::validateConfig(options.output);
        if (!outputError.empty()) {
            if (externalOutput && !chunkcastSelected() && outputUrlInput_->text().trimmed().isEmpty())
                showInputError(outputUrlInput_, QString::fromStdString(outputError));
            else
                updateStatus(QString::fromStdString(outputError), "error");
            return;
        }

#ifdef _WIN32
        if (gamePickerEnabled() && !game.firstWindow.pid) {
            const auto current = video::identifyGameWindow(selectedWindowId);
            if (localTest && current.minimized) {
                updateStatus("Restore your game before testing the stream.", "error");
                return;
            }
            game.follow = !localTest && followGameSelect_->currentIndex() != 0;
            game.fullscreenOnly = game.follow && followGameSelect_->currentData() == "fullscreen";
            if (game.follow) {
                for (const auto &path : approvedGames_) game.alsoAllow.push_back(path.toStdWString());
            }
            if (selectedGame_.pid && !selectedGame_.sameInstance(current)) {
                updateStatus("The selected window changed. Select the game again.", "error");
                return;
            }
            if (game.follow && !current.pid && (!selectedWindowId.empty() || game.alsoAllow.empty())) {
                updateStatus("Select the main game window or turn off Follow game.", "error");
                return;
            }
            if (game.follow || current.minimized || selectedGame_.minimized) game.selected = current;
            if (current.minimized || (game.follow && (!current.pid || (game.fullscreenOnly && !current.fullscreen)))) {
                waitForGame(game);
                return;
            }
            game.firstWindow = game.selected;
        }
#endif
        if (compare) {
            if (externalOutput || config.codec != video::VideoCodec::H264) {
                updateStatus("Choose VDO.Ninja and H.264 to compare stream settings.", "error");
                return;
            }
            prepareComparison(width, height, fps, encoderMode, cameraMode);
        }
        if (parsedTarget.isUrl && trials_.empty()) finishInvitation();

        reconnectNoticeActive_ = false;
        startInProgress_ = true;
        testingLocally_ = localTest;
        localTestReport_.clear();
#ifdef __linux__
        applyDesktopCaptureOptions();
        core_->prepareCaptureStart();
#endif
        forceQuitEnabled_ = false;
        const quint64 startOpId = ++startOpId_;
        updateStatus("Starting...", "connecting");
        setConfigControlsEnabled(false);
        if (previewTimer_) {
            previewTimer_->stop();
        }
        if (goLiveButton_) {
            goLiveButton_->setEnabled(false);
        }
        updateGoLiveButton();

        QPointer<MainWindow> self(this);
        auto *core = core_;
        startFuture_ = QtConcurrent::run([self,
                                           core,
                                           startOpId,
                                           selectedWindowId,
#ifdef _WIN32
                                           game,
#endif
                                           sourceModeValue,
                                           config,
                                           options,
                                           encoderMode,
                                           audioSourceValue,
                                           includeMicrophone,
                                           microphoneDeviceId,
                                           microphoneMap,
#ifdef __linux__
                                           communicationsOutputDeviceId,
                                           audioProcessId,
                                           audioProcessStartTime,
#endif
                                           primaryAudioGain,
                                           microphoneAudioGain,
                                           audioLimiterEnabled,
                                           audioBitrateKbps,
                                           audioChannels,
                                           pcmAudio,
                                           audioRed,
                                           requiresFfmpeg]() {
            bool started = false;
            QString failureStatus;
            const auto cleanupFailedStartup = [core]() {
                try {
                    core->stopLive();
                    core->stopCapture();
                } catch (const std::exception &cleanupError) {
                    spdlog::warn("[UI] Go Live failure cleanup failed: {}", cleanupError.what());
                } catch (...) {
                    spdlog::warn("[UI] Go Live failure cleanup failed with unknown exception");
                }
            };

            try {
                // Preflight belongs on the startup worker too: a custom FFmpeg
                // can time out, or wait behind an in-flight settings probe.
                if (requiresFfmpeg) {
                    const auto info = versus::video::VideoEncoder::probeFfmpeg(config.ffmpegPath);
                    if (!info.resolved || !info.error.empty()) {
                        failureStatus = QString("FFmpeg unavailable: %1. Choose a working FFmpeg path or repair the bundled installation.")
                            .arg(QString::fromStdString(info.error));
                    } else if (versus::video::rejectBundledFfmpeg(info.bundled, info.gplEnabled, info.nonfreeEnabled)) {
                        failureStatus = "Bundled FFmpeg rejected (GPL/nonfree flags). Repair the installation.";
                    } else if ((config.codec == versus::video::VideoCodec::VP9 ||
                                (config.enableAlpha && config.codec == versus::video::VideoCodec::H264)) &&
                               !info.hasLibvpxVp9) {
                        failureStatus = "FFmpeg lacks libvpx-vp9. Choose a compatible FFmpeg for the VP9/alpha workflow.";
                    }
#if defined(__APPLE__) || defined(__linux__)
                    else if (config.codec == versus::video::VideoCodec::AV1 && !info.hasLibaomAv1) {
                        failureStatus = "FFmpeg lacks libaom-av1. Choose a compatible FFmpeg for AV1 publishing.";
                    }
#endif
                }
#ifdef __linux__
                if (core->captureStartCancelled()) {
                    failureStatus = "Capture startup cancelled";
                }
#endif
                if (failureStatus.isEmpty()) {
                    const auto sourceMode = videoSourceModeFromUiValue(sourceModeValue);
                    core->setSelectedWindow(selectedWindowId);
                    core->setVideoSourceMode(sourceMode);
                    core->setVideoConfig(config);
                    core->setAudioSourceMode(audioSourceModeFromUiValue(audioSourceValue));
#ifdef __linux__
                    core->setAudioProcess(audioProcessId, audioProcessStartTime);
                    core->setCommunicationsOutputDeviceId(communicationsOutputDeviceId.toStdString());
#endif
                    core->setIncludeMicrophone(includeMicrophone);
                    core->setMicrophoneDeviceId(microphoneDeviceId.toStdString(), microphoneMap);
                    core->setAudioMixConfig(primaryAudioGain, microphoneAudioGain, audioLimiterEnabled);

                    if (!core->setAudioEncodingConfig(audioBitrateKbps, audioChannels, pcmAudio, audioRed)) {
                        failureStatus = audioChannels == 6 && pcmAudio
                            ? "Six-channel audio requires Opus. Select Opus to start."
                            : "Failed to apply audio encoding settings";
#ifdef _WIN32
                    } else if (!core->startCapture(sourceMode, selectedWindowId, options.output.audioOnly, game)) {
#else
                    } else if (!core->startCapture(sourceMode, selectedWindowId, options.output.audioOnly)) {
#endif
                        const std::string detail = core->lastCaptureError();
#ifdef __linux__
                        if (core->captureStartCancelled()) {
                            failureStatus = "Capture startup cancelled";
                        } else
#endif
                        failureStatus = detail.empty()
                            ? QStringLiteral("Failed to start capture")
                            : QString::fromStdString(detail);
                    } else {
#ifdef __linux__
                        if (core->captureStartCancelled()) {
                            failureStatus = "Capture startup cancelled";
                            cleanupFailedStartup();
                        } else
#endif
                        if (!core->goLive(options)) {
#ifdef __linux__
                            failureStatus = core->captureStartCancelled()
                                ? "Capture startup cancelled" : "Failed to connect";
#else
                            failureStatus = "Failed to connect";
#endif
                            cleanupFailedStartup();
                        } else {
                            started = true;
                        }
                    }
                }
            } catch (const std::exception &e) {
                spdlog::error("[UI] Go Live startup failed with exception: {}", e.what());
                failureStatus = "Startup failed; see log";
                cleanupFailedStartup();
            } catch (...) {
                spdlog::error("[UI] Go Live startup failed with unknown exception");
                failureStatus = "Startup failed; see log";
                cleanupFailedStartup();
            }

            if (!self) {
                return;
            }
            QMetaObject::invokeMethod(self, [self, startOpId, started, failureStatus]() {
                if (!self) {
                    return;
                }
                if (startOpId != self->startOpId_) {
                    return;
                }

                const bool stopAfterStart = self->stopAfterPendingStart_;
                self->stopAfterPendingStart_ = false;
                self->startInProgress_ = false;
                self->forceQuitEnabled_ = false;
                if (!started) {
                    self->trials_.clear();
                    self->testingLocally_ = false;
                    self->isLive_ = false;
                    self->updateStatus(failureStatus.isEmpty() ? "Failed to start stream" : failureStatus,
#ifdef __linux__
                        self->core_->captureStartCancelled() ? "idle" :
#endif
                        "error");
                    self->setConfigControlsEnabled(true);
                    if (self->previewTimer_) {
                        self->previewTimer_->start();
                    }
                    if (self->windowListWidget_) {
                        self->windowListWidget_->setAutoRefreshEnabled(true);
                    }
                    self->refreshSelectedWindowPreview();
                    self->updateGoLiveButton();
                    self->maybeQuitAfterPendingOperations();
                    return;
                }

                self->isLive_ = true;
                // A sender browsed while live may be used for the next Go Live.
                if (self->publishedSourceMode_ == "spout" && !self->testingLocally_ &&
                    self->preferredSpoutSender_ != self->publishedSourceId_) {
                    self->preferredSpoutSender_ = self->publishedSourceId_;
                    self->savePersistedSettings();
                }
                if (self->testingLocally_) {
                    QTimer::singleShot(8000, self, [self, startOpId] {
                        if (!self || self->startOpId_ != startOpId || !self->testingLocally_ ||
                            !self->isLive_ || self->stopInProgress_) return;
                        const auto status = self->core_->getOutputStatus();
                        const auto data = QJsonDocument::fromJson(
                            QByteArray::fromStdString(self->core_->buildDiagnosticsJson())).object();
                        const auto result = data["stream_test"].toObject();
                        if (!self->trials_.empty()) {
                            auto &trial = self->trials_[self->trialIndex_];
                            const auto video = data["video"].toObject();
                            trial.activeEncoder = video["active_encoder"].toString();
                            trial.decodedFps = status.decodedFps;
                            trial.encodeMs = data["pipeline"].toObject()["encode_ms"].toDouble();
                            trial.delayMs = status.decodeDelayMs;
                            trial.sustainable = result["media_decoded"].toBool() &&
                                result["recommendation"].toObject()["reason"].toString() == "on_target" &&
                                video["encode_failures"].toInt() == 0 && video["send_failures"].toInt() == 0;
                        }
                        const auto audio = !result["audio_enabled"].toBool() ? "Audio off" :
                            !status.decodedAudio ? "No audio decoded" :
                            result["audio_silent"].toBool() ? "Silent audio" : "Audio detected";
                        if (status.state == output::State::Error) {
                            self->localTestReport_ = QString::fromStdString(status.message);
                        } else if (status.decodedVideo < 2) {
                            self->localTestReport_ = "Local test failed. No continuous video decoded.";
                        } else {
                            self->localTestReport_ = QString("Local test   %1 fps   |   %2 ms encode   |   %3 ms to decode   |   %4")
                                .arg(status.decodedFps, 0, 'f', 1)
                                .arg(data["pipeline"].toObject()["encode_ms"].toDouble(), 0, 'f', 1)
                                .arg(status.decodeDelayMs, 0, 'f', 0).arg(audio);
                            const auto suggestion = result["recommendation"].toObject();
                            if (!suggestion.isEmpty()) {
                                const auto verb = suggestion["reason"].toString() == "on_target" ? "Keep" : "Try";
                                self->localTestReport_ += QString("\n%1 %2x%3 at %4 fps, %5 kbps (%6)")
                                    .arg(verb).arg(suggestion["width"].toInt()).arg(suggestion["height"].toInt())
                                    .arg(suggestion["fps"].toInt()).arg(suggestion["bitrate_kbps"].toInt())
                                    .arg(suggestion["encoder"].toString());
                            }
                        }
                        self->requestStop();
                    });
                }
                self->reconnectNoticeActive_ = false;
                if (self->statsTimer_) {
                    self->statsTimer_->start();
                }
                if (self->previewTimer_) {
                    self->previewTimer_->stop();
                }
                self->setConfigControlsEnabled(false);

                self->updateStatus(!self->trials_.empty() ?
                    QString("Comparing settings   %1 of %2").arg(self->trialIndex_ + 1).arg(self->trials_.size()) :
                    self->testingLocally_ ? "Testing locally..." :
                    self->core_->isExternalOutput() ? "Connecting to output..." : "LIVE",
                    self->core_->isExternalOutput() ? "connecting" : "live");
                self->refreshPublisherPreview();

                self->updateShareLink();

                if (self->statsPanel_) {
                    self->statsPanel_->setVisible(true);
                }

                if (self->trayIcon_) {
                    self->updateTrayLiveIndicator(!self->testingLocally_);
                }

                const QString activeEncoder = QString::fromStdString(self->core_->getVideoEncoderName());
                const QString activeText = activeEncoder.isEmpty() ? "Unknown" : activeEncoder;
                const QString requestedEncoder = QString::fromStdString(
                    self->core_->getRequestedVideoEncoderMode());
                const QString encoderCategory = QString::fromStdString(
                    self->core_->getVideoEncoderCategory());
                const QString fallbackReason = QString::fromStdString(
                    self->core_->getVideoEncoderFallbackReason());
                if (self->encoderStatusLabel_) {
                    QString statusText = QString("Requested Encoder: %1 | Active Encoder: %2 (%3)")
                        .arg(requestedEncoder, activeText, encoderCategory);
                    if (!fallbackReason.isEmpty()) {
                        statusText += QString(" | Fallback: %1").arg(fallbackReason);
                    }
                    self->encoderStatusLabel_->setText(statusText);
                }

                const bool fallbackActive = !fallbackReason.isEmpty();

                if (self->encoderStatusLabel_) {
                    if (fallbackActive) {
                        self->encoderStatusLabel_->setStyleSheet(
                            QString("color: %1; font-size: 11px; font-weight: bold;").arg(COLOR_YELLOW));
                        if (!self->core_->isExternalOutput()) self->updateStatus("LIVE (fallback encoder)", "live");
                    } else {
                        self->encoderStatusLabel_->setStyleSheet(
                            QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
                    }
                }

                if (self->windowListWidget_) {
                    self->windowListWidget_->setAutoRefreshEnabled(false);
                }
                self->updateGoLiveButton();
                if (stopAfterStart) {
                    QTimer::singleShot(0, self, [self]() {
                        if (!self) {
                            return;
                        }
                        if (self->startFuture_.isValid()) {
                            self->startFuture_.waitForFinished();
                        }
                        self->requestStop();
                    });
                } else {
                    self->maybeQuitAfterPendingOperations();
                }
            }, Qt::QueuedConnection);
        });
    }

    updateGoLiveButton();
}

void MainWindow::updateShareLink() {
    const QString link = QString::fromStdString(core_->getShareLink());
    if (displayedLink_ == link && !link.isEmpty()) return;
    displayedLink_ = link;
    const QString escaped = link.toHtmlEscaped();
    shareLabel_->setText(link.isEmpty() ? QString() :
        QString("<a href=\"%1\" style=\"color: %2; text-decoration: underline;\">%3</a>")
            .arg(escaped, COLOR_ACCENT, chunkcastSelected() ? QString("Chunkcast viewer link") : escaped));
    shareLabel_->setTextFormat(Qt::RichText);
    for (auto *button : {copyShareLinkButton_, openShareLinkButton_})
        button->setEnabled(!link.isEmpty());
    for (auto *action : {copyShareLinkAction_, copyShareLinkTrayAction_, openShareLinkAction_, openShareLinkTrayAction_})
        if (action) action->setEnabled(!link.isEmpty());
}

QString MainWindow::chunkcastAudioForSource(const QString &sourceMode) const {
    // Audio controls are locked while live. Only app audio depends on the
    // video selection, and only if the user started with app audio enabled.
    if (initialAudioMode_ != "selected-window" || sourceMode == "window")
        return initialAudioMode_;
    return publishedWithMic_ ? "default-microphone" : "none";
}

void MainWindow::switchChunkcastSource() {
    if (!isLive_ || !chunkcastSelected() || testingLocally_ || hasPendingAsyncOperation() ||
        startInProgress_ || stopInProgress_ || selectedWindowId_.isEmpty()) return;
    const auto mode = sourceModeSelect_->currentData().toString();
    const auto id = selectedWindowId_;
    const auto audio = chunkcastAudioForSource(mode);
    const auto oldMode = publishedSourceMode_, oldId = publishedSourceId_;
    const auto oldAudio = chunkcastAudioForSource(oldMode);
    startInProgress_ = true;
    setConfigControlsEnabled(false);
    updateGoLiveButton();
    updateStatus("Switching source...", "connecting");
    QPointer<MainWindow> self(this);
    const bool audioOnly = audioOnlyCheck_->isChecked();
    startFuture_ = QtConcurrent::run([self, core = core_, mode, id, audio, audioOnly, oldMode, oldId, oldAudio] {
        core->setAudioSourceMode(audioSourceModeFromUiValue(audio));
        const bool started = core->startCapture(videoSourceModeFromUiValue(mode), id.toStdString(), audioOnly);
        bool restored = false;
        if (!started) {
            core->setAudioSourceMode(audioSourceModeFromUiValue(oldAudio));
            restored = core->startCapture(videoSourceModeFromUiValue(oldMode), oldId.toStdString(), audioOnly);
        }
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, started, restored, id, mode, audio] {
            if (!self) return;
            self->startFuture_.waitForFinished();
            self->startInProgress_ = false;
            if (started) {
                self->publishedSourceId_ = id;
                self->publishedSourceMode_ = mode;
                if (mode == "spout") self->preferredSpoutSender_ = id;
                self->previousSourceMode_ = mode;
                self->audioSourceSelect_->setCurrentIndex(self->audioSourceSelect_->findData(audio));
                self->savePersistedSettings();
            } else if (restored) {
                self->updateStatus("Source unavailable. Still broadcasting the previous source.", "error");
            }
            self->setConfigControlsEnabled(false);
            self->updateGoLiveButton();
            if ((!started && !restored) || self->stopAfterPendingStart_) {
                self->stopAfterPendingStart_ = false;
                self->requestStop();
            }
            self->maybeQuitAfterPendingOperations();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::updateGoLiveButton() {
#ifdef __APPLE__
    refreshMicrophoneWarning();
#endif
    if (!goLiveButton_) {
        return;
    }
#ifdef __linux__
    if (windowPreviewButton_) {
        windowPreviewButton_->setVisible(!isLive_ && sourceModeSelect_ &&
            sourceModeSelect_->currentData().toString() == "window" && selectedWindowId_.startsWith("portal:"));
        windowPreviewButton_->setEnabled(!startInProgress_ && !stopInProgress_);
        const QString text = core_ && core_->hasWindowPreview() ? "Stop preview" : "Preview window";
        windowPreviewButton_->setText(text);
        windowPreviewButton_->setAccessibleName(text);
    }
    if (previewStartInProgress_ || previewStopInProgress_) {
        goLiveButton_->setText("GO LIVE");
        goLiveButton_->setAccessibleName("Go live");
        goLiveButton_->setAccessibleDescription("Wait for the local preview operation to finish.");
        goLiveButton_->setEnabled(false);
        if (goLiveAction_) goLiveAction_->setEnabled(false);
        if (goLiveMenuAction_) goLiveMenuAction_->setEnabled(false);
        return;
    }
#endif

    const bool running = isLive_ && !stopInProgress_ && !testingLocally_;
    const bool casting = running && chunkcastSelected();
    switchSourceButton_->setVisible(casting);
    switchSourceButton_->setEnabled(casting && !startInProgress_ && !selectedWindowId_.isEmpty() &&
        (selectedWindowId_ != publishedSourceId_ || sourceModeSelect_->currentData().toString() != publishedSourceMode_));
    if (muteBroadcastButton_) muteBroadcastButton_->setVisible(casting && publishedWithAudio_);
    if (compactAction_) compactAction_->setEnabled(running);
    if (viewersAction_) viewersAction_->setEnabled(running && core_ && !core_->isExternalOutput());
    testStreamButton_->setVisible(!chunkcastSelected() && !isLive_ && !startInProgress_ && !stopInProgress_);
    testStreamButton_->setEnabled(!selectedWindowId_.isEmpty() && platform::capabilities().canPublish());
    compareAction_->setEnabled(!chunkcastSelected() && testStreamButton_->isEnabled() && !isLive_ && !startInProgress_ && !stopInProgress_);
#ifdef _WIN32
    if (gameWait_) {
        testStreamButton_->setEnabled(false);
        compareAction_->setEnabled(false);
        goLiveButton_->setText("CANCEL");
        goLiveButton_->setAccessibleName("Cancel waiting for the game");
        goLiveButton_->setToolTip("Cancel waiting for the game");
        goLiveButton_->setEnabled(true);
        if (goLiveAction_) goLiveAction_->setText("Cancel");
        if (goLiveMenuAction_) goLiveMenuAction_->setText("Cancel");
        return;
    }
#endif
    if (startInProgress_) {
        goLiveButton_->setText("STARTING...");
        goLiveButton_->setAccessibleName("Starting stream");
        goLiveButton_->setAccessibleDescription("Game Capture is starting the stream.");
        goLiveButton_->setToolTip("Starting the stream...");
        goLiveButton_->setEnabled(false);
        goLiveButton_->setStyleSheet(QString(
            "QPushButton:disabled { background-color: %1; color: %2; border: 1px solid #ffd47a; "
            "font-size: 14px; font-weight: bold; }")
            .arg(COLOR_YELLOW, COLOR_ACCENT_TEXT));
        if (goLiveAction_) {
            goLiveAction_->setText("Starting...");
            goLiveAction_->setEnabled(false);
        }
        if (goLiveMenuAction_) {
            goLiveMenuAction_->setText("Starting...");
            goLiveMenuAction_->setEnabled(false);
        }
        return;
    }

    if (stopInProgress_) {
        goLiveButton_->setText("STOPPING...");
        goLiveButton_->setAccessibleName("Stopping stream");
        goLiveButton_->setAccessibleDescription("Game Capture is stopping the stream.");
        goLiveButton_->setToolTip("Stopping the stream...");
        goLiveButton_->setEnabled(false);
        goLiveButton_->setStyleSheet(QString(
            "QPushButton:disabled { background-color: %1; color: %2; border: 1px solid #ffd47a; "
            "font-size: 14px; font-weight: bold; }")
            .arg(COLOR_YELLOW, COLOR_ACCENT_TEXT));
        if (goLiveAction_) {
            goLiveAction_->setText("Stopping...");
            goLiveAction_->setEnabled(false);
        }
        if (goLiveMenuAction_) {
            goLiveMenuAction_->setText("Stopping...");
            goLiveMenuAction_->setEnabled(false);
        }
        return;
    }

    if (isLive_) {
        goLiveButton_->setText(testingLocally_ ? "CANCEL TEST" : "STOP");
        goLiveButton_->setAccessibleName("Stop streaming");
        goLiveButton_->setAccessibleDescription("Stop the active stream.");
        goLiveButton_->setToolTip("Stop streaming");
        goLiveButton_->setEnabled(true);
        goLiveButton_->setStyleSheet(QString(
            "QPushButton { background-color: %1; color: %2; border: 1px solid #ff8991; "
            "font-size: 14px; font-weight: bold; }"
            "QPushButton:hover:enabled { background-color: #ff7a84; }"
            "QPushButton:focus { border: 2px solid %2; }"
        ).arg(COLOR_RED, COLOR_ACCENT_TEXT));
        if (goLiveAction_) {
            goLiveAction_->setText("Stop");
            goLiveAction_->setEnabled(true);
        }
        if (goLiveMenuAction_) {
            goLiveMenuAction_->setText("Stop");
            goLiveMenuAction_->setEnabled(true);
        }
    } else {
        bool sourceSelected = !selectedWindowId_.isEmpty() && platform::capabilities().canPublish();
#ifdef _WIN32
        if (gamePickerEnabled() && followGameSelect_ && followGameSelect_->currentIndex() && !approvedGames_.isEmpty())
            sourceSelected = true;
#endif
        goLiveButton_->setText(sourceSelected ? "GO LIVE" : "SELECT A SOURCE");
        goLiveButton_->setAccessibleName(sourceSelected ? "Go live" : "Go live unavailable");
        goLiveButton_->setAccessibleDescription(
            sourceSelected
                ? QStringLiteral("Start streaming the selected source.")
                : QStringLiteral("Select a video source above before going live."));
        goLiveButton_->setToolTip(
            sourceSelected
                ? QStringLiteral("Start streaming the selected source")
                : QStringLiteral("Select a video source above before going live"));
        goLiveButton_->setEnabled(sourceSelected);
        goLiveButton_->setStyleSheet(QString());
        if (goLiveAction_) {
            goLiveAction_->setText("Go Live");
            goLiveAction_->setEnabled(sourceSelected);
        }
        if (goLiveMenuAction_) {
            goLiveMenuAction_->setText("Go Live");
            goLiveMenuAction_->setEnabled(sourceSelected);
            goLiveMenuAction_->setStatusTip(
                sourceSelected
                    ? QStringLiteral("Start streaming the selected source")
                    : QStringLiteral("Select a source before going live"));
        }
    }
}

#if defined(__linux__) || defined(_WIN32)
void MainWindow::refreshAudioCaptureWarning() {
#ifdef __linux__
    if (retryAudioButton_) {
        const bool reconnecting = core_ && core_->audioReconnecting();
        retryAudioButton_->setEnabled(isLive_ && !startInProgress_ && !stopInProgress_ && !reconnecting);
        retryAudioButton_->setText(reconnecting ? "Reconnecting selected audio…" : "Reconnect selected audio");
    }
#endif
    if (!audioCaptureWarningLabel_) return;
    const auto warning = core_ ? QString::fromStdString(core_->audioCaptureWarning()) : QString();
    const auto text = warning.isEmpty() ? QString() : "Audio: " + warning;
    if (audioCaptureWarningLabel_->text() == text) return;
    audioCaptureWarningLabel_->setText(text);
    audioCaptureWarningLabel_->setVisible(!text.isEmpty());
    if (!text.isEmpty()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QAccessibleAnnouncementEvent event(audioCaptureWarningLabel_, text);
#else
        QAccessibleEvent event(audioCaptureWarningLabel_, QAccessible::NameChanged);
#endif
        QAccessible::updateAccessibility(&event);
    }
}
#endif

void MainWindow::showInputError(QWidget *field, const QString &message) {
    if (field != streamIdInput_ && field != passwordInput_) advancedToggle_->setChecked(true);
    field->setFocus();
    updateStatus(message, "error");
    invalidField_ = field;
}

void MainWindow::updateStatus(const QString &text, const QString &statusClass) {
    if (statusClass == "error") {
        QString category = "general";
        for (const auto type : {"FFmpeg", "encoder", "audio", "microphone", "camera", "capture",
                                "target", "source", "password", "connect", "timeout", "stream"}) {
            if (text.contains(type, Qt::CaseInsensitive)) { category = type; break; }
        }
        lastSupportError_ = category + " | " + QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    }
    invalidField_ = nullptr;
#if defined(__linux__) || defined(_WIN32)
    refreshAudioCaptureWarning();
#endif
    if (!statusLabel_) {
        return;
    }
    const bool changed = statusLabel_->text() != text;
    statusLabel_->setText(text);
#ifdef __linux__
    statusIsError_ = statusClass == "error";
#endif

    QString color;
    if (statusClass == "live") {
        color = COLOR_ACCENT;
    } else if (statusClass == "error") {
        color = COLOR_RED;
    } else if (statusClass == "connecting") {
        color = COLOR_YELLOW;
    } else {
        color = COLOR_TEXT_DIM;
    }

    statusLabel_->setStyleSheet(QString("color: %1; font-weight: %2;")
        .arg(color, statusClass == "live" ? "bold" : "normal"));
    if (changed && statusLabel_->isVisible()) {
        // Alert plays the Windows system sound even without a screen reader.
        // Announce status changes without turning routine UI/background updates
        // into audible system alerts.
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QAccessibleAnnouncementEvent event(statusLabel_, text);
#else
        QAccessibleEvent event(statusLabel_, QAccessible::NameChanged);
#endif
        QAccessible::updateAccessibility(&event);
    }
}

void MainWindow::updateStats(const StreamStats &stats) {
    statsPanel_->updateStats(stats);
}

void MainWindow::onTrayIconActivated(QSystemTrayIcon::ActivationReason reason) {
    if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
        if (isVisible()) {
            hide();
            if (showHideAction_) {
                showHideAction_->setText("Show");
            }
        } else {
            show();
            raise();
            activateWindow();
            if (showHideAction_) {
                showHideAction_->setText("Hide");
            }
        }
    }
}

void MainWindow::onStatsTimer() {
#if defined(__linux__) || defined(_WIN32)
    refreshAudioCaptureWarning();
#endif
#ifdef __APPLE__
    refreshMicrophoneWarning();
#endif
    if (core_ && isLive_ && !stopInProgress_) {
        StreamStats stats;
        const auto metrics = core_->getStreamMetrics();
        const auto health = core_->getConnectionHealth();
        stats.videoBitrateIsTarget = metrics.videoBitrateKbps <= 0.0;
        stats.videoBitrate = stats.videoBitrateIsTarget ? selectedBitrateKbps() : metrics.videoBitrateKbps;
        stats.audioBitrate = metrics.audioBitrateKbps > 0.0 ? metrics.audioBitrateKbps : 0.0;
        if (core_->isExternalOutput()) {
            const auto state = core_->getOutputStatus();
            if (trials_.empty() || state.state == output::State::Error)
                updateStatus(QString::fromStdString(state.message), state.state == output::State::Live ? "live" :
                    state.state == output::State::Error ? "error" : "connecting");
            const auto protocol = outputConfigFromUi().protocol;
            if (protocol == output::Protocol::Chunkcast) updateShareLink();
            if (protocol == output::Protocol::Srt || protocol == output::Protocol::Udp || protocol == output::Protocol::Rist || protocol == output::Protocol::Rtmp || output::isRtsp(protocol)) {
                stats.audioBitrateIsTarget = audioSourceSelect_->currentData().toString() != "none" || includeMicrophoneCheck_->isChecked();
                stats.audioBitrate = stats.audioBitrateIsTarget ? aacBitrateSpin_->value() : 0;
            }
        }
        stats.frameRateIsTarget = metrics.frameRate <= 0.0;
        if (sourceModeSelect_->currentData().toString() == "window")
            stats.captureRate = metrics.captureRate;
        stats.frameRate = stats.frameRateIsTarget ? fpsSelect_->currentData().toInt() : metrics.frameRate;
#ifdef __APPLE__
        if (core_->getSourceHealth().suspended) {
            updateStatus("Window capture paused. Restore the source window to resume video.", "connecting");
        }
#endif
        stats.width = metrics.width;
        stats.height = metrics.height;

        std::string activeCodec = metrics.codec;
        if (activeCodec.empty()) {
            activeCodec = "H.264";
        }
        stats.codec = activeCodec;
        std::string encoderName = metrics.encoder;
        if (encoderName.empty()) {
            stats.encoder = core_->isHardwareVideoEncoder() ? "Hardware" : "Software";
        } else {
            stats.encoder = encoderName;
        }
        stats.rtt = health.videoRttMs;
        if (chunkcastSelected()) {
            if (audioOnlyCheck_->isChecked()) {
                stats.audioOnly = true;
                stats.codec = "Opus";
                stats.encoder = "libopus";
            } else {
                stats.audioBitrateIsTarget = publishedWithAudio_;
                stats.audioBitrate = publishedWithAudio_ ? versus::defaults::AudioBitrateKbps : 0;
            }
        }

        if (encoderStatusLabel_) {
            const QString requestedEncoder = QString::fromStdString(
                core_->getRequestedVideoEncoderMode());
            const QString activeEncoder = encoderName.empty()
                ? QStringLiteral("Unknown")
                : QString::fromStdString(encoderName);
            const QString encoderCategory = QString::fromStdString(
                core_->getVideoEncoderCategory());
            const QString fallbackReason = QString::fromStdString(
                core_->getVideoEncoderFallbackReason());
            QString statusText = QString("Requested Encoder: %1 | Active Encoder: %2 (%3)")
                .arg(requestedEncoder, activeEncoder, encoderCategory);
            if (!fallbackReason.isEmpty()) {
                statusText += QString(" | Fallback: %1").arg(fallbackReason);
            }
            encoderStatusLabel_->setText(statusText);
            encoderStatusLabel_->setStyleSheet(fallbackReason.isEmpty()
                ? QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM)
                : QString("color: %1; font-size: 11px; font-weight: bold;").arg(COLOR_YELLOW));
        }

        updateStats(stats);
        updateOperatorHealthUi(health);
        if (primaryAudioSourceLabel_) {
            primaryAudioSourceLabel_->setText(audioSourceSummaryText());
        }
        if (microphoneAudioSourceLabel_) {
            microphoneAudioSourceLabel_->setText(microphoneSourceSummaryText());
        }

        updateAudioMeter(audioMeter_, audioLevelLabel_, core_->getAudioLevelRms(), core_->getAudioPeak());
        const bool sixChannels = audioChannelsSelect_->currentData().toInt() == 6 && !chunkcastSelected();
        channelMeterRow_->setVisible(sixChannels);
        if (sixChannels) {
            for (size_t i = 0; i < channelMeters_.size(); ++i) {
                const float peak = std::clamp(core_->getOutputChannelPeak(i), .001f, 1.f);
                channelMeters_[i]->setValue(int(60 + 20 * std::log10(peak)));
            }
        }
        updateAudioMeter(
            primaryAudioMeter_,
            primaryAudioLevelLabel_,
            core_->getPrimaryAudioLevelRms(),
            core_->getPrimaryAudioPeak());
        const bool showAdditionalMicLevel =
            includeMicrophoneCheck_ &&
            includeMicrophoneCheck_->isChecked() &&
            (chunkcastSelected() || !audioSourceSelect_ ||
             audioSourceSelect_->currentData().toString() != QStringLiteral("default-microphone"));
        updateAudioMeter(
            microphoneAudioMeter_,
            microphoneAudioLevelLabel_,
            showAdditionalMicLevel ? core_->getAdditionalAudioLevelRms() : 0.0f,
            showAdditionalMicLevel ? core_->getAdditionalAudioPeak() : 0.0f);
        if (sourceModeSelect_ && sourceModeSelect_->currentData().toString() == "spout") {
            refreshSelectedWindowPreview();
        } else {
            refreshPublisherPreview();
        }
    } else {
        resetOperatorHealthUi();
    }
}

void MainWindow::onBitratePresetChanged(int) {
    const bool custom = bitrateSelect_->currentData().toInt() <= 0;
    customBitrateSpin_->setEnabled(custom);
}

void MainWindow::onAdvancedToggleChanged(bool checked) {
    if (!advancedPanel_) {
        return;
    }
    advancedPanel_->setVisible(checked);
}

output::Config MainWindow::outputConfigFromUi() const {
    output::Config config;
    if (!outputSelect_) return config;
    config.protocol = output::parseProtocol(outputSelect_->currentData().toString().toStdString());
    if (chunkcastSelected() && !switchingOutput_) {
        config.audioOnly = audioOnlyCheck_->isChecked();
        config.chunkcastExtendedRecovery = chunkcastRecoveryCheck_->isChecked();
        return config;
    }
    config.url = outputUrlInput_->text().trimmed().toStdString();
    const auto secret = outputSecretInput_->text().toStdString();
    if (config.protocol == output::Protocol::Whip) config.bearerToken = secret;
    if (config.protocol == output::Protocol::Rtmp) config.streamKey = secret;
    if (config.protocol == output::Protocol::Srt) config.passphrase = secret;
    config.streamId = outputStreamIdInput_->text().toStdString();
    config.latencyMs = outputLatencySpin_->value();
    config.aacBitrateKbps = aacBitrateSpin_->value();
    return config;
}

bool MainWindow::chunkcastSelected() const {
    return outputSelect_ && outputSelect_->currentData().toString() == "chunkcast";
}

void MainWindow::switchOutputProtocol() {
    if (switchingOutput_) return;
    switchingOutput_ = true;
#ifdef _WIN32
    const bool changePicker = !loadingPersistedSettings_ && sourceModeSelect_->currentData() == "window" &&
        (previousOutput_ == "vdo") != (outputSelect_->currentData() == "vdo");
#endif
    if (previousOutput_ != "vdo" && previousOutput_ != "chunkcast") {
        auto old = outputConfigFromUi();
        old.protocol = output::parseProtocol(previousOutput_.toStdString());
        old.bearerToken.clear(); old.streamKey.clear(); old.passphrase.clear();
        const auto secret = outputSecretInput_->text().toStdString();
        if (previousOutput_ == "whip") old.bearerToken = secret;
        if (previousOutput_ == "rtmp") old.streamKey = secret;
        if (previousOutput_ == "srt") old.passphrase = secret;
        outputProfiles_.insert(previousOutput_, old);
    }
    previousOutput_ = outputSelect_->currentData().toString();
#ifdef _WIN32
    if (pendingChunkcastMicGainMigration_ && chunkcastSelected()) {
        // The old explicit mic-only mode used primary gain. Apply the lower
        // level on first use of Chunkcast, leaving other profiles untouched.
        pendingChunkcastMicGainMigration_ = false;
        if (audioSourceSelect_->currentData() == "default-microphone")
            microphoneAudioGainSpin_->setValue(std::min(primaryAudioGainSpin_->value(),
                                                        microphoneAudioGainSpin_->value()));
    }
#endif
    const auto config = outputProfiles_.value(previousOutput_);
    outputUrlInput_->setText(QString::fromStdString(config.url));
    outputSecretInput_->setText(QString::fromStdString(previousOutput_ == "whip" ? config.bearerToken :
        previousOutput_ == "srt" ? config.passphrase : config.streamKey));
    if (outputSecretRevealButton_) outputSecretRevealButton_->setChecked(false);
    outputSecretInput_->setEchoMode(QLineEdit::Password);
    outputStreamIdInput_->setText(QString::fromStdString(config.streamId));
    outputLatencySpin_->setValue(config.latencyMs);
    aacBitrateSpin_->setValue(config.aacBitrateKbps);
    switchingOutput_ = false;
    updateOutputControls();
#ifdef _WIN32
    if (changePicker) refreshWindowList();
#endif
    syncCodecUiState();
    updateGoLiveButton();
    savePersistedSettings();
}

void MainWindow::updateVideoFormatControls() {
    const bool camera = sourceModeSelect_->currentData().toString() == "camera";
    const bool video = !chunkcastSelected() || !audioOnlyCheck_->isChecked();
    if (cameraOptionsPanel_) cameraOptionsPanel_->setVisible(camera && video);
#ifdef _WIN32
    if (gameOptions_) {
        const bool show = gamePickerEnabled();
        setFormRowVisible(advancedForm_, gameOptions_, show);
        if (!show) followGameSelect_->setCurrentIndex(0);
    }
    // Camera capture publishes at the size and rate selected above the preview.
    setFormRowVisible(advancedForm_, resolutionSelect_, video && !camera);
    setFormRowVisible(advancedForm_, fpsSelect_, video && !camera);
#endif
}

void MainWindow::updateOutputControls() {
    if (!outputSelect_ || !audioCodecSelect_ || switchingOutput_) return;
    const QString protocol = outputSelect_->currentData().toString();
    const bool vdo = protocol == "vdo", srt = protocol == "srt", whip = protocol == "whip", rtsp = protocol.startsWith("rtsp");
    vdoTargetPanel_->setVisible(vdo);
    const bool chunkcast = chunkcastSelected();
    setFormRowVisible(advancedForm_, outputPanel_, !vdo && !chunkcast);
    setFormRowVisible(advancedForm_, audioOnlyCheck_, chunkcast);
    setFormRowVisible(advancedForm_, chunkcastRecoveryCheck_, chunkcast);
    setFormRowVisible(advancedForm_, chunkcastFreshFramesCheck_, chunkcast && !audioOnlyCheck_->isChecked());
    updateVideoFormatControls();
#ifdef _WIN32
    const bool video = !chunkcast || !audioOnlyCheck_->isChecked();
    for (QWidget *field : std::initializer_list<QWidget *>{encoderSelect_,
            bitrateSelect_, customBitrateSpin_, ffmpegPathInput_, ffmpegOptionsInput_, ffmpegStatusLabel_})
        setFormRowVisible(advancedForm_, field, video);
    for (QWidget *field : std::initializer_list<QWidget *>{alphaBackgroundModeSelect_, alphaBackgroundColorButton_, audioEncodingToggle_})
        setFormRowVisible(advancedForm_, field, !chunkcast);
    setFormRowVisible(advancedForm_, spoutPremultipliedCheck_,
        !chunkcast && sourceModeSelect_->currentData().toString() == "spout");
    setFormRowVisible(advancedForm_, audioEncodingPanel_, !chunkcast && audioEncodingToggle_->isChecked());
    if (encoderStatusLabel_) encoderStatusLabel_->setVisible(video);
#endif
    outputSummaryLabel_->setVisible(!vdo && !chunkcast);
    outputSummaryLabel_->setText(QString::fromStdString(output::destinationLabel(outputConfigFromUi())));
    if (heroSubtitle_) heroSubtitle_->setText(vdo
        ? "Share a game or app window with VDO.Ninja."
        : chunkcast && audioOnlyCheck_->isChecked() ? "Share an audio-only Chunkcast broadcast."
        : chunkcast ? "Go live and share your Chunkcast viewer link."
        : "Send a game or app window to your streaming server.");
    for (QWidget *field : std::initializer_list<QWidget *>{roomInput_, labelInput_, groupsInput_, viewerLimitSpin_, roomModeLqCheck_, videoPacingCheck_,
            freshFramesCheck_, protectAudioCheck_, adaptiveBitrateCheck_, viewerFallbackCheck_, videoFecCheck_,
             remoteControlCheck_, remoteControlTokenInput_, codecSelect_, alphaWorkflowCheck_, alphaTransportSelect_})
        setFormRowVisible(advancedForm_, field, vdo);
#ifdef __APPLE__
    setFormRowVisible(advancedForm_, alphaWorkflowCheck_, vdo &&
        (!sourceModeSelect_ || sourceModeSelect_->currentData().toString() == "window" ||
         sourceModeSelect_->currentData().toString() == "syphon") &&
        codecSupportsAlphaWorkflow(codecFromUiValue(codecSelect_->currentData().toString())));
#endif
    setFormRowVisible(advancedForm_, iceModeSelect_, vdo || whip);
    iceModeSelect_->setToolTip(whip
        ? "WHIP uses the ICE servers advertised by its endpoint. Relay Only requires an advertised TURN server."
        : "Auto allows host, STUN/direct, and TURN relay candidates. ICE selects the working path automatically.");
    setFormRowVisible(outputForm_, outputStreamIdInput_, srt);
    setFormRowVisible(outputForm_, outputLatencySpin_, srt || protocol == "rist");
    const QString latencyLabel = protocol == "rist" ? "RIST recovery buffer" : "SRT latency";
    if (auto *label = qobject_cast<QLabel*>(outputForm_->labelForField(outputLatencySpin_))) label->setText(latencyLabel);
    outputLatencySpin_->setAccessibleName(latencyLabel);
    setFormRowVisible(outputForm_, outputSecretInput_->parentWidget() == this ? static_cast<QWidget*>(outputSecretInput_) : outputSecretInput_->parentWidget(), !rtsp && protocol != "file" && protocol != "udp" && protocol != "rist");
    outputSecretLabel_->setText(whip ? "Bearer token" : srt ? "Passphrase" : "Stream key");
    outputSecretInput_->setAccessibleName(whip ? "WHIP bearer token" : srt ? "SRT passphrase" : "RTMP stream key");
    outputSecretInput_->setPlaceholderText("Optional");
    outputUrlInput_->setPlaceholderText(whip ? "https://server.example/live/whip" :
        protocol == "udp" ? "udp://receiver.example:5000" : protocol == "rist" ? "rist://receiver.example:8194" :
        srt ? "srt://server.example:8890" : rtsp ? "rtsp://server.example:8554/live" : "rtmps://server.example/live");
    outputUrlInput_->setToolTip(rtsp ? "Publishing URL from your RTSP server. Optional authentication: rtsp://user:password@host:8554/live. The VRChat viewing URL may be different." : "Publishing URL supplied by your streaming server.");
    outputHelp_->setText(protocol == "udp" ? "H.264/AAC MPEG-TS for OBS or VLC on a trusted LAN. Start a UDP receiver first. No delivery acknowledgement or loss recovery."
        : protocol == "rist" ? "H.264/AAC MPEG-TS using RIST Main profile. Start a RIST receiver first. Latency sets the packet recovery buffer. This output is unencrypted; use a trusted link or VPN."
        : rtsp ? "H.264 video and 48 kHz AAC audio. Requires an RTSP publishing server. TCP is recommended for VRChat; use the server's rtspt:// viewing link in an AVPro player. RTMP services can also provide a separate VRChat viewing link."
        : whip ? "H.264 video and 48 kHz Opus audio. Enter the complete WHIP publishing endpoint."
        : srt ? "H.264 video and 48 kHz AAC audio. Caller mode connects to a listening receiver. Higher latency allows more time to recover lost packets."
        : "H.264 video and 48 kHz AAC audio. Enter a server URL and stream key, or paste the complete publishing URL. RTMPS encrypts the connection.");
    updateAudioEncodingControls();
    if (!isLive_) resetOperatorHealthUi();
}

int MainWindow::effectiveAudioChannels() const {
    return !chunkcastSelected() && audioChannelsSelect_ ? audioChannelsSelect_->currentData().toInt() : 2;
}

void MainWindow::editInputRouting() {
    const QString id = microphoneDeviceSelect_->currentData().toString();
    if (id == "none" || !audioChannelsSelect_->isEnabled()) return;
    QDialog panel(this);
    const int outputs = effectiveAudioChannels();
    const auto key = inputRouteKey(id, outputs);
    panel.setWindowTitle(outputs == 6 ? "Six-channel input routing" :
                         outputs == 2 ? "Stereo input routing" : "Mono input routing");
    auto *grid = new QGridLayout(&panel);
    auto *name = new QLabel(microphoneDeviceSelect_->currentText(), &panel);
    name->setTextFormat(Qt::PlainText);
    name->setWordWrap(true);
    grid->addWidget(name, 0, 0, 1, 3);
    grid->addWidget(new QLabel("Output"), 1, 0);
    grid->addWidget(new QLabel("Device input"), 1, 1);
    grid->addWidget(new QLabel("Input level"), 1, 2);
    grid->setColumnMinimumWidth(2, 160);
    const auto map = audio::parseInputMap(inputRoutes_.value(key).toString().toStdString(), outputs);
    bool automatic = !map;
    uint32_t deviceChannels = 0;
    const auto defaultChannel = [&](size_t slot) {
        // A single input is centered when no explicit stereo route is set.
        return outputs == 2 && deviceChannels == 1 ? 1 : int(slot + 1);
    };
    std::vector<QComboBox *> inputs(outputs);
    std::vector<QProgressBar *> levels(outputs);
    const bool asio = id.startsWith("asio:");
    auto populate = [&](QComboBox *input, int selected, const audio::CaptureResult *format) {
        const QSignalBlocker block(input);
        input->clear();
        input->addItem(tr("None"), 0);
        const int count = format ? std::min(256, int(format->channels)) : 256;
        for (int channel = 1; channel <= count; ++channel) {
            QString text = QString::number(channel);
            if (format && size_t(channel) <= format->inputNames.size()) {
                const auto name = QString::fromStdString(format->inputNames[channel - 1]);
                if (!name.isEmpty()) text += " - " + name;
            }
            input->addItem(text, channel);
        }
        // A temporarily missing route must remain silent, even after reset.
        if (selected > count) input->addItem(tr("%1 - Unavailable").arg(selected), selected);
        input->setCurrentIndex(input->findData(selected));
    };
    for (int i = 0; i < outputs; ++i) {
        auto *input = inputs[i] = new QComboBox(&panel);
        input->setObjectName(QString("inputSlot%1").arg(i + 1));
        input->setAccessibleName(tr("Input for output %1").arg(i + 1));
        input->setMinimumContentsLength(22);
        input->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        populate(input, map ? int((*map)[i]) : defaultChannel(i), nullptr);
        connect(input, QOverload<int>::of(&QComboBox::currentIndexChanged), &panel,
                [&](int) { automatic = false; });
        installComboWheelGuard(input);
        auto *meter = levels[i] = new QProgressBar(&panel);
        meter->setTextVisible(false);
        meter->setRange(0, 60);
        meter->setValue(0);
        grid->addWidget(new QLabel(QString::number(i + 1)), i + 2, 0);
        grid->addWidget(input, i + 2, 1);
        grid->addWidget(meter, i + 2, 2);
    }
    auto *status = new QLabel("Missing inputs and None are silent. Preview stays on this PC.", &panel);
    status->setWordWrap(true);
    status->setObjectName("inputPreviewStatus");
    status->setTextFormat(Qt::PlainText);
    grid->addWidget(status, 8, 0, 1, 3);
    auto *preview = new QPushButton("Start preview", &panel);
    preview->setObjectName("previewInputs");
    preview->setCheckable(true);
    grid->addWidget(preview, 9, 0, 1, 3);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, &panel);
    grid->addWidget(buttons, 10, 0, 1, 3);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, &panel, [&] {
        for (size_t i = 0; i < inputs.size(); ++i) {
            auto *input = inputs[i];
            const int channel = defaultChannel(i);
            if (input->findData(channel) < 0) input->addItem(tr("%1 - Unavailable").arg(channel), channel);
            input->setCurrentIndex(input->findData(channel));
        }
        automatic = true;
    });
    connect(buttons, &QDialogButtonBox::accepted, &panel, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &panel, &QDialog::reject);

    std::array<std::atomic<float>, 256> peaks{};
    QString format;
    QElapsedTimer lastSignal;
    bool waiting = false;
    bool rateMismatch = false;
    auto applyFormat = [&](const audio::CaptureResult &result) {
        rateMismatch = false;
        deviceChannels = result.channels;
        for (size_t i = 0; i < inputs.size(); ++i)
            populate(inputs[i], automatic ? defaultChannel(i) : inputs[i]->currentData().toInt(), &result);
        format = result.channels == 1
            ? QString("1 input at %1 Hz. Unavailable inputs are silent.").arg(result.sampleRate)
            : QString("%1 inputs at %2 Hz. Unavailable inputs are silent.").arg(result.channels).arg(result.sampleRate);
        waiting = false;
        lastSignal.start();
        status->setText(format);
    };
    std::mutex statusMutex;
    std::optional<std::pair<audio::InputState, audio::CaptureResult>> pending;
    auto report = [&](audio::InputState state, const audio::CaptureResult &result) {
        std::lock_guard lock(statusMutex);
        pending.emplace(state, result);
    };
    audio::WindowAudioCaptureCore monitor;
    QTimer refresh;
    connect(&refresh, &QTimer::timeout, &panel, [&] {
        {
            std::lock_guard lock(statusMutex);
            if (pending) {
                const auto &[state, result] = *pending;
                if (state == audio::InputState::Reopened || state == audio::InputState::Resumed) {
                    applyFormat(result);
                } else if (state == audio::InputState::RateMismatch || state == audio::InputState::RateRecovered) {
                    rateMismatch = state == audio::InputState::RateMismatch;
                } else {
                    waiting = true;
                    status->setText(state == audio::InputState::Reopening
                        ? tr("ASIO input unavailable. Retrying the selected interface.")
                        : tr("ASIO stopped sending audio. Check the interface and its clock."));
                }
                pending.reset();
            }
        }
        bool selected = false;
        std::array<float, 256> samples{};
        for (size_t i = 0; i < peaks.size(); ++i) samples[i] = peaks[i].exchange(0);
        for (size_t i = 0; i < inputs.size(); ++i) {
            const int ch = inputs[i]->currentData().toInt();
            const float peak = ch ? samples[ch - 1] : 0;
            selected |= ch != 0;
            if (peak >= .001f) lastSignal.restart();
            levels[i]->setValue(int(60 + 20 * std::log10(std::clamp(peak, .001f, 1.f))));
        }
        if (asio && !waiting) {
            status->setText(rateMismatch ? QString::fromUtf8(audio::AsioRateWarning)
                : !selected ? tr("All output slots are set to None.")
                : lastSignal.elapsed() >= 3000
                    ? tr("No signal above −60 dB on the selected inputs. Check driver routing, cables and gain.")
                    : format);
        }
        if (!monitor.IsCapturing()) {
            preview->setChecked(false);
            status->setText("Input disconnected or changed. Restart preview.");
        }
    });
    connect(preview, &QPushButton::toggled, &panel, [&](bool on) {
        if (!on) {
            refresh.stop();
            monitor.StopCapture();
            pending.reset(); // Worker has joined.
            status->setText(tr("Preview stopped. Start it again to check the inputs."));
            preview->setText("Start preview");
            for (auto &peak : peaks) peak = 0;
            for (auto *meter : levels) meter->setValue(0);
            return;
        }
        auto observe = [&peaks](audio::StreamChunk &&chunk) {
            if (!chunk.channels) return;
            for (size_t ch = 0; ch < std::min<size_t>(chunk.channels, peaks.size()); ++ch) {
                float peak = 0;
                for (size_t i = ch; i < chunk.samples.size(); i += chunk.channels)
                    peak = std::max(peak, std::abs(chunk.samples[i]));
                if (peak > peaks[ch].load()) peaks[ch].store(peak);
            }
        };
        const auto result = id.isEmpty()
            ? monitor.StartDefaultEndpointStreamCapture(audio::DefaultAudioEndpoint::MultimediaInput, observe)
            : monitor.StartInputDeviceStreamCapture(id.toStdString(), observe, report);
        if (result.pending) {
            waiting = true;
            status->setText(tr("ASIO input unavailable. Retrying the selected interface."));
        } else if (!result.success) {
            preview->setChecked(false);
            status->setText(QString::fromStdString(result.error));
            return;
        }
        if (result.success) applyFormat(result);
        preview->setText("Stop preview");
        refresh.start(80);
    });
    // Open the explicitly selected device only while the routing dialog is open.
    QTimer::singleShot(0, &panel, [preview] { preview->setChecked(true); });
    const int result = panel.exec();
    refresh.stop();
    monitor.StopCapture();
    if (result != QDialog::Accepted) return;
    QStringList selected;
    for (const auto *input : inputs) selected << input->currentData().toString();
    if (automatic && outputs < 6) inputRoutes_.remove(key);
    else inputRoutes_.insert(key, selected.join(','));
    updateAudioEncodingControls();
    savePersistedSettings();
}

void MainWindow::updateAudioEncodingControls() {
    if (!audioCodecSelect_ || !audioRedCheck_) return;
    const auto protocol = outputSelect_ ? outputSelect_->currentData().toString() : QString("vdo");
    const bool vdo = protocol == "vdo", aac = protocol == "srt" || protocol == "udp" || protocol == "rist" || protocol == "rtmp" || protocol.startsWith("rtsp");
    const bool multichannel = audioChannelsSelect_->currentData().toInt() == 6;
    if (inputRoutingButton_) {
        const bool hasInput = microphoneDeviceSelect_->currentData().toString() != "none";
        setFormRowVisible(audioEncodingForm_, inputRoutingButton_, (multichannel || hasInput) && protocol != "chunkcast");
        inputRoutingButton_->setEnabled(audioChannelsSelect_->isEnabled() && hasInput);
        if (chunkcastRoutingButton_) {
            const auto id = microphoneDeviceSelect_->currentData().toString();
            const auto route = audio::parseInputMap(inputRoutes_.value(inputRouteKey(id, 2)).toString().toStdString(), 2);
            const auto label = [](uint32_t ch) { return ch ? QString::number(ch) : QStringLiteral("None"); };
            chunkcastRoutingButton_->setText(route
                ? tr("Left %1, right %2 - route inputs...").arg(label((*route)[0]), label((*route)[1]))
                : tr("Automatic (1 and 2, or mono centered) - route inputs..."));
            setFormRowVisible(advancedForm_, chunkcastRoutingButton_, protocol == "chunkcast" && hasInput);
            chunkcastRoutingButton_->setEnabled(audioChannelsSelect_->isEnabled() && hasInput);
        }
    }
    // Six-channel mode is Opus only: grey out PCM like RED, and fall back to Opus
    // if PCM was selected. The index change re-enters this slot with the new state.
    if (auto *codecModel = qobject_cast<QStandardItemModel *>(audioCodecSelect_->model())) {
        if (auto *pcmItem = codecModel->item(audioCodecSelect_->findData("pcm"))) {
            pcmItem->setEnabled(!multichannel);
        }
    }
    if (multichannel && audioCodecSelect_->currentData().toString() == "pcm") {
        audioCodecSelect_->setCurrentIndex(std::max(0, audioCodecSelect_->findData("opus")));
        return;
    }
    const bool pcm = vdo && audioCodecSelect_->currentData().toString() == "pcm";
    setFormRowVisible(audioEncodingForm_, audioCodecSelect_, vdo);
    setFormRowVisible(audioEncodingForm_, audioRedCheck_, vdo);
    setFormRowVisible(audioEncodingForm_, audioBitrateSpin_, !aac);
    setFormRowVisible(audioEncodingForm_, aacBitrateSpin_, aac);
    const bool enabled = audioCodecSelect_->isEnabled();
    audioBitrateSpin_->setEnabled(enabled && !pcm);
    audioRedCheck_->setEnabled(enabled && !pcm && !multichannel);
    const bool mono = audioChannelsSelect_->currentData().toInt() == 1;
    audioEncodingNote_->setText(multichannel
        ? QString(aac ? "Six-channel AAC. Check that your destination accepts six channels."
                      : "Six-channel Opus with stereo fallback. Try 384 kbps for music. PCM and RED are unavailable in this mode.")
        : aac ? QString("48 kHz AAC. Default: 128 kbps stereo. Changes apply on the next stream.") : pcm
        ? (mono ? "16-bit PCM: 48 kHz mono, 768 kbps before network overhead. "
                : "16-bit PCM: 32 kHz stereo, 1,024 kbps before network overhead. ") +
            QString("Use the generated viewer link in Chrome. Other viewers may use Opus instead. RED is available with Opus.")
        : (audioBitrateSpin_->value() < 32
            ? QString("Very low bitrates reduce fidelity and may collapse stereo. Use mono or increase the bitrate. Changes apply on the next stream.")
            : QString("Default: 128 kbps stereo. Changes apply on the next stream.")));
}

void MainWindow::syncRoomModeLqUiState() {
    if (!roomModeLqCheck_) {
        return;
    }

    const bool available =
        codecSelect_ &&
        codecSelect_->currentData().toString() == QStringLiteral("h264");
    {
        QSignalBlocker blocker(roomModeLqCheck_);
        roomModeLqCheck_->setChecked(available && roomModeLqPreference_);
    }
    roomModeLqCheck_->setEnabled(configControlsEnabled_ && available);

    if (roomModeLqAvailabilityLabel_) {
        roomModeLqAvailabilityLabel_->setVisible(!available);
    }
}

void MainWindow::syncCodecUiState() {
    syncRoomModeLqUiState();
    if (!encoderSelect_ || !codecSelect_) {
        return;
    }

    const bool externalOutput = outputSelect_ && outputSelect_->currentData().toString() != "vdo";
    const bool muxedOutput = outputSelect_ && ((outputSelect_->currentData().toString() == "srt" || outputSelect_->currentData().toString() == "udp" || outputSelect_->currentData().toString() == "rist") || (outputSelect_->currentData().toString() == "rtmp" || outputSelect_->currentData().toString().startsWith("rtsp")));
    const QString mode = encoderSelect_->currentData().toString();
#ifdef __linux__
    if (auto *model = qobject_cast<QStandardItemModel *>(codecSelect_->model())) {
        for (int i = 0; i < codecSelect_->count(); ++i) {
            const auto codec = codecSelect_->itemData(i).toString();
            const bool allowed = mode == "v4l2" ? codec == "h264" :
                mode == "vaapi" ? (codec == "h264" || codec == "h265") : true;
            if (auto *item = model->item(i)) item->setEnabled(allowed);
        }
        if (auto *item = model->item(codecSelect_->currentIndex()); item && !item->isEnabled())
            codecSelect_->setCurrentIndex(codecSelect_->findData("h264"));
    }
#endif
    const auto selectedCodec = codecFromUiValue(effectiveCodecValue());
    const bool usesExternalFfmpeg = codecUsesExternalFfmpeg(selectedCodec);
    const bool alphaWorkflowSelected = alphaWorkflowEffectiveForSelectedCodec();
    const bool publishingMp4 = chunkcastSelected() && !audioOnlyCheck_->isChecked();
    const bool enableFfmpegFields =
#ifdef __linux__
        selectedCodec == versus::video::VideoCodec::VP9 || selectedCodec == versus::video::VideoCodec::AV1 ||
#endif
        muxedOutput || mode == "ffmpeg_nvenc" || mode == "qsv" || mode == "amf" || usesExternalFfmpeg || alphaWorkflowSelected;
    if (ffmpegPathInput_) {
        ffmpegPathInput_->setEnabled(configControlsEnabled_ && (publishingMp4 || enableFfmpegFields));
#ifdef _WIN32
        if (chunkcastSelected()) {
            const bool showPath = publishingMp4 && (enableFfmpegFields || !ffmpegPathInput_->text().trimmed().isEmpty());
            setFormRowVisible(advancedForm_, ffmpegPathInput_, showPath);
            setFormRowVisible(advancedForm_, ffmpegStatusLabel_, showPath);
            setFormRowVisible(advancedForm_, ffmpegOptionsInput_, publishingMp4 && enableFfmpegFields);
        }
#endif
    }
    if (ffmpegOptionsInput_) {
        // Browser alpha rejects custom FFmpeg options. Do not invite new ones, but keep leftover
        // text reachable so it can be cleared even when the selected encoder greys this field out.
        const bool browserAlphaActive = browserAlphaEffectiveForSelectedCodec();
        const bool leftoverOptions = !ffmpegOptionsInput_->text().trimmed().isEmpty();
        ffmpegOptionsInput_->setEnabled(
            configControlsEnabled_ && (browserAlphaActive ? leftoverOptions : enableFfmpegFields));
        ffmpegOptionsInput_->setToolTip(browserAlphaActive
            ? QString("Browser alpha uses default FFmpeg options. Clear this field to go live.")
            : QString(kFfmpegOptionsTooltip));
#if defined(__APPLE__) || defined(__linux__)
        ffmpegOptionsInput_->setPlaceholderText("Optional VP9/AV1 options (for example: -threads 4)");
        const bool softwareCodec = !externalOutput && (selectedCodec == versus::video::VideoCodec::VP9 ||
                                                       selectedCodec == versus::video::VideoCodec::AV1);
        ffmpegOptionsInput_->setEnabled(configControlsEnabled_ && (browserAlphaActive ? leftoverOptions : softwareCodec));
        setFormRowVisible(advancedForm_, ffmpegOptionsInput_, softwareCodec || (browserAlphaActive && leftoverOptions));
        ffmpegPathInput_->setEnabled(configControlsEnabled_ && (muxedOutput || softwareCodec || alphaWorkflowSelected));
        setFormRowVisible(advancedForm_, ffmpegPathInput_, muxedOutput || softwareCodec || alphaWorkflowSelected);
        setFormRowVisible(advancedForm_, ffmpegStatusLabel_, muxedOutput || softwareCodec || alphaWorkflowSelected);
#endif
    }

    const bool browserAlpha = alphaTransportSelect_ && alphaTransportSelect_->currentData().toString() == "browser";
    const bool browserAlphaCodec = selectedCodec == versus::video::VideoCodec::H264;
    bool supportsAlpha = !externalOutput && (browserAlpha ? browserAlphaCodec : codecSupportsAlphaWorkflow(selectedCodec));
    if (spoutPremultipliedCheck_) {
        setFormRowVisible(advancedForm_, spoutPremultipliedCheck_, !chunkcastSelected() && sourceModeSelect_->currentData().toString() == "spout");
        spoutPremultipliedCheck_->setEnabled(configControlsEnabled_);
    }
    if (alphaTransportSelect_) alphaTransportSelect_->setEnabled(configControlsEnabled_ && !externalOutput);
#ifdef __APPLE__
    supportsAlpha = supportsAlpha && (!sourceModeSelect_ || sourceModeSelect_->currentData().toString() == "window" ||
                                      sourceModeSelect_->currentData().toString() == "syphon");
#endif
    if (alphaWorkflowCheck_) {
#ifdef __APPLE__
        setFormRowVisible(advancedForm_, alphaWorkflowCheck_, !externalOutput && supportsAlpha);
#endif
        alphaWorkflowCheck_->setEnabled(configControlsEnabled_ && supportsAlpha);
        // A greyed-out checkbox should say what unlocks it.
        if (externalOutput) {
            alphaWorkflowCheck_->setText(browserAlpha ? "Enable browser alpha (H.264)" : alphaWorkflowTextFor(selectedCodec));
            alphaWorkflowCheck_->setToolTip("Transparency is available with the VDO.Ninja output only.");
        } else if (browserAlpha) {
            alphaWorkflowCheck_->setText(browserAlphaCodec ? "Enable browser alpha (H.264)" : "Enable browser alpha (requires H.264)");
            alphaWorkflowCheck_->setToolTip(browserAlphaCodec
                ? QString(kBrowserAlphaTooltip)
                : QString("Browser alpha requires the H.264 video codec. Select H.264 under Video Codec, or set "
                          "Alpha Playback to OBS native receiver."));
        } else {
            alphaWorkflowCheck_->setText(alphaWorkflowTextFor(selectedCodec));
            alphaWorkflowCheck_->setToolTip(alphaWorkflowTooltipFor(selectedCodec));
        }
    }
    const bool alphaWorkflowEnabled = alphaWorkflowSelected || browserAlphaEffectiveForSelectedCodec();
    const bool ordinaryH264 = !externalOutput && selectedCodec == video::VideoCodec::H264 && !alphaWorkflowEnabled;
    viewerFallbackCheck_->setEnabled(configControlsEnabled_ && ordinaryH264 && roomInput_->text().trimmed().isEmpty());
    videoFecCheck_->setEnabled(configControlsEnabled_ && ordinaryH264);
#ifdef _WIN32
    adaptiveBitrateCheck_->setEnabled(configControlsEnabled_ && ordinaryH264 && !enableFfmpegFields && mode != "nvenc");
#else
    setFormRowVisible(advancedForm_, adaptiveBitrateCheck_, false);
#endif
#ifdef __APPLE__
    const bool supportsBackground = !sourceModeSelect_ || sourceModeSelect_->currentData().toString() == "window" ||
         sourceModeSelect_->currentData().toString() == "syphon";
    setFormRowVisible(advancedForm_, alphaBackgroundModeSelect_, supportsBackground);
    setFormRowVisible(advancedForm_, alphaBackgroundColorButton_, supportsBackground);
#else
    const bool supportsBackground = true;
#endif
    if (alphaBackgroundModeSelect_) {
        alphaBackgroundModeSelect_->setEnabled(
            configControlsEnabled_ && supportsBackground && !alphaWorkflowEnabled && alphaBackgroundModeSelect_->count() > 1);
        alphaBackgroundModeSelect_->setToolTip(alphaWorkflowEnabled
            ? "Alpha-preserving encode is enabled, so Game Capture keeps the source alpha instead of compositing a background."
#ifdef __APPLE__
            : "Composites transparent window or Syphon pixels over the chosen color before encoding. Use chroma background for green-screen output or opaque background for a solid fill.");
#else
            : "Composites transparent BGRA/Spout2 pixels over a solid color before encoding. Use chroma background with H.264/NVENC when true VP9 alpha is too CPU-heavy.");
#endif
    }
    if (alphaBackgroundColorButton_) {
        const bool backgroundEnabled = alphaBackgroundModeSelect_ &&
            alphaBackgroundModeSelect_->currentData().toString() != "none" &&
            !alphaWorkflowEnabled;
        alphaBackgroundColorButton_->setEnabled(
            configControlsEnabled_ && supportsBackground && backgroundEnabled);
    }

    if (codecSelect_) {
        codecSelect_->setToolTip(codecTooltipFor(selectedCodec));
    }
    refreshFfmpegStatus();
}

void MainWindow::updateAlphaBackgroundColorButton() {
    if (!alphaBackgroundColorButton_) {
        return;
    }
    const QString hex = colorToHex(alphaBackgroundColor_);
    const QString textColor = readableTextColor(alphaBackgroundColor_);
    alphaBackgroundColorButton_->setText(hex);
    alphaBackgroundColorButton_->setStyleSheet(QString(
        "QPushButton { background-color: %1; color: %2; border: 1px solid #2a4158; border-radius: 6px; font-weight: 700; }"
        "QPushButton:focus { border: 2px solid %2; }"
        "QPushButton:disabled { background-color: #172330; color: #6f849a; }")
        .arg(hex, textColor));
}

void MainWindow::chooseAlphaBackgroundColor() {
    const QColor chosen = QColorDialog::getColor(alphaBackgroundColor_, this, "Choose Alpha Background Color");
    if (!chosen.isValid()) {
        return;
    }
    alphaBackgroundColor_ = chosen;
    updateAlphaBackgroundColorButton();
    savePersistedSettings();
}

void MainWindow::refreshFfmpegStatus() {
    if (!ffmpegStatusLabel_) {
        return;
    }
    ++ffmpegProbeRevision_;
    ffmpegProbeRequested_ = false;
    if (ffmpegProbeTimer_) {
        ffmpegProbeTimer_->stop();
    }
    const bool muxedOutput = outputSelect_ && ((outputSelect_->currentData().toString() == "srt" || outputSelect_->currentData().toString() == "udp" || outputSelect_->currentData().toString() == "rist") || (outputSelect_->currentData().toString() == "rtmp" || outputSelect_->currentData().toString().startsWith("rtsp")));
    const bool alphaWorkflowSelected = alphaWorkflowEffectiveForSelectedCodec();
    const auto selectedCodec = codecFromUiValue(effectiveCodecValue());
#ifdef __linux__
    const bool customHelper = (ffmpegPathInput_ && !ffmpegPathInput_->text().trimmed().isEmpty()) ||
        (ffmpegOptionsInput_ && !ffmpegOptionsInput_->text().trimmed().isEmpty());
    const bool needsFfmpeg = muxedOutput || (chunkcastSelected() && !audioOnlyCheck_->isChecked()) || (customHelper &&
        (selectedCodec == versus::video::VideoCodec::VP9 || selectedCodec == versus::video::VideoCodec::AV1 || alphaWorkflowSelected));
#else
    const bool needsFfmpeg =
        codecSelect_ &&
        (muxedOutput || (chunkcastSelected() && !audioOnlyCheck_->isChecked()) || codecUsesExternalFfmpeg(selectedCodec) ||
         (encoderSelect_ && (encoderSelect_->currentData().toString() == "ffmpeg_nvenc" ||
                             (encoderSelect_->currentData().toString() == "qsv" || encoderSelect_->currentData().toString() == "amf"))) ||
         alphaWorkflowSelected);
#endif
    if (!needsFfmpeg) {
#ifdef __linux__
        ffmpegStatusLabel_->setText("Leave the path and options empty for default encoding. Custom FFmpeg settings apply to VP9/AV1.");
#elif defined(__APPLE__)
        ffmpegStatusLabel_->setText("The bundled FFmpeg helper handles VP9, AV1 and SRT, RTMP, RTSP, UDP and RIST output.");
#else
        ffmpegStatusLabel_->setText("NVIDIA H.264 uses the bundled FFmpeg. Select FFmpeg NVENC (Advanced) for custom options.");
#endif
        ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
        return;
    }
#if defined(__APPLE__) || defined(__linux__)
    ffmpegStatusLabel_->setText("Checking FFmpeg...");
#else
    ffmpegStatusLabel_->setText("Checking ffmpeg.exe...");
#endif
    ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
    ffmpegProbeRequested_ = true;
    if (!ffmpegProbeTimer_) {
        ffmpegProbeTimer_ = new QTimer(this);
        ffmpegProbeTimer_->setSingleShot(true);
        ffmpegProbeTimer_->setInterval(200);
        connect(ffmpegProbeTimer_, &QTimer::timeout, this, &MainWindow::startFfmpegStatusProbe);
    }
    // Debounce typing and allow only one probe per window at a time.
    ffmpegProbeTimer_->start();
}

void MainWindow::startFfmpegStatusProbe() {
    if (!ffmpegProbeRequested_ || ffmpegProbeWatcher_) {
        return;
    }
    ffmpegProbeRequested_ = false;
    const quint64 revision = ffmpegProbeRevision_;
    const std::string path = ffmpegPathInput_ ? ffmpegPathInput_->text().trimmed().toStdString() : std::string();
    auto *watcher = new QFutureWatcher<versus::video::FfmpegProbeInfo>(this);
    ffmpegProbeWatcher_ = watcher;
    connect(watcher, &QFutureWatcher<versus::video::FfmpegProbeInfo>::finished, this, [this, watcher, revision]() {
        const auto info = watcher->result();
        ffmpegProbeWatcher_ = nullptr;
        watcher->deleteLater();
        if (revision == ffmpegProbeRevision_) {
            showFfmpegStatus(info);
        }
        if (ffmpegProbeRequested_ && !ffmpegProbeTimer_->isActive()) {
            startFfmpegStatusProbe();
        }
    });
    // No window is captured by the worker. Closing it safely discards delivery.
    watcher->setFuture(QtConcurrent::run([path]() {
        try {
            return versus::video::VideoEncoder::probeFfmpeg(path);
        } catch (const std::exception &error) {
            versus::video::FfmpegProbeInfo info;
            info.error = error.what();
            return info;
        } catch (...) {
            versus::video::FfmpegProbeInfo info;
            info.error = "Unexpected FFmpeg probe failure";
            return info;
        }
    }));
}

void MainWindow::showFfmpegStatus(const versus::video::FfmpegProbeInfo &info) {
    const bool alphaWorkflowSelected = alphaWorkflowEffectiveForSelectedCodec();
    const auto selectedCodec = codecFromUiValue(effectiveCodecValue());
    if (!info.error.empty()) {
        ffmpegStatusLabel_->setText(QString("FFmpeg unavailable: %1. Choose a working FFmpeg path or repair the bundled installation.")
            .arg(QString::fromStdString(info.error)));
        ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px; font-weight: 600;").arg(COLOR_YELLOW));
        return;
    }
    if (!info.resolved) {
#ifdef __linux__
        ffmpegStatusLabel_->setText("FFmpeg was not found. Install FFmpeg or choose a compatible executable.");
#elif defined(__APPLE__)
        ffmpegStatusLabel_->setText("FFmpeg was not found. Repair the bundled installation or select a compatible helper.");
#else
        ffmpegStatusLabel_->setText("ffmpeg.exe not found. Use the bundled FFmpeg or a compatible custom path for the selected codec/workflow.");
#endif
        ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px; font-weight: 600;").arg(COLOR_YELLOW));
        return;
    }
    const bool selectedVp9 = selectedCodec == versus::video::VideoCodec::VP9;
    const bool needsLibvpxVp9 = selectedVp9 ||
        (alphaWorkflowSelected && selectedCodec == versus::video::VideoCodec::H264);
    const QString source = info.userOverride
        ? QStringLiteral("custom")
        : (info.bundled ? QStringLiteral("bundled") :
#ifdef __linux__
            QStringLiteral("system"));
#else
            QStringLiteral("development"));
#endif
    QString status = QString("Using %1 FFmpeg: %2").arg(source, QString::fromStdString(info.path));
    if (!info.version.empty()) {
        status += QString("\n%1").arg(QString::fromStdString(info.version));
    }
    if (info.gplEnabled || info.nonfreeEnabled) {
        status += "\nWarning: GPL/nonfree flags detected.";
        ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px; font-weight: 600;").arg(COLOR_YELLOW));
        ffmpegStatusLabel_->setText(status);
        return;
    }
    if (needsLibvpxVp9 && !info.hasLibvpxVp9) {
        status += "\nMissing libvpx-vp9; VP9 alpha will not start.";
        ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px; font-weight: 600;").arg(COLOR_YELLOW));
        ffmpegStatusLabel_->setText(status);
        return;
    }
    if (needsLibvpxVp9) {
        status += alphaWorkflowSelected
            ? "\nlibvpx-vp9 available; the alpha mask is CPU encoded."
            : "\nlibvpx-vp9 available.";
    }
#if defined(__APPLE__) || defined(__linux__)
    if (selectedCodec == versus::video::VideoCodec::AV1) {
        status += info.hasLibaomAv1 ? "\nlibaom-av1 available; AV1 is CPU encoded." : "\nMissing libaom-av1; AV1 will not start.";
        if (!info.hasLibaomAv1) {
            ffmpegStatusLabel_->setText(status);
            ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px; font-weight: 600;").arg(COLOR_YELLOW));
            return;
        }
    }
#endif
    ffmpegStatusLabel_->setText(status);
    ffmpegStatusLabel_->setStyleSheet(QString("color: %1; font-size: 11px;").arg(COLOR_TEXT_DIM));
}

int MainWindow::selectedBitrateKbps() const {
    const int presetValue = bitrateSelect_->currentData().toInt();
    if (presetValue > 0) {
        return presetValue;
    }
    return customBitrateSpin_->value();
}

QString MainWindow::audioSourceSummaryText() const {
    if (!audioSourceSelect_) {
        return QStringLiteral("Primary: -");
    }
#ifdef _WIN32
    if (chunkcastSelected() && audioSourceSelect_->currentData() == "default-microphone")
        return QStringLiteral("Primary: No game audio");
#endif
    const QString text = audioSourceSelect_->currentText().trimmed();
    const int gain = primaryAudioGainSpin_ ? primaryAudioGainSpin_->value() : 100;
#ifdef __linux__
    if (isLive_ && core_ && core_->microphoneIsPrimary())
        return QStringLiteral("Primary: Selected microphone/input (%1%)").arg(gain);
#endif
    if (audioSourceSelect_->currentData().toString() == "none") return QStringLiteral("Primary: No audio");
    return QStringLiteral("Primary: %1 (%2%)").arg(text.isEmpty() ? QStringLiteral("-") : text).arg(gain);
}

#ifdef __APPLE__
void MainWindow::refreshMicrophoneWarning() {
    if (!microphoneWarningLabel_) return;
    const bool requested = (includeMicrophoneCheck_ && includeMicrophoneCheck_->isChecked()) ||
        (audioSourceSelect_ && audioSourceSelect_->currentData().toString() == "default-microphone");
    QString message;
    // Capture state, rather than signal level or permission alone, distinguishes
    // an unavailable input from intentional mute/silence. Granting permission
    // after startup does not start capture until the operator restarts streaming.
    if (core_ && isLive_ && !stopInProgress_ && requested && !core_->isMicrophoneCaptureActive()) {
        const auto permission = platform::microphonePermissionStatus();
        if (permission == "not_determined") {
            message = tr("Microphone audio is off. Allow Game Capture in the macOS microphone prompt, then stop and start streaming again.");
        } else if (permission == "denied" || permission == "restricted") {
            message = tr("Microphone audio is off. Allow Game Capture in System Settings > Privacy & Security > Microphone, then stop and start streaming again.");
        } else {
            message = tr("Microphone audio is off. Reconnect or select an input, then stop and start streaming again.");
        }
    }
    const bool changed = microphoneWarningLabel_->text() != message;
    microphoneWarningLabel_->setText(message);
    microphoneWarningLabel_->setVisible(!message.isEmpty());
    if (changed && microphoneWarningLabel_->isVisible()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QAccessibleAnnouncementEvent event(microphoneWarningLabel_, message);
#else
        QAccessibleEvent event(microphoneWarningLabel_, QAccessible::NameChanged);
#endif
        QAccessible::updateAccessibility(&event);
    }
}
#endif

QString MainWindow::microphoneSourceSummaryText() const {
    if (microphoneMuteButton_ && microphoneMuteButton_->isEnabled() && microphoneMuteButton_->isChecked()) return "Mic/input: Muted";
    const QString primarySource = audioSourceSelect_ ? audioSourceSelect_->currentData().toString() : QString();
    if ((primarySource == QStringLiteral("default-microphone") && !chunkcastSelected())
#ifdef __linux__
        || (isLive_ && core_ && core_->microphoneIsPrimary())
#endif
    ) {
        return QStringLiteral("Mic/input: Primary source");
    }
    if (!includeMicrophoneCheck_ || !includeMicrophoneCheck_->isChecked()) {
        return QStringLiteral("Mic/input: Off");
    }
    const QString text = microphoneDeviceSelect_ ? microphoneDeviceSelect_->currentText().trimmed() : QString();
    const int gain = microphoneAudioGainSpin_ ? microphoneAudioGainSpin_->value() : 100;
    return QStringLiteral("Mic/input: %1 (%2%)")
        .arg(text.isEmpty() ? DEFAULT_MICROPHONE_LABEL : text)
        .arg(gain);
}

void MainWindow::updateAudioMeter(QProgressBar *meter, QLabel *label, float rms, float peak) {
    if (!meter || !label) {
        return;
    }

    double db = (rms > 1.0e-6f) ? (20.0 * std::log10(static_cast<double>(rms))) : -90.0;
    db = std::clamp(db, -90.0, 0.0);
    int meterPct = static_cast<int>(std::round(((db + 60.0) / 60.0) * 100.0));
    meterPct = std::clamp(meterPct, 0, 100);
    meterPct = std::max(meterPct, static_cast<int>(std::round(std::clamp(peak, 0.0f, 1.0f) * 100.0f)));
    meter->setValue(meterPct);

    if (db <= -89.0) {
        label->setText("-inf dB");
    } else {
        label->setText(QString("%1 dB").arg(db, 0, 'f', 1));
    }

    QString meterColor = COLOR_ACCENT;
    if (meterPct >= 85) {
        meterColor = COLOR_RED;
    } else if (meterPct >= 65) {
        meterColor = COLOR_YELLOW;
    }
    meter->setStyleSheet(QString(
        "QProgressBar { border: 1px solid #2f4254; border-radius: 4px; background: #0d1620; }"
        "QProgressBar::chunk { background-color: %1; border-radius: 3px; }").arg(meterColor));
}

void MainWindow::resetOperatorHealthUi() {
    if (connectionHealthLabel_) {
        connectionHealthLabel_->setText(outputSelect_ && outputSelect_->currentData().toString() != "vdo"
            ? QString::fromStdString(output::destinationLabel(outputConfigFromUi())) + " | Not publishing"
            : QStringLiteral("ICE: - | Selected path: - | Peers: 0"));
        connectionHealthLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    }
    if (connectionMediaLabel_) {
        connectionMediaLabel_->setText("Codec: - | FPS: - | Resolution: - | Bitrate: -");
        connectionMediaLabel_->setToolTip({});
        connectionMediaLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    }
    if (systemResourceLabel_) {
        systemResourceLabel_->setText("System: CPU - | RAM -");
        systemResourceLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    }
    if (connectionIssueLabel_) {
        connectionIssueLabel_->setText("Drops/encode/video/audio send: 0/0/0/0 | Last disconnect: none");
        connectionIssueLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    }

    if (primaryAudioSourceLabel_) {
        primaryAudioSourceLabel_->setText(audioSourceSummaryText());
    }
    if (microphoneAudioSourceLabel_) {
        microphoneAudioSourceLabel_->setText(microphoneSourceSummaryText());
    }

    if (channelMeterRow_) channelMeterRow_->hide();
    updateAudioMeter(audioMeter_, audioLevelLabel_, 0.0f, 0.0f);
    updateAudioMeter(primaryAudioMeter_, primaryAudioLevelLabel_, 0.0f, 0.0f);
    updateAudioMeter(microphoneAudioMeter_, microphoneAudioLevelLabel_, 0.0f, 0.0f);
}

void MainWindow::updateOperatorHealthUi(const versus::app::ConnectionHealth &health) {
    const QString iceMode = QString::fromStdString(health.iceMode.empty() ? std::string("-") : health.iceMode);
    const QString candidatePath = QString::fromStdString(
        health.candidatePath.empty() ? std::string("-") : health.candidatePath);

    if (connectionHealthLabel_) {
        connectionHealthLabel_->setText(QString("ICE: %1 | Selected path: %2 | Peers: %3 (%4 HQ / %5 LQ, V%6/A%7)")
            .arg(iceMode)
            .arg(candidatePath)
            .arg(health.peerCount)
            .arg(health.hqPeerCount)
            .arg(health.lqPeerCount)
            .arg(health.activeVideoPeers)
            .arg(health.activeAudioPeers));
        const bool relayPath = candidatePath.contains("Relay", Qt::CaseInsensitive);
        connectionHealthLabel_->setStyleSheet(QString("color: %1;").arg(relayPath ? COLOR_YELLOW : COLOR_TEXT_DIM));
    }

    if (connectionMediaLabel_) {
        QStringList network;
        if (health.videoLossPercent >= 0)
            network << QString("Highest reported video loss %1%").arg(health.videoLossPercent, 0, 'f', 1);
        if (health.videoLossPercent >= 0 || health.videoRetransmissions)
            network << QString("Video packets resent %1").arg(health.videoRetransmissions);
        if (health.pacingDelayMs >= 0)
            network << QString("Highest average pacing delay %1 ms").arg(health.pacingDelayMs, 0, 'f', 1);
        connectionMediaLabel_->setToolTip(network.join('\n'));
        const QString codec = QString::fromStdString(health.codec.empty() ? std::string("-") : health.codec);
        const QString resolution = (health.width > 0 && health.height > 0)
            ? QString("%1x%2").arg(health.width).arg(health.height)
            : QStringLiteral("-");
        connectionMediaLabel_->setText(QString("Codec: %1 | FPS: %2 | Sent: %3 | Bitrate: %4 kbps video / %5 kbps audio")
            .arg(codec)
            .arg(health.frameRate, 0, 'f', 1)
            .arg(resolution)
            .arg(health.videoBitrateKbps, 0, 'f', 0)
            .arg(health.audioBitrateKbps, 0, 'f', 0));
        connectionMediaLabel_->setStyleSheet(QString("color: %1;").arg(COLOR_TEXT_DIM));
    }

    if (systemResourceLabel_) {
        systemResourceLabel_->setText(QString("System: CPU %1 | RAM %2")
            .arg(percentText(health.systemCpuPercent))
            .arg(percentText(health.systemMemoryPercent)));
        systemResourceLabel_->setStyleSheet(
            QString("color: %1;").arg(systemResourceColor(health.systemCpuPercent, health.systemMemoryPercent)));
    }

    if (connectionIssueLabel_) {
        const QString lastDisconnect = health.lastPeerDisconnectReason.empty()
            ? QStringLiteral("none")
            : QString::fromStdString(health.lastPeerDisconnectReason);
        connectionIssueLabel_->setText(QString("Drops/encode/video/audio send: %1 (%2/s) / %3 / %4 / %5 | Last disconnect: %6")
            .arg(static_cast<qulonglong>(health.videoFramesDropped))
            .arg(health.droppedFrameRate, 0, 'f', 1)
            .arg(static_cast<qulonglong>(health.videoEncodeFailures + health.videoEncodeTimeouts))
            .arg(static_cast<qulonglong>(health.videoSendFailures))
            .arg(static_cast<qulonglong>(health.audioSendFailures))
            .arg(lastDisconnect));
        if (health.packedAlphaWaitingPeers > 0) {
            connectionIssueLabel_->setText(
                QString("Browser alpha: %1 viewer(s) not ready for video. Use an updated VDO.Ninja viewer with WebGL enabled.\n")
                    .arg(health.packedAlphaWaitingPeers) + connectionIssueLabel_->text());
        }
        const bool hasFailures = health.videoFramesDropped > 0 ||
                                 health.videoEncodeFailures > 0 ||
                                 health.videoEncodeTimeouts > 0 ||
                                 health.videoSendFailures > 0 ||
                                 health.audioSendFailures > 0 ||
                                 health.packedAlphaWaitingPeers > 0;
        connectionIssueLabel_->setStyleSheet(QString("color: %1;").arg(hasFailures ? COLOR_YELLOW : COLOR_TEXT_DIM));
    }
    if (core_ && core_->isExternalOutput()) {
        const auto status = core_->getOutputStatus();
        if (status.localTest) {
            if (connectionHealthLabel_) connectionHealthLabel_->setText("Local test");
            if (connectionMediaLabel_) connectionMediaLabel_->setText(
                QString("%1 frames decoded   |   %2 audio packets").arg(status.decodedVideo).arg(status.decodedAudio));
            return;
        }
        const auto config = outputConfigFromUi();
        if (config.protocol == output::Protocol::Chunkcast) {
            connectionHealthLabel_->setText(QString("Chunkcast   |   %1 %2   |   %3 direct %4")
                .arg(status.viewers).arg(status.viewers == 1 ? "viewer" : "viewers")
                .arg(status.openPeers).arg(status.openPeers == 1 ? "peer" : "peers"));
            connectionMediaLabel_->setText(QString("%1 signed chunks   |   %2 relay frames   |   %3 reconnects")
                .arg(status.chunks).arg(status.relayFrames).arg(status.reconnects));
            return;
        }
        if (connectionHealthLabel_) connectionHealthLabel_->setText(QString::fromStdString(output::destinationLabel(config)) +
            QString(" | Reconnects: %1 | Queued: %2 KiB").arg(status.reconnects).arg(status.queuedBytes / 1024));
        if (connectionMediaLabel_) {
            const bool aac = config.protocol != output::Protocol::Whip;
            const bool audioEnabled = audioSourceSelect_->currentData().toString() != "none" || includeMicrophoneCheck_->isChecked();
            connectionMediaLabel_->setText(QString("H.264 | %1x%2 | %3 fps | %4%5")
                .arg(health.width).arg(health.height).arg(health.frameRate, 0, 'f', 1)
                .arg(audioEnabled ? (aac ? "AAC audio" : "Opus audio") : "No audio")
                .arg(audioEnabled && aac ? QString(" (%1 kbps target)").arg(config.aacBitrateKbps) : QString()));
        }
    }
}

void MainWindow::setConfigControlsEnabled(bool enabled) {
#ifdef __linux__
    const bool captureEditable = enabled && !(core_ && core_->hasWindowPreview());
    showCursorCheck_->setEnabled(captureEditable);
    rememberSourceCheck_->setEnabled(captureEditable);
    for (auto *margin : cropMargins_) margin->setEnabled(captureEditable);
#endif
    configControlsEnabled_ = enabled;
#ifdef _WIN32
    gameOptions_->setEnabled(enabled);
#endif
    if (enabled && !isLive_ && chunkcastSelected() &&
        previousSourceMode_ != sourceModeSelect_->currentData().toString()) {
        // Stopped while browsing an unconfirmed source. Apply its idle preferences now.
        applySourceAudioPreference(sourceModeSelect_->currentData().toString());
        savePersistedSettings();
    }
    const bool switchingSource = isLive_ && chunkcastSelected() && !startInProgress_ && !stopInProgress_ && !testingLocally_;
    audioOnlyCheck_->setEnabled(enabled);
    chunkcastRecoveryCheck_->setEnabled(enabled);
    for (QWidget *field : std::initializer_list<QWidget *>{outputSelect_, outputUrlInput_, outputSecretInput_,
            outputSecretRevealButton_, outputStreamIdInput_, outputLatencySpin_, aacBitrateSpin_})
        if (field) field->setEnabled(enabled && platform::capabilities().canPublish());
    if (!enabled && outputSecretRevealButton_) outputSecretRevealButton_->setChecked(false);

    if (resetDefaultsAction_) {
        resetDefaultsAction_->setEnabled(enabled && runtimeOptions_.persistedSettingsEnabled);
        profilesMenu_->setEnabled(enabled && runtimeOptions_.persistedSettingsEnabled);
    }

    if (windowListWidget_) {
        windowListWidget_->setEnabled(enabled || switchingSource);
    }
#ifdef __APPLE__
    if (syphonAlphaSelect_) syphonAlphaSelect_->setEnabled(enabled);
#endif
    if (sourceModeSelect_) {
        sourceModeSelect_->setEnabled((enabled || switchingSource) && platform::capabilities().canCapture());
    }
    if (cameraResolutionSelect_) {
        cameraResolutionSelect_->setEnabled(enabled);
    }
    if (cameraFpsSelect_) {
        cameraFpsSelect_->setEnabled(enabled);
    }
    if (streamIdInput_) {
        streamIdInput_->setEnabled(enabled);
    }
    if (passwordInput_) {
        passwordInput_->setEnabled(enabled);
    }
    setSensitiveRevealEnabled(passwordInput_, passwordRevealButton_, enabled, "password");
    if (advancedToggle_) {
        const bool locked = !enabled;
        advancedToggle_->setEnabled(enabled);
        advancedToggle_->setCheckable(true);
        advancedToggle_->setProperty("locked", locked);
        advancedToggle_->setCursor(enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
        advancedToggle_->setToolTip(locked
            ? QStringLiteral("Cannot change settings while live. Stop stream first.")
            : QString());
        advancedToggle_->setAccessibleDescription(locked
            ? QStringLiteral("Unavailable while streaming. Stop the stream before changing advanced settings.")
            : QStringLiteral("Show or hide advanced stream, audio, encoder, and network settings."));
        advancedToggle_->style()->unpolish(advancedToggle_);
        advancedToggle_->style()->polish(advancedToggle_);
        advancedToggle_->update();
    }

    if (roomInput_) {
        roomInput_->setEnabled(enabled);
    }
    if (labelInput_) {
        labelInput_->setEnabled(enabled);
    }
    groupsInput_->setEnabled(enabled);
    if (resolutionSelect_) {
        resolutionSelect_->setEnabled(enabled);
    }
    if (fpsSelect_) {
        fpsSelect_->setEnabled(enabled);
    }
    if (bitrateSelect_) {
        bitrateSelect_->setEnabled(enabled);
    }
    freshFramesCheck_->setEnabled(enabled);
    chunkcastFreshFramesCheck_->setEnabled(enabled);
    protectAudioCheck_->setEnabled(enabled);
    adaptiveBitrateCheck_->setEnabled(enabled);
    viewerFallbackCheck_->setEnabled(enabled);
    videoFecCheck_->setEnabled(enabled);
    videoPacingCheck_->setEnabled(enabled);
    if (customBitrateSpin_) {
        const bool customBitrateSelected = bitrateSelect_ && bitrateSelect_->currentData().toInt() <= 0;
        customBitrateSpin_->setEnabled(enabled && customBitrateSelected);
    }
    if (viewerLimitSpin_) {
        viewerLimitSpin_->setEnabled(enabled);
    }
    if (iceModeSelect_) {
        iceModeSelect_->setEnabled(enabled);
    }
    if (audioSourceSelect_) {
        audioSourceSelect_->setEnabled(enabled && platform::capabilities().audioCapture);
#ifdef __linux__
        if (communicationsOutputSelect_) communicationsOutputSelect_->setEnabled(enabled);
        if (communicationsOutputRefresh_) communicationsOutputRefresh_->setEnabled(enabled);
        if (audioApplicationSelect_) audioApplicationSelect_->setEnabled(enabled);
        if (audioApplicationRefresh_) audioApplicationRefresh_->setEnabled(enabled);
#endif
    }
    if (audioBitrateSpin_) {
        audioBitrateSpin_->setEnabled(enabled);
    }
    if (audioChannelsSelect_) {
        audioChannelsSelect_->setEnabled(enabled);
    }
    if (audioCodecSelect_) audioCodecSelect_->setEnabled(enabled);
    updateAudioEncodingControls();
    if (includeMicrophoneCheck_) {
        includeMicrophoneCheck_->setEnabled(enabled && platform::capabilities().microphoneCapture);
    }
    if (microphoneDeviceSelect_) {
        microphoneDeviceSelect_->setEnabled(enabled && platform::capabilities().microphoneCapture);
    }
    if (primaryAudioGainSpin_) {
        primaryAudioGainSpin_->setEnabled(enabled);
    }
    if (microphoneAudioGainSpin_) {
        microphoneAudioGainSpin_->setEnabled(enabled);
    }
    if (audioLimiterCheck_) {
        audioLimiterCheck_->setEnabled(enabled);
    }
    if (remoteControlCheck_) {
        remoteControlCheck_->setEnabled(enabled);
    }
    if (remoteControlTokenInput_) {
        const bool remoteControlEnabled = remoteControlCheck_ && remoteControlCheck_->isChecked();
        remoteControlTokenInput_->setEnabled(enabled && remoteControlEnabled);
        setSensitiveRevealEnabled(
            remoteControlTokenInput_,
            remoteControlTokenRevealButton_,
            enabled && remoteControlEnabled,
            "control token");
    }
    if (encoderSelect_) {
        encoderSelect_->setEnabled(enabled && platform::capabilities().videoEncoding);
    }
    if (codecSelect_) {
        codecSelect_->setEnabled(enabled && platform::capabilities().videoEncoding);
    }
    if (enabled) {
        onBitratePresetChanged(bitrateSelect_ ? bitrateSelect_->currentIndex() : 0);
    }
    syncCodecUiState();
}

void MainWindow::copyShareLink() {
    if (!core_) return;
    const auto link = QString::fromStdString(core_->getShareLink());
    if (link.isEmpty()) return;
#ifdef __linux__
    // GNOME rejects Wayland clipboard offers from an unfocused client. A tray
    // menu belongs to the shell, so complete its request after our window gains
    // focus instead of claiming that an unaccepted clipboard write succeeded.
    if (QGuiApplication::platformName().startsWith("wayland") &&
        (!isVisible() || QGuiApplication::applicationState() != Qt::ApplicationActive)) {
        pendingShareLinkCopy_ = link;
        updateStatus("Activate this window to finish copying the share link.", "ready");
        if (isMinimized()) showNormal(); else show();
        raise();
        activateWindow();
        if (showHideAction_) showHideAction_->setText("Hide");
        QTimer::singleShot(0, this, &MainWindow::finishPendingShareLinkCopy);
        return;
    }
    pendingShareLinkCopy_.clear();
#endif
    QGuiApplication::clipboard()->setText(link);
    updateStatus("Share link copied to clipboard", "ready");
}

#ifdef __linux__
void MainWindow::finishPendingShareLinkCopy() {
    if (pendingShareLinkCopy_.isEmpty() || quitRequested_ || !isVisible() ||
        QGuiApplication::applicationState() != Qt::ApplicationActive) return;
    const auto link = pendingShareLinkCopy_;
    pendingShareLinkCopy_.clear();
    QGuiApplication::clipboard()->setText(link);
    updateStatus("Share link copied to clipboard", "ready");
}
#endif

void MainWindow::updateTrayLiveIndicator(bool live) {
    if (!trayIcon_) {
        return;
    }

    trayIcon_->setToolTip(live ? APP_TRAY_LIVE : APP_TRAY_IDLE);
    trayIcon_->setIcon(makeTrayLiveIcon(trayBaseIcon_, live));
}

#ifdef __linux__
void MainWindow::applyDesktopCaptureOptions() {
    video::DesktopCaptureOptions options;
    options.showCursor = showCursorCheck_->isChecked();
    options.rememberSource = rememberSourceCheck_->isChecked();
    options.cropLeft = cropMargins_[0]->value(); options.cropTop = cropMargins_[1]->value();
    options.cropRight = cropMargins_[2]->value(); options.cropBottom = cropMargins_[3]->value();
    if (runtimeOptions_.persistedSettingsEnabled) options.settingsFile = makeUiSettings().fileName().toStdString();
    core_->setDesktopCaptureOptions(options);
}

void MainWindow::onWindowPreviewClicked() {
    if (!core_ || isLive_ || startInProgress_ || stopInProgress_ || hasPendingAsyncOperation()) return;
    if (core_->hasWindowPreview()) { stopWindowPreview(); return; }
    if (!sourceModeSelect_ || sourceModeSelect_->currentData().toString() != "window" ||
        !selectedWindowId_.startsWith("portal:")) return;
    previewStartInProgress_ = startInProgress_ = true;
    stopAfterPendingStart_ = false;
    applyDesktopCaptureOptions();
    core_->prepareCaptureStart();
    setConfigControlsEnabled(false);
    updateStatus("Choose a window for local preview. Audio and publishing are off.", "connecting");
    refreshSelectedWindowPreview();
    updateGoLiveButton();
    struct Result { bool started = false; QString error; };
    auto result = std::make_shared<Result>();
    auto *watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher, result]() {
        watcher->deleteLater();
        previewStartInProgress_ = startInProgress_ = false;
        const bool stopRequested = stopAfterPendingStart_;
        stopAfterPendingStart_ = false;
        setConfigControlsEnabled(true);
        updateStatus(result->started ? "Local preview — audio and publishing are off."
                                    : result->error.isEmpty() ? "Window preview cancelled or unavailable." : result->error,
                     result->started || result->error.isEmpty() ? "idle" : "error");
        refreshSelectedWindowPreview();
        updateGoLiveButton();
        if (stopRequested && core_->hasWindowPreview()) stopWindowPreview();
        else maybeQuitAfterPendingOperations();
    });
    auto *core = core_;
    const auto sourceId = selectedWindowId_.toStdString();
    startFuture_ = QtConcurrent::run([core, result, sourceId]() {
        try { result->started = core->startWindowPreview(sourceId); }
        catch (const std::exception &error) { result->error = QString::fromUtf8(error.what()); }
        catch (...) { result->error = "Window preview failed; see log."; }
    });
    watcher->setFuture(startFuture_);
}

void MainWindow::stopWindowPreview() {
    if (!core_ || startInProgress_ || stopInProgress_ || hasPendingAsyncOperation()) return;
    previewStopInProgress_ = stopInProgress_ = true;
    setConfigControlsEnabled(false);
    previewLabel_->setPixmap(QPixmap());
    previewLabel_->setText("Stopping local preview...");
    previewLabel_->setAccessibleDescription(previewLabel_->text());
    updateGoLiveButton();
    auto *watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher]() {
        watcher->deleteLater();
        previewStopInProgress_ = stopInProgress_ = false;
        setConfigControlsEnabled(true);
        updateStatus("Local preview stopped.", "idle");
        refreshSelectedWindowPreview();
        updateGoLiveButton();
        maybeQuitAfterPendingOperations();
    });
    auto *core = core_;
    stopFuture_ = QtConcurrent::run([core]() { core->stopCapture(); });
    watcher->setFuture(stopFuture_);
}
#endif

void MainWindow::refreshSelectedWindowPreview() {
    if (!previewLabel_) {
        return;
    }
    if (!platform::capabilities().canCapture()) {
        previewLabel_->setText(platform::capabilities().unavailableReason);
        previewLabel_->setWordWrap(true);
        return;
    }

    const QString sourceMode = sourceModeSelect_ ? sourceModeSelect_->currentData().toString() : QString("window");
    // Texture previews contain instructions. Let Qt expose their current text
    // to assistive technology and retain the image label for thumbnail previews.
    const bool texturePreview = sourceMode == "spout" || sourceMode == "syphon";
    previewLabel_->setWordWrap(sourceMode == "spout");
    previewLabel_->setAccessibleName(texturePreview ? QString() : QStringLiteral("Selected source preview"));
#ifdef _WIN32
    auto *thumbnail = static_cast<WindowsThumbnail *>(previewLabel_);
    if (sourceMode == "window") {
        thumbnail->setSource(selectedWindowId_);
        if (!windowListWidget_->previewsCheck()->isChecked())
            previewLabel_->setText("Window previews off");
        else if (selectedWindowId_.isEmpty())
            previewLabel_->setText("Select a window to see live preview");
        else
            previewLabel_->setText("Preview unavailable for this window");
        return;
    }
    thumbnail->setSource({});
#endif
#ifdef __linux__
    if (core_ && core_->hasWindowPreview() && !startInProgress_ && !stopInProgress_ &&
        (sourceMode != "window" || !selectedWindowId_.startsWith("portal:") || !core_->isWindowPreviewActive())) {
        stopWindowPreview();
    }
    if (sourceMode != "camera" &&
        (sourceMode != "window" || !selectedWindowId_.startsWith("portal:")))
        previewLabel_->setAccessibleDescription(QString());
#endif
    if (selectedWindowId_.isEmpty()) {
#ifdef __linux__
        previewLabel_->setAccessibleDescription(QString());
#endif
        previewLabel_->setPixmap(QPixmap());
        previewLabel_->setText(
#ifdef __APPLE__
            sourceMode == "syphon" ? "Select a Syphon sender" :
#endif
            sourceMode == "spout"
                ? "Select a Spout2 sender"
                : (sourceMode == "camera"
                    ? "Select a camera / webcam"
                    : "Select a window to see live preview"));
        return;
    }

#ifdef __linux__
    if (sourceMode == "window" && selectedWindowId_.startsWith("portal:")) {
        if (previewStartInProgress_ || previewStopInProgress_) {
            previewLabel_->setPixmap(QPixmap());
            previewLabel_->setText(previewStartInProgress_ ? "Choose a window in the desktop permission dialog."
                                                         : "Stopping local preview...");
            previewLabel_->setAccessibleDescription(previewLabel_->text());
        } else if (isLive_ || (core_ && core_->isWindowPreviewActive())) {
            refreshPublisherPreview();
        } else {
            previewLabel_->setPixmap(QPixmap());
            previewLabel_->setText("Preview window to choose a source before going live.\nYour desktop will ask for permission.");
            previewLabel_->setWordWrap(true);
            previewLabel_->setAccessibleDescription(previewLabel_->text());
        }
        return;
    }
#endif

    if (sourceMode == "camera") {
        previewLabel_->setPixmap(QPixmap());
        QString cameraName = windowListWidget_
            ? windowListWidget_->selectedWindowName()
            : QString();
        if (cameraName.isEmpty()) {
            cameraName = QStringLiteral("Selected camera");
        }

        QStringList lines;
        lines << "Camera selected" << cameraName;
        if (cameraResolutionSelect_ && cameraFpsSelect_) {
            lines << QString("Requested mode: %1 at %2 fps")
                .arg(cameraResolutionSelect_->currentData().toString())
                .arg(cameraFpsSelect_->currentData().toInt());
        }
        const QString microphoneName = microphoneDeviceSelect_
            ? microphoneDeviceSelect_->currentText().trimmed()
            : QString();
        lines << QString("Microphone: %1").arg(
            microphoneName.isEmpty() ? DEFAULT_MICROPHONE_LABEL : microphoneName);

        const QString audioMode = audioSourceSelect_
            ? audioSourceSelect_->currentData().toString()
            : QStringLiteral("default-microphone");
        if (audioMode == "default-microphone") {
            lines << "Selected microphone/input will be the primary audio";
        } else if (audioMode == "none") {
            lines << (includeMicrophoneCheck_ && includeMicrophoneCheck_->isChecked()
                ? "Selected microphone/input will be sent" : "Audio is disabled");
        } else if (includeMicrophoneCheck_ && includeMicrophoneCheck_->isChecked()) {
            lines << "Selected microphone/input will be mixed with the primary audio";
        } else {
            lines << "Select a microphone/input above to add microphone audio";
        }

        if (core_) {
            const auto sourceHealth = core_->getSourceHealth();
            if (sourceHealth.mode == versus::app::VideoSourceMode::Camera &&
                QString::fromStdString(sourceHealth.sourceId) == selectedWindowId_ &&
                sourceHealth.hasFrame) {
                lines << QString("Last capture: %1x%2")
                    .arg(sourceHealth.width)
                    .arg(sourceHealth.height);
            }
        }
        lines << "Camera opens when streaming starts";
        previewLabel_->setText(lines.join('\n'));
#ifdef __linux__
        previewLabel_->setAccessibleDescription(previewLabel_->text());
#endif
        return;
    }

#ifdef __APPLE__
    if (sourceMode == "syphon") {
        previewLabel_->setPixmap(QPixmap());
        QStringList lines{"Syphon sender selected", selectedWindowId_};
        if (core_) {
            const auto health = core_->getSourceHealth();
            if (health.mode == versus::app::VideoSourceMode::Syphon &&
                QString::fromStdString(health.sourceId) == selectedWindowId_ && health.hasFrame) {
                lines << QString("%1x%2").arg(health.width).arg(health.height);
                lines << (health.alphaDetected ? "Transparency detected" : "No transparency detected");
                if (health.resizeCount) lines << QString("Sender resized %1 times").arg(health.resizeCount);
            }
        }
        lines << "Video only; choose audio separately";
        lines << textureAlphaPreviewText();
        lines << "Output uses selected stream resolution";
        previewLabel_->setText(lines.join('\n'));
        return;
    }
#endif
    if (sourceMode == "spout") {
        QStringList lines;
        lines << "Spout2 sender selected" << selectedWindowId_;
        if (core_) {
            const auto sourceHealth = core_->getSourceHealth();
            const bool hasFrame = sourceHealth.mode == versus::app::VideoSourceMode::Spout &&
                QString::fromStdString(sourceHealth.sourceId) == selectedWindowId_ &&
                sourceHealth.hasFrame;
            // Source discovery pauses while live. Keep the selected row and preview in sync.
            if (isLive_ && hasFrame) {
                lines << QString("%1x%2").arg(sourceHealth.width).arg(sourceHealth.height);
                for (auto &sender : spoutSenders_) {
                    if (sender.id != sourceHealth.sourceId) continue;
                    if (sender.width != sourceHealth.width || sender.height != sourceHealth.height) {
                        sender.width = sourceHealth.width;
                        sender.height = sourceHealth.height;
                        windowListWidget_->setWindowList(spoutSenders_);
                    }
                    break;
                }
            } else if (!isLive_) {
                const auto senders = core_->listSpoutSenders();
                const auto match = std::find_if(senders.begin(), senders.end(), [this](const auto &sender) {
                    return QString::fromStdString(sender.id) == selectedWindowId_;
                });
                if (match != senders.end() && match->width > 0 && match->height > 0) {
                    lines << QString("%1x%2").arg(match->width).arg(match->height);
                }
            }
            if (hasFrame) {
                if (sourceHealth.alphaDetected) {
                    lines << "Transparency detected";
                } else if (sourceHealth.greenBackgroundLikely) {
                    lines << "Green background detected";
                } else if (sourceHealth.bgra) {
                    lines << "No transparency detected";
                } else {
                    lines << "Source format does not expose alpha";
                }
                if (sourceHealth.largeSource) {
                    lines << "Large source may lower FPS";
                }
                if (sourceHealth.resizeCount > 0) {
                    lines << QString("Sender resized %1 time%2")
                        .arg(static_cast<qulonglong>(sourceHealth.resizeCount))
                        .arg(sourceHealth.resizeCount == 1 ? "" : "s");
                }
            } else if (isLive_) {
                lines << "Checking source alpha...";
            }
        }

        lines << textureAlphaPreviewText();
        lines << "Video only; choose audio separately";
        lines << "Output uses selected stream resolution";
        previewLabel_->setText(lines.join('\n'));
        return;
    }

#ifndef _WIN32
    QPixmap preview = versus::video::WindowCapture::captureWindowThumbnail(
        selectedWindowId_.toStdString(), 420, 220);
    if (preview.isNull()) {
        previewLabel_->setPixmap(QPixmap());
        previewLabel_->setText("Preview unavailable for this window");
        return;
    }

    previewLabel_->setText(QString());
    QSize targetSize = previewLabel_->contentsRect().size();
    if (!targetSize.isValid() || targetSize.isEmpty()) {
        targetSize = previewLabel_->size();
    }
    if (!targetSize.isValid() || targetSize.isEmpty()) {
        targetSize = QSize(420, 220);
    }
    previewLabel_->setPixmap(preview.scaled(
        targetSize,
        Qt::KeepAspectRatio,
        Qt::SmoothTransformation));
#endif
}

void MainWindow::refreshPublisherPreview() {
    if (!previewLabel_ || !core_ || !sourceModeSelect_) {
        return;
    }
#ifdef __linux__
    if (!isLive_ && !core_->isWindowPreviewActive()) return;
#else
    if (!isLive_) return;
#endif
    const auto sourceMode = sourceModeSelect_->currentData().toString();
    const bool camera = sourceMode == QStringLiteral("camera");
#ifdef _WIN32
    if (gamePickerEnabled() && !testingLocally_ && followGameSelect_->currentIndex() != 0) {
        const auto id = QString::fromStdString(core_->getSourceHealth().sourceId);
        static_cast<WindowsThumbnail *>(previewLabel_)->setSource(id);
        previewLabel_->setText(!windowListWidget_->previewsCheck()->isChecked() ? "Window previews off" :
            id.isEmpty() ? "Waiting for the game" : "Preview unavailable for this window");
        return;
    }
#endif
    if (!camera
#ifdef __linux__
        && sourceMode != QStringLiteral("window")
#endif
    ) {
        return;
    }

    // Reuse the current capture generation; Wayland preview must not create a
    // second portal session or retain pixels after consent/capture has ended.
#ifdef __linux__
    previewLabel_->setAccessibleDescription(!isLive_ ? "Local window preview. Audio and publishing are off."
        : camera ? "Live preview of the selected camera" : "Live preview of the selected window");
#endif
    const auto frame = core_->getPublisherPreviewFrame();
    if (!frame || frame->data.empty() || frame->width <= 0 || frame->height <= 0) {
        previewLabel_->setPixmap(QPixmap());
        previewLabel_->setText(camera ? "Waiting for live camera preview..." : "Waiting for live window preview...");
        return;
    }

    QImage image;
    if (frame->format == versus::video::CapturedFrame::Format::BGRA &&
        frame->stride >= frame->width * 4 &&
        frame->data.size() >=
            static_cast<size_t>(frame->stride) * static_cast<size_t>(frame->height)) {
        image = QImage(
                    frame->data.data(),
                    frame->width,
                    frame->height,
                    frame->stride,
                    QImage::Format_ARGB32)
                    .copy();
    } else if (frame->format == versus::video::CapturedFrame::Format::Gray &&
               frame->stride >= frame->width &&
               frame->data.size() >=
                   static_cast<size_t>(frame->stride) * static_cast<size_t>(frame->height)) {
        image = QImage(
                    frame->data.data(),
                    frame->width,
                    frame->height,
                    frame->stride,
                    QImage::Format_Grayscale8)
                    .copy();
    }

    if (image.isNull()) {
        previewLabel_->setPixmap(QPixmap());
        previewLabel_->setText(camera ? "Live camera preview is unavailable for this pixel format"
                                      : "Live window preview is unavailable for this pixel format");
        return;
    }

    QSize targetSize = previewLabel_->contentsRect().size();
    if (!targetSize.isValid() || targetSize.isEmpty()) {
        targetSize = previewLabel_->size();
    }
    if (!targetSize.isValid() || targetSize.isEmpty()) {
        targetSize = QSize(420, 220);
    }

    previewLabel_->setText(QString());
    previewLabel_->setPixmap(QPixmap::fromImage(image).scaled(
        targetSize,
        Qt::KeepAspectRatio,
        Qt::SmoothTransformation));
}

void MainWindow::closeEvent(QCloseEvent *event) {
    savePersistedSettings();
#ifdef __linux__
    pendingShareLinkCopy_.clear();
#endif

    if (!runtimeOptions_.systemIntegrationsEnabled) {
#ifdef _WIN32
        cancelGameWait();
#endif
        QMainWindow::closeEvent(event);
        return;
    }

    if (!quitRequested_ && minimizeToTrayOnClose_) {
        if (!trayIcon_ && QSystemTrayIcon::isSystemTrayAvailable()) {
            setupTrayIcon();
        }

        if (trayIcon_ && !trayIcon_->isVisible()) {
            trayIcon_->show();
        }

        if (!trayIcon_ || !trayIcon_->isVisible()) {
            event->ignore();
            show();
            raise();
            activateWindow();
            updateStatus("System tray unavailable. App remains open.", "error");
            spdlog::warn("[UI] Close-to-tray requested but tray icon is unavailable; keeping window visible");
            return;
        }

        event->ignore();
        hide();
        if (showHideAction_) {
            showHideAction_->setText("Show");
        }
        return;
    }

#ifdef _WIN32
    cancelGameWait();
#endif
    if (hasPendingAsyncOperation() && !forceQuitRequested_) {
        quitRequested_ = true;
#ifdef __linux__
        if (core_ && (startInProgress_ || (startFuture_.isValid() && !startFuture_.isFinished()))) {
            core_->cancelCaptureStart();
        }
#endif
        if (forceQuitEnabled_ || quitAfterPendingOps_) {
            forceQuitRequested_ = true;
            qApp->setProperty("force_exit_without_shutdown", true);
        } else {
            quitAfterPendingOps_ = true;
            event->ignore();
            updateStatus("Waiting for the current stream operation to finish. Close again to force quit.", "connecting");
            return;
        }
    }

    QMainWindow::closeEvent(event);
}

}  // namespace versus::ui
