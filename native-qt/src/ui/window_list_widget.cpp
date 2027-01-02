#include "versus/ui/window_list_widget.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFont>
#include <QSet>
#include <QPainter>
#include <QLinearGradient>
#include <QStyle>

#include "versus/video/window_capture.h"
#ifdef _WIN32
#include "windows_thumbnail.h"
#endif
#ifdef __APPLE__
#include "versus/platform/macos_source_list.h"
#endif

namespace versus::ui {

WindowListWidget::WindowListWidget(QWidget *parent)
    : QWidget(parent) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    // Header with label and refresh button
    auto *headerLayout = new QHBoxLayout();
    headerLabel_ = new QLabel("Select Game/Window:", this);
    headerLabel_->setObjectName("sourceListHeader");
    refreshButton_ = new QPushButton("Refresh", this);
    refreshButton_->setObjectName("refreshSourcesButton");
    refreshButton_->setAccessibleName("Refresh available sources");
    refreshButton_->setFixedWidth(80);

    headerLayout->addWidget(headerLabel_);
    headerLayout->addStretch();
#ifdef _WIN32
    previewsCheck_ = new QCheckBox("Previews", this);
    previewsCheck_->setObjectName("windowPreviewsCheck");
    previewsCheck_->setAccessibleName("Window previews");
    const bool disabled = QCoreApplication::arguments().contains("--no-window-previews");
    previewsCheck_->setChecked(!disabled);
    previewsCheck_->setEnabled(!disabled);
    previewsCheck_->setToolTip(disabled ? "Window previews are disabled for this launch."
                                        : "Show window thumbnails and the selected window preview.");
    headerLayout->addWidget(previewsCheck_);
#endif
    headerLayout->addWidget(refreshButton_);
    layout->addLayout(headerLayout);

#ifdef __APPLE__
    sourceFilter_ = new QLineEdit(this);
    sourceFilter_->setObjectName("sourceFilterInput");
    sourceFilter_->setAccessibleName("Filter capture sources");
    sourceFilter_->setPlaceholderText("Filter by source or app name");
    sourceFilter_->setClearButtonEnabled(true);
    layout->addWidget(sourceFilter_);
    connect(sourceFilter_, &QLineEdit::textChanged, this, &WindowListWidget::applySourceFilter);
#endif

    // Window list
#ifdef __APPLE__
    listWidget_ = platform::createMacSourceList(this);
#else
    listWidget_ = new QListWidget(this);
#endif
    listWidget_->setObjectName("sourceList");
    listWidget_->setAccessibleName("Available capture sources");
    listWidget_->setAccessibleDescription(
        "Choose a source, then use the Go Live button. Press Enter to select the focused source.");
    listWidget_->setMinimumHeight(200);
    listWidget_->setSpacing(4);
    layout->addWidget(listWidget_);

    // Auto-refresh timer (3 seconds)
    autoRefreshTimer_ = new QTimer(this);
    autoRefreshTimer_->setInterval(3000);

    // Connections
    connect(listWidget_, &QListWidget::itemSelectionChanged, this, &WindowListWidget::onSelectionChanged);
    connect(refreshButton_, &QPushButton::clicked, this, &WindowListWidget::onRefreshClicked);
    connect(autoRefreshTimer_, &QTimer::timeout, this, &WindowListWidget::onAutoRefresh);

    // Start auto-refresh
    autoRefreshTimer_->start();
}

