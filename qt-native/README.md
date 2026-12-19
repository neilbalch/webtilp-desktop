# WebTILP Qt 0.2.1

Native **Qt 6 / Kirigami** desktop client for TI calculators. USB goes through
**libticables / libticalcs / libusb** (the tilp2 stack). **No Electron. No WebUSB.**

UI tokens and dual-pane transfer flow are inspired by [WebTILP](https://web.tilp.info)
(`dark-modern`), not classic tilp2 GTK.

A sibling **hybrid PoC** may exist on another branch; it must not be a runtime
dependency. USB lessons from that PoC should merge into `TiBridge` over time.

## What works (MVP)

| Feature | Mock (no hardware) | Native USB |
| --- | --- | --- |
| Probe / connect / disconnect | Yes | Yes (needs cable + udev) |
| Directory list | Sample list | `ticalcs_calc_get_dirlist` |
| Send var / group / app | Simulated | `send_var2` / `send_app2` |
| Receive var / app | Writes placeholder file | `recv_var2` / `recv_app2` |
| Progress + cancel + errors | Yes | Via `CalcUpdate` hooks |
| Screenshot | Tiny mock PPM | Native capture converted to 320×240 / 96×64 RGB888 PPM |
| Screen preview | Mock frames | Low-rate `recv_screen` loop on the open connection |
| Delete var / app | Yes, after confirm | `ticalcs_calc_del_var` after confirm |
| Backup / restore | Mock `.tig` | `.tig` group on CE; classic backup where the calc supports it |
| ROM dump | Mock `.rom` | `dump_rom_1` / `dump_rom_2` → `calculator_dump.rom` |
| OS send | Greyed out on mock CE | `send_os2` after confirm, only when the model supports it |
| OS receive | Greyed out on mock CE | TI-Nspire only |
| Clock sync / device info | Mock values | `set_clock` / `get_version` + `get_memfree` |
| Cable reconnect | Mock reconnect | Close + attach again; no USB reset |

## Architecture

```
QML (Kirigami shell when KF6 available, else Qt Quick Controls)
    ↓ context property tiBridge
TiBridge / CalcFileModel / LocalFileModel
    ↓
libticalcs2 → libticables2 → libusb
              ↘ libtifiles2 / libticonv
```

## Dependencies

### Kubuntu 26.04 (product target — rebuild or use the downloadable tarball)

```bash
sudo apt install build-essential cmake ninja-build pkg-config g++ \
  qt6-base-dev qt6-declarative-dev qt6-tools-dev \
  libkirigami-dev qml6-module-org-kde-kirigami \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtquick-window qml6-module-qtquick-templates \
  qml6-module-qtqml qml6-module-qtqml-workerscript \
  libticables-dev libticalcs-dev libtifiles-dev libticonv-dev \
  libusb-1.0-0-dev libglib2.0-dev
```

### Ubuntu 24.04 Noble (CI / this build VM)

Same list **without** `libkirigami-dev` / `qml6-module-org-kde-kirigami`.
CMake falls back to `MainQuick.qml`.

## Build from source

```bash
cmake -S qt-native -B qt-native/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build qt-native/build
ctest --test-dir qt-native/build --output-on-failure
./qt-native/build/webtlp-qt
```

Unit tests cover TI filename and header detection, SHA-256 sidecars,
list sorting, 2nd/ALPHA key translation, send progress text, and local
path handling. They do not need a calculator or USB. GitHub Actions runs
the same build and tests on push and pull request.

Mock / dry-run:

```bash
WEBTILP_MOCK=1 ./qt-native/build/webtlp-qt
./qt-native/build/webtlp-qt --smoke-mock
```

## Downloadable package (Kubuntu)

```bash
./qt-native/packaging/make-dist.sh
```

Creates the AppImage, the tarball, and a `.sha256` file for each. Both
packages include udev rules and `INSTALL-KUBUNTU.md`. The AppImage does
not install those udev rules by itself.

On Kubuntu the AppImage can be run without installing. To install for
the current user, including the desktop launcher and udev rules:

```bash
chmod +x install-kubuntu.sh
./install-kubuntu.sh --user
```

System install: `./install-kubuntu.sh --system`. Remove a user install
with `./install-kubuntu.sh --uninstall`.

See the tarball’s `INSTALL-KUBUNTU.md` for details.

## udev

```bash
sudo cp qt-native/packaging/udev/69-webtlp-qt.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
sudo udevadm trigger
```

Close tilp2 / TI Connect / browsers holding the device.

**0.1.8:** Connect maps the calc from USB device_info, then
`ticalcs_cable_attach()` is the only claim of iface 0. A probe claim
followed by close/reclaim made CE bulk IN time out (`slv_bulk_read` /
dirlist error 4) even after claim succeeded. After attach the app requires
DUSB `is_ready` (buffer size + mode set) before version and dirlist.
PID `e008` fallback is CE, not TI-84+. No USB reset.

**0.1.9:** Screenshot uses `ticalcs_calc_recv_screen` plus
`ticalcs_screen_convert_native_to_rgb888`. CE frames are 320×240 RGB565 LE,
not a raw RGB888 dump. Connect/dirlist are unchanged.

**0.1.10:** Send enables when a local TI file is selected and the calc is
connected. Received programs were saved as the var name with no suffix
(`CE2048`), so the computer list did not treat them as TI files. Detection
now also reads the TI header, receive writes the proper `.8xp` name, and
Send does not require a calculator-side selection.

**0.1.11:** Sending that received `CE2048` failed with error 516
(`tifiles` `ERR_BAD_CALC`). `tifiles_file_get_model()` uses only the
filename extension, so `send_var2` could not read the file. Send now
adds the TI suffix from the file header before calling ticalcs.

**0.1.12:** After a successful send the app refreshes the calculator
directory. ticalcs labels that scan `Parsing <varname>`, and the last
label (`Parsing Français`) stayed on screen, so Send looked stuck.
The send result is restored after the refresh. Send copies an
extensionless file to a suffixed name instead of renaming the original.
Receive still writes type-specific suffixes.

**0.1.13:** Delete a selected calculator variable or app after a confirm
dialog. Backup saves a `.tig` group on CE (classic backup is a no-op on
that model). Restore, ROM dump, OS send, clock sync, and fuller device
info are in the connect bar. After a failed transfer the app closes and
reattaches the cable; it does not USB-reset the calculator. Connect,
dirlist, send, receive, screenshot, receive extensions, and `Send complete`
are unchanged.

**0.1.14:** Leave exam mode on a CE by sending a temporary file, then
deleting it. Remote keys, Ctrl-click multi-select receive, and CE clock
timezone when PID 0x0026 is readable. Receive OS works for TI-Nspire
via the installed OS image fetch. Folder create is enabled on 68k and
Nspire. Backup list reads a `.tig` or backup file. libticalcs cannot
download an OS from a CE. Calculator info and the other dialogs use the
dark theme. Connect-bar buttons are compact. Both file lists sort by
name, type, or size, ascending or descending. Delete stays on the
transfer rail, with confirm.

**0.1.15:** Both file lists show a Type column next to Name and Size.
Sort by name, type, or size, ascending or descending, is unchanged.
Double-click or Open on the computer list opens a file with the desktop
default application. Calculator-side items are not opened until they
have been received. The computer list has Up, Browse, an editable path,
and a `..` parent row. Remote keys use a TI-84 Plus CE layout. Digits,
arrow keys, and Backspace on the PC keyboard send those keys, and
Backspace deletes the last character. Top actions are grouped as
connection, screen, device, and storage. Send OS and Receive OS stay
greyed out on a TI-84 Plus CE, and stay available only for models that
support them. The other 0.1.14 features stay.

**0.1.16:** Remote keys show each button's 2nd and alpha function.
The dialog shows 2nd on, alpha on, and alpha lock. Holding a PC key
keeps at most one pending repeat and drops extras, with a short gap
between keys the calculator can accept.

**0.1.17:** Stream shows a low-rate live screen from the connected
calculator. Stop stream ends the preview and leaves the calculator
connected. The preview reuses the open USB handle, pauses during keys
and transfers, and stops if a frame fails. It does not USB-reset and
does not write a file for each frame. The frame rate is whatever the
cable delivers; it has not been measured on hardware yet. The 2nd and
ALPHA buttons send those keys to the calculator, and 2nd then ALPHA
sends both keys so alpha lock can turn on. Key pacing is unchanged.

**0.1.18:** The large WebTILP title and subtitle inside the window are
gone. The OS window title stays WebTILP. Stream waits at least 2 seconds
after a frame finishes before the next capture. Keys and other USB work
go first. A later frame is scheduled again after that work. On 0.1.17,
pressing 2nd opened MEM and pressing ALPHA opened STAT PLOT. Those
buttons no longer send `0x36` or `0x30`. They set the local modifier, and
the next key sends that key's 2nd or alpha result. 2nd then ALPHA still
sets alpha lock in the dialog. No published TI-84 Plus CE DUSB code
presses the physical 2nd or ALPHA key, so the calculator indicator is
not driven by those buttons. Key pacing is unchanged.

**0.1.19:** Keypad clicks send the key again. Since 0.1.16 a click only
emitted a signal that the other buttons did not handle, so 2nd or ALPHA
followed by a click sent nothing. 2nd then a key now sends that key's
2nd result. ALPHA then a key sends the alpha result. Alpha lock keeps
sending alpha results until ALPHA is pressed again. Stream waits at
least 4 seconds after a frame finishes, and 1 second after the last
key. It does not start a capture while a key is pending. These gaps
are not a measured frame rate. Key pacing is unchanged.

**0.2.0:** Production package of the CE app Neil confirmed on 0.1.19.
The footer and `--version` show 0.2.0. Install notes cover the AppImage,
the tarball, checksums, and udev. The udev rules grant access to the
known TI DirectLink IDs, including CE `0451:e008`. The AppImage and the
tarball both carry those rules. CE OS download, Nspire leave exam,
68k rename, the Zero updater, and serial backups are not part of this
release.

**0.2.1:** Adds `install-kubuntu.sh`. It can install for the current
user or system-wide, add a desktop launcher, install the udev rules,
and uninstall. The AppImage still runs without installing.

## Hardware testing checklist (on your machine)

1. Install udev rules; replug cable.
2. Run the 0.2.1 AppImage, the installed launcher, or `./run-webtlp-qt.sh`. The footer should show **WebTILP 0.2.1**. Status should show **USB seen** after Probe.
3. Connect → confirm calc name / OS → directory fills.
4. Send a small `.8xp` from the computer pane; refresh calc list.
5. Receive a var back into `~/Documents/WebTILP`.
6. Optional: Screenshot.
7. Optional: Stream, then Stop stream. The calculator should stay connected. The preview should keep updating, with at least 4 seconds after each frame finishes. A key press should still reach the calculator while the preview is running, and a pending key should go out before the next capture.
8. Optional: Keys, press 2nd. MEMORY should not open. The dialog should show 2nd on. Click a key that has a 2nd function and confirm that function is sent. Click ALPHA, then a letter key, and confirm the letter is sent. Press 2nd then ALPHA. The dialog should show alpha lock, and the next letter key should send the letter. The calculator's own 2nd indicator is not expected to change. Key pacing should stay the same as 0.1.16.
9. Optional: the window title bar should say WebTILP. The large WebTILP heading and the subtitle under it should be gone.

## License note

tilibs are **GPLv2**. A distributed binary that links them inherits copyleft obligations.
