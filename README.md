# DualShock 4 Controller Monitor

A Python terminal monitor for the Sony DUALSHOCK 4 CUH-ZCT1U controller on macOS. It reads the connected controller through `hidapi`; macOS handles Bluetooth pairing and connection.

## What it displays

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
