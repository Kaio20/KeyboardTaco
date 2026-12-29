# KeyboardTaco v0.3.2 – echte Tastatur-HID-Eingaben

Ziel: Logitech Pebble Keys 2 K380s direkt per Bluetooth Low Energy auf Nintendo Switch 1 in TacoMD verwenden. Kein künstlicher Controller, keine zusätzlichen Sticks, kein Dongle, kein PC als Vermittler. Die Zielkonfiguration laut Nutzer ist emuMMC 21.1.0 mit Atmosphère 1.12.2 (21.1.0 AMS 1.12.2E).

## Was geändert wurde

- Die Controller-Signaturcodierung aus v0.1.0 ist entfernt. Die Eingabeschicht verarbeitet echte HID Keyboard/Keypad Usages (Usage Page 0x07).
- USB-System-HID und BLE-Eingaben erhalten dieselbe Ereignisstruktur, aber getrennte Zustände.
- BLE-Test: vollständiger 128-Bit-HID-Filter, alternative UUID-Byte-Reihenfolge als Diagnose, direkte Geräteadresse, bewusstes Auswählen eines Geräts, GATT-Verbindung, Auflistung von Diensten, HID-Characteristics/Deskriptoren und Report-Map-Leseversuch. Eine authentifizierte Leseanfrage ist optional und erfordert eine Bestätigung per Controller.
- Keine automatische Registrierung eines Controllers, kein Sysmodul, keine Änderung an Atmosphère, keine absichtliche Änderung bestehender Kopplungen. Bei Wahl einer authentifizierten Leseanfrage kann die Bluetooth-Implementierung eine Pairing-/Sicherheitsprozedur auslösen.
- Die Report Map beschreibt den Aufbau der Reports, nicht die getippten Buchstaben. Rohdaten von Tasten werden ausschließlich während des ausdrücklich gestarteten Notification-Tests protokolliert. Keine Passwörter oder vertraulichen Daten eingeben; nur Testtasten verwenden.

**Status:** Der plattformunabhängige C++17-Eingabekern wurde in automatisierten PC-Tests geprüft. Die Diagnose-NRO wurde mit devkitA64/libnx gebaut. Die Bildschirmtastatur und der neue Ablauf wurden noch nicht auf der Switch getestet. Pairing, die erfolgreiche Zustellung von HID-Notifications auf echter Hardware, das konkrete K380s-Reportformat und Wiederverbindung sind noch offen. Die C-Diagnose und der Native-HID-Adapter wurden zusätzlich mit nachgebildeten API-Deklarationen auf Host-Syntax geprüft; das ersetzt keinen libnx-Build. Ein Scan- oder Verbindungsfehler beweist nicht automatisch, dass der gesamte Weg unmöglich ist.

## Dateien

- `include/keyboard_taco.hpp`: gemeinsame direkte HID-Eingabeschicht.
- `include/switch_native_keyboard.hpp`: Adapter für die native Switch-HID-Tastaturschnittstelle (z.B. USB).
- `tests/test.cpp`: portable Tests.
- `probe/main.c`: eigenständige Diagnose-Homebrew.
- `probe/Makefile`: devkitA64/libnx-NRO-Build.

Das Archiv enthält den Ordner `KeyboardTaco`. Entpacke ihn nach `E:\Dev\TacoMD`. Falls du eine ältere Version bereits angepasst hast, sichere deine lokalen Änderungen und übernimm die neuen Dateien gezielt. Die alte `mapping.csv` und der alte Test-Binary werden nicht mehr benötigt.

## 1. Diagnose auf der originalen Hardware

### Bluetooth Classic für Logitech K380 (Y-R0056)

`make -C probe classic` baut `KeyboardTacoClassic.nro`. Kopiere die Datei nach `/switch/KeyboardTaco/` auf die SD-Karte und starte **KeyboardTaco Classic** im Homebrew-Menü. Als Startziel ist die K380-Adresse `F4:73:35:65:A9:C2` hinterlegt.

