# Wilhelm Heater ESP32 Controller

ESP32 firmware for controlling the **Wilhelm** terrace heater sold by **Plantasjen / Plantagen**.

The Wilhelm heater is controlled over Bluetooth Low Energy. It normally uses the **SunKare** mobile app. This project lets an ESP32 act as the controller instead and expose the heater to **Home Assistant via MQTT Discovery**.

It may also work with other heaters that use the same SunKare/Teranovo BLE protocol, but this project is tested and documented around the Plantasjen/Plantagen Wilhelm heater.

## Tested hardware

Tested with two physical Wilhelm heaters.

Retail product details from the box/manual:

```text
Store/brand: Plantasjen / Plantagen
Product name: Wilhelm
Article number: 541591
Type: Terrace Infrared Heater
Output: 0-2000 W
Protection class: IP65
App: SunKare app, iOS and Android
Bluetooth app range stated on box: <= 20 meters
```

Device information read from one tested unit:

```text
BLE default advertised name: Wilhelm Heater
BLE model: W310-006-T
Firmware: CHANGZHOU-SOUND-DRAGON-FW-3.1
Hardware: TERANOVO-W31x-HW-3.0
Software: TERANOVO.COM-AP-4.3
Manufacturer: Changzhou Liangdi
```

## What this firmware does

The ESP32 connects to:

```text
Home Assistant / MQTT broker over Wi-Fi
Wilhelm heater over BLE
```

It provides:

- Home Assistant MQTT Discovery
- Local web interface
- Setup portal
- Serial console
- Heater on/off
- Heater percentage 0-100 %
- Indicator LED on/off
- BLE reconnect button
- Wi-Fi and MQTT diagnostics
- Automatic BLE reconnect
- Queued commands if BLE is temporarily disconnected

Home Assistant entities created through MQTT Discovery:

- `number`: Heat level
- `switch`: Power
- `switch`: Indicator LED
- `binary_sensor`: BLE connected
- `sensor`: Wi-Fi RSSI
- `sensor`: Heater RSSI
- `sensor`: State age
- `sensor`: Last error
- `button`: Reconnect BLE

## What you need

- ESP32 development board
- USB cable
- Computer with Visual Studio Code
- PlatformIO extension for Visual Studio Code
- Wi-Fi network
- MQTT broker reachable by Home Assistant
- Wilhelm heater already configured with a SunKare password, or a known heater password

The ESP32 board type in `platformio.ini` is set to a common ESP32 dev board:

```ini
board = esp32dev
```

Change this if your board is different.

## Install Visual Studio Code and PlatformIO

1. Install Visual Studio Code.
2. Open Visual Studio Code.
3. Go to Extensions.
4. Install **PlatformIO IDE**.
5. Restart Visual Studio Code if requested.

## Open the project

1. Unzip this project.
2. In Visual Studio Code, choose **File -> Open Folder**.
3. Open the folder:

```text
wilhelm-heater-esp32
```

4. Wait for PlatformIO to install dependencies.

Dependencies are defined in `platformio.ini`:

```ini
lib_deps =
  h2zero/NimBLE-Arduino
  knolleary/PubSubClient
  bblanchon/ArduinoJson
```

## Flash the ESP32

Connect the ESP32 by USB.

In VS Code / PlatformIO:

1. Click the PlatformIO icon.
2. Choose **Upload**.

Or use terminal:

```bash
pio run -t upload
```

Open the serial monitor:

```bash
pio device monitor -b 115200
```

The firmware prints IP address, setup portal address, Wi-Fi status, MQTT status, BLE status and errors.

## First setup

On first boot, the ESP32 starts a protected setup Wi-Fi network:

```text
SSID: WilhelmSetup-XXXX
Password: wilhelm123
URL: http://192.168.4.1
```

Connect your phone or laptop to that Wi-Fi network and open:

```text
http://192.168.4.1
```

Fill in settings:

### Wi-Fi

Use **Scan Wi-Fi networks**, select your Wi-Fi, and enter the Wi-Fi password.

### MQTT

Enter your MQTT broker settings:

```text
Host: usually the Home Assistant IP address
Port: usually 1883
Username: your MQTT username
Password: your MQTT password
```

Use a dedicated MQTT user if possible. Do not use your main Home Assistant login.

### Heater

Use **Scan BLE heaters** and select the Wilhelm heater.

Typical BLE name:

```text
Wilhelm Heater
```

Enter the heater password from the SunKare app.

### Bluetooth when heating is off

Recommended:

```text
Enable
```

This keeps Bluetooth available when heating is off, so the ESP32 can later turn the heater on again.

### Home Assistant

Choose a stable device ID and friendly name.

Example:

```text
Device ID: wilhelm_terrasse1
Device name: Wilhelm Terrasse 1
```

