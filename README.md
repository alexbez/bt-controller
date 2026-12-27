# macOS Controller Monitors

A Python terminal monitor for the Sony DUALSHOCK 4 CUH-ZCT1U controller on macOS. It reads the connected controller through `hidapi`; macOS handles Bluetooth pairing and connection.

Also includes a wired **MY-POWER 2In1 USB Joystick (`0E8F:0003`)** monitor.
Both scripts use the same environment and `requirements.txt`.

## MY-POWER wired USB joystick

Connect the joystick to your Mac over USB, then run:

```zsh
.venv/bin/python mypower_monitor.py
```

If the environment is not installed yet, follow the setup section below first.
No Bluetooth pairing, additional driver, or extra Python package is required.
Press **Ctrl+C** to stop. The monitor automatically retries after unplug/replug.

It shows all 12 numbered buttons, the eight-way D-pad, four axes (`X`, `Y`,
`Z`, `Rz`) with normalized and raw values, and the complete raw HID report.
The decoder follows the HID descriptor read from the attached MY-POWER device:
eight input bytes, without a report-ID prefix. Undefined/vendor bytes are shown
without inventing meanings. Other report lengths produce a visible warning.
Physical button labels and stick assignments are not assumed. If sticks act
like buttons or the D-pad, try the controller's Analog/Mode button, if present.
There is no battery, motion, or touch telemetry in this device's descriptor.

```zsh
.venv/bin/python mypower_monitor.py --list
.venv/bin/python mypower_monitor.py --index 0 --rate 30 --deadzone 0.08
.venv/bin/python mypower_monitor.py --duration 10
```

`--index` selects a zero-based device from `--list`; indices can change after
reconnecting. `--rate` accepts 0 exclusive to 120 inclusive (default 20 Hz);
`--deadzone` accepts 0 inclusive to 1 exclusive (default 0.05).
`--duration` optionally stops after a positive number of seconds.
Idle controllers are not treated as disconnected merely for sending no reports.
The display samples the latest state, so very brief presses between refreshes
can be missed. Non-interactive output prints changed snapshots rather than
terminal redraw sequences.

If it is not detected, check the USB cable/adapter and close games or other
controller tools. For access errors, check **System Settings → Privacy &
Security → Input Monitoring** for your terminal, then restart the terminal.
The monitor only reads input; it does not send configuration or output reports.

## What the DualShock 4 monitor displays

- Buttons, D-pad, both analog sticks, and L2/R2 trigger pressure.
- Estimated battery percentage, charging status, and USB power connection.
- Gyroscope XYZ in degrees/second and accelerometer XYZ in g, plus raw readings. These use nominal, uncalibrated sensitivity.
- Two touchpad contacts, tracking IDs, coordinates, and touchpad click status. The touch surface is 1920 × 942, with `(0, 0)` at the top left.

## Set up the virtual environment

Run commands from this repository's directory. Python 3.12 is recommended.

Create a project-local virtual environment once:

```zsh
python3.12 -m venv .venv
```

Activate it and install the dependencies:

```zsh
source .venv/bin/activate
python -m pip install -r requirements.txt
```

The environment keeps project dependencies separate from your system Python. The `.venv` directory is ignored by Git.

For each new terminal session, activate the existing environment again:

```zsh
source .venv/bin/activate
```

When finished, leave it with:

```zsh
deactivate
```

## Pair the controller over Bluetooth

1. Disconnect the controller's USB cable.
2. If the controller is on, hold **PS** until it turns off.
3. Hold **SHARE + PS** until the light bar flashes.
4. Open **System Settings → Bluetooth** on your Mac.
5. Find **DUALSHOCK 4 Wireless Controller** or **Wireless Controller** and click **Connect**.
6. If it is paired but not connected, press and release **PS**.

After the initial pairing, pressing **PS** normally reconnects the controller. To use Bluetooth rather than USB, leave the USB cable unplugged.

## Run the monitor

With the virtual environment activated:

```zsh
python ds4_monitor.py
```

The monitor waits for a controller, refreshes the display as inputs change, and retries after a disconnect. Press **Ctrl+C** to stop.

You can also run it without activating the environment:

```zsh
.venv/bin/python ds4_monitor.py
```

### List controllers and select one

```zsh
python ds4_monitor.py --list
python ds4_monitor.py --index 0
```

Indices are zero-based and refer to the supported Sony DS4 HID devices shown by `--list`. Without `--index`, the first supported device is selected. Indices may change when devices reconnect.

