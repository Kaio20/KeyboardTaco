#include "keyboard_taco.hpp"
#include <cassert>
#include <iostream>

using namespace keyboard_taco;
static void check(const KeyEvent& e, Source s, unsigned u, bool down, unsigned mods) {
    assert(e.source==s && e.usage==u && e.pressed==down && e.modifiers==mods);
}
int main() {
    KeyboardState ble(Source::BluetoothKeyboard), usb(Source::NativeKeyboard);
    std::vector<KeyEvent> events;

    // Left Shift + A + B + Space. Space remains a normal keyboard usage.
    const std::uint8_t report[8]={2,0,4,5,space,0,0,0};
    assert(ble.ingestBootReport(report,8,events));
    assert(events.size()==4);
    check(events[0],Source::BluetoothKeyboard,0xe1,true,2);
    check(events[1],Source::BluetoothKeyboard,4,true,2);
    check(events[2],Source::BluetoothKeyboard,5,true,2);
    check(events[3],Source::BluetoothKeyboard,space,true,2);
    events.clear();
    assert(ble.ingestBootReport(report,8,events) && events.empty());
    const std::uint8_t rollover[8]={2,0,1,1,1,1,1,1};
    assert(!ble.ingestBootReport(rollover,8,events) && events.empty());
    assert(!ble.ingestBootReport(report,7,events) && events.empty());
    assert(ble.held(4) && ble.held(space));

    Bitmap bits{};
    bits[4/64] |= 1ull<<(4%64);
    bits[0xe6/64] |= 1ull<<(0xe6%64); // Right Alt / AltGr key
    assert(usb.ingestBitmap(bits,events) && events.size()==2);
    check(events[0],Source::NativeKeyboard,0xe6,true,64);
    check(events[1],Source::NativeKeyboard,4,true,64);
    events.clear();
    // A on both devices may be held independently.
    ble.reset(events);
    assert(events.size()==4);
    check(events[0],Source::BluetoothKeyboard,4,false,2);
    check(events[3],Source::BluetoothKeyboard,0xe1,false,0);
    assert(usb.held(4) && !ble.held(4));
    events.clear();
    usb.reset(events);
    assert(events.size()==2);
    check(events[0],Source::NativeKeyboard,4,false,64);
    check(events[1],Source::NativeKeyboard,0xe6,false,0);
    events.clear();
    assert(usb.ingestBitmap({},events) && events.empty());

    unsigned supported=0;
    for (unsigned u=0;u<=255;++u) {
        if (!validUsage(static_cast<std::uint8_t>(u))) continue;
        const auto key=static_cast<std::uint8_t>(u);
        assert(ble.ingestUsages(&key,1,events) && events.size()==1);
        assert(events[0].usage==u && events[0].pressed);
        events.clear();
        ble.reset(events);
        assert(events.size()==1 && events[0].usage==u && !events[0].pressed);
        events.clear();
        ++supported;
    }
    assert(supported==228);
    const std::uint8_t invalid[]={4,1};
    assert(!ble.ingestUsages(invalid,2,events) && events.empty());
    const std::uint8_t duplicates[]={4,4,0,4};
    assert(ble.ingestUsages(duplicates,4,events) && events.size()==1);
    ble.reset(events);
    assert(events.size()==2);
    std::cout << "OK: " << supported << " direct HID usage values; boot and bitmap, "
                 "multi-key, modifiers, source separation, error and reset.\n";
}
