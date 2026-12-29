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
    char last_key[48] = "Warte auf Eingabe";
    char last_code[80] = "Warte auf Eingabe";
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
    std::snprintf(input.last_code, sizeof(input.last_code), "Seite 0x%02X  Code 0x%04X  Report 0x%02X  Mod 0x%02X",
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
        case 0x2a: name = "Ruecktaste"; break;
        case 0x2b: name = "Tab"; break;
        case 0x2c: name = "Leertaste"; break;
        case 0x2d: name = "Eszett / Fragezeichen"; break;
        case 0x2e: name = "Akzent"; break;
        case 0x2f: name = "Ue"; break;
        case 0x30: name = "Plus / Stern"; break;
        case 0x31: case 0x32: name = "Raute / Apostroph"; break;
        case 0x33: name = "Oe"; break;
        case 0x34: name = "Ae"; break;
        case 0x35: name = "Zirkumflex / Grad"; break;
        case 0x36: name = "Komma / Semikolon"; break;
        case 0x37: name = "Punkt / Doppelpunkt"; break;
        case 0x38: name = "Minus / Unterstrich"; break;
        case 0x39: name = "Feststelltaste"; break;
        case 0x46: name = "Druck"; break;
        case 0x47: name = "Rollen"; break;
        case 0x48: name = "Pause"; break;
        case 0x49: name = "Einfg"; break;
        case 0x4a: name = "Pos1"; break;
        case 0x4b: name = "Bild auf"; break;
        case 0x4c: name = "Entf"; break;
        case 0x4d: name = "Ende"; break;
        case 0x4e: name = "Bild ab"; break;
        case 0x4f: name = "Pfeil rechts"; break;
        case 0x50: name = "Pfeil links"; break;
        case 0x51: name = "Pfeil ab"; break;
        case 0x52: name = "Pfeil auf"; break;
        case 0x64: name = "Kleiner / Groesser"; break;
        case 0x65: name = "Kontextmenue"; break;
        case 0xe0: name = "Strg links"; break;
        case 0xe1: name = "Umschalt links"; break;
        case 0xe2: name = "Alt links"; break;
        case 0xe3: name = "Systemtaste links"; break;
        case 0xe4: name = "Strg rechts"; break;
        case 0xe5: name = "Umschalt rechts"; break;
        case 0xe6: name = "Alt Gr"; break;
        case 0xe7: name = "Systemtaste rechts"; break;
        default: break;
    }
    if (name) std::snprintf(input.last_key, sizeof(input.last_key), "%s", name);
    else std::snprintf(input.last_key, sizeof(input.last_key), "HID-Taste 0x%02X", static_cast<unsigned>(usage));
}

void TypeAltGr(K380TextInput &input, std::uint8_t usage) {
    switch (usage) {
        case 0x08: Insert(input, "€"); break;
        case 0x10: Insert(input, "µ"); break;
        case 0x14: Insert(input, "@"); break;
        case 0x24: Insert(input, "{"); break;
        case 0x25: Insert(input, "["); break;
        case 0x26: Insert(input, "]"); break;
        case 0x27: Insert(input, "}"); break;
        case 0x2d: Insert(input, "\\"); break;
        case 0x30: Insert(input, "~"); break;
        case 0x64: Insert(input, "|"); break;
        default: break;
    }
}

void TypeKey(K380TextInput &input, keyboard_taco::KeyEvent key) {
    const bool shifted = (key.modifiers & 0x22) != 0;
    const bool upper = shifted != input.caps;
    const auto usage = key.usage;
    if ((key.modifiers & 0x9d) != 0) return;
    if ((key.modifiers & 0x40) != 0) {
        TypeAltGr(input, usage);
        return;
    }
    if (usage >= 0x04 && usage <= 0x1d) {
        char ch = Letters[usage - 0x04];
        if (upper) {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
        Insert(input, std::string_view(&ch, 1));
        return;
    }
    if (usage >= 0x1e && usage <= 0x27) {
        constexpr std::string_view Digits[]{"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
        constexpr std::string_view Symbols[]{"!", "\"", "§", "$", "%", "&", "/", "(", ")", "="};
        Insert(input, (shifted ? Symbols : Digits)[usage - 0x1e]);
        return;
    }

    switch (usage) {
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
        case 0x2c: Insert(input, " "); break;
        case 0x2d: Insert(input, shifted ? "?" : "ß"); break;
        case 0x2e: Insert(input, shifted ? "`" : "´"); break;
        case 0x2f: Insert(input, upper ? "Ü" : "ü"); break;
        case 0x30: Insert(input, shifted ? "*" : "+"); break;
        case 0x31: case 0x32: Insert(input, shifted ? "'" : "#"); break;
        case 0x33: Insert(input, upper ? "Ö" : "ö"); break;
        case 0x34: Insert(input, upper ? "Ä" : "ä"); break;
        case 0x35: Insert(input, shifted ? "°" : "^"); break;
        case 0x36: Insert(input, shifted ? ";" : ","); break;
        case 0x37: Insert(input, shifted ? ":" : "."); break;
        case 0x38: Insert(input, shifted ? "_" : "-"); break;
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
        case 0x64: Insert(input, shifted ? ">" : "<"); break;
        default: break;
    }
}

void ReportConsumerKeys(K380TextInput &input, const std::uint8_t *report) {
    // Order of the thirteen Consumer page usages in this K380's descriptor.
    struct ConsumerKey { const char *name; unsigned usage; };
    constexpr ConsumerKey keys[]{
        {"Zurueck", 0x0224}, {"Menue", 0x0040}, {"Startseite", 0x0223},
        {"Tastaturlayout", 0x01ae}, {"Suchen", 0x0221}, {"Vorheriger Titel", 0x00b6},
        {"Wiedergabe / Pause", 0x00cd}, {"Naechster Titel", 0x00b5}, {"Stumm", 0x00e2},
        {"Leiser", 0x00ea}, {"Lauter", 0x00e9}, {"Ein/Aus", 0x0030}, {"Menue", 0x0040},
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
                std::snprintf(input->last_key, sizeof(input->last_key), "Ruhezustand");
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
