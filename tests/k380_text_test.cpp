#include "keyboard_taco/k380_text.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>

int main() {
    auto *input = k380TextCreate();
    assert(input != nullptr);
    const auto report = [&input](unsigned modifiers, unsigned usage, unsigned id = 1) {
        const std::array<std::uint8_t, K380_KEYBOARD_REPORT_SIZE> bytes{
            static_cast<std::uint8_t>(id), static_cast<std::uint8_t>(modifiers), 0,
            static_cast<std::uint8_t>(usage), 0, 0, 0, 0, 0,
        };
        return k380TextReport(input, bytes.data(), bytes.size());
    };

    assert(report(0, 0x04));
    assert(report(0, 0x04));
    assert(k380TextPresses(input) == 1);
    assert(report(0, 0));
    assert(report(2, 0x05));
    assert(report(0, 0));
    assert(report(0, 0x1c));
    assert(report(0, 0));
    assert(report(0, 0x1d));
    assert(std::strcmp(k380TextPreview(input), "aBzy") == 0);

    assert(report(0, 0x33));
    assert(report(0, 0x2a));
    assert(std::strcmp(k380TextPreview(input), "aBzy") == 0);
    assert(!report(0, 0x04, 2));
    assert(!report(0, 1));
    assert(std::strcmp(k380TextPreview(input), "aBzy") == 0);

    assert(report(0, 0x04));
    k380TextReleaseKeys(input);
    assert(report(0, 0x04));
    assert(std::strcmp(k380TextPreview(input), "aBzyaa") == 0);

    assert(report(0, 0x34));
    assert(report(0, 0x33));
    assert(report(0, 0x2f));
    assert(report(2, 0x34));
    assert(report(2, 0x33));
    assert(report(2, 0x2f));
    assert(report(0, 0x2d));
    assert(report(2, 0x20));
    assert(std::strcmp(k380TextPreview(input), "aBzyaaäöüÄÖÜß§") == 0);
    char console[K380_TEXT_PREVIEW_CAPACITY];
    k380TextConsolePreview(input, console, sizeof(console));
    assert(std::strcmp(console, "aBzyaa\x84\x94\x81\x8e\x99\x9a\xe1\x15") == 0);
    k380TextConsolePreview(input, console, 8);
    assert(std::strcmp(console, "aBzyaa\x84") == 0);
    k380TextConsolePreview(input, console, 0);
    assert(std::strcmp(console, "aBzyaa\x84") == 0);
    k380TextDestroy(input);

    input = k380TextCreate();
    assert(input != nullptr);
    const auto tap = [&](unsigned usage, unsigned modifiers = 0) {
        assert(report(modifiers, usage));
        assert(report(0, 0));
    };
    tap(0x04);  // a
    tap(0x34);  // ä
    tap(0x05);  // b
    tap(0x50);  // left
    tap(0x50);
    assert(k380TextConsolePreview(input, console, sizeof(console)) == 1);
    tap(0x4c);  // Delete removes a complete UTF-8 character to the right.
    assert(std::strcmp(k380TextLastKey(input), "Entf") == 0);
    assert(std::strcmp(k380TextLastCode(input), "Seite 0x07  Code 0x004C  Report 0x01  Mod 0x00") == 0);
    assert(std::strcmp(k380TextPreview(input), "ab") == 0);
    tap(0x06);  // insert c between a and b
    assert(std::strcmp(k380TextPreview(input), "acb") == 0);
    tap(0x4c);
    tap(0x2a);
    assert(std::strcmp(k380TextPreview(input), "a") == 0);
    tap(0x14, 0x40);
    tap(0x08, 0x40);
    assert(std::strcmp(k380TextPreview(input), "a@€") == 0);
    assert(k380TextConsolePreview(input, console, sizeof(console)) == 5);
    assert(std::strcmp(console, "a@EUR") == 0);
    tap(0x4a);
    assert(k380TextConsolePreview(input, console, sizeof(console)) == 0);
    tap(0x4d);
    assert(k380TextConsolePreview(input, console, sizeof(console)) == 5);
    tap(0x3a);
    assert(std::strcmp(k380TextLastKey(input), "F1") == 0);
    assert(std::strstr(k380TextLastCode(input), "Code 0x003A") != nullptr);
    tap(0x45, 2);
    assert(std::strcmp(k380TextLastCode(input), "Seite 0x07  Code 0x0045  Report 0x01  Mod 0x02") == 0);

    constexpr const char *consumer[]{
        "Zurueck", "Menue", "Startseite", "Tastaturlayout", "Suchen",
        "Vorheriger Titel", "Wiedergabe / Pause", "Naechster Titel", "Stumm",
        "Leiser", "Lauter", "Ein/Aus", "Menue",
    };
    const auto before_consumer = k380TextPresses(input);
    const std::uint8_t consumer_release[]{2, 0, 0};
    for (unsigned bit = 0; bit < std::size(consumer); ++bit) {
        const unsigned pressed = 1u << bit;
        const std::uint8_t frame[]{2, static_cast<std::uint8_t>(pressed), static_cast<std::uint8_t>(pressed >> 8)};
        assert(k380TextReport(input, frame, sizeof(frame)));
        assert(k380TextReport(input, frame, sizeof(frame)));
        assert(std::strcmp(k380TextLastKey(input), consumer[bit]) == 0);
        if (bit == 10) assert(std::strcmp(k380TextLastCode(input), "Seite 0x0C  Code 0x00E9  Report 0x02  Mod 0x00") == 0);
        assert(k380TextReport(input, consumer_release, sizeof(consumer_release)));
    }
    assert(k380TextPresses(input) == before_consumer + std::size(consumer));
    const std::uint8_t system_sleep[]{4, 1};
    assert(k380TextReport(input, system_sleep, sizeof(system_sleep)));
    assert(std::strcmp(k380TextLastKey(input), "Ruhezustand") == 0);
    assert(std::strcmp(k380TextLastCode(input), "Seite 0x01  Code 0x0082  Report 0x04  Mod 0x00") == 0);
    const std::uint8_t device_status[]{3, 15, 0, 0, 0, 0, 0, 0};
    assert(k380TextReport(input, device_status, sizeof(device_status)));
    assert(k380TextPresses(input) == before_consumer + std::size(consumer) + 1);
    assert(std::strcmp(k380TextPreview(input), "a@€") == 0);
    k380TextDestroy(input);
}