void WindowListWidget::applyThumbnail(QLabel *thumbnailLabel,
                                      const versus::video::WindowInfo &window,
                                      bool forceRefresh) {
    if (!thumbnailLabel) {
        return;
    }

    const QString windowId = QString::fromStdString(window.id);
#ifdef _WIN32
    static_cast<WindowsThumbnail *>(thumbnailLabel)->setSource(
        spoutModeEnabled_ || cameraModeEnabled_ ? QString() : windowId);
#endif
    if (spoutModeEnabled_ || cameraModeEnabled_
#ifdef __APPLE__
        || syphonModeEnabled_
#endif
    ) {
        QPixmap fallback(thumbnailLabel->size());
        fallback.fill(Qt::transparent);
        QPainter painter(&fallback);
        painter.setRenderHint(QPainter::Antialiasing, true);

        QLinearGradient gradient(0, 0, fallback.width(), fallback.height());
        gradient.setColorAt(
            0.0,
            cameraModeEnabled_ ? QColor("#28355a") : QColor("#143a46"));
        gradient.setColorAt(1.0, QColor("#101927"));
        painter.setBrush(gradient);
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(fallback.rect(), 6, 6);

        painter.setPen(cameraModeEnabled_ ? QColor("#a9bfff") : QColor("#5de6ff"));
        QFont font = painter.font();
        font.setBold(true);
        font.setPointSize(14);
        painter.setFont(font);
        painter.drawText(
            fallback.rect(),
            Qt::AlignCenter,
            cameraModeEnabled_ ? QStringLiteral("Camera") :
#ifdef __APPLE__
            syphonModeEnabled_ ? QStringLiteral("Syphon") :
#endif
            QStringLiteral("Spout2"));

        thumbnailLabel->setPixmap(fallback);
        thumbnailLabel->setText(QString());
        thumbnailLabel->setProperty("hasThumbnail", true);
        thumbnailLabel->setProperty("thumbnailRetryCount", 0);
        thumbnailCache_[windowId] = fallback;
        return;
    }

#ifndef _WIN32
    if (!forceRefresh) {
        const auto cached = thumbnailCache_.constFind(windowId);
        if (cached != thumbnailCache_.constEnd() && !cached.value().isNull()) {
            thumbnailLabel->setPixmap(cached.value());
            thumbnailLabel->setText(QString());
            thumbnailLabel->setProperty("hasThumbnail", true);
            thumbnailLabel->setProperty("thumbnailRetryCount", 0);
            return;
        }
    }

    QPixmap thumb = versus::video::WindowCapture::captureWindowThumbnail(window.id);
    if (!thumb.isNull()) {
        thumbnailLabel->setPixmap(thumb);
        thumbnailLabel->setText(QString());
        thumbnailLabel->setProperty("hasThumbnail", true);
        thumbnailLabel->setProperty("thumbnailRetryCount", 0);
        thumbnailCache_[windowId] = thumb;
        return;
    }
#else
    Q_UNUSED(forceRefresh)
#endif

    QPixmap fallback(thumbnailLabel->size());
    fallback.fill(Qt::transparent);
    QPainter painter(&fallback);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient gradient(0, 0, fallback.width(), fallback.height());
    gradient.setColorAt(0.0, QColor("#1b1b31"));
    gradient.setColorAt(1.0, QColor("#0f1020"));
    painter.setBrush(gradient);
    painter.setPen(Qt::NoPen);
    painter.drawRoundedRect(fallback.rect(), 6, 6);

    QString initials;
    const QString exe = QString::fromStdString(window.executableName).trimmed();
    if (!exe.isEmpty()) {
        initials = exe.left(1).toUpper();
    } else {
        const QString title = QString::fromStdString(window.name).trimmed();
        initials = title.isEmpty() ? "?" : title.left(1).toUpper();
    }

    painter.setPen(QColor("#96a3ff"));
    QFont font = painter.font();
    font.setBold(true);
    font.setPointSize(18);
    painter.setFont(font);
    painter.drawText(fallback.rect(), Qt::AlignCenter, initials);

    thumbnailLabel->setPixmap(fallback);
    thumbnailLabel->setText(QString());
    thumbnailLabel->setProperty("hasThumbnail", false);
    thumbnailLabel->setProperty("thumbnailRetryCount", 0);
}

QString WindowListWidget::secondaryTextFor(const versus::video::WindowInfo &window) const {
    QString text = QString::fromStdString(window.executableName).trimmed();
#ifdef _WIN32
    if (window.minimized) return text.isEmpty() ? "Minimized" : text + " - Minimized";
#endif
    if (window.width > 0 && window.height > 0) {
        const QString dimensions = QString("%1x%2").arg(window.width).arg(window.height);
        text = text.isEmpty() ? dimensions : QString("%1 - %2").arg(text).arg(dimensions);
    }
    return text;
}