### Adjust refresh rate and stick deadzone

```zsh
python ds4_monitor.py --rate 30 --deadzone 0.08
```

- `--rate`: display polling frequency in Hz, greater than 0 and at most 120. Default: `20`.
- `--deadzone`: values near the stick center are displayed as zero; range is 0 inclusive to 1 exclusive. Default: `0.05`.
- Stick axes range from `-1` to `+1`; up is negative Y.

Show all options:

```zsh
python ds4_monitor.py --help
```

## Troubleshooting

### No controllers found

- Confirm the controller is connected, not just paired, in macOS Bluetooth settings.
- Press **PS** to reconnect, or repeat the pairing steps.
- Charge the controller if necessary.
- Close games, Steam, or other controller tools that may hold the device.
- Try a USB data cable to check whether the controller can be detected over USB.

### HID access fails

Close other controller applications. If macOS requests Input Monitoring access, allow your terminal application under **System Settings → Privacy & Security → Input Monitoring**, then restart the terminal and run the monitor again.

### Battery, motion, or touch data is unavailable

The script reads feature report `0x02` to request extended Bluetooth input reports. If only basic reports arrive, controls still work, but the display marks advanced telemetry unavailable. Disconnect and reconnect the controller, close competing controller applications, and retry.

Battery percentages are coarse estimates, not precise measurements. Motion readings are not factory-calibrated. macOS may intercept the PS button.

## Run the tests

With the virtual environment activated:

```zsh
python -m unittest -v
```

Tests use synthetic HID reports and do not require a connected controller.

## ESP32 stock Arduino DS4 monitor

The standalone **`esp32-arduino-stock/`** project uses the stock ESP32 Arduino
core, DS4-32, and TFT_eSPI on the original **LilyGO T-Display V1.1**.
It was verified on hardware on **2026-12-27**: discovery, both HID channels,
and live controller input worked after the fixes below.
This is a separate firmware build from the Bluepad32 variant described next.

- Set the controller's Bluetooth MAC in
  `esp32-arduino-stock/include/config.h`. The verified address is
  **`8C:41:F2:AE:E2:B9`**, not the earlier mistyped address ending in `:89`.
- **Apply the included DS4-32 2.2.0 patch before building a fresh install.**
  The upstream outgoing connection callback does not send its configuration
  request, causing a stall after the controller advertises MTU 672.
  The patch completes configuration, opens the interrupt channel, and prevents
  retries from replacing channels that are still connecting.
- A boot-time Bluetooth Classic scan prints addresses, names, RSSI, and a
  target-match summary. Serial runs at **115200 baud**.
- The successful hardware capture reached report **#8449** and showed
  changing sticks, buttons, D-pad, and L2 trigger input.

See **[stock firmware setup and troubleshooting](esp32-arduino-stock/USAGE.txt)**
for dependency installation, patch application, build/upload commands, tests,
and the detailed diagnosis. The patch is saved in Git but is **not applied
automatically**; reinstalling dependencies requires applying it again.
Machine-local SDK logging changes are not included in the repository.

## ESP32 Arduino Bluetooth monitor

The Arduino-framework variant is in **`esp32-arduino/`** and targets the
**LilyGO TTGO T-Display V1.1**: original ESP32, 4 MB flash, built-in 1.14-inch
135 × 240 ST7789 color display. PlatformIO selects `lilygo-t-display`.
This is **not** the T-Display-S3 or a LoRa/OLED board. ESP32-S3, C3, and other
BLE-only chips cannot connect to a DS4 over Bluetooth Classic.
The original ESP-IDF variant remains in **`esp32/`**, unchanged.

Open `esp32-arduino/` in PlatformIO, or run from the repository root:

```zsh
pio run -d esp32-arduino
pio run -d esp32-arduino -t upload
pio device monitor -d esp32-arduino
```

