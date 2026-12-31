# KeyboardTaco HCI trace

This diagnostic observes the Bluetooth Classic link between a Switch on Horizon 21.1.0 and the K380 configured in `/switch/KeyboardTaco/address.txt`. It records the pairing capabilities, prompts, and statuses seen at the Bluetooth driver's UART. It tracks the K380's L2CAP HID Interrupt channel and counts input reports before Horizon processes them as keyboard events. Only the occurrence of a passkey notification is logged. The log omits passkeys, link keys, and HID report contents.

The logger appends to `/atmosphere/k380-pairing.log`. Each line starts with a system tick. `-1` indicates a field that does not apply to the pairing event. The v8 heading is followed by separate registration results for the Service Manager service and named port, plus markers for attachment to the Bluetooth driver's UART session. Classic inquiry commands, completion, and replies from the target K380 are recorded. Startup events are queued until the SD filesystem is ready. The log stops growing at 256 KiB.

## Read a test

The counters are cumulative within one K380 ACL connection. `rx_acl_pdus` counts completed inbound L2CAP packets from the keyboard. `rx_interrupt_pdus` counts the subset on the HID Interrupt channel. `rx_input_reports` counts the inbound HIDP DATA Input packets on that channel in L2CAP Basic mode. Other negotiated modes still produce a channel traffic count. A physical key press and release can each produce a report. Live counter updates can be combined into one snapshot.

The live test opens a local IPC session while it is in focus. The app turns reports into key transitions, displays a German-layout text preview, and records only counters. Closing the session clears queued reports. KeyboardTaco Classic 0.2.9 and HCI v5 can also transfer the other documented report groups from this K380's cached HID descriptor.

| Report ID | Contents | Test behavior |
| --- | --- | --- |
| `0x01` | Keyboard input | Text, navigation, modifiers and function-key names |
| `0x02` | Consumer controls | Key names for media, volume, search, home, layout selection, back, power and menu |
| `0x03` | Device status and vendor data | Report count |
| `0x04` | System sleep | Key name without invoking sleep |

The original keyboard-only and extended IPC entry points remain available. KeyboardTaco Classic 0.4.0 and HCI v7 expose Usage codes in the live test and show the ID and length of unsupported reports. Individual key codes and report contents stay out of the SD logs.

During a Classic scan, KeyboardTaco Classic 0.4.0 opens a local IPC session and reads the driver results at the end of the scan. Addresses are deduplicated and extended inquiry names are used when available. App-side `Inquiry` and `HCI Classic results` lines record separate counts so the driver and MissionControl scan paths can be compared.

## Build

Use the [Atmosphère 1.12.2 source](https://github.com/Atmosphere-NX/Atmosphere/tree/1.12.2) with devkitA64 and the [libnx revision used for this build](https://github.com/switchbrew/libnx/tree/b156b4774fb2df7b93402169509266da7547fc4c). The port reuses the service definitions and forwarding shim from the [historical UART diagnostic](https://git.niklascfw.de/OmniNX/Atmosphere/tree/c9dd93687bbc2838150c0d965d8ada3c5cfea0c1/stratosphere/ams_mitm/source/uart_mitm). Apply it to a separate copy of the Atmosphère source tree.

```powershell
./port.ps1 -AtmosphereSource <atmosphere-1.12.2-root> -UpstreamUartSource <historical-uart_mitm-folder>
```

Run `make -C stratosphere/ams_mitm` from the Atmosphère source tree with the devkitPro environment configured. Use the resulting `ams_mitm.kip` with an emuMMC boot profile. Place its `kip1=` entry after `pkg3=` so Hekate loads it after the bundled KIP.

The HCI and L2CAP framing, HID channel selection, and live capture can be tested with a host C++20 compiler. Build and run `test_trace.cpp` with `-I include/keyboard_taco` from the project root. Build `tests/k380_text_test.cpp` and `src/k380_text.cpp` together with `-I include` to test text decoding.
