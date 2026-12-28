#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace keyboard_taco {

// USB and Bluetooth HID Keyboard/Keypad Usage Page (0x07). No artificial
// controller buttons, joystick coordinates, or virtual gamepads.
enum class Source { NativeKeyboard, BluetoothKeyboard };
struct KeyEvent {
    Source source;
    std::uint8_t usage;
    bool pressed;
    // HID modifier bits E0..E7, AFTER this event.
    std::uint8_t modifiers;
};
constexpr std::uint8_t space = 0x2c;
constexpr bool validUsage(std::uint8_t u) { return u >= 0x04 && u <= 0xe7; }
using Bitmap = std::array<std::uint64_t,4>;

// One instance per input source/device. Keep simultaneous keys from distinct
// devices separate; the editor decides how to combine their semantics.
class KeyboardState {
public:
    explicit KeyboardState(Source source) : source_(source) {}
    using Snapshot = std::array<bool,256>;

    // Native 256-bit HID Keyboard/Keypad snapshot (e.g. libnx keys[4]).
    bool ingestBitmap(const Bitmap& bitmap, std::vector<KeyEvent>& output) {
        if (bitmap[0] & 0x0eULL) return false; // HID error/rollover usages
        Snapshot next{};
        for (unsigned u=4; u<=0xe7; ++u)
            next[u] = ((bitmap[u/64] >> (u%64)) & 1u) != 0;
        transition(next, output);
        return true;
    }

    // Standard eight-byte Boot Keyboard INPUT payload only. The BLE backend
    // must verify the characteristic/report-map first. Not a generic HID parser.
    bool ingestBootReport(const std::uint8_t* bytes, std::size_t size,
                          std::vector<KeyEvent>& output) {
        if (!bytes || size!=8 || bytes[1]!=0) return false;
        Snapshot next{};
        for (unsigned i=0; i<8; ++i)
            next[0xe0+i] = (bytes[0] & (1u<<i)) != 0;
        for (unsigned i=2; i<8; ++i) {
            const auto code = bytes[i];
            if (code==0) continue;
            if (!validUsage(code) || code>=0xe0) return false;
            next[code] = true;
        }
        transition(next, output);
        return true;
    }

    // Adapter for other HID report formats after their Report Map is decoded.
    // Unknown/reserved/error usages are rejected without changing held keys.
    bool ingestUsages(const std::uint8_t* usages, std::size_t size,
                      std::vector<KeyEvent>& output) {
        if ((!usages && size) || size>256) return false;
        Snapshot next{};
        for (std::size_t i=0; i<size; ++i) {
            const auto u=usages[i];
            if (u==0) continue;
            if (!validUsage(u)) return false;
            next[u]=true;
        }
        transition(next, output);
        return true;
    }

    // Call on disconnect, loss of focus or transport reset.
    void reset(std::vector<KeyEvent>& output) { transition({},output); }
    bool held(std::uint8_t u) const { return held_[u]; }
    std::uint8_t modifiers() const {
        std::uint8_t m=0;
        for (unsigned i=0; i<8; ++i)
            if (held_[0xe0+i]) m |= static_cast<std::uint8_t>(1u<<i);
        return m;
    }

private:
    Source source_;
    Snapshot held_{};

    void update(unsigned u, bool down, std::vector<KeyEvent>& out) {
        if (held_[u]==down) return;
        held_[u]=down;
        out.push_back({source_,static_cast<std::uint8_t>(u),down,modifiers()});
    }
    void transition(const Snapshot& next, std::vector<KeyEvent>& out) {
        // Ordinary key releases before modifier releases, modifier presses
        // before ordinary key presses. Stable report order, no fake repeats.
        for (unsigned u=4;u<0xe0;++u)
            if (!next[u]) update(u,false,out);
        for (unsigned u=0xe0;u<=0xe7;++u)
            if (!next[u]) update(u,false,out);
        for (unsigned u=0xe0;u<=0xe7;++u)
            if (next[u]) update(u,true,out);
        for (unsigned u=4;u<0xe0;++u)
            if (next[u]) update(u,true,out);
    }
};
} // namespace keyboard_taco
