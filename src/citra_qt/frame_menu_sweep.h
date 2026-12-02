// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#pragma once

// AzaharFrame qtfit: a test driver (AZAHARFRAME_TEST_MENU_SWEEP) that goes through every action
// of the main window's menu bar: each one that opens a window is checked (it shows, fits the
// screen with its buttons, every control can be reached with the gamepad's D-pad) and closed
// again. Actions that quit, delete, download or reach the internet are only listed.

#include <QString>

class QMainWindow;
class QWidget;

namespace FrameMenuSweep {

void Run(QMainWindow* main, const QString& dir);

/// Every page and tab of a dialog with tabs (Configure, Properties): logs what the pad reaches
/// on each ("xr test: sweep page ...").
void CheckPages(QWidget* dialog, const QString& what);

} // namespace FrameMenuSweep
