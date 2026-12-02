// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: Configure and a game's Properties fit the screen. The VR group makes the
// Graphics page about 1700 px tall, and Qt sized the whole window to its tallest page, so OK and
// Cancel ended up below the screen on any monitor. Each page now sits in a scroll area that asks
// for the page's own size (so a big screen still shows a page whole), and the window is capped to
// the screen it opens on.

#pragma once

#include <algorithm>
#include <QDialog>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>

namespace FrameFit {

// How much of the screen the window may take at most.
inline constexpr double kScreenShare = 0.92;

// A scroll area whose size hint is its page's, so the window still opens at its natural size when
// the screen has room for it (QScrollArea's own hint stops at about 600 x 400).
class PageArea final : public QScrollArea {
public:
    explicit PageArea(QWidget* page, QWidget* parent) : QScrollArea(parent) {
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        setWidget(page);
    }

    QSize sizeHint() const override {
        if (!widget()) {
            return QScrollArea::sizeHint();
        }
        // Room for a vertical scroll bar, so a capped window does not also need a horizontal one
        const int bar = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this);
        return widget()->sizeHint() + QSize(bar, 0);
    }
};

// The scroll area that holds the page, or nullptr.
inline QScrollArea* AreaOf(QWidget* page) {
    for (QWidget* w = page ? page->parentWidget() : nullptr; w; w = w->parentWidget()) {
        if (auto* area = qobject_cast<QScrollArea*>(w)) {
            return area;
        }
    }
    return nullptr;
}

// The page shown by a tab: the scroll area's page, or the tab itself.
inline QWidget* PageOf(QWidget* tab) {
    if (auto* area = qobject_cast<QScrollArea*>(tab); area && area->widget()) {
        return area->widget();
    }
    return tab;
}

// The dialog's own size, capped to the screen its parent (or the dialog) is on.
inline void ToScreen(QDialog* dialog) {
    QScreen* screen = dialog->parentWidget() ? dialog->parentWidget()->screen() : dialog->screen();
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        return;
    }
    const QRect avail = screen->availableGeometry();
    const QSize most(static_cast<int>(avail.width() * kScreenShare),
                     static_cast<int>(avail.height() * kScreenShare));
    // The hint, not adjustSize(): that one stops a window at 2/3 of the screen
    const QSize want = dialog->sizeHint().expandedTo(dialog->minimumSizeHint());
    dialog->resize(want.boundedTo(most));
    // Centred on the screen, which Qt only does by itself over a parent that is centred
    const QRect frame(QPoint(0, 0), dialog->size());
    dialog->move(avail.center() - frame.center());
}

} // namespace FrameFit
