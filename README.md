# esp-brewbar

<img src="docs/images/logo.png" width="160" alt="BrewBar logo: a shot's pressure and weight curves above the name">

A touch screen brew monitor for espresso and pour-over. It reads your pressure gauge and scales over Bluetooth
and shows pressure, weight, ratio and a live graph on one screen.

<p>
  <img src="docs/images/brewing.png" width="24%" alt="Espresso shot in progress with pressure, weight, ratio and a live graph">
  <img src="docs/images/pour-over.png" width="24%" alt="Filter brew in progress with flow rate and weight">
  <img src="docs/images/shot-detail.png" width="24%" alt="Saved shot with its values and graph">
  <img src="docs/images/standby.png" width="24%" alt="Standby clock with the time, date and a button for each brew mode">
</p>

## Features

- Three modes: espresso with pressure, filter with flow rate, and ratio as a plain display with a stopwatch
- Ready waits for pressure or your first pour, so nothing records by accident
- Automatic stop when pressure drops, with Resume and Save so a false stop never loses a shot
- Dose from the scale or typed in
- Last five shots saved on the board, with graphs
- Read-only web page and JSON/CSV API on your local network
- Standby clock, set over Wi-Fi

## Hardware

The firmware runs on the [Waveshare ESP32-S3-Touch-LCD-4B](https://www.waveshare.com/esp32-s3-touch-lcd-4b.htm)
(480 x 480 touch screen).

| Device | Used for |
| --- | --- |
| Bookoo EM | Pressure |
| Felicita Arc | Weight |
| Timemore Basic 3 Link | Weight |

Filter and ratio brews need a scale. Espresso works with the Bookoo, a scale or both; without the Bookoo, start and
stop shots by hand.

## Getting started

You need [ESP-IDF 5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/get-started/index.html).
With its environment loaded, run these from the project folder:

```bash
idf.py set-target esp32s3
```

```bash
idf.py -p <port> flash monitor
```

`<port>` is the board's serial port, such as `/dev/ttyACM0` on Linux or `/dev/cu.usbmodem*` on macOS.

Then, on the board:

1. Tap the Bluetooth button, switch on your devices and connect them.
2. Tap the mode button (bottom left) to pick the mode and scale and set the dose.
3. Tap Ready, then brew.
4. Optionally, join Wi-Fi in Settings to set the clock and open the web page.

If the Timemore will not connect, remove it from your phone first: it pairs with one device at a time.

## Web page and API

Once on Wi-Fi, open the address shown in Settings from any device on the same network.

<img src="docs/images/web-page.png" width="70%" alt="Web page with live readings, the current shot, devices and saved shots">

| Endpoint | Returns |
| --- | --- |
| `/` | The web page |
| `/api/live` | Current readings, shot state and devices (JSON) |
| `/api/shots` | Saved shots with their curves (JSON) |
| `/api/shots?format=csv` | One row per saved shot (CSV) |

It accepts GET requests only and cannot control the board. There is no login, so anyone on the network can read it.

## Documentation

The [behaviour guide](docs/behaviour.md) covers each screen, what Ready waits for, automatic stop, the pressure
offset, what is saved and the API's conventions.

## Development

The Bluetooth parsers and shot logic have no hardware dependency and are tested on your computer:

```bash
make -C test/host test
```

| Path | Contents |
| --- | --- |
| `main/brew.c`, `main/history.c` | Shot logic and saved shots |
| `main/protocol.c`, `main/devices.c`, `main/ble_link.c` | Device protocols and Bluetooth connections |
| `main/ui*.c` | Touch screen, built with LVGL |
| `main/api_*.c`, `main/web/` | API and web page |
| `test/host/` | Tests |

## Acknowledgements

- [Beanconqueror](https://github.com/graphefruit/Beanconqueror), whose source was the reference for how these devices communicate
- [Bookoo's published protocol](https://github.com/BooKooCode/OpenSource/blob/main/espresso_monitor/protocols.md)

This project is not affiliated with Bookoo, Felicita, Timemore or Waveshare.

## Licence

Copyright (C) 2026 Gerald Yeo. Licensed under the [GNU General Public License v3.0](LICENSE).