1. Mit **A** nach Bluetooth-Geräten suchen. Für die Funksuche Easy-Switch **3** an der K380 etwa drei Sekunden halten, bis die LED schnell blinkt. Das Hekate-Profil **KeyboardTaco HCI Diagnose (emuMMC)** liefert Funktreffer direkt vom Bluetooth-Treiber. Die Ergebnisliste kennzeichnet sie als **HCI-Funk** oder **HCI + gekoppelt**. Die bekannte K380 steht oben und ist auch als Direktadresse auswählbar. Mit dem Steuerkreuz ein Gerät markieren und mit **A** übernehmen.
2. Mit **R** direkt eine Kopplungsanfrage für das angezeigte Ziel starten. Das geht auch ohne Scan-Treffer und bei einem bereits gespeicherten Eintrag. Bei einer Bestätigungsanfrage am Controller **A** drücken. Bei einem angezeigten Kopplungscode die Zahl auf der Tastatur eingeben und **Enter** drücken. MissionControl 0.16.2 stellt der Probe Kopplungsmeldungen bereit. Der Bluetooth-Dienst bestimmt die Kopplungsmethode.
3. Sobald die Verbindung steht, startet der Tastentest automatisch. Für die K380 lädt das Hekate-Profil **KeyboardTaco HCI Diagnose (emuMMC)** den Eingabedienst aus `k380-hci.kip`. Tippe im Test Buchstaben. KeyboardTaco zeigt den Text mit deutschem QWERTZ-Layout, die Cursorposition und die zuletzt erkannte Taste. Pfeiltasten bewegen den Cursor. **Entf** löscht rechts vom Cursor und die Rücktaste links davon. **X** verbindet die Tastatur erneut. **Y** öffnet den Tastentest separat. Für andere ausgewählte Geräte verwendet der Test die System-Tastatur.

Der Tastentest zeigt HID-Seite, Usage-Code, Report-ID und Modifikatorbits der letzten erkannten Taste. Medien-, Lautstärke- und Systemmeldungen erscheinen mit ihrem Namen und Code. Die Easy-Switch-Kanalwahl steuert die Tastatur selbst. Welche Codes eine Fn-Kombination sendet, hängt von der Tastatureinstellung und dem ausgewählten Host ab. Bei einem unbekannten Report zeigt HCI v6 dessen ID und Länge.

Die Diagnose hängt jedes Testergebnis an `/switch/KeyboardTaco/classic-probe.log` an. Sie misst Tastendrücke, die das System an die Anwendung weitergibt. Verfügbarkeit der Treiberaufrufe und Weiterleitung der K380-Eingaben sind auf der Konsole zu prüfen.

### Bauen

Voraussetzung ist devkitPro mit switch-dev und einer aktuellen, kompatiblen libnx-Version. In der devkitPro/MSYS2-Shell:

```sh
cd /e/Dev/TacoMD/KeyboardTaco
make probe
```

Der vorgesehene Output lautet `probe/KeyboardTacoProbe.nro`. Kopiere ihn auf die SD-Karte:

```text
/switch/KeyboardTaco/KeyboardTacoProbe.nro
```

Die NRO wird in diesem Quellarchiv nicht mitgeliefert, da die Switch-Toolchain hier fehlt.

### Schritt 1 – prüfen, ob die App BLE nutzen darf

1. Flugmodus ausschalten. Homebrew-Menü in emuMMC starten, vorzugsweise im Title-Takeover-Modus, nicht im Album/Applet-Modus.
2. Probe starten. Der Log protokolliert `btdevInitialize()`. Bei einem Fehler werden die User-Services `btm:u` und `bt` separat geprüft.
3. Auf der Tastatur einen freien Easy-Switch-Kanal etwa drei Sekunden halten, bis die LED schnell blinkt. Einen schon mit einem anderen Gerät verbundenen Kanal nicht überschreiben.

### Schritt 2 – K380s finden

A startet einen 15 Sekunden langen Scan des HID-Dienstes 0x1812 mit vollständigem 128-Bit-UUID. Führe nach Möglichkeit einen Vergleichsscan ohne Tastatur im Pairing-Modus und danach einen Scan im Pairing-Modus durch. Eine neu auftauchende Adresse ist ein Indiz, nicht automatisch ein Identitätsnachweis. L testet eine alternative Byte-Reihenfolge desselben Filters.

Die Anwendungs-BLE-Schnittstelle ist **kein universeller Scanner**. Wenn die K380s den HID-Dienst nicht in passenden Advertising-Daten sendet, liefert sie möglicherweise keine Treffer.

### Schritt 3 – Direktverbindung, auch ohne Scan-Treffer