QWidget* WindowListWidget::createItemWidget(const versus::video::WindowInfo &window) {
#ifdef __APPLE__
    auto *widget = new platform::MacSourceRow(listWidget_, QString::fromStdString(window.id));
    widget->setAccessibleName(QString::fromStdString(window.name) + " - " + secondaryTextFor(window));
#else
    auto *widget = new QWidget();
#endif
    widget->setObjectName("itemWidget");
    auto *itemLayout = new QHBoxLayout(widget);
    itemLayout->setContentsMargins(4, 4, 4, 4);
    itemLayout->setSpacing(8);

    // Thumbnail label
#ifdef _WIN32
    auto *thumbnailLabel = new WindowsThumbnail(previewsCheck_);
#else
    auto *thumbnailLabel = new QLabel();
#endif
    thumbnailLabel->setObjectName("thumbnail");
    thumbnailLabel->setFixedSize(120, 68);
    thumbnailLabel->setStyleSheet("background-color: #0a0a14; border-radius: 4px;");
    thumbnailLabel->setAlignment(Qt::AlignCenter);
    applyThumbnail(thumbnailLabel, window);
    itemLayout->addWidget(thumbnailLabel);

    // Text container
    auto *textLayout = new QVBoxLayout();
    textLayout->setContentsMargins(0, 0, 0, 0);
    textLayout->setSpacing(2);

    auto *titleLabel = new QLabel(QString::fromStdString(window.name));
    titleLabel->setTextFormat(Qt::PlainText);
    titleLabel->setObjectName("title");
    QFont titleFont = titleLabel->font();
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    titleLabel->setWordWrap(true);

    auto *exeLabel = new QLabel(secondaryTextFor(window));
    exeLabel->setTextFormat(Qt::PlainText);
    exeLabel->setObjectName("exe");
    exeLabel->setStyleSheet("color: #a9b9c8;");

    textLayout->addWidget(titleLabel);
    textLayout->addWidget(exeLabel);
    textLayout->addStretch();
    itemLayout->addLayout(textLayout, 1);

    return widget;
}

void WindowListWidget::updateItemWidget(QWidget *widget,
                                        const versus::video::WindowInfo &window,
                                        bool forceThumbnailRefresh) {
#ifdef __APPLE__
    widget->setAccessibleName(QString::fromStdString(window.name) + " - " + secondaryTextFor(window));
#endif
    if (auto *titleLabel = widget->findChild<QLabel*>("title")) {
        titleLabel->setText(QString::fromStdString(window.name));
    }
    if (auto *exeLabel = widget->findChild<QLabel*>("exe")) {
        exeLabel->setText(secondaryTextFor(window));
    }
    if (auto *thumbnailLabel = widget->findChild<QLabel*>("thumbnail")) {
        if (forceThumbnailRefresh) {
            applyThumbnail(thumbnailLabel, window, true);
            return;
        }
#ifdef _WIN32
        if (!spoutModeEnabled_ && !cameraModeEnabled_) {
            static_cast<WindowsThumbnail *>(thumbnailLabel)->setSource(QString::fromStdString(window.id));
            return;
        }
#endif

        if (thumbnailLabel->property("hasThumbnail").toBool()) {
            return;
        }

        const int retryCount = thumbnailLabel->property("thumbnailRetryCount").toInt() + 1;
        thumbnailLabel->setProperty("thumbnailRetryCount", retryCount);
        if (retryCount % 4 == 0) {
            applyThumbnail(thumbnailLabel, window);
        }
    }
}

