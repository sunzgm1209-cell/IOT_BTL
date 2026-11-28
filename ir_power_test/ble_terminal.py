import asyncio

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError

DEVICE_NAME = "AC-IR-Test"
RX_UUID = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
TX_UUID = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"


def handle_notification(_sender, data):
    print(data.decode("utf-8", errors="replace"), end="", flush=True)


async def main():
    print(f"Scanning for {DEVICE_NAME}...")
    devices = await BleakScanner.discover(timeout=8)
    device = next((item for item in devices if item.name == DEVICE_NAME), None)
    if device is None:
        raise RuntimeError(
            f"{DEVICE_NAME} not found. Check that the ESP32 is powered and BLE is enabled."
        )

    try:
        async with BleakClient(
            device,
            timeout=60,
            winrt={"use_cached_services": False},
        ) as client:
            await client.start_notify(TX_UUID, handle_notification)
            print("Connected. Commands: G, E, R, S. Type exit to disconnect.")

            while True:
                command = await asyncio.to_thread(input, "> ")
                if command.strip().lower() == "exit":
                    break
                if command:
                    await client.write_gatt_char(
                        RX_UUID, (command.strip() + "\n").encode("utf-8")
                    )
    except (TimeoutError, BleakError) as error:
        raise RuntimeError(
            "Windows connected to AC-IR-Test but could not enumerate GATT services "
            f"({error}). Close other BLE apps, remove any AC-IR-Test pairing in "
            "Windows Bluetooth Settings, restart the ESP32, and retry. Keep USB "
            "Serial Monitor open to check whether the ESP32 reports a disconnect."
        ) from error


if __name__ == "__main__":
    asyncio.run(main())