Wenn A/L keine eindeutige Adresse liefert:

1. Auf einem Smartphone oder Rechner mit BLE-Scanner die K380s nur suchen, während die Pairing-LED blinkt. Beispielsweise Android mit nRF Connect. Nicht darüber mit der Tastatur verbinden.
2. Auf der Switch **Y** drücken und die Adresse über die Bildschirmtastatur eingeben. Die Probe akzeptiert zwölf Hex-Zeichen, optional mit Doppelpunkten oder Bindestrichen zwischen den sechs Bytes. Alternativ die Adresse ohne Kommentare oder Präfix in diese Datei auf der SD-Karte schreiben:

   `/switch/KeyboardTaco/address.txt`

   Beispiel (fiktive Adresse): `AA:BB:CC:DD:EE:FF`.
3. **ZL** lädt die Adresse aus der Datei. **ZR** lädt sie mit umgekehrter Byte-Reihenfolge als Diagnose. Die Adresse wird angezeigt; erst X startet den Versuch. Bei einer zufällig wechselnden BLE-Adresse kann der erneute Scan nötig sein. Der Scanner ist nur einmalig ein Hilfsmittel, kein dauerhaftes Zwischengerät.

### Schritt 4 – gezielte GATT-Verbindung und HID-Discovery

Nach einem Switch-Scan mit Steuerkreuz oben/unten das richtige Gerät wählen. Eingegebene oder aus address.txt geladene Adressen sind bereits ausgewählt. **X** startet die Verbindung.

Die Probe meldet:

- Result-Code der Verbindungsanforderung und tatsächlich erhaltenen Connection Handle.
- Liste der Services und Characteristics, insbesondere HID 0x1812.
- Lesbare Report Map (0x2A4B) und Beschreibungen der HID-Characteristics, falls zugänglich.
- Rohstatus der GATT-Leseoperation (libnx wandelt den BLE-Status in einen eigenen Status um).
- Optional: Wenn der normale Leseversuch scheitert, R drücken, um einen authentifizierten GATT-Leseversuch anzufordern, oder B, um ihn zu überspringen. Das ist noch keine vollständige Pairing-/Passkey-Implementierung. Die Probe erfindet keine PIN und schwächt nicht die Sicherheit ab.

Die Probe trennt eine selbst aufgebaute Verbindung danach wieder. Eine zuvor schon bestehende Verbindung zu dem Gerät wird nicht übernommen. Ein Verbindungsversuch ist asynchron; falls kein Handle zurückkommt, wird der nächste Versuch bis zum Neustart der Probe blockiert. Im Falle eines Hängers die Probe beenden und, falls erforderlich, die emuMMC neu starten. Kein Versuch zum Löschen bestehender Bluetooth-Bonds. B bricht laufende Scans/Leseversuche ab; + beendet die App an den nächsten sicheren Kontrollpunkten.

### Schritt 5 – Tastaturmeldungen empfangen

Wenn die Probe einen passenden HID-Eingabereport anbietet, mit **X** den Test starten. Auf „Tastaturtest laeuft“ warten und dann A, Umschalt+A, Leertaste und Rücktaste drücken und loslassen. Die Probe zeigt den laufenden Zähler und die Bytes der letzten Meldung. Das Ergebnis erscheint nach dem Test im Hauptmenü.

### Log zurückgeben

Nach dem Test die Datei `/switch/KeyboardTaco/ble-probe.log` bereitstellen. Bluetooth-Adressen dürfen bei Bedarf geschwärzt werden, aber je Gerät konsistent. Die Report Map enthält keine getippten Passwörter; trotzdem während des Tests keine vertraulichen Daten eingeben.

## 2. Wie entscheiden wir anhand des Ergebnisses?

