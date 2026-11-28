# AC IR power test

Standalone ESP32-S3 test firmware. It leaves the main firmware and IR capture
project unchanged. GPIO 4 transmits; GPIO 5 receives, so one board can verify
its own transmitted signal with a separate receiver module.

The library does not expose a protocol named `CASPER`. This test provides:

- `GREE`: a candidate to test because the current main firmware is configured
  to send GREE.
- `ELECTRA_AC`: the protocol actually decoded from the supplied remote capture.
- `R`: replay the captured ELECTRA_AC power-off and power-on states exactly.
  This is the best first test because it uses the remote's captured state bytes,
  rather than constructing a new state.

## Wiring

Connect the V1221 transmitter's DAT to GPIO 4 and its GND to ESP32 GND. Connect
the V1222 receiver's OUT to GPIO 5, its VCC to 3V3, and its GND to ESP32 GND.
Keep the modules separate and face them toward each other, about 10-20 cm apart.
Use only a supply voltage supported by each module. Never connect 5 V to GPIO 4
or GPIO 5.

## Upload and run

```powershell
Set-Location D:\CVProject\ir_power_test
$pio = 'C:\Users\ASUS\.platformio\penv\Scripts\platformio.exe'
& $pio run -t upload
& $pio device monitor -b 115200
```

In the serial monitor, type `R` to replay the captured ON/OFF states, `G` to
test the GREE candidate, or `E` to test a generated ELECTRA_AC state. The ESP32
sends power ON and OFF alternately, one command every 10 seconds. The same
board listens on GPIO 5 and prints any decoded signal, including the ELECTRA_AC
state bytes, to Serial. For the loopback check, type `R` and look for `[RX]`
output after each `[ELECTRA_AC captured] Sent` line. Type `S` to stop before
selecting another test. Close the serial monitor and upload the main project
again when finished.

## Use BLE from a Windows laptop

The firmware advertises a Nordic UART BLE service as `AC-IR-Test`. BLE output
is sent as notifications, and single-letter commands can be written to its RX
characteristic. It does not create a Windows COM port.

Install the laptop client and run it from PowerShell:

```powershell
Set-Location D:\CVProject\ir_power_test
python -m pip install -r requirements.txt
python .\ble_terminal.py
```

Enable Bluetooth on the laptop, keep the ESP32 powered, and leave the terminal
script running while it scans and connects. Enter `R`, `G`, `E`, or `S` at the
prompt; received logs appear in the same window. Enter `exit` to disconnect.

If Windows finds the ESP32 but service discovery times out, close any other BLE
client using it. If `AC-IR-Test` was paired in Windows Bluetooth Settings, remove
that pairing, restart the ESP32, and retry with the terminal script.

The test firmware clears stored ESP32 BLE bonds at startup because this UART
does not require pairing. If Serial shows SMP/link-key errors, remove
`AC-IR-Test` from Windows Bluetooth & devices, power-cycle the ESP32, then run
the terminal script again. Do not pair from Windows Settings; connect from the
BLE terminal client instead.

Received frames print their decoded state and `resultToSourceCode()` output,
including raw timing data when the frame is not overflowed.

The captured Electra states can also be sent individually over USB Serial or
BLE. These commands transmit once; they do not enable the timed toggle loop:

| Command | Captured remote state |
| --- | --- |
| `O` / `P` | Power off / on |
| `1`, `2`, `3` | Fan speed 1, 2, 3 |
| `T`, `A`, `Q` | Turbo, Auto, Silence |
| `16`–`32` | Set the captured full AC state to that temperature in °C |

`R` still starts the periodic captured ON/OFF test; `S` stops it.
Temperature commands are entered as a number followed by Enter, for example
`26`. The code uses the captured 16–32°C state pattern and recomputes its
checksum.
