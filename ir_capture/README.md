# IR remote capture firmware

This is a standalone PlatformIO project for capturing air-conditioner remote
signals. It does not modify or replace the main firmware project.

## Wiring

Connect a 38 kHz demodulating IR receiver such as a VS1838B:

| Receiver | ESP32-S3 |
| --- | --- |
| OUT / DATA | GPIO 5 |
| GND | GND |
| VCC | 3V3 |

Power the receiver from 3.3 V so its output is safe for the ESP32.

## Upload and capture

In PowerShell:

```powershell
Set-Location D:\CVProject\ir_capture
$pio = 'C:\Users\ASUS\.platformio\penv\Scripts\platformio.exe'
& $pio run -t upload
& $pio device monitor -b 115200
```

If PlatformIO cannot select the board's serial port automatically, add
`--upload-port COMx` to the upload command, replacing `COMx` with the correct
port. Point the remote at the receiver and press one button at a time. Save the
complete `IR CAPTURE` output, including the source-code block. If the output
reports a buffer overflow, capture at closer range or increase
`kCaptureBufferSize` in `src/main.cpp`.

To restore the main firmware later, close the serial monitor, return to
`D:\CVProject`, then run:

```powershell
$pio = 'C:\Users\ASUS\.platformio\penv\Scripts\platformio.exe'
& $pio run -t upload
```