void WindowListWidget::setWindowList(const std::vector<versus::video::WindowInfo> &windows) {
#ifdef _WIN32
    previewsCheck_->setVisible(!spoutModeEnabled_ && !cameraModeEnabled_);
#endif
    // Removing a selected row can briefly select its neighbor. Refresh must
    // preserve the user's source or clear it, never silently choose another.
    const QSignalBlocker selectionBlocker(listWidget_);
    const bool forceThumbnailRefresh = forceThumbnailRefreshOnNextSet_;
    forceThumbnailRefreshOnNextSet_ = false;
    if (forceThumbnailRefresh) {
        thumbnailCache_.clear();
    }

    // Build set of incoming window IDs
    QSet<QString> incomingIds;
    for (const auto &window : windows) {
        QString id = QString::fromStdString(window.id);
        incomingIds.insert(id);
    }

    // Handle empty state: remove placeholder if windows arrived, or add if empty
    if (windows.empty()) {
        // Clear all and show placeholder
        if (windowItems_.isEmpty() && listWidget_->count() == 1) {
            // Already showing placeholder
            return;
        }
        listWidget_->clear();
        windowItems_.clear();
        thumbnailCache_.clear();
        if (!selectedWindowId_.isEmpty()) {
            selectedWindowId_.clear();
            emit windowSelected(selectedWindowId_);
        }
        auto *item = new QListWidgetItem(emptyText_);
        item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
        item->setForeground(QColor(136, 136, 136));
        listWidget_->addItem(item);
        return;
    }

    // Remove placeholder if it exists (check if we have no tracked windows but list has an item)
    if (windowItems_.isEmpty() && listWidget_->count() > 0) {
        listWidget_->clear();
    }

    // Remove windows that no longer exist
    QList<QString> toRemove;
    for (auto it = windowItems_.begin(); it != windowItems_.end(); ++it) {
        if (!incomingIds.contains(it.key())) {
            toRemove.append(it.key());
        }
    }
    for (const QString &id : toRemove) {
        if (QListWidgetItem *item = windowItems_.value(id)) {
            int row = listWidget_->row(item);
            if (row >= 0) {
                delete listWidget_->takeItem(row);
            }
            windowItems_.remove(id);
            thumbnailCache_.remove(id);
        }
    }

    if (!selectedWindowId_.isEmpty() && !incomingIds.contains(selectedWindowId_)) {
        selectedWindowId_.clear();
        listWidget_->setCurrentItem(nullptr);
        listWidget_->clearSelection();
        emit windowSelected(selectedWindowId_);
    }

    // Add new windows and update existing ones
    for (const auto &window : windows) {
        QString id = QString::fromStdString(window.id);
        const QString title = QString::fromStdString(window.name).trimmed();
        const QString secondary = secondaryTextFor(window);
        const QString accessibleText = secondary.isEmpty()
            ? title
            : QString("%1 - %2").arg(title, secondary);

        if (windowItems_.contains(id)) {
            // Update existing item
            QListWidgetItem *item = windowItems_[id];
            // The custom row widget renders the visible title/details. Leaving
            // DisplayRole populated makes the item delegate paint the same text
            // underneath that widget, which can show through and overlap it.
            item->setText(QString());
            item->setData(Qt::AccessibleTextRole, accessibleText);
            item->setToolTip(accessibleText);
            if (QWidget *widget = listWidget_->itemWidget(item)) {
                updateItemWidget(widget, window, forceThumbnailRefresh);
            }
        } else {
            // Add new item
            auto *item = new QListWidgetItem();
            item->setData(Qt::UserRole, id);
            item->setText(QString());
            item->setData(Qt::AccessibleTextRole, accessibleText);
            item->setToolTip(accessibleText);
            item->setSizeHint(QSize(0, 84));

            QWidget *widget = createItemWidget(window);

            listWidget_->addItem(item);
            listWidget_->setItemWidget(item, widget);
            windowItems_[id] = item;
        }
    }

    // Restore selection if it still exists
    if (!selectedWindowId_.isEmpty() && windowItems_.contains(selectedWindowId_)) {
        listWidget_->setCurrentItem(windowItems_[selectedWindowId_]);
    }
#ifdef __APPLE__
    applySourceFilter();
#endif
    updateSelectionVisuals();
}

#ifdef __APPLE__
void WindowListWidget::applySourceFilter() {
    if (!listWidget_ || !sourceFilter_) return;
    const QString query = sourceFilter_->text().trimmed();
    bool selectionHidden = false;
    for (auto it = windowItems_.cbegin(); it != windowItems_.cend(); ++it) {
        const bool hidden = !it.value()->data(Qt::AccessibleTextRole).toString()
            .contains(query, Qt::CaseInsensitive);
        it.value()->setHidden(hidden);
        selectionHidden |= hidden && it.key() == selectedWindowId_;
    }
    if (selectionHidden) clearSelection();
}
#endif

QString WindowListWidget::selectedWindowId() const {
    return selectedWindowId_;
}

bool WindowListWidget::selectWindowId(const QString &id) {
    auto *item = windowItems_.value(id);
    if (!item || item->isHidden() || !(item->flags() & Qt::ItemIsEnabled)) return false;
    listWidget_->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
    return selectedWindowId_ == id;
}

