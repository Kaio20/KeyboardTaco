#pragma once
// Switch-only adapter. Uses the system's native HID keyboard, such as a
// compatible USB keyboard. It does NOT make a Bluetooth device pairable.
#include <switch.h>
#include "keyboard_taco.hpp"

namespace keyboard_taco {
class SwitchNativeKeyboard {
public:
    void initialize() { hidInitializeKeyboard(); }
    bool poll(std::vector<KeyEvent>& output) {
        HidKeyboardState snapshot{};
        if (hidGetKeyboardStates(&snapshot,1)==0) return false;
        if (have_sample_ && snapshot.sampling_number==last_sample_) return true;
        last_sample_=snapshot.sampling_number;
        have_sample_=true;
        // libnx keys[] is the physical HID usage bitmap. Use distinct
        // left/right modifier usages rather than aggregate modifier flags.
        const Bitmap b{
            snapshot.keys[0],snapshot.keys[1],snapshot.keys[2],snapshot.keys[3]
        };
        return keys_.ingestBitmap(b,output);
    }
    void reset(std::vector<KeyEvent>& output) {
        have_sample_=false;
        keys_.reset(output);
    }
private:
    KeyboardState keys_{Source::NativeKeyboard};
    std::uint64_t last_sample_=0;
    bool have_sample_=false;
};
}
