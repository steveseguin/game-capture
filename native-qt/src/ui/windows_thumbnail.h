#pragma once

#include <QCheckBox>
#include <QEvent>
#include <QGuiApplication>
#include <QLabel>
#include <windows.h>
#include <dwmapi.h>

namespace versus::ui {

// Let the compositor display the existing window surface. Never ask a game to
// paint into our DC or substitute pixels from the desktop if DWM declines.
class WindowsThumbnail final : public QLabel {
  public:
    explicit WindowsThumbnail(QCheckBox *previews, QWidget *parent = nullptr)
        : QLabel(parent), previewsEnabled_(previews->isChecked()) {
        connect(previews, &QCheckBox::toggled, this, [this](bool enabled) {
            previewsEnabled_ = enabled;
            if (enabled) refresh();
            else detach();
        });
    }

    ~WindowsThumbnail() override { detach(); }

    void setSource(const QString &id) {
        const auto source = reinterpret_cast<HWND>(id.toULongLong());
        if (source != source_) {
            detach();
            source_ = source;
        }
        refresh();
    }

  protected:
    void showEvent(QShowEvent *event) override {
        QLabel::showEvent(event);
        // DWM draws into the top-level HWND. A row can move when either
        // scroll area scrolls, without the label receiving a move event.
        for (auto *parent = parentWidget(); parent; parent = parent->parentWidget())
            parent->installEventFilter(this);
        refresh();
    }

    void hideEvent(QHideEvent *event) override {
        for (auto *parent = parentWidget(); parent; parent = parent->parentWidget())
            parent->removeEventFilter(this);
        detach();
        QLabel::hideEvent(event);
    }

    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Move || event->type() == QEvent::Resize ||
            event->type() == QEvent::WinIdChange || event->type() == QEvent::ScreenChangeInternal)
            refresh();
        return QLabel::eventFilter(object, event);
    }

    void moveEvent(QMoveEvent *event) override {
        QLabel::moveEvent(event);
        refresh();
    }

    void resizeEvent(QResizeEvent *event) override {
        QLabel::resizeEvent(event);
        refresh();
    }

    void paintEvent(QPaintEvent *event) override {
        if (thumbnail_) QFrame::paintEvent(event);
        else QLabel::paintEvent(event);
    }

  private:
    void detach() {
        if (!thumbnail_) return;
        DwmUnregisterThumbnail(thumbnail_);
        thumbnail_ = nullptr;
        update();
    }

    void refresh() {
        if (!previewsEnabled_ || !source_ || !isVisible()) return;
        auto *top = window();
        const auto destination = reinterpret_cast<HWND>(top->internalWinId());
        const QRect visible = visibleRegion().boundingRect().intersected(contentsRect());
        if (!destination || destination == source_ || visible.isEmpty() ||
            QGuiApplication::platformName() != "windows" || !IsWindowVisible(source_) || IsIconic(source_)) {
            detach();
            return;
        }
        DWORD cloaked = 0;
        DWORD affinity = WDA_NONE;
        if ((SUCCEEDED(DwmGetWindowAttribute(source_, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) ||
            (GetWindowDisplayAffinity(source_, &affinity) && affinity != WDA_NONE)) {
            detach();
            return;
        }
        if (destination != destination_) {
            detach();
            destination_ = destination;
        }
        if (!thumbnail_) {
            if (FAILED(DwmRegisterThumbnail(destination, source_, &thumbnail_))) return;
            update();
        }
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(thumbnail_, &size)) || size.cx <= 0 || size.cy <= 0) {
            detach();
            return;
        }

        // Fit first, then crop the source and destination together so a
        // partially scrolled thumbnail cannot draw over nearby controls.
        QRect image(QPoint(), QSize(size.cx, size.cy).scaled(contentsRect().size(), Qt::KeepAspectRatio));
        image.moveCenter(contentsRect().center());
        const QRect crop = image.intersected(visible);
        if (crop.isEmpty()) {
            detach();
            return;
        }
        const auto pos = mapTo(top, crop.topLeft());
        const auto scale = top->devicePixelRatioF();
        const auto offset = crop.topLeft() - image.topLeft();
        DWM_THUMBNAIL_PROPERTIES props{};
        props.dwFlags = DWM_TNP_VISIBLE | DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE;
        props.fVisible = TRUE;
        props.rcDestination = {qRound(pos.x() * scale), qRound(pos.y() * scale),
                               qRound((pos.x() + crop.width()) * scale), qRound((pos.y() + crop.height()) * scale)};
        props.rcSource = {MulDiv(offset.x(), size.cx, image.width()), MulDiv(offset.y(), size.cy, image.height()),
                          MulDiv(offset.x() + crop.width(), size.cx, image.width()),
                          MulDiv(offset.y() + crop.height(), size.cy, image.height())};
        if (FAILED(DwmUpdateThumbnailProperties(thumbnail_, &props))) detach();
    }

    bool previewsEnabled_;
    HWND source_ = nullptr;
    HWND destination_ = nullptr;
    HTHUMBNAIL thumbnail_ = nullptr;
};

}  // namespace versus::ui
