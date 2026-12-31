# Integrate KeyboardTaco input into Switch homebrew

The HCI module publishes `ktaco:in` as a named port. HCI v8 also registers the same protocol as a Service Manager service for Home Menu forwarders. Users install the module, set the K380 Bluetooth address and pair the keyboard in KeyboardTaco Classic or an app with its own pairing UI. Once paired, a foreground app can read reports from the module. Use the public [IPC header](include/keyboard_taco/k380_input.h) for the command IDs, versions and packet layouts.

## Session lifecycle

1. When your app gains focus and needs keyboard input, check for `K380_INPUT_SERVICE` with Atmosphère's nonblocking SM command 65100. If registered, open it with `smGetService`. The forwarder's service access list must allow `ktaco:in`. For modules that only publish a named port, call `svcConnectToNamedPort` and wrap the handle with `serviceCreate`. A forwarder that reaches its IPC session limit on the named port needs the updated module.
2. Send `K380_INPUT_START_EXTENDED` with a `u32` output and check that it returns `K380_INPUT_EXTENDED_VERSION` (2). This mode exposes keyboard, consumer, device-status and system reports. For older modules, you can retry with `K380_INPUT_START` (1) for keyboard reports. `K380_INPUT_START_DIAGNOSTIC` (3) also exposes unknown-report metadata for a diagnostics screen.
3. During each foreground update, drain a bounded number of `K380_INPUT_READ` replies until `K380_INPUT_EMPTY`. The output is one 16-byte `K380InputFrame`. Both `channel_open` and `dropped` can carry information on an empty frame.
4. Release all keys held by this input source on `K380_INPUT_RESET`, a nonzero `dropped` count, an HID channel closure or an IPC failure. Close the session when the app loses focus or exits. When focus returns, open a fresh session and let the next valid report establish its input state. The module serves one capture client at a time.

If the port is unavailable or busy, keep the app usable with its usual controller, touch or system keyboard input. Offer a retry after the user boots the prepared Hekate profile or exits an active KeyboardTaco test.

## Decode and route the reports

An application that embeds first-time pairing can save the selected address in
`address.txt` and call `K380_INPUT_REFRESH_ADDRESS` with that address as a
48-bit value in a `u64`. The output is the currently loaded address. Retry
briefly until it matches before requesting a bond or opening its HID link.
The module reloads the file on its filesystem thread and resets capture when
the target changes. A zero input queries the currently loaded address without
requesting a reload. Older modules support capture of the address loaded at boot.

- Validate `report_size` against the frame capacity and `k380InputReportSize(report[0])` before decoding a `K380_INPUT_REPORT` frame.
- Report `0x01` has the ID, modifier byte, reserved byte and six HID keyboard usage slots. Compare consecutive states to emit key-down and key-up events. Treat rollover as a loss of state so modifiers and keys cannot get stuck. Apply your existing key-repeat timing and layout at the app layer. The [C++ HID decoder](include/keyboard_taco.hpp) can decode the eight keyboard bytes following the ID. [The sample text decoder](src/k380_text.cpp) shows a German QWERTZ preview.
- Apps using German QWERTZ can call `k380KeyText(usage, modifiers, caps)` from the [text decoder API](include/keyboard_taco/k380_text.h). It returns printable UTF-8 or an empty string. Handle editing keys in your app.
- Report `0x02` carries consumer keys. Route these to your app's media shortcuts if supported. Reports `0x03` and `0x04` are device status and system controls. Keep these out of the text stream.
- `K380_INPUT_UNKNOWN_REPORT` contains the ID and the original size only. Use it for diagnostics. Keep raw keystrokes and entered text out of logs.
- Keep each input source's held-key state separate. This lets you reset the Bluetooth source without cancelling a key still held on another keyboard. Send decoded text and editing actions to the focused control only.

## Verify the integration

Pair the K380 once in KeyboardTaco, close its test, then open your own app. Check letters, Shift, AltGr, Backspace, Delete, focus changes and reconnecting after the keyboard sleeps. Test both a boot with the module and a boot where the service is absent. If the rest of the app runs normally in both cases, the keyboard bridge can remain an optional dependency.
