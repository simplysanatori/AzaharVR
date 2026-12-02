// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: Configure's pages in scroll areas (citra_qt/configuration/frame_fit.h).

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <catch2/catch_test_macros.hpp>
#include "citra_qt/configuration/frame_fit.h"

namespace {

QApplication& FitApp() {
    static int argc = 1;
    static char arg0[] = "frame_qt_tests";
    static char* argv[] = {arg0, nullptr};
    if (auto* app = qobject_cast<QApplication*>(QApplication::instance())) {
        return *app;
    }
    static QApplication* app = new QApplication(argc, argv);
    return *app;
}

void Wheel(QWidget* w, int delta) {
    const QPointF at(w->width() / 2.0, w->height() / 2.0);
    QWheelEvent e(at, w->mapToGlobal(at), QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier,
                  Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(w, &e);
}

} // namespace

TEST_CASE("FrameFit: the wheel scrolls the page, not a setting under it", "[frame_xr]") {
    FitApp();
    QDialog dialog;
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* combo = new QComboBox;
    combo->addItems({QStringLiteral("One"), QStringLiteral("Two"), QStringLiteral("Three")});
    layout->addWidget(combo);
    auto* tall = new QWidget;
    tall->setMinimumHeight(3000);
    layout->addWidget(tall);
    auto* area = new FrameFit::PageArea(page, &dialog);
    auto* dl = new QVBoxLayout(&dialog);
    dl->addWidget(area);
    dialog.resize(400, 300);
    dialog.show();
    QCoreApplication::processEvents();

    combo->clearFocus(); // not clicked (an earlier test may have left the focus here)
    QCoreApplication::processEvents();
    REQUIRE(combo->focusPolicy() == Qt::StrongFocus);
    REQUIRE_FALSE(combo->hasFocus());
    REQUIRE(area->verticalScrollBar()->value() == 0);
    Wheel(combo, -120); // down
    QCoreApplication::processEvents();
    REQUIRE(combo->currentIndex() == 0);             // the setting stays
    REQUIRE(area->verticalScrollBar()->value() > 0); // the page moved

    // Clicked (focused): the wheel is the combo box's again
    combo->setFocus();
    QCoreApplication::processEvents();
    if (combo->hasFocus()) { // offscreen platforms may not give focus without a window manager
        Wheel(combo, -120);
        QCoreApplication::processEvents();
        REQUIRE(combo->currentIndex() == 1);
    }

    // The page's own size is the hint (the window opens whole when the screen has room)
    REQUIRE(area->sizeHint().height() >= 3000);
    REQUIRE(FrameFit::PageOf(area) == page);
    REQUIRE(FrameFit::AreaOf(page) == area);
}
