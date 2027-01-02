#include "versus/ui/main_window.h"

#include <QApplication>
#include <QBuffer>
#include <QJsonArray>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollArea>

namespace versus::ui {
namespace {

QJsonObject rejected(const QString &reason) {
    return {{"ok", false}, {"error", reason}};
}

QJsonObject describe(QWidget *widget) {
    QJsonObject info{{"enabled", widget->isEnabled()}};
    if (auto *combo = qobject_cast<QComboBox *>(widget)) {
        QJsonArray choices;
        for (int i = 0; i < combo->count(); ++i) {
            if (combo->model()->index(i, combo->modelColumn()).flags() & Qt::ItemIsEnabled)
                choices.append(combo->itemText(i));
        }
        info["choices"] = choices;
        info["value"] = combo->currentText();
    } else if (auto *spin = qobject_cast<QSpinBox *>(widget)) {
        info["min"] = spin->minimum();
        info["max"] = spin->maximum();
        info["value"] = spin->value();
    } else if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
        if (button->isCheckable()) info["value"] = button->isChecked();
        else info["action"] = true;
    }
    return info;
}

}  // namespace

QJsonObject MainWindow::controlUi(const QJsonObject &action) {
    // Only bind ordinary stream controls. Never dispatch arbitrary widget names,
    // key events, URLs, credential fields, file dialogs or clipboard actions.
    QMap<QString, QWidget *> controls{
        {"advanced", advancedToggle_}, {"sourceMode", sourceModeSelect_}, {"sourceId", windowListWidget_},
        {"output", outputSelect_}, {"resolution", resolutionSelect_}, {"fps", fpsSelect_},
        {"cameraResolution", cameraResolutionSelect_}, {"cameraFps", cameraFpsSelect_},
        {"bitrate", bitrateSelect_}, {"customBitrate", customBitrateSpin_}, {"encoder", encoderSelect_},
        {"codec", codecSelect_}, {"videoPacing", videoPacingCheck_}, {"videoFec", videoFecCheck_},
        {"freshFrames", chunkcastSelected() ? chunkcastFreshFramesCheck_ : freshFramesCheck_},
        {"adaptiveBitrate", adaptiveBitrateCheck_},
        {"protectAudio", protectAudioCheck_}, {"viewerFallback", viewerFallbackCheck_},
        {"audioSource", audioSourceSelect_}, {"microphone", microphoneDeviceSelect_},
        {"microphoneMuted", microphoneMuteButton_}, {"audioGain", primaryAudioGainSpin_},
        {"microphoneGain", microphoneAudioGainSpin_}, {"audioLimiter", audioLimiterCheck_},
        {"audioOnly", audioOnlyCheck_}, {"extendedRecovery", chunkcastRecoveryCheck_},
        {"broadcastMuted", muteBroadcastButton_}, {"switchSource", switchSourceButton_},
        {"testStream", testStreamButton_}
    };
    const auto output = outputSelect_->currentData().toString();
    const auto mode = sourceModeSelect_->currentData().toString();
#ifdef _WIN32
    controls.insert("windowPreviews", windowListWidget_->previewsCheck());
#endif
    if (output == "vdo") controls.insert("streamId", streamIdInput_);
    if (!isLive_ && (output == "vdo" || output == "chunkcast")) controls.insert("goLive", goLiveButton_);

    const bool blocked = QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
                         !isVisible() || quitRequested_ || startInProgress_ || stopInProgress_ || hasPendingAsyncOperation();
    if (action.isEmpty()) {
        QJsonObject fields;
        for (auto it = controls.cbegin(); it != controls.cend(); ++it) {
            if (!it.value() || !it.value()->isVisibleTo(this)) continue;
            auto info = describe(it.value());
            if (it.value() == windowListWidget_) info["value"] = selectedWindowId_;
            if (it.value() == streamIdInput_) info["writeOnly"] = true;
            fields[it.key()] = info;
        }
        return {{"ok", true}, {"blocked", blocked}, {"live", isLive_}, {"output", output},
                {"sourceMode", mode}, {"sourceId", selectedWindowId_}, {"controls", fields}};
    }

    const auto key = action.value("control").toString();
    const auto value = action.value("value");
    if (key == "screenshot") {
        // Render only Game Capture, including its scrollable settings when offscreen.
        auto *scroll = findChild<QScrollArea *>("mainScrollArea");
        auto *content = scroll ? scroll->widget() : centralWidget();
        auto image = content->grab();
        if (image.isNull()) return rejected("Game Capture could not render its window.");
        QPainter painter(&image);
        auto mask = [&](QWidget *field) {
            if (field && content->isAncestorOf(field) && field->isVisibleTo(content))
                painter.fillRect(QRect(field->mapTo(content, QPoint()), field->size()), Qt::black);
        };
        for (auto *edit : content->findChildren<QLineEdit *>()) {
            if (!qobject_cast<QAbstractSpinBox *>(edit->parentWidget()) &&
                !qobject_cast<QComboBox *>(edit->parentWidget())) mask(edit);
        }
        mask(shareLabel_);
        mask(outputSummaryLabel_);
        painter.end();
        if (image.width() > 2048 || image.height() > 2048)
            image = image.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QBuffer png;
        png.open(QIODevice::WriteOnly);
        if (!image.save(&png, "PNG")) return rejected("Could not encode the image.");
        return {{"ok", true}, {"png", QString::fromLatin1(png.data().toBase64())}};
    }

    auto *widget = controls.value(key);
    if (blocked || !widget || !widget->isVisibleTo(this) || !widget->isEnabled())
        return rejected("Control unavailable. Inspect the window again.");
    if (widget == windowListWidget_) {
        // Automatic refresh pauses while live. Include senders that just appeared.
        refreshWindowList();
        if (value.toString().isEmpty() || !windowListWidget_->selectWindowId(value.toString()))
            return rejected("Source unavailable. Check source mode and refresh the source list.");
    } else if (widget == streamIdInput_) {
        static const QRegularExpression id(R"(^[A-Za-z0-9_-]{1,1024}\z)");
        if (!id.match(value.toString()).hasMatch()) return rejected("Use a plain stream ID.");
        streamIdInput_->setText(value.toString());
    } else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
        const int index = combo->findText(value.toString());
        if (!value.isString() || index < 0 || !(combo->model()->index(index, combo->modelColumn()).flags() & Qt::ItemIsEnabled))
            return rejected("Choose an enabled option by its exact label.");
        for (int i = index + 1; i < combo->count(); ++i)
            if (combo->itemText(i) == value.toString()) return rejected("Ambiguous choice. Select it in the app.");
        combo->setCurrentIndex(index);
    } else if (auto *spin = qobject_cast<QSpinBox *>(widget)) {
        const int n = value.toInt();
        if (!value.isDouble() || value.toDouble() != n || n < spin->minimum() || n > spin->maximum())
            return rejected("Expected an integer in the displayed range.");
        spin->setValue(n);
    } else if (auto *button = qobject_cast<QAbstractButton *>(widget)) {
        if (button->isCheckable()) {
            if (!value.isBool()) return rejected("Expected true or false.");
            if (value.toBool() != button->isChecked()) button->click();
        } else {
            // A second click on Go Live would stop a running stream. Require the
            // reviewed source and destination again before starting or switching.
            if (value.toString() != output || action.value("sourceMode").toString() != mode ||
                selectedWindowId_.isEmpty() || action.value("sourceId").toString() != selectedWindowId_)
                return rejected("Confirm the current output, sourceMode and sourceId.");
            if (mode == "window") {
                const auto pid = action.value("sourcePid").toInt();
                bool found = false;
                for (const auto &window : core_->listWindows()) {
                    if (QString::fromStdString(window.id) == selectedWindowId_ &&
                        pid > 0 && int(window.processId) == pid) found = true;
                }
                if (!found) return rejected("Window changed. Check sourcePid with the current source list.");
            }
            button->click();
            if (!startInProgress_) return rejected("Could not start the operation. Check the source, audio and output settings.");
        }
    } else {
        return rejected("Unsupported control.");
    }
    return controlUi({});
}

}  // namespace versus::ui
