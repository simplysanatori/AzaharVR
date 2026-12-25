// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
// Refer to the license.txt file included.

#include "frame_xr/menu/pad_editor.h"

namespace FrameXr::Menu {

void PadEditor::Select(const std::string& id) {
    Stop();
    if (remap.Editing()) {
        remap.Done();
    }
    selected = id;
    save_failed = false;
    names = ButtonNames::Generic;
    if (id.empty()) {
        return;
    }
    for (const PadDevice& d : backend.Devices()) {
        if (d.id == id) {
            names = d.names;
        }
    }
    remap.Begin(backend.Table(id), backend.DefaultTable(id), RemapSource::Pad, backend.Sticks(id),
                backend.DefaultSticks(id));
}

Remap::Event PadEditor::Choose(int target) {
    if (selected.empty()) {
        return Remap::Event::None;
    }
    if (listening) { // another target (or the same: it stops) listens from scratch
        backend.CancelListen();
        listening = false;
    }
    return remap.Choose(target);
}

Remap::Event PadEditor::ResetToDefault() {
    if (selected.empty()) {
        return Remap::Event::None;
    }
    Stop();
    return Changed(remap.Reset());
}

// As VR's Edit Controls does for a gamepad (menu_panel.cpp, RemapSource::Pad).
Remap::Event PadEditor::Update(float seconds) {
    using State = PadBackend::Heard::State;
    if (remap.Listening() < 0) {
        if (listening) {
            backend.CancelListen();
            listening = false;
        }
        return Remap::Event::None;
    }
    Remap::Event last = Remap::Event::None;
    const auto note = [&last](Remap::Event e) {
        if (e != Remap::Event::None) {
            last = e;
        }
    };
    if (!listening) {
        listening = backend.BeginListen(selected);
    }
    if (listening) {
        const PadBackend::Heard r = backend.Poll();
        if (remap.ListeningStick()) {
            // Two pushes of one stick; a button pressed meanwhile ends the backend's listening:
            // it listens again next time.
            if (r.state == State::Listening) {
                for (std::size_t i = 0; i < r.sticks.size(); i++) {
                    note(Changed(remap.Stick(static_cast<int>(i), r.sticks[i])));
                }
            } else if (r.state == State::Pressed) {
                listening = false;
            } else {
                listening = false;
                note(Changed(remap.Cancel())); // the pad went away
            }
            if (remap.Listening() < 0 && listening) {
                backend.CancelListen();
                listening = false;
            }
        } else if (r.state == State::Pressed) {
            listening = false;
            if (r.control >= 0) {
                note(Changed(remap.Press(r.control)));
            } // Guide, the touchpad click: keep listening
        } else if (r.state != State::Listening) {
            listening = false;
            note(Changed(remap.Cancel())); // the pad went away
        }
    }
    note(Changed(remap.Tick(seconds)));
    return last;
}

void PadEditor::Stop() {
    if (listening) {
        backend.CancelListen();
        listening = false;
    }
    if (remap.Listening() >= 0) {
        remap.Cancel();
    }
}

std::string PadEditor::Name(int target) const {
    if (Remap::IsStick(target)) {
        return StickRouteName(remap.Sticks()[target == DsButton::CirclePad ? 0 : 1]);
    }
    if (target < 0 || target >= static_cast<int>(remap.Table().size())) {
        return {};
    }
    return SourceName(names, remap.Table()[static_cast<std::size_t>(target)]);
}

Remap::Event PadEditor::Changed(Remap::Event e) {
    if (e == Remap::Event::Moved || e == Remap::Event::Swapped || e == Remap::Event::Added ||
        e == Remap::Event::Removed) {
        save_failed = !backend.Save(selected, remap.Table(), remap.Sticks());
    } else if (e == Remap::Event::Reset) {
        save_failed = !backend.Reset(selected);
    }
    return e;
}

} // namespace FrameXr::Menu