The first build downloads the pinned **Bluepad32-enabled Arduino core** and
**TFT_eSPI 2.5.43**. Display configuration lives in `esp32-arduino/platformio.ini`;
no edits to TFT_eSPI's installed headers are needed. It uses the original
T-Display pinout: MOSI 19, SCLK 18, CS 5, DC 16, reset 23, and backlight 4.
Bluepad32 is bundled with this core: installing it as an ordinary Arduino
library on top of the stock ESP32 core is not sufficient. The PlatformIO
configuration uses a commit-pinned, PlatformIO-compatible repackaging from
[`maxgerhardt/pio-framework-bluepad32`](https://github.com/maxgerhardt/pio-framework-bluepad32).
This is an Arduino-only framework build, not Arduino as an ESP-IDF component.
It does not change the existing ESP-IDF toolchain or project configuration.

If using the isolated Python 3.12 PlatformIO environment created locally for
the ESP-IDF build, replace `pio` above with this command prefix:

```zsh
PLATFORMIO_CORE_DIR="$PWD/esp32/.pio/core" \
PLATFORMIO_PACKAGES_DIR="$HOME/.platformio/packages" \
PLATFORMIO_PLATFORMS_DIR="$HOME/.platformio/platforms" \
esp32/.pio/penv/bin/pio run -d esp32-arduino
```

The firmware uses Arduino `setup()`, `loop()`, and `Serial` at **921600 baud**.
It retains the same buttons, sticks, triggers, battery/charging/USB status,
raw and nominally scaled motion, and both touch contacts as the ESP-IDF
monitor. It shares `esp32/main/ds4_reports.hpp`, so keep both directories
together. A Bluetooth-thread raw-report observer preserves telemetry that
the standard Bluepad32 Arduino controller API does not expose. Snapshots are
coalesced through a one-item queue; both Serial printing and screen drawing
run only in Arduino's loop, not on the Bluetooth task.

### Built-in display

The screen uses landscape orientation (240 × 135) and three pages:

1. **Controls**: all buttons (`1` means pressed), D-pad, normalized sticks,
   trigger percentages, and controller battery estimate / USB power.
2. **Motion**: charging status, gyroscope and accelerometer readings with
   units and raw values. Scaling is nominal and uncalibrated.
3. **Touch / raw**: raw sticks and triggers, plus both touch contacts,
   tracking IDs, and coordinates.

Press the onboard **GPIO0 button** for the next page or the **GPIO35 button**
for the previous page. Buttons are debounced and wrap between pages; holding
one does not repeatedly change pages. Do not hold GPIO0 during reset/power-on,
as it is also the ESP32 bootloader button.

All pages show pairing/connection messages when appropriate. Basic input
reports explicitly mark unavailable battery, motion, and touch data rather
than displaying invented readings. Disconnecting clears the displayed state.
Screen navigation also works while no new controller reports arrive, and
does not affect the complete Serial telemetry stream.

The screen uses a 32.4 KB, 8-bit framebuffer to reduce redraw flicker. If that
allocation fails, it logs a Serial warning and draws directly instead.
No external display wiring is required; the board can operate on USB power
without a computer after flashing.

Pair with **SHARE + PS**, then press **PS** to reconnect after reboot. Disconnect
the DS4 from your Mac/console first. The Arduino monitor accepts one Sony DS4
(`054c:05c4` or `054c:09cc`) and ignores virtual touchpad devices. Adjust
`kRefreshMs`, `kDeadzone`, `kAnsiDisplay`, or `kForgetBondsOnBoot` in
`esp32-arduino/src/main.cpp`. Leave bond reset disabled except for a deliberate
one-boot pairing reset. Uploading overwrites the board's current firmware;
the two variants are separate builds, not simultaneous firmware.

Run `python -m unittest -v` for decoder tests and mocked Arduino lifecycle,
screen layout, telemetry-page, and button-navigation tests. These do not test
physical Bluetooth pairing or the actual LCD. Bluepad32 and BTstack
licensing considerations described below also apply to the Arduino variant.

## ESP32 ESP-IDF C++ Bluetooth monitor

The standalone ESP-IDF firmware is in `esp32/main/ds4_monitor.cpp`. It pairs
directly with the DS4, without a PC Bluetooth connection, and displays the
same controls, battery/charging/USB-power status, raw and nominally scaled
motion readings, and both touch contacts with IDs and absolute coordinates.
The Python monitor is unchanged.

### Hardware and toolchain

- Use an **original ESP32**, such as an ESP32-WROOM-32 or ESP32-WROVER DevKit,
  with at least 4 MB flash. DS4 uses **Bluetooth Classic (BR/EDR)**; ESP32-S2,
  S3, C3, C6, and other BLE-only variants cannot connect to it.
- Install [ESP-IDF 5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32/get-started/)
  and activate its environment in your terminal.
- Git and internet access are needed for the first build. CMake downloads a
  pinned [Bluepad32](https://github.com/ricardoquesada/bluepad32) revision and
  its BTstack submodule into the ignored build directory.
- This is an **ESP-IDF project**, not an Arduino sketch; the ordinary Arduino
  ESP32 core alone is not enough. No extra Bluetooth module or wiring is needed.

### PlatformIO project

Open the **`esp32/` folder** in VS Code with the PlatformIO IDE extension
installed. Its `platformio.ini` selects an original ESP32 Dev Module
(`esp32dev`) and pins Espressif32 6.13.0 / ESP-IDF 5.5.3. PlatformIO manages its
own toolchain, so you do **not** need to activate a separate ESP-IDF installation.
The project reuses `main/ds4_monitor.cpp` and the existing CMake configuration;
Bluepad32 and BTstack are downloaded automatically on the first build.

Use PlatformIO's **Build**, **Upload**, and **Monitor** actions, or run these
commands from the repository root in a terminal where `pio` is available:

```zsh
pio run -d esp32
pio run -d esp32 -t upload
pio device monitor -d esp32
```

Upload overwrites the firmware on the selected board. If several serial
devices are connected, pass `--upload-port /dev/cu.YOUR_ESP32_PORT` to the
upload command and `--port /dev/cu.YOUR_ESP32_PORT` to the monitor command.
Replace that example with the actual device shown by `pio device list`.
Exit PlatformIO's monitor with **Ctrl+C**. The monitor baud rate is already
configured as 921600. After uploading, pair using SHARE + PS as described below.

For a different original-ESP32 board, change `board` to its PlatformIO board
ID. Do not select an ESP32-S3/C3 or other BLE-only chip. The C++ decoder adapter
in `tests/` is host-only and is exercised by the repository's Python test suite,
not by `pio test`.

### Build, flash, and pair

From the repository root, with the ESP-IDF environment active:

```zsh
idf.py -C esp32 set-target esp32
idf.py -C esp32 build
idf.py -C esp32 flash monitor
```

To select a port explicitly, use `idf.py -C esp32 -p /dev/cu.YOUR_ESP32_PORT flash monitor`,
replacing the port with your board's actual serial device. Flashing overwrites
the firmware already on that board.

1. Connect the ESP32 to your computer with a USB data cable and open its monitor.
2. Disconnect the DS4 USB cable. Disconnect it from your Mac/console, or turn
   off Bluetooth on the competing host while pairing.
3. Hold **SHARE + PS** until the controller light bar flashes.
4. The ESP32 scans and pairs automatically. Its USB serial output shows the inputs.
5. Bond keys are retained across reboots. Press **PS** to reconnect; if it
   connects to another host instead, repeat SHARE + PS pairing.

Serial output uses **921600 baud** to accommodate the multi-line telemetry.
`idf.py monitor` reads that rate from the project configuration. Boot ROM output
may appear garbled because it uses 115200 baud. Exit the monitor with **Ctrl+]**.
The ESP32 can run independently with USB power; the computer is only needed to
flash it and view serial telemetry.

### Configuration and behavior

Edit the constants near the top of `esp32/main/ds4_monitor.cpp`, then rebuild:

- `kRefreshMs = 50`: maximum display rate of 20 Hz. Slow serial connections
  may reduce the actual rate; snapshots are coalesced instead of blocking Bluetooth.
- `kDeadzone = 0.05f`: same stick deadzone as the Python monitor.
- `kAnsiDisplay = false`: scrolling output by default; set true to redraw
  in place in an ANSI-capable terminal.
- `kForgetBondsOnBoot = false`: normally leave false. If pairing gets stuck,
  set true and flash/boot once, then restore false and reflash before pairing.
  This removes the ESP32's saved Bluetooth bonds, not the Mac's.

The firmware monitors one Sony DS4 (`054c:05c4` or `054c:09cc`) at a time,
clears telemetry after disconnection, and continues waiting for a reconnect.
Touch state is retained when an input packet has no new touch frame. Basic
reports are marked as missing advanced telemetry rather than showing invented
values. Battery estimates and nominal, uncalibrated motion units match Python.
The display samples current state; very brief presses between refreshes can
be missed. The controller must be paired again when switching back to the Mac.

Bluepad32 is Apache-2.0 licensed; its BTstack dependency has separate licensing,
including commercial licensing requirements for closed-source ESP32 products.
Review the upstream licenses before distributing firmware.

### ESP32 decoder tests

`python -m unittest -v` also compiles the firmware's decoder with the host `c++`
compiler and checks it against Python using synthetic and randomized reports.
These tests do not require ESP-IDF or hardware; they skip if no C++ compiler is
installed. They do not verify radio pairing or replace a target firmware build.
