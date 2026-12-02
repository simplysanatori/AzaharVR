// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

// AzaharFrame qtfit: see frame_menu_sweep.h.

#include <utility>
#include <vector>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QScreen>
#include <QSet>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include "citra_qt/frame_menu_sweep.h"
#include "citra_qt/frame_pad_nav.h"
#include "citra_qt/frame_test_env.h"
#include "common/logging/log.h"
#include "frame_xr/frame_xr.h"

namespace FrameMenuSweep {
namespace {

struct Entry {
    QString path;
    QAction* action;
};

void Collect(QMenu* menu, const QString& path, std::vector<Entry>& out) {
    for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
            continue;
        }
        const QString name =
            path + QStringLiteral(" > ") + QString(a->text()).remove(QLatin1Char('&'));
        if (a->menu()) {
            Collect(a->menu(), name, out);
        } else {
            out.push_back({name, a});
        }
    }
}

/// Why an action is only listed: it quits, deletes, downloads, opens another program or
/// reaches the internet. Empty: it is tried.
QString Skipped(const QString& path) {
    static const char* const kWords[] = {
        "Exit",       "Quit",      "Remove",  "Delete",        "Uninstall",    "Update",
        "Download",   "Check for", "Report",  "Compatibility", "Public",       "Lobby",
        "Folder",     "Restart",   "Website", "FAQ",           "Discord",      "GitHub",
        "Ko-fi",      "Donate",    "Upload",  "Emerald",       "Recent Files", "Load State",
        "Save State", "Autosave",  "Quick",   "Debug >",       "Clear",        "Open Log",
        "Switch to",  "Stop",      "Reset",   "Close Room",    "Leave Room",
    };
    for (const char* w : kWords) {
        if (path.contains(QLatin1String(w), Qt::CaseInsensitive)) {
            return QString::fromLatin1(w);
        }
    }
    const QString extra = FrameTestEnv("AZAHARFRAME_TEST_MENU_SWEEP_SKIP");
    for (const QString& w : extra.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (path.contains(w, Qt::CaseInsensitive)) {
            return w;
        }
    }
    return {};
}

void Wait(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

QString Describe(QWidget* w, QMainWindow* main) {
    QString out = QString::fromLatin1(w->metaObject()->className());
    if (!w->windowTitle().isEmpty()) {
        out += QStringLiteral(" \"") + w->windowTitle() + QLatin1Char('"');
    }
    const QRect screen = main->screen() ? main->screen()->availableGeometry() : QRect();
    const QRect win = w->frameGeometry();
    const bool vr = FrameXr::IsStarted() && FrameXr::VrShowing();
    // VR keeps its windows off the screen (they show on the VR panel): only the size counts.
    bool fits = win.width() <= screen.width() && win.height() <= screen.height();
    if (!vr) {
        fits = fits && screen.contains(win);
        if (auto* box = w->findChild<QDialogButtonBox*>(); box && box->isVisible()) {
            fits = fits && screen.contains(QRect(box->mapToGlobal(QPoint(0, 0)), box->size()));
        }
    }
    int total = 0;
    QStringList missed;
    const int reached = FramePadNav::Reachable(w, &total, &missed);
    out += QStringLiteral("; %1x%2 %3; pad reaches %4/%5")
               .arg(win.width())
               .arg(win.height())
               .arg(fits ? QStringLiteral("fits") : QStringLiteral("DOES NOT FIT"))
               .arg(reached)
               .arg(total);
    if (!missed.isEmpty()) {
        out += QStringLiteral(" (MISSES ") + missed.mid(0, 6).join(QStringLiteral(", ")) +
               (missed.size() > 6 ? QStringLiteral(", ...") : QString()) + QLatin1Char(')');
    }
    return out;
}

} // namespace

