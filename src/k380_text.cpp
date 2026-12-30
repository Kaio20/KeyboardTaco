#include "keyboard_taco/k380_text.h"
#include "keyboard_taco.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <new>
#include <string>
#include <string_view>

struct K380TextInput {
    keyboard_taco::KeyboardState keys{keyboard_taco::Source::BluetoothKeyboard};
    std::vector<keyboard_taco::KeyEvent> events;
    std::string preview;
    std::size_t cursor = 0;
    char last_key[48] = "Waiting for input";
    char last_code[80] = "Waiting for input";
    std::uint16_t consumer_keys = 0;
    bool system_sleep = false;
    bool overwrite = false;
    unsigned presses = 0;
    bool caps = false;
};

namespace {

constexpr std::size_t PreviewLimit = K380_TEXT_PREVIEW_CAPACITY - 1;

bool Continuation(char byte) {
    return (static_cast<unsigned char>(byte) & 0xc0) == 0x80;
}

std::size_t Previous(const std::string &text, std::size_t pos) {
    if (pos != 0) {
        --pos;
        while (pos != 0 && Continuation(text[pos])) --pos;
    }
    return pos;
}

std::size_t Next(const std::string &text, std::size_t pos) {
    if (pos < text.size()) {
        ++pos;
        while (pos < text.size() && Continuation(text[pos])) ++pos;
    }
    return pos;
}

std::size_t LineStart(const std::string &text, std::size_t pos) {
    if (pos == 0) return 0;
    const auto newline = text.rfind('\n', pos - 1);
    return newline == std::string::npos ? 0 : newline + 1;
}

std::size_t LineEnd(const std::string &text, std::size_t pos) {
    const auto newline = text.find('\n', pos);
    return newline == std::string::npos ? text.size() : newline;
}

void MoveLine(K380TextInput &input, bool down) {
    const auto &text = input.preview;
    const auto start = LineStart(text, input.cursor);
    const auto end = LineEnd(text, input.cursor);
    if ((down && end == text.size()) || (!down && start == 0)) return;
    auto destination = down ? end + 1 : LineStart(text, start - 1);
    const auto limit = LineEnd(text, destination);
    for (auto pos = start; pos < input.cursor && destination < limit; pos = Next(text, pos)) {
        destination = Next(text, destination);
    }
    input.cursor = destination;
}

void Insert(K380TextInput &input, std::string_view text) {
    const auto pos = input.cursor;
    const auto replaced = input.overwrite && pos < input.preview.size() && input.preview[pos] != '\n' && text != "\n"
        ? Next(input.preview, pos) - pos : 0;
    if (text.size() <= PreviewLimit - input.preview.size() + replaced) {
        input.preview.replace(pos, replaced, text.data(), text.size());
        input.cursor += text.size();
    }
}

constexpr char Letters[] = "abcdefghijklmnopqrstuvwxzy";

void SetKeyCode(K380TextInput &input, unsigned report, unsigned page, unsigned usage, unsigned modifiers = 0) {
    std::snprintf(input.last_code, sizeof(input.last_code), "Page 0x%02X  Code 0x%04X  Report 0x%02X  Mod 0x%02X",
                  page, usage, report, modifiers);
}

void NameKeyboardKey(K380TextInput &input, std::uint8_t usage) {
    if (usage >= 0x04 && usage <= 0x1d) {
        std::snprintf(input.last_key, sizeof(input.last_key), "%c", Letters[usage - 0x04] - 'a' + 'A');
        return;
    }
    if (usage >= 0x1e && usage <= 0x27) {
        std::snprintf(input.last_key, sizeof(input.last_key), "%c", "1234567890"[usage - 0x1e]);
        return;
    }
    if (usage >= 0x3a && usage <= 0x45) {
        std::snprintf(input.last_key, sizeof(input.last_key), "F%u", static_cast<unsigned>(usage - 0x39));
        return;
    }
    const char *name = nullptr;
    switch (usage) {
        case 0x28: name = "Enter"; break;
        case 0x29: name = "Esc"; break;
        case 0x2a: name = "Backspace"; break;
        case 0x2b: name = "Tab"; break;
        case 0x2c: name = "Space"; break;
        case 0x2d: name = "Sharp S / Question mark"; break;
        case 0x2e: name = "Accent"; break;
        case 0x2f: name = "U with umlaut"; break;
        case 0x30: name = "Plus / Asterisk"; break;
        case 0x31: case 0x32: name = "Hash / Apostrophe"; break;
        case 0x33: name = "O with umlaut"; break;
        case 0x34: name = "A with umlaut"; break;
        case 0x35: name = "Caret / Degree"; break;
        case 0x36: name = "Comma / Semicolon"; break;
        case 0x37: name = "Period / Colon"; break;
        case 0x38: name = "Minus / Underscore"; break;
        case 0x39: name = "Caps Lock"; break;
        case 0x46: name = "Print Screen"; break;
        case 0x47: name = "Scroll Lock"; break;
        case 0x48: name = "Pause"; break;
        case 0x49: name = "Insert"; break;
        case 0x4a: name = "Home"; break;
        case 0x4b: name = "Page Up"; break;
        case 0x4c: name = "Delete"; break;
        case 0x4d: name = "End"; break;
        case 0x4e: name = "Page Down"; break;
        case 0x4f: name = "Right Arrow"; break;
        case 0x50: name = "Left Arrow"; break;
        case 0x51: name = "Down Arrow"; break;
        case 0x52: name = "Up Arrow"; break;
        case 0x64: name = "Less than / Greater than"; break;
        case 0x65: name = "Context Menu"; break;
        case 0xe0: name = "Left Ctrl"; break;
        case 0xe1: name = "Left Shift"; break;
        case 0xe2: name = "Left Alt"; break;
        case 0xe3: name = "Left System key"; break;
        case 0xe4: name = "Right Ctrl"; break;
        case 0xe5: name = "Right Shift"; break;
        case 0xe6: name = "Alt Gr"; break;
        case 0xe7: name = "Right System key"; break;
        default: break;
    }
    if (name) std::snprintf(input.last_key, sizeof(input.last_key), "%s", name);
    else std::snprintf(input.last_key, sizeof(input.last_key), "HID key 0x%02X", static_cast<unsigned>(usage));
}

const char *AltGrText(std::uint8_t usage) {
    switch (usage) {
        case 0x08: return "€";
        case 0x10: return "µ";
        case 0x14: return "@";
        case 0x24: return "{";
        case 0x25: return "[";
        case 0x26: return "]";
        case 0x27: return "}";
        case 0x2d: return "\\";
        case 0x30: return "~";
        case 0x64: return "|";
        default: return "";
    }
}

const char *KeyText(std::uint8_t usage, std::uint8_t modifiers, bool caps) {
    const bool shifted = (modifiers & 0x22) != 0;
    const bool upper = shifted != caps;
    if ((modifiers & 0x9d) != 0) return "";
    if ((modifiers & 0x40) != 0) return AltGrText(usage);
    if (usage >= 0x04 && usage <= 0x1d) {
        static constexpr auto letters = [] {
            std::array<std::array<char, 2>, 26> lowercase{}, uppercase{};
            for (std::size_t i = 0; i < lowercase.size(); ++i) {
                lowercase[i][0] = Letters[i];
                uppercase[i][0] = static_cast<char>(Letters[i] - 'a' + 'A');
            }
            return std::array{lowercase, uppercase};
        }();
        return letters[upper][usage - 0x04].data();
    }
    if (usage >= 0x1e && usage <= 0x27) {
        constexpr const char *Digits[]{"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
        constexpr const char *Symbols[]{"!", "\"", "§", "$", "%", "&", "/", "(", ")", "="};
        return (shifted ? Symbols : Digits)[usage - 0x1e];
    }
    switch (usage) {
        case 0x2c: return " ";
        case 0x2d: return shifted ? "?" : "ß";
        case 0x2e: return shifted ? "`" : "´";
        case 0x2f: return upper ? "Ü" : "ü";
        case 0x30: return shifted ? "*" : "+";
        case 0x31: case 0x32: return shifted ? "'" : "#";
        case 0x33: return upper ? "Ö" : "ö";
        case 0x34: return upper ? "Ä" : "ä";
        case 0x35: return shifted ? "°" : "^";
        case 0x36: return shifted ? ";" : ",";
        case 0x37: return shifted ? ":" : ".";
        case 0x38: return shifted ? "_" : "-";
        case 0x64: return shifted ? ">" : "<";
        default: return "";
    }
}

void TypeKey(K380TextInput &input, keyboard_taco::KeyEvent key) {
    if (const char *text = KeyText(key.usage, key.modifiers, input.caps); *text) {
        Insert(input, text);
        return;
    }
    if ((key.modifiers & 0xdd) != 0) return;
    switch (key.usage) {
        case 0x28:
            if (std::count(input.preview.begin(), input.preview.end(), '\n') < 3) {
                Insert(input, "\n");
            }
            break;
        case 0x2a: {
            const auto previous = Previous(input.preview, input.cursor);
            input.preview.erase(previous, input.cursor - previous);
            input.cursor = previous;
            break;
        }
        case 0x2b: Insert(input, "    "); break;
        case 0x39: input.caps = !input.caps; break;
        case 0x49: input.overwrite = !input.overwrite; break;
        case 0x4a: input.cursor = LineStart(input.preview, input.cursor); break;
        case 0x4b: input.cursor = 0; break;
        case 0x4c: input.preview.erase(input.cursor, Next(input.preview, input.cursor) - input.cursor); break;
        case 0x4d: input.cursor = LineEnd(input.preview, input.cursor); break;
        case 0x4e: input.cursor = input.preview.size(); break;
        case 0x4f: input.cursor = Next(input.preview, input.cursor); break;
        case 0x50: input.cursor = Previous(input.preview, input.cursor); break;
        case 0x51: MoveLine(input, true); break;
        case 0x52: MoveLine(input, false); break;
        default: break;
    }
}

void ReportConsumerKeys(K380TextInput &input, const std::uint8_t *report) {
    // Order of the thirteen Consumer page usages in this K380's descriptor.
    struct ConsumerKey { const char *name; unsigned usage; };
    constexpr ConsumerKey keys[]{
        {"Back", 0x0224}, {"Menu", 0x0040}, {"Home", 0x0223},
        {"Keyboard Layout", 0x01ae}, {"Search", 0x0221}, {"Previous Track", 0x00b6},
        {"Play / Pause", 0x00cd}, {"Next Track", 0x00b5}, {"Mute", 0x00e2},
        {"Volume Down", 0x00ea}, {"Volume Up", 0x00e9}, {"Power", 0x0030}, {"Menu", 0x0040},
    };
    const auto held = static_cast<std::uint16_t>((report[1] | (report[2] << 8)) & 0x1fff);
    const auto pressed = held & ~input.consumer_keys;
    input.consumer_keys = held;
    for (unsigned bit = 0; bit < std::size(keys); ++bit) {
        if ((pressed & (1u << bit)) != 0) {
            ++input.presses;
            std::snprintf(input.last_key, sizeof(input.last_key), "%s", keys[bit].name);
            SetKeyCode(input, K380_CONSUMER_REPORT_ID, 0x0c, keys[bit].usage);
        }
    }
}

}

K380TextInput *k380TextCreate(void) {
    return new (std::nothrow) K380TextInput;
}

const char *k380KeyText(std::uint8_t usage, std::uint8_t modifiers, bool caps) {
    return KeyText(usage, modifiers, caps);
}

void k380TextDestroy(K380TextInput *input) {
    delete input;
}

bool k380TextReport(K380TextInput *input, const std::uint8_t *report, std::size_t size) {
    // The K380 keyboard collection declares ID 1, eight modifier bits, one
    // reserved byte and six 8-bit key usages. Other report IDs are separate.
    if (report == nullptr || size == 0 || size != k380InputReportSize(report[0])) {
        return false;
    }
    switch (report[0]) {
        case K380_CONSUMER_REPORT_ID: ReportConsumerKeys(*input, report); return true;
        case K380_SYSTEM_REPORT_ID: {
            const bool sleep = (report[1] & 1) != 0;
            if (sleep && !input->system_sleep) {
                ++input->presses;
                std::snprintf(input->last_key, sizeof(input->last_key), "Sleep");
                SetKeyCode(*input, K380_SYSTEM_REPORT_ID, 0x01, 0x0082);
            }
            input->system_sleep = sleep;
            return true;
        }
        case K380_DEVICE_STATUS_REPORT_ID: return true;
        default: break;
    }
    input->events.clear();
    if (!input->keys.ingestBootReport(report + 1, size - 1, input->events)) {
        return false;
    }
    for (const auto key : input->events) {
        if (key.pressed) {
            ++input->presses;
            NameKeyboardKey(*input, key.usage);
            SetKeyCode(*input, K380_KEYBOARD_REPORT_ID, 0x07, key.usage, key.modifiers);
            TypeKey(*input, key);
        }
    }
    return true;
}

void k380TextReleaseKeys(K380TextInput *input) {
    input->events.clear();
    input->keys.reset(input->events);
    input->events.clear();
    input->consumer_keys = 0;
    input->system_sleep = false;
}

unsigned k380TextPresses(const K380TextInput *input) {
    return input->presses;
}

const char *k380TextPreview(const K380TextInput *input) {
    return input->preview.c_str();
}

const char *k380TextLastKey(const K380TextInput *input) {
    return input->last_key;
}

const char *k380TextLastCode(const K380TextInput *input) {
    return input->last_code;
}

std::size_t k380TextConsolePreview(const K380TextInput *input, char *output, std::size_t capacity) {
    struct Glyph {
        std::string_view utf8;
        unsigned char slot;
    };
    // The libnx default console font uses one byte per glyph.
    constexpr Glyph glyphs[]{
        {"ä", 0x84}, {"ö", 0x94}, {"ü", 0x81}, {"Ä", 0x8e},
        {"Ö", 0x99}, {"Ü", 0x9a}, {"ß", 0xe1}, {"§", 0x15},
        {"°", 0xf8}, {"µ", 0xe6}, {"´", '\''},
    };
    if (capacity == 0) {
        return 0;
    }
    std::string_view remaining = input->preview;
    std::size_t used = 0;
    std::size_t cursor = 0;
    while (!remaining.empty() && used < capacity - 1) {
        if (input->preview.size() - remaining.size() <= input->cursor) cursor = used;
        const auto first = static_cast<unsigned char>(remaining.front());
        if (first < 0x80) {
            output[used++] = remaining.front();
            remaining.remove_prefix(1);
            continue;
        }
        if (remaining.substr(0, std::string_view("€").size()) == "€" && capacity - 1 - used >= 3) {
            output[used++] = 'E';
            output[used++] = 'U';
            output[used++] = 'R';
            remaining.remove_prefix(std::string_view("€").size());
            continue;
        }
        const auto glyph = std::find_if(std::begin(glyphs), std::end(glyphs), [&](Glyph entry) {
            return remaining.substr(0, entry.utf8.size()) == entry.utf8;
        });
        if (glyph != std::end(glyphs)) {
            output[used++] = static_cast<char>(glyph->slot);
            remaining.remove_prefix(glyph->utf8.size());
        } else {
            output[used++] = '?';
            remaining.remove_prefix(1);
            while (!remaining.empty() && (static_cast<unsigned char>(remaining.front()) & 0xc0) == 0x80) {
                remaining.remove_prefix(1);
            }
        }
    }
    output[used] = '\0';
    return input->preview.size() - remaining.size() <= input->cursor ? used : cursor;
}
