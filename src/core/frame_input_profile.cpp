// Copyright Azahar for Frame contributors
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

// AzaharFrame cpphelpers: see frame_input_profile.h.

#include "core/frame_input_profile.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <utility>

namespace FrameInputProfile {

namespace {

constexpr char kName[] = "Flat Gamepad";
// Earlier versions put 3DS Home on the left stick click, as VR no longer has it.
constexpr char kOldHome[] = "\"api:controller,button:7,engine:sdl,maptype:all,name:LS Click\"";

std::string Strip(const std::string& s, const char* chars) {
    const auto first = s.find_first_not_of(chars);
    if (first == std::string::npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(chars) - first + 1);
}

std::optional<int> ToInt(const std::string& s) {
    const std::string t = Strip(s, " \t\r\n\f\v");
    if (t.empty()) {
        return std::nullopt;
    }
    std::size_t i = (t[0] == '+' || t[0] == '-') ? 1 : 0;
    if (i == t.size()) {
        return std::nullopt;
    }
    for (std::size_t j = i; j < t.size(); ++j) {
        if (t[j] < '0' || t[j] > '9') {
            return std::nullopt;
        }
    }
    try {
        return std::stoi(t);
    } catch (...) {
        return std::nullopt;
    }
}

bool StartsWith(const std::string& s, const std::string& prefix) {
    return s.compare(0, prefix.size(), prefix) == 0;
}

/// The [Controls] section of the file's lines, as the Python version kept it.
struct Section {
    std::vector<std::string>& lines;
    std::size_t start;
    std::size_t end;

    std::optional<std::string> Get(const std::string& key) const {
        const std::string prefix = key + "=";
        for (std::size_t i = start + 1; i < end; ++i) {
            if (StartsWith(lines[i], prefix)) {
                return lines[i].substr(prefix.size());
            }
        }
        return std::nullopt;
    }

    void Put(const std::string& key, const std::string& value) {
        const std::string prefix = key + "=";
        for (std::size_t i = start + 1; i < end; ++i) {
            if (StartsWith(lines[i], prefix)) {
                lines[i] = prefix + value;
                return;
            }
        }
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(end), prefix + value);
        ++end;
    }
};

/// An SDL binding as the emulator writes it: the keys sorted, quoted as one value.
std::string Sdl(std::map<std::string, std::string> kw) {
    kw["api"] = "controller";
    kw["engine"] = "sdl";
    kw["maptype"] = "all";
    std::string out = "\"";
    for (const auto& [k, v] : kw) {
        if (out.size() > 1) {
            out += ",";
        }
        out += k + ":" + v;
    }
    return out + "\"";
}

// SDL game controller buttons: A 0, B 1, X 2, Y 3, Back 4, Start 6, left stick 7, left/right
// shoulder 9/10, d-pad up/down/left/right 11..14; axes: left stick 0/1, right stick 2/3,
// left/right trigger 4/5.
std::string Button(int index, const std::string& name) {
    return Sdl({{"button", std::to_string(index)}, {"name", name}});
}
std::string Trigger(int axis, const std::string& name) {
    return Sdl({{"axis", std::to_string(axis)},
                {"name", name},
                {"direction", "+"},
                {"threshold", "0.500000"}});
}
std::string Stick(int x, int y, const std::string& name_x, const std::string& name_y) {
    return Sdl({{"axis_x", std::to_string(x)},
                {"axis_y", std::to_string(y)},
                {"name_x", name_x},
                {"name_y", name_y}});
}

} // namespace