void WindowListWidget::clearSelection() {
    const bool hadSelection = !selectedWindowId_.isEmpty();
    selectedWindowId_.clear();
    if (listWidget_) {
        listWidget_->clearSelection();
        listWidget_->setCurrentItem(nullptr);
    }
    updateSelectionVisuals();
    if (hadSelection) {
        emit windowSelected(QString());
    }
}

QString WindowListWidget::selectedWindowName() const {
    const auto itemIt = windowItems_.constFind(selectedWindowId_);
    if (itemIt == windowItems_.constEnd() || !itemIt.value() || !listWidget_) {
        return {};
    }
    QWidget *widget = listWidget_->itemWidget(itemIt.value());
    QLabel *titleLabel = widget ? widget->findChild<QLabel *>("title") : nullptr;
    return titleLabel ? titleLabel->text().trimmed() : QString();
}

void WindowListWidget::setAutoRefreshEnabled(bool enabled) {
    if (enabled) {
        autoRefreshTimer_->start();
    } else {
        autoRefreshTimer_->stop();
    }
}

void WindowListWidget::requestThumbnailRefresh() {
    forceThumbnailRefreshOnNextSet_ = true;
}

void WindowListWidget::setHeaderText(const QString &text) {
    if (headerLabel_) {
        headerLabel_->setText(text);
    }
}

void WindowListWidget::setEmptyText(const QString &text) {
    if (emptyText_ == text) {
        return;
    }
    emptyText_ = text;
    if (windowItems_.isEmpty() && listWidget_ && listWidget_->count() == 1) {
        listWidget_->item(0)->setText(emptyText_);
    }
}

#ifdef __APPLE__
void WindowListWidget::setSyphonModeEnabled(bool enabled) {
    if (syphonModeEnabled_ == enabled) return;
    syphonModeEnabled_ = enabled;
    if (enabled) {
        spoutModeEnabled_ = false;
        cameraModeEnabled_ = false;
    }
    if (sourceFilter_) sourceFilter_->clear();
    thumbnailCache_.clear();
    requestThumbnailRefresh();
}
#endif

void WindowListWidget::setSpoutModeEnabled(bool enabled) {
    if (spoutModeEnabled_ == enabled && (!enabled || !cameraModeEnabled_)) {
        return;
    }
    spoutModeEnabled_ = enabled;
    if (enabled) {
        cameraModeEnabled_ = false;
    }
    thumbnailCache_.clear();
    requestThumbnailRefresh();
}

void WindowListWidget::setCameraModeEnabled(bool enabled) {
    if (cameraModeEnabled_ == enabled && (!enabled || !spoutModeEnabled_)) {
        return;
    }
    cameraModeEnabled_ = enabled;
#ifdef __APPLE__
    if (sourceFilter_) sourceFilter_->clear();
#endif
    if (enabled) {
        spoutModeEnabled_ = false;
    }
    thumbnailCache_.clear();
    requestThumbnailRefresh();
}

void WindowListWidget::onSelectionChanged() {
    const auto selected = listWidget_->selectedItems();
    const QString id = selected.isEmpty() ? QString() : selected.first()->data(Qt::UserRole).toString();
    if (id == selectedWindowId_) {
        return;
    }

    selectedWindowId_ = id;
    updateSelectionVisuals();
    emit windowSelected(selectedWindowId_);
}

void WindowListWidget::updateSelectionVisuals() {
    for (auto it = windowItems_.constBegin(); it != windowItems_.constEnd(); ++it) {
        QListWidgetItem *item = it.value();
        QWidget *widget = item && listWidget_ ? listWidget_->itemWidget(item) : nullptr;
        if (!widget) {
            continue;
        }
#ifdef __APPLE__
        const bool wasSelected = widget->property("selectedSource").toBool();
#endif
        widget->setProperty("selectedSource", it.key() == selectedWindowId_);
#ifdef __APPLE__
        if (wasSelected != (it.key() == selectedWindowId_)) platform::notifyMacSourceSelection(widget);
#endif
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
        widget->update();
    }
}

void WindowListWidget::onRefreshClicked() {
    requestThumbnailRefresh();
    emit refreshRequested();
}

void WindowListWidget::onAutoRefresh() {
    emit autoRefreshRequested();
}

}  // namespace versus::ui
