#include "versus/ui/stats_panel.h"

#include <QVBoxLayout>

namespace versus::ui {

StatsPanel::StatsPanel(QWidget *parent)
    : QWidget(parent) {
    setupUI();
}

void StatsPanel::setupUI() {
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);

    auto *titleLabel = new QLabel("Live Statistics:", this);
    QFont titleFont = titleLabel->font();
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    mainLayout->addWidget(titleLabel);

    auto *gridLayout = new QGridLayout();
    gridLayout->setColumnStretch(0, 1);
    gridLayout->setColumnStretch(1, 1);
    gridLayout->setSpacing(4);

    auto createLabel = [this](const QString &text) {
        auto *label = new QLabel(text, this);
        label->setStyleSheet("color: #888888;");
        return label;
    };

    auto createValue = [this]() {
        auto *label = new QLabel("-", this);
        return label;
    };

    int row = 0;

    // Video Bitrate
    gridLayout->addWidget(createLabel("Video Bitrate:"), row, 0);
    videoBitrateValue_ = createValue();
    gridLayout->addWidget(videoBitrateValue_, row++, 1);

    // Audio Bitrate
    gridLayout->addWidget(createLabel("Audio Bitrate:"), row, 0);
    audioBitrateValue_ = createValue();
    gridLayout->addWidget(audioBitrateValue_, row++, 1);

    // Frame Rate
    gridLayout->addWidget(createLabel("Frame Rate:"), row, 0);
    frameRateValue_ = createValue();
    gridLayout->addWidget(frameRateValue_, row++, 1);

    // Resolution
    gridLayout->addWidget(createLabel("Resolution:"), row, 0);
    resolutionValue_ = createValue();
    gridLayout->addWidget(resolutionValue_, row++, 1);

    // Codec
    gridLayout->addWidget(createLabel("Codec:"), row, 0);
    codecValue_ = createValue();
    gridLayout->addWidget(codecValue_, row++, 1);

    // Encoder
    gridLayout->addWidget(createLabel("Encoder:"), row, 0);
    encoderValue_ = createValue();
    gridLayout->addWidget(encoderValue_, row++, 1);

    // RTT
    gridLayout->addWidget(createLabel("RTT:"), row, 0);
    rttValue_ = createValue();
    rttValue_->setObjectName("rttValue");
    rttValue_->setAccessibleName("Round-trip network latency");
    rttValue_->setToolTip("Highest round-trip time from recent viewer video reports.");
    gridLayout->addWidget(rttValue_, row++, 1);

    mainLayout->addLayout(gridLayout);
}

void StatsPanel::updateStats(const StreamStats &stats) {
    videoBitrateValue_->setText(QString::number(stats.videoBitrate, 'f', 0) +
        (stats.videoBitrateIsTarget ? " kbps target" : " kbps"));
    audioBitrateValue_->setText(QString::number(stats.audioBitrate, 'f', 0) +
        (stats.audioBitrateIsTarget ? " kbps target" : " kbps"));
    QString rate = QString::number(stats.frameRate, 'f', 1) +
        (stats.frameRateIsTarget ? " fps target" : " fps");
    if (stats.captureRate >= 0)
        rate += tr(" / %1 captured").arg(stats.captureRate, 0, 'f', 1);
    frameRateValue_->setText(rate);
    frameRateValue_->setToolTip(stats.captureRate >= 0 && !stats.audioOnly
        ? tr("Output can repeat frames. Captured counts new window frames per second, including identical pictures.")
        : QString());
    resolutionValue_->setText(QString::number(stats.width) + "x" + QString::number(stats.height));
    if (stats.audioOnly) {
        videoBitrateValue_->setText("-");
        frameRateValue_->setText("-");
        resolutionValue_->setText("-");
    }
    codecValue_->setText(QString::fromStdString(stats.codec));
    encoderValue_->setText(QString::fromStdString(stats.encoder));
    updateRttColor(stats.rtt);
}

void StatsPanel::clear() {
    videoBitrateValue_->setText("-");
    audioBitrateValue_->setText("-");
    frameRateValue_->setText("-");
    frameRateValue_->setToolTip({});
    resolutionValue_->setText("-");
    codecValue_->setText("-");
    encoderValue_->setText("-");
    updateRttColor(-1);
}

void StatsPanel::updateRttColor(double rtt) {
    if (rtt < 0) {
        rttValue_->setText("-");
        rttValue_->setStyleSheet("");
        rttValue_->setAccessibleDescription("No recent round-trip measurement.");
        return;
    }
    QString color;
    QString severity;
    if (rtt > 200) {
        color = "#ff6673";
        severity = "Poor";
    } else if (rtt > 100) {
        color = "#f0c95a";
        severity = "Caution";
    } else {
        color = "#4bd98a";
        severity = "Good";
    }
    rttValue_->setText(QString("%1 ms (%2)")
        .arg(rtt < 1.0 ? QStringLiteral("<1") : QString::number(rtt, 'f', 0))
        .arg(severity));
    rttValue_->setAccessibleDescription(QString("Network latency is %1.").arg(severity));
    rttValue_->setStyleSheet(QString("color: %1;").arg(color));
}

}  // namespace versus::ui