std::optional<std::string> Prepare(const std::string& text, const std::string& mode,
                                   std::vector<std::string>* notes) {
    std::vector<std::string> lines;
    {
        std::size_t from = 0;
        while (true) {
            const std::size_t nl = text.find('\n', from);
            if (nl == std::string::npos) {
                lines.push_back(text.substr(from));
                break;
            }
            lines.push_back(text.substr(from, nl - from));
            from = nl + 1;
        }
    }

    // Locate [Controls].
    std::size_t start = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (Strip(lines[i], " \t\r\n\f\v") == "[Controls]") {
            start = i;
            break;
        }
    }
    if (start == lines.size()) {
        if (!lines.empty() && lines.back().empty()) {
            lines.pop_back();
        }
        lines.insert(lines.end(), {"", "[Controls]", ""});
        start = lines.size() - 2;
    }
    std::size_t end = lines.size();
    for (std::size_t i = start + 1; i < lines.size(); ++i) {
        if (StartsWith(lines[i], "[")) {
            end = i;
            break;
        }
    }
    Section c{lines, start, end};

    int size = 0;
    if (const auto value = c.Get("profiles\\size"); value && !value->empty()) {
        const auto n = ToInt(*value);
        if (!n) {
            return std::nullopt;
        }
        size = *n;
    }
    if (size == 0) { // the emulator makes its Default profile on first read; make it explicit
        c.Put("profiles\\1\\name", "Default");
        c.Put("profiles\\1\\name\\default", "false");
        size = 1;
    }
    std::vector<std::string> names;
    for (int n = 1; n <= size; ++n) {
        const auto name = c.Get("profiles\\" + std::to_string(n) + "\\name");
        names.push_back(Strip(name && !name->empty() ? *name : "Default", "\""));
    }

    if (std::find(names.begin(), names.end(), kName) == names.end()) {
        const int n = size + 1;
        const std::string pre = "profiles\\" + std::to_string(n) + "\\";
        const std::vector<std::pair<std::string, std::string>> binds = {
            {"button_a", Button(1, "B")},
            {"button_b", Button(0, "A")},
            {"button_x", Button(3, "Y")},
            {"button_y", Button(2, "X")},
            {"button_up", Button(11, "D-Pad Up")},
            {"button_down", Button(12, "D-Pad Down")},
            {"button_left", Button(13, "D-Pad Left")},
            {"button_right", Button(14, "D-Pad Right")},
            {"button_l", Button(9, "LB")},
            {"button_r", Button(10, "RB")},
            {"button_zl", Trigger(4, "Left Trigger")},
            {"button_zr", Trigger(5, "Right Trigger")},
            {"button_start", Button(6, "Start")},
            {"button_select", Button(4, "Back/Select")},
            {"button_home", "[empty]"}, // no Home, as in VR
            {"circle_pad", Stick(0, 1, "Left Stick X", "Left Stick Y")},
            {"c_stick", Stick(2, 3, "Right Stick X", "Right Stick Y")},
        };
        c.Put(pre + "name", kName);
        c.Put(pre + "name\\default", "false");
        c.Put(pre + "input_maptype", "0"); // all controllers
        c.Put(pre + "input_maptype\\default", "false");
        for (const auto& [key, value] : binds) {
            c.Put(pre + key, value);
            c.Put(pre + key + "\\default", "false");
        }
        size = n;
        names.emplace_back(kName);
        c.Put("profiles\\size", std::to_string(size));
        notes->push_back(std::string("added the input profile '") + kName + "'");
    }

    const auto flat_at = static_cast<std::size_t>(
        std::distance(names.begin(), std::find(names.begin(), names.end(), kName)));
    const std::string pre = "profiles\\" + std::to_string(flat_at + 1) + "\\";
    if (c.Get(pre + "button_home") == std::optional<std::string>(kOldHome)) {
        c.Put(pre + "button_home", "[empty]");
        notes->push_back(std::string("removed Home from the input profile '") + kName + "'");
    }

    std::size_t want = flat_at;
    if (mode != "flat") {
        want = 0;
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (names[i] != kName) {
                want = i;
                break;
            }
        }
    }
    int cur = 0;
    if (const auto value = c.Get("profile"); value && !value->empty()) {
        cur = ToInt(*value).value_or(0);
    }
    if (c.Get("profile\\default") == std::optional<std::string>("true")) {
        cur = 0;
    }
    if (cur != static_cast<int>(want)) {
        c.Put("profile", std::to_string(want));
        c.Put("profile\\default", "false");
        notes->push_back("input profile: " + names[want]);
    }

    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i) {
            out += '\n';
        }
        out += lines[i];
    }
    if (out.empty() || out.back() != '\n') {
        out += '\n';
    }
    return out;
}

int RunCli(const std::vector<std::string>& args) {
    if (args.size() != 2) {
        std::fprintf(stderr, "usage: azahar --frame-input-profile QT_CONFIG_INI flat|vr\n");
        return 1;
    }
    const std::string& conf = args[0];
    std::error_code ec;
    if (!std::filesystem::is_regular_file(conf, ec)) {
        return 0; // the emulator writes it on its first start
    }
    std::string text;
    {
        std::ifstream in(conf, std::ios::binary);
        if (!in) {
            std::fprintf(stderr, "input profile: cannot read %s\n", conf.c_str());
            return 1;
        }
        std::ostringstream buf;
        buf << in.rdbuf();
        // Line ends as Python's text mode read them: \r\n and \r become \n
        const std::string raw = buf.str();
        text.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\r') {
                text += '\n';
                if (i + 1 < raw.size() && raw[i + 1] == '\n') {
                    ++i;
                }
            } else {
                text += raw[i];
            }
        }
    }
    std::vector<std::string> notes;
    const auto out = Prepare(text, args[1], &notes);
    if (!out) {
        std::fprintf(stderr, "input profile: profiles\\size in %s is not a number\n", conf.c_str());
        return 1;
    }
    for (const std::string& note : notes) {
        std::printf("%s\n", note.c_str());
    }
    if (*out == text) {
        return 0;
    }
    const std::string tmp = conf + ".new";
    {
        std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
        file << *out;
        if (!file.flush()) {
            std::fprintf(stderr, "input profile: cannot write %s\n", tmp.c_str());
            std::remove(tmp.c_str());
            return 1;
        }
    }
    std::filesystem::rename(tmp, conf, ec); // over the old file, on every system
    if (ec) {
        std::fprintf(stderr, "input profile: cannot replace %s\n", conf.c_str());
        std::remove(tmp.c_str());
        return 1;
    }
    return 0;
}

} // namespace FrameInputProfile