void CheckPages(QWidget* dialog, const QString& what) {
    auto* list = dialog->findChild<QListWidget*>(QStringLiteral("selectorList"));
    QTabWidget* tabs = nullptr;
    int best = 0;
    for (auto* t : dialog->findChildren<QTabWidget*>()) {
        const int size = t->width() * t->height();
        if (t->isVisible() && size > best) {
            best = size;
            tabs = t;
        }
    }
    const int rows = list ? list->count() : 1;
    for (int r = 0; r < rows; r++) {
        if (list) {
            if (list->isRowHidden(r)) {
                continue;
            }
            list->setCurrentRow(r);
            Wait(100);
        }
        for (int t = 0; tabs && t < tabs->count(); t++) {
            if (!tabs->isTabVisible(t) || !tabs->isTabEnabled(t)) {
                continue;
            }
            tabs->setCurrentIndex(t);
            Wait(100);
            int total = 0;
            QStringList missed;
            const int reached = FramePadNav::Reachable(dialog, &total, &missed);
            LOG_INFO(Frontend, "xr test: sweep page {} {}{}: pad reaches {}/{}{}",
                     what.toStdString(),
                     list ? list->item(r)->text().toStdString() + " > " : std::string(),
                     tabs->tabText(t).remove(QLatin1Char('&')).toStdString(), reached, total,
                     missed.isEmpty()
                         ? std::string()
                         : " (MISSES " + missed.join(QStringLiteral(", ")).toStdString() + ")");
        }
    }
}

void Run(QMainWindow* main, const QString& dir) {
    std::vector<Entry> entries;
    for (QAction* top : main->menuBar()->actions()) {
        if (top->menu() && top->isVisible()) {
            Collect(top->menu(), QString(top->text()).remove(QLatin1Char('&')), entries);
        }
    }
    const bool list_only = !FrameTestEnv("AZAHARFRAME_TEST_MENU_SWEEP_LIST").isEmpty();
    int n = 0;
    for (const Entry& e : entries) {
        n++;
        const QString skip = Skipped(e.path);
        if (list_only || !e.action->isEnabled() || !e.action->isVisible() || !skip.isEmpty()) {
            LOG_INFO(Frontend, "xr test: sweep {:02} {} ({}): {}", n, e.path.toStdString(),
                     e.action->objectName().toStdString(),
                     !e.action->isVisible()   ? "hidden"
                     : !e.action->isEnabled() ? "disabled"
                     : !skip.isEmpty()        ? "listed only (" + skip.toStdString() + ")"
                                              : std::string("listed"));
            continue;
        }
        QSet<QWidget*> before;
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (w->isVisible()) {
                before.insert(w);
            }
        }
        QStringList found;
        int shot = 0;
        // Each new window is checked, pictured and closed; a window that opens another as it
        // closes (a question) gets its turn on the next round.
        const auto inspect = [&] {
            for (QWidget* w : QApplication::topLevelWidgets()) {
                if (!w->isVisible() || before.contains(w) || w == main ||
                    w->objectName() == QStringLiteral("framePadFocusRing") ||
                    w->windowType() == Qt::ToolTip) {
                    continue;
                }
                found.push_back(Describe(w, main));
                if (w->inherits("ConfigureDialog")) {
                    CheckPages(w, QStringLiteral("Configure"));
                }
                w->grab().save(QStringLiteral("%1/sweep-%2-%3.png")
                                   .arg(dir)
                                   .arg(n, 2, 10, QLatin1Char('0'))
                                   .arg(shot++));
                if (auto* d = qobject_cast<QDialog*>(w)) {
                    d->reject();
                } else {
                    w->close();
                }
            }
        };
        QTimer watch;
        watch.setInterval(1500);
        QObject::connect(&watch, &QTimer::timeout, inspect);
        watch.start();
        e.action->trigger(); // may not return until its dialog closes (the timer closes it)
        Wait(1600);
        inspect();
        if (e.action->isCheckable()) {
            e.action->trigger(); // back as it was
            Wait(800);
            inspect();
        }
        watch.stop();
        LOG_INFO(Frontend, "xr test: sweep {:02} {} ({}): {}", n, e.path.toStdString(),
                 e.action->objectName().toStdString(),
                 found.isEmpty() ? std::string("no window")
                                 : found.join(QStringLiteral(" | ")).toStdString());
    }
    LOG_INFO(Frontend, "xr test: sweep done, {} actions", n);
}

} // namespace FrameMenuSweep
