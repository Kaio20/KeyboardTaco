# KeyboardTaco

<img src="assets/keyboardtaco-logo.svg" alt="KeyboardTaco logo with a taco in front of a keyboard" width="104">

KeyboardTaco Classic connects a bluetooth keyboard (tested here with Logitech K380 (model **Y-R0056**, Bluetooth Classic)) directly to a Nintendo Switch. It shows live text, key names and HID usage codes inside the app. The interface is English and the text preview uses the German QWERTZ layout (as this is my Model). This is a vibecoded app just fyi!

[Switch welcome screen and setup guide](#set-up-from-the-switch)

## Requirements

- A Switch already running Hekate with an Atmosphere emuMMC boot entry in `bootloader/hekate_ipl.ini`.
- **Horizon 21.1.0** in that emuMMC and the official **Atmosphere 1.12.2** `package3` from build `4e3f3703`. Confirm the emuMMC firmware in **System Settings > System** before installing. [Atmosphere 1.12.2](https://github.com/Atmosphere-NX/Atmosphere/releases/tag/1.12.2)
- **MissionControl 0.16.2**. If it is missing, download the official ZIP and pass it to the installer. [MissionControl 0.16.2](https://github.com/ndeadly/MissionControl/releases/tag/v0.16.2)
- A PC with Windows 11 and an SD card reader. Bluetooth on the PC is useful for finding the address the first time.

The supported model is printed on the back of the keyboard. Use these versions when preparing the emuMMC and bootloader.

## Bluetooth Low Energy on Nintendo Switch (first generation)

KeyboardTaco's first-generation Switch setup supports **Bluetooth Classic HID keyboards**. Bluetooth Low Energy (BLE) keyboards, including Logitech's **Pebble Keys 2 K380s**, are unsupported by this release. The Switch has Bluetooth 4.1 and libnx exposes BLE APIs for homebrew. [Nintendo Switch specifications](https://www.nintendo.com/en-ca/gaming-systems/switch/tech-specs/) · [libnx BLE API](https://switchbrew.github.io/libnx/btdev_8h.html) · [Logitech K380s specifications](https://support.logi.com/hc/en-001/articles/16170852473751-Specification-Pebble-Keys-2-K380s)

## Find the keyboard's Bluetooth MAC address on Windows 11

1. On the K380, hold a free **Pair Button** (one of the three numbered buttons) for about three seconds until its LED flashes quickly.
2. On the PC, open **Settings > Bluetooth & devices > Add device > Bluetooth** and select **Keyboard K380**. If Windows shows a number, type it on the K380 and press **Enter**.
3. Open **Device Manager**, expand **Bluetooth**, and open the properties of **Keyboard K380**. Go to **Details > Device instance path**. Find the 12 hexadecimal digits after `BTHENUM\DEV_`. For example, `BTHENUM\DEV_021122334455\...` gives the address `02:11:22:33:44:55`. Use the keyboard entry.
4. If the Device Manager entry is hard to find, run this in **Windows PowerShell** and find the row named **Keyboard K380**. [Microsoft Get-PnpDevice documentation](https://learn.microsoft.com/powershell/module/pnpdevice/get-pnpdevice)

```powershell
Get-PnpDevice -Class Bluetooth | ForEach-Object {
    if ($_.InstanceId -match '^BTHENUM\\DEV_([0-9A-F]{12})(?:\\|$)') {
        [pscustomobject]@{
            Name = $_.FriendlyName
            Address = $Matches[1] -replace '(..)(?=.)', '$1:'
        }
    }
} | Format-Table -AutoSize
```

If no named row appears, keep the K380 paired and wake it. In an administrator PowerShell window you can also read the names and addresses stored in the Windows Bluetooth device cache.

```powershell
Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Services\BTHPORT\Parameters\Devices' |
    ForEach-Object {
        $name = Get-ItemPropertyValue -LiteralPath $_.PSPath -Name Name -ErrorAction SilentlyContinue
        if ($name -is [byte[]] -and $_.PSChildName -match '^[0-9a-f]{12}$') {
            [pscustomobject]@{
                Name = [Text.Encoding]::UTF8.GetString($name).TrimEnd([char]0)
                Address = $_.PSChildName.ToUpperInvariant() -replace '(..)(?=.)', '$1:'
            }
        }
    } | Format-Table -AutoSize
```

Keep the Windows pairing on its current numbered slot. Pick a different slot for the Switch. After getting the address, the keyboard connects directly to the Switch and no PC is needed while you type.

## Set up from the Switch

1. Extract the release ZIP and copy `payload/KeyboardTacoClassic.nro` to `/switch/KeyboardTaco/` on the SD card. The NRO includes the HCI module.
2. If the card already has MissionControl 0.16.2, launch KeyboardTaco Classic in emuMMC. Otherwise, extract the official MissionControl 0.16.2 ZIP into `/switch/KeyboardTaco/missioncontrol/`, so its `atmosphere/` and `config/` folders are inside that directory. Setup can install verified files from this local copy. Use the Windows installer to update or replace a conflicting MissionControl installation.
3. The first launch opens the **KeyboardTaco setup** welcome screen when the address or HCI service is missing. Press **L** from the main menu to reopen it. Select **[Y] Enter or change the keyboard address** to save the K380 address with the on-screen keyboard.
4. Verify the Hekate profile shown and select **[A] Install setup files** when it appears. Setup chooses **Atmosphere emuMMC** when it is eligible, or the only eligible entry with `emummcforce=1`. If the choice is ambiguous, use the Windows installer with `-Profile`.
5. If setup asks you to restart, restart your console. If Hekate opens, select the profile shown in setup. Hekate loads the KIP at boot. When **L** shows **Installed and running**, you can start using the keyboard. Setup backs up any replaced files to `/KeyboardTaco-backups/`.

Press **B** to return to the main menu, then follow [Pair and test](#pair-and-test).

## Install from Windows

1. Shut down the Switch and mount its SD card on the PC. Extract `KeyboardTaco-v0.4.3.zip`. Open PowerShell in the extracted folder. If Windows blocks the downloaded script, verify the ZIP against `SHA256SUMS.txt` and run `Unblock-File -LiteralPath .\Install-KeyboardTaco.ps1`.
2. Replace the example drive and address and run the installer. Add `-WhatIf` to validate the prerequisites and preview the changes.

   ```powershell
   .\Install-KeyboardTaco.ps1 -SdRoot 'D:\' -KeyboardAddress '02:11:22:33:44:55'
   ```

   If your Hekate entry has another name, add `-Profile 'Your emuMMC label'`. If MissionControl needs to be installed or repaired, add `-MissionControlArchive 'C:\Downloads\MissionControl-0.16.2-master-ae377e66.zip'`. If a valid `address.txt` already exists on the SD card, you can omit `-KeyboardAddress`.

3. The installer writes `KeyboardTacoClassic.nro`, `k380-hci.kip` and `address.txt` to `/switch/KeyboardTaco/`. It adds the KIP to the chosen emuMMC entry immediately after `pkg3=`. Backups of files it replaces are in `/KeyboardTaco-backups/`. An existing MissionControl config is kept. [Hekate boot-entry documentation](https://github.com/CTCaer/hekate#boot-entry-keyvalue-combinations)
4. Safely eject the card and boot your normal **Atmosphere emuMMC** entry in Hekate. Open **KeyboardTaco Classic** in the Homebrew Menu, preferably launched by holding **R** while opening a game.

## Pair and test

1. Check that the **Target** displayed in KeyboardTaco matches the K380's address. Hold the **Pair Button** you reserved for the Switch until its LED flashes quickly.
2. Press **R** on the controller to pair with that target. If a number appears, type it on the K380 and press **Enter**. Press **A** when the screen specifically requests controller confirmation. The Bluetooth stack chooses the pairing method, so a connection can succeed without displaying a number.
3. The test opens when the link connects. Type a few letters, then try **Shift**, **Backspace**, **Delete** and **Fn** combinations. Watch **Key presses**, **Last key** and **HID usage**. The keyboard handles Fn and the numbered Pair Buttons locally.
4. **B** returns to the menu. **X** (**Reconnect paired keyboard**) uses the saved pairing and opens the test. Use **R** to pair the keyboard for the first time or pair it again. **Y** opens the test separately. **A** scans for nearby Classic devices. In scan results, **HCI scan** means the device replied over the radio. **Configured address** means you can try direct pairing even without a reply.

The HCI module reads `address.txt` at boot. Restart your console after changing the address. If the test says the K380 input service is unavailable, check your Hekate boot entry and look for the v7 startup marker in `/atmosphere/k380-pairing.log`. App logs are in `/switch/KeyboardTaco/classic-probe.log`. The app log may include the Bluetooth address. The direct input test keeps typed text in memory and writes report and key counts to the log.

KeyboardTaco supplies K380 input to its own app and to homebrew that connects to the local `ktaco:in` service. See the [integration guide](INTEGRATION.md) for session handling, version negotiation and integration with existing input.

## Roll back

To disable the module, shut down the Switch and remove `kip1=switch/KeyboardTaco/k380-hci.kip` from the selected Hekate entry. For a Windows installation, open the timestamped backup shown by the installer, restore the backed-up files to their matching paths and remove the files listed in `new-files.txt`. For on-console setup, the backup contains the prior versions of any replaced `hekate_ipl.ini`, `k380-hci.kip` or `address.txt`. Keep any logs you want to inspect. If you changed your Hekate INI after installation, remove the KIP line manually to keep those edits.

## Build offline on Windows

Prepare the dependencies once, then disconnect from the network and build from local files:

- Keep `KeyboardTaco-source-v0.4.3.zip` and `KeyboardTaco-offline-sources-v0.4.3.zip`. The first archive contains KeyboardTaco's source and build script. The second contains pristine Atmosphere 1.12.2 and libnx source archives and the historical UART sources required by the port. [Atmosphere source](https://github.com/Atmosphere-NX/Atmosphere/tree/1.12.2), [pinned libnx source](https://github.com/switchbrew/libnx/tree/b156b4774fb2df7b93402169509266da7547fc4c), [UART source](https://git.niklascfw.de/OmniNX/Atmosphere/tree/c9dd93687bbc2838150c0d965d8ada3c5cfea0c1/stratosphere/ams_mitm/source/uart_mitm)
- Install devkitPro's Windows MSYS2 environment with GNU Make, Python 3, `switch-dev`, `switch-glm` and `switch-libjpeg-turbo`. The NRO was built with **libnx 4.12.0**. Keep this libnx installation locally and pass its directory with `-ClassicLibnx` if it is separate. The script builds the older, pinned libnx revision for the KIP in an isolated workspace. [devkitPro setup](https://devkitpro.org/wiki/Getting_Started)
- Use a project and toolchain path without spaces, as required by the upstream Makefiles. The toolchain is installed separately.

Run from the project source directory. Use `-DevkitPro` and `-Bash` if your installation uses a different path.

```powershell
.\Build-Offline.ps1 -SourceBundle 'C:\Downloads\KeyboardTaco-offline-sources-v0.4.3.zip'
```

Both binaries are written to `build/release/payload/`. To install your local build, run the installer from the source directory with `-PayloadDirectory .\build\release\payload`. The build script executes against local files and does not fetch dependencies.

The BLE probe in `probe/main.c` remains available for development via `make probe`. The [HCI diagnostics notes](hci-trace/README.md) describe the report counters and the input service.

## Source and licenses

The application and HCI integration sources are in this repository. The HCI port uses Atmosphere's GPL-2.0-only sources and the UART sources in the offline bundle. See [LICENSE](LICENSE) and the license files supplied with the upstream archives.

The logo combines Microsoft's Fluent Emoji keyboard and taco artwork under the MIT license. [Fluent Emoji](https://github.com/microsoft/fluentui-emoji) · [License notice](assets/fluent-emoji-LICENSE.txt)