| Beobachtung | Nächster Schritt |
| --- | --- |
| btdevInitialize scheitert | Applet- und Title-Takeover-Zugriff sowie libnx-Version prüfen. |
| Kein HID-Scan-Treffer | Adresse im BLE-Scanner ermitteln; direkt verbinden. |
| Verbindungsanforderung erfolgreich, aber kein Handle | Adresse, Byte-Reihenfolge, Advertising/Pairing-Slot, eventuelle wechselnde Adresse sowie BLE-Stack-Grenzen prüfen. |
| Handle und HID-Dienst sichtbar | Report Map und Sicherheitsstatus ermitteln. |
| Zugriff geschützt bzw. authentifizierter Versuch schlägt fehl | BLE-Security und eventuell Passkey/Bonding über die vorhandenen Switch-Services genauer untersuchen. Nicht einfach ein Pin-Verfahren voraussetzen. |
| Report Map lesbar | Passende Report-Characteristics/Report-Reference auswählen, CCCD aktivieren und Notifications abonnieren. Testdaten wie A, Shift+A, Y/Z, Leertaste, Ctrl+S auswerten. |
| Notifications funktionieren | BLE-Adapter in TacoMD einhängen, Wiederverbindung, Disconnect-Reset, QWERTZ und Repeat testen. |

Die Switch hat BLE-GATT-Client-Funktionen. Ein anderes Homebrew-Projekt (nx.js) dokumentiert einen tatsächlich auf Switch-Hardware getesteten GATT-Pfad und die Möglichkeit, per bekannter Geräteadresse zu verbinden. Ein BLE-Drucker ist aber kein Nachweis für die verschlüsselte HID-Verbindung zur K380s. Eine separate systemweite Lösung sollte erst in Betracht gezogen werden, wenn die vorhandenen User-Services wirklich an einer nachgewiesenen Grenze scheitern.

## 3. Eingabe-API für TacoMD

Die BLE-HID-Usage-Codes entsprechen der Familie der USB-HID-Tastencodes. Space ist immer 0x2C, A = 0x04, Left Shift = 0xE1 usw. Keine Umwege über Buttons oder Achsen. Ob der physische Tastencode einen Buchstaben, ein Umlautzeichen oder einen Shortcut ergibt, wird im Editor über das aktive Tastaturlayout und die Modifier entschieden.

```cpp
#include "keyboard_taco.hpp"
using namespace keyboard_taco;

KeyboardState ble(Source::BluetoothKeyboard);
KeyboardState native(Source::NativeKeyboard);
std::vector<KeyEvent> events;

// NUR wenn die tatsächliche BLE-Characteristic ein Standard-Bootreport ist:
const std::uint8_t report[8] = {0,0,0x04,0,0,0,0,0};
ble.ingestBootReport(report, sizeof(report), events);
// events enthält einen direkten KeyDown für Usage 0x04
for (const auto& event : events) {
    // Übergabe an gemeinsame TacoMD-Editor-Eingabelogik.
}
events.clear();

// Bei einem Disconnect oder Fokusverlust:
ble.reset(events);
```

`SwitchNativeKeyboard` aktiviert die libnx-Tastaturschnittstelle und übersetzt das 256-Bit-Key-Array in dieselbe Ereignisstruktur. Der Beispieladapter pollt nur den neuesten Snapshot; ein späterer Echtbetrieb sollte auch schneller aufeinanderfolgende Reports und Lock-State-Handling testen. `ingestBootReport` verarbeitet kein beliebiges Report-ID-, NKRO- oder Multimedia-Format. `ingestUsages` erlaubt einem späteren echten Report-Map-Decoder die Übergabe weiterer HID-Tastatur-Snapshots. Textwiederholung, QWERTZ, AltGr, Dead Keys und Unicode sind Aufgabe der Editor-Logik. Ein Controller-Y kann unabhängig davon als Bedienaktion zugewiesen werden.

## 4. Portabler Test

```sh
make test
```

Geprüft: 228 HID-Codewerte (nicht 228 physische Tasten), deduplizierte HID-Reports, KeyDown/KeyUp, mehrere Tasten, Modifier einschließlich Right Alt, getrennte Eingabequellen, Rollover, ungültige Länge und Reset.

## Quellen

- Logitech K380s: https://support.logi.com/hc/de/articles/16170852473751-Erste-Schritte-Pebble-Keys-2-K380s
- libnx btdev: https://switchbrew.github.io/libnx/btdev_8h.html
- libnx btmu: https://switchbrew.github.io/libnx/btmu_8h.html
- libnx HID: https://switchbrew.github.io/libnx/hid_8h.html
- Switchbrew BTM-Dokumentation (128-Bit-Scanfilter): https://switchbrew.org/wiki/BTM_services
- nx.js Bluetooth (andere Switch-Homebrew mit GATT-Client): https://nxjs.n8.io/runtime/concepts/bluetooth