The MQTT topic base will then be:

```text
wilhelm/wilhelm_terrasse1
```

### Web login and recovery AP

Set a web username and password.

Important:

- The web password must be at least 8 characters.
- After setup, the recovery access point uses this web password as its WPA2 password.
- The local web interface also uses this login.

After saving, the ESP32 restarts.

## After setup

Open the IP address printed in the serial monitor, or find the ESP32 in your router.

The web UI shows:

- Wi-Fi status
- MQTT status
- BLE status
- Heater percent
- Power state
- Indicator LED state
- Last error
- Reconnect button
- Settings page

## Home Assistant

The firmware publishes MQTT Discovery automatically.

In Home Assistant, make sure MQTT is configured. Then the Wilhelm heater should appear as a device with entities for power, heat level, LED, BLE status and diagnostics.

If entities do not appear:

1. Check serial monitor.
2. Check MQTT settings using the web UI button **Test saved MQTT settings**.
3. Check that MQTT Discovery is enabled in Home Assistant.
4. Restart Home Assistant or MQTT integration if needed.

## MQTT topics

Default topic structure:

```text
wilhelm/<device_id>/availability
wilhelm/<device_id>/state
wilhelm/<device_id>/set/percent
wilhelm/<device_id>/set/power
wilhelm/<device_id>/set/indicator_led
wilhelm/<device_id>/cmd/reconnect
```

Example with `device_id = wilhelm_terrasse1`:

```text
wilhelm/wilhelm_terrasse1/state
wilhelm/wilhelm_terrasse1/set/percent
wilhelm/wilhelm_terrasse1/set/power
```

State payload example:

```json
{
  "percent": 25,
  "power": "ON",
  "ble_connected": true,
  "indicator_led": true,
  "heater_rssi": -65,
  "wifi_rssi": -54,
  "last_error": ""
}
```

Commands should not be retained.

Discovery and state topics are retained.

## Serial console

Open the serial monitor:

```bash
pio device monitor -b 115200
```

Commands:

```text
help
status
ip
reconnect
mqtt
on 25
off
led on
led off
config
reset_config
```

`config` prints a non-secret summary. It does not print passwords.

## Security notes

This is a local network hobby project.

The firmware stores Wi-Fi, MQTT, heater and web passwords in ESP32 flash. They are not shown back in the web settings form, but they are still stored on the ESP32.

After first setup:

- The ESP32 does not start an open access point.
- If Wi-Fi is down, it does not automatically start a recovery AP.
- To start the protected recovery AP, hold the BOOT/setup button during reset for about 3 seconds.
- Recovery AP uses the saved web password as WPA2 password.
- Web UI requires login.

If someone has physical access to the ESP32 and advanced tools, they may be able to extract flash contents unless ESP32 flash encryption and secure boot are enabled. This firmware does not enable those advanced protections.

Recommended:

- Use a dedicated MQTT user.
- Put ESP32 devices on an IoT VLAN/network if possible.
- Do not expose the web UI to the internet.
- Do not reuse important passwords.

## Recovery portal

After setup, recovery portal does not start automatically.

To start it:

1. Hold the ESP32 BOOT button.
2. Press and release RESET/EN.
3. Keep BOOT held for about 3 seconds.
4. Connect to:

```text
SSID: WilhelmSetup-XXXX
Password: your web password
URL: http://192.168.4.1
```

## Erase settings

Normal firmware upload does not erase saved settings. This is intentional.

To erase flash/NVS during development:

```bash
pio run -t erase
```

Then upload again:

```bash
pio run -t upload
```

You can also use the serial console:

```text
reset_config
```

## Optional compile-time defaults

Copy:

```bash
cp include/config.example.h include/config.h
```

Then edit:

```text
include/config.h
```

`include/config.h` is ignored by git.

Web portal settings override compile-time defaults after they are saved.

## Known working features

Confirmed through the Python prototype and ESP32 testing:

- Setup portal
- Wi-Fi setup
- MQTT Discovery
- Web UI
- Serial console
- BLE connection to Wilhelm heater
- Heater on/off
- Heat percentage 0-100 %
- Indicator LED on/off
- Password-protected web UI
- Automatic BLE reconnect

## Not implemented

- Multi-heater control from one ESP32
- Load balancing between heaters
- Tilt reset/sensitivity controls
- Timer/preset/group editing
- OTA/firmware update of the heater
- Factory reset of the heater

Recommended setup for multiple heaters:

```text
One ESP32 per heater
Home Assistant automation for any load balancing
```

## Safety

This controls a 2000 W heater. Only use it when the heater is installed correctly and physically safe.

Do not test with flammable items nearby.

Do not expose heater controls to the public internet.
