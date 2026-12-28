# KeyboardTaco HCI trace

This diagnostic observes the Bluetooth Classic link between a Switch on Horizon 21.1.0 and the K380 at `F4:73:35:65:A9:C2`. It records the pairing capabilities, prompts, and statuses seen at the Bluetooth driver's UART. It tracks the K380's L2CAP HID Interrupt channel and counts input reports before Horizon processes them as keyboard events. Only the occurrence of a passkey notification is logged. The log omits passkeys, link keys, and HID report contents.

The logger appends to `/atmosphere/k380-pairing.log`. Each line starts with a system tick. `-1` indicates a field that does not apply to the pairing event. The v3 heading is followed by markers for service registration and attachment to the Bluetooth driver's UART session. Startup events are queued until the SD filesystem is ready. The log stops growing at 64 KiB.

## Read a test

The counters are cumulative within one K380 ACL connection. `rx_acl_pdus` counts completed inbound L2CAP packets from the keyboard. `rx_interrupt_pdus` counts the subset on the HID Interrupt channel. `rx_input_reports` counts the inbound HIDP DATA Input packets on that channel in L2CAP Basic mode. Other negotiated modes still produce a channel traffic count. A physical key press and release can each produce a report. Live counter updates can be combined into one snapshot.

Start the Hekate diagnostic profile, connect the K380 in KeyboardTaco Classic, and press and release several keys while the keyboard test is running. Compare `rx_input_reports` in `k380-pairing.log` with the system keyboard events in `/switch/KeyboardTaco/classic-probe.log`.

## Build

Use the [Atmosphère 1.12.2 source](https://github.com/Atmosphere-NX/Atmosphere/tree/1.12.2) with devkitA64 and the [libnx revision used for this build](https://github.com/switchbrew/libnx/tree/b156b4774fb2df7b93402169509266da7547fc4c). The port reuses the service definitions and forwarding shim from the [historical UART diagnostic](https://git.niklascfw.de/OmniNX/Atmosphere/tree/c9dd93687bbc2838150c0d965d8ada3c5cfea0c1/stratosphere/ams_mitm/source/uart_mitm). Apply it to a separate copy of the Atmosphère source tree.

```powershell
./port.ps1 -AtmosphereSource <atmosphere-1.12.2-root> -UpstreamUartSource <historical-uart_mitm-folder>
```

Run `make -C stratosphere/ams_mitm` from the Atmosphère source tree with the devkitPro environment configured. Use the resulting `ams_mitm.kip` with a separate emuMMC boot profile. Place its `kip1=` entry after `pkg3=` so Hekate loads it after the bundled KIP.

The HCI and L2CAP framing, HID channel selection, and report filtering can be tested independently with a host C++20 compiler. Build and run `test_trace.cpp`.
