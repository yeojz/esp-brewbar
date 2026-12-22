# esp32-coffee

Espresso brew monitor firmware for the Waveshare ESP32-S3-Touch-LCD-4B (480 x 480 touch screen).
It connects over BLE to a Bookoo EM espresso monitor (pressure), a Felicita Arc and a Timemore Basic 3 Link
(weight), and shows pressure, weight, brew ratio and a live pressure and weight graph during a shot.

## Screen

- The top bar holds the Bluetooth button, the shot history button, the shot timer, the standby button (blue moon), the reset button and the settings
  button. The Bluetooth button shows how many of the devices you asked for are connected, such as 2/3: green when
  all are, amber while any is still searching.
- Reset clears the dose, output, graph and timer.
- While a shot runs or is paused, the top bar buttons are dimmed and disabled, and the ratio cannot be tapped.
- The readouts show pressure (flow in g/s for pour-over), live weight on the brew scale and the brew ratio.
  Tap the ratio to type the dose (the ground coffee), or fill it from the scale. The ratio is output over dose.
- The graph plots pressure or flow (orange, 0 to 12) and weight (teal, axis grows past 60 g) over 90 seconds.
- The bottom row is the brew setup button, Dose, Tare, and Start (green) or Stop (red).
- The brew setup button shows the brew scale and mode, such as Arc | ESP or B3L | PO, teal when the scale is
  connected and grey when not. Tap it to pick the brew scale (connected scales only) and Espresso or Pour-over.
  The choices never change by themselves and are kept across restarts.
- Pour-over has no pressure, so the shot never starts or stops by itself: use Start and Stop. Flow is the weight
  gained on the brew scale over the last second.
- The Dose button saves the weight on the Timemore, or on the brew scale when the Timemore is not connected.
- The Tare button tares the brew scale.
- While a shot runs, the bottom row is a single Stop button. Stopping, by hand or automatically, pauses the shot
  and freezes the output; the row becomes Continue and Finish. Nothing starts or stops by itself while paused, so
  a Flair chamber can be cleared. Continue resumes the same shot, its time counted from the original start; after
  it, auto-stop waits for pressure to build again. Finish saves the shot, with its time ending at the last stop,
  and re-arms auto-start once pressure has dropped.

## Devices

Opening the devices panel scans for 15 seconds; Scan runs it again. A device that has not been seen recently is
greyed out and cannot be connected until a scan finds it. Once a device has connected, the board remembers it and
reconnects whenever it is switched on. The bin icon forgets a device after a confirmation.

The Timemore Basic 3 Link pairs with one device at a time and ignores everyone else, including scan requests.
To use it with the board, remove it from the phone first. The board pairs with it and keeps the pairing.
Forgetting it on the board while it is connected also tells the scale to forget the board, so a phone can pair
with it again.

## Shot history

Every shot that runs for at least five seconds is saved when you tap Finish: its start time (when the clock is set),
mode, shot time, dose and output, ratio, peak pressure (peak flow for pour-over), the pressure offset in use
and the pressure or flow curve with the weight curve,
one point per second for up to 90 seconds. The last five are kept in flash, newest first, and the oldest is
dropped when a sixth is saved. A dose entered after the shot still reaches its record until the next shot or a
reset. The list button opens the history; tap a shot for its values and graph, and the bin icon there deletes just that shot. Clear deletes them all.

## Standby

The standby button disconnects every device, stops scanning, dims the screen and shows the time and date with a
Start brewing button, which reconnects the saved devices. The board keeps its mode across restarts.
The time comes from the board's clock chip, which is set from the internet over Wi-Fi or by hand in Settings.

## Wi-Fi, time and the API

Settings, under Wi-Fi, lists nearby networks; pick one and type its password on the on-screen keyboard. The board
keeps the network and reconnects by itself. Hidden networks are not listed. Once connected it sets its clock from
pool.ntp.org and stores the time in the clock chip, so the clock survives restarts without Wi-Fi. Set your time
zone in Settings as an offset from UTC; daylight saving is not applied. The Wi-Fi password is stored only on the
board.

While connected, the board serves a read-only web page and API on port 80 at the address shown in Settings.
The page lives in `main/web/index.html` and is built into the firmware, so it works without internet access. It answers GET
requests only; nothing in it can change the board. Anyone on the same network can read it.

| Endpoint | Returns |
| --- | --- |
| `/` | A web page with the live readings, the current shot's graph, the devices and the saved shots with their graphs |
| `/api/live` | JSON: mode, shot state and time, pressure, weight and flow on the brew scale, dose, output, ratio, and each device's connection and battery |
| `/api/shots` | JSON: the saved shots, newest first, each with its one-second weight curve and its pressure curve (espresso) or flow curve (pour-over) |
| `/api/shots?format=csv` | CSV: one summary row per saved shot; `format=json` is the default |

Values the board does not know, such as pressure with the Bookoo disconnected, are `null` rather than zero.
Times are given as seconds since 1970 (UTC) and as local ISO 8601 text.

```bash
curl http://<board address>/api/live
```

## Display

Settings holds the screen brightness (10 to 100 percent) and the screen rotation (0, 90, 180 or 270 degrees, applied when you let go of the slider).
Both apply at once and are kept across restarts. Standby dims to 20 percent, or stays at the chosen brightness
when that is lower.

## Auto start

Settings has a pressure offset, from -1.0 to +1.0 bar, added to every Bookoo reading (the tile, graph, history,
API and the auto start and stop thresholds) so the readings match a reference gauge. Readings below 0.1 bar are
left at rest, so a positive offset never starts a shot by itself.
Saved pressures already include the offset, and each espresso shot records the offset it used
(`pressure_offset_bar` in the API and CSV), so the raw reading is the saved value minus the offset. Readings
under 0.1 bar, and values a negative offset clamped at 0, are the exception. Changing the offset never alters
saved shots.

With the Bookoo connected, a shot starts when pressure stays above the start pressure for the hold time,
which also resets and starts the scale timer and optionally tares the scale. It stops when pressure stays
below the stop pressure for the stop time, but never in the first five seconds, so pre-infusion dips do not end it.
The automatic stop pauses the shot like the Stop button. After Finish, pressure has to fall before another shot
can start automatically.
All thresholds are in the settings panel and stored in flash.

## Build and flash

Requires ESP-IDF 5.5.

```bash
. ~/esp/esp-idf-v5.5.7/export.sh
```

```bash
idf.py set-target esp32s3
```

```bash
idf.py -p <port> flash monitor
```

## Host tests

The protocol parsers and the shot logic build and run on the development machine.

```bash
make -C test/host test
```
