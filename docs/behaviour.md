# Behaviour guide

How the board behaves, screen by screen. For setup, see the [README](../README.md).

- [Main screen](#main-screen)
- [A shot from start to finish](#a-shot-from-start-to-finish)
- [Ready and automatic stop](#ready-and-automatic-stop)
- [Pressure offset](#pressure-offset)
- [Brew setup](#brew-setup)
- [Devices](#devices)
- [Shot history](#shot-history)
- [Standby](#standby)
- [Wi-Fi and time](#wi-fi-and-time)
- [Display](#display)
- [API conventions](#api-conventions)

## Main screen

<img src="images/splash.png" width="320" alt="Start-up screen with the BrewBar name">

A start-up screen shows for about two seconds after power-on; tap to skip it.

The top bar, left to right:

| Button | Action |
| --- | --- |
| Bluetooth | Opens the devices. Shows how many are connected, such as 2/3: green when all are, amber while searching |
| List | Opens the shot history |
| Moon | Goes to standby |
| Circular arrows | Clears the dose, output, graph and timer |
| Gear | Opens the settings |

The ratio is output divided by dose. In ratio mode the pressure tile and line are hidden.

The graph covers 90 seconds. Pressure or flow is orange, on a 0 to 12 scale. Weight is teal, on a scale that starts
at 60 g and grows.

The bottom row holds five buttons:

- **Mode** (Esp, Filter or Ratio) opens the [brew setup](#brew-setup).
- **Scale** (Arc or B3L) switches to the next connected scale. It is teal when the scale is connected. With no
  scale connected, it opens the devices.
- **Dose** saves the weight on the Timemore, or on the brew scale when the Timemore is not connected.
- **Tare** zeroes the brew scale.
- **Ready** waits for the shot to begin. It reads Start when there is nothing to wait for, and then begins at once.
  It is disabled until something can be recorded: the chosen scale or, for espresso, the Bookoo.

## A shot from start to finish

1. **Ready.** The graph clears and the bottom row becomes a single Cancel button. The top bar is disabled until
   the shot is finished or cancelled.
2. **Brewing.** The shot starts and the row becomes a single Stop button.
3. **Paused.** Stopping, by hand or automatically, freezes the output and offers Continue and Finish. Nothing
   starts or stops by itself, so a lever machine's chamber can be cleared.
4. **Continue** resumes the same shot. Its time counts from the original start, including the pause.
5. **Finish** saves the shot. Its time ends at the last stop. Nothing starts again until you tap Ready.

A shot left paused is not saved until you tap Finish.

Taps within 0.4 seconds of the bottom row changing are ignored, so a double tap does not press the next button.

An espresso shot recorded without the scale is saved with its output and ratio unknown.

## Ready and automatic stop

Nothing starts by itself until you tap Ready. What it waits for depends on the mode:

- **Espresso, with the Bookoo:** pressure stays above the start pressure for the hold time. If pressure is already
  up, the shot starts straight away. The scale is tared as the shot starts.
- **Filter and ratio:** 2 g or more lands on the scale and stays there. The scale is tared when you tap Ready, so put
  the cup or brewer on first. Lifting it and putting it back does not start the shot, but adding something does.
  If the scale disconnects, Ready is cancelled.
- **Espresso without the Bookoo:** there is nothing to wait for, so the button reads Start.

Two settings change this: with "Ready waits for pressure or a pour" off, the button always reads Start; with "Tare
scale for each shot" off, a pour is measured from the weight already on the scale.

Espresso also stops by itself, if the Bookoo is connected, when pressure stays below the stop pressure for the stop
time. The first five seconds are ignored, so a dip during pre-infusion does not end the shot. After Continue, it waits
for pressure to build again. Stop filter and ratio brews by hand.

## Pressure offset

If the Bookoo reads differently from your machine's gauge, set an offset from -1.0 to +1.0 bar in Settings. It is
added to every reading, including those used for automatic start and stop.

Saved pressures include the offset, and each espresso shot records the offset it used. Subtract it to get the
original reading. Two cases cannot be reversed this way: readings below 0.1 bar are left unchanged, so an offset
never starts a shot, and a negative offset never takes a value below zero.

Changing the offset does not alter saved shots.

## Brew setup

<img src="images/setup.png" width="320" alt="Brew setup with mode, scale and dose">

Changes apply at once.

- **Mode.** Espresso shows pressure. Filter shows flow instead: the weight gained over the last second. Ratio shows
  weight and ratio only.
- **Scale.** Pick from those connected.
- **Dose.** Step by 0.1 g, or hold to go faster. Tap the number to type it. Use scale does the same as the Dose button.

The mode and scale are kept across restarts and never change by themselves.

## Devices

<img src="images/devices.png" width="320" alt="Devices with connection state and battery">

Opening this screen scans for 15 seconds; Scan runs it again. Devices not seen recently are greyed out. Once
connected, a device reconnects whenever it is switched on. The bin icon forgets it.

The Timemore Basic 3 Link pairs with one device at a time. Remove it from your phone before connecting it here.
To give it back, forget it on the board while it is connected, which also tells the scale to drop the pairing.

## Shot history

The last five shots of at least five seconds are kept, and a sixth replaces the oldest. Each has its start time,
mode, duration, dose, output, ratio, peak, pressure offset, and a curve of one point per second for up to 90 seconds.

A dose entered after Finish still reaches that shot until you tap Ready or
reset. Delete one shot with the bin
icon in its details, or all of them with Clear.

## Standby

<img src="images/standby.png" width="320" alt="Standby clock with Esp, Filter and Ratio buttons">

Standby disconnects the devices, stops scanning, dims the screen and shows the time. Esp, Filter and Ratio
reconnect the saved devices and open the main screen in that mode. The board stays in standby across restarts.

## Wi-Fi and time

Choose a network in Settings and type its password. The board stores it and reconnects by itself. Hidden networks
are not listed.

Once connected, the board sets its clock from pool.ntp.org and keeps the time across restarts. Without Wi-Fi, set
it by hand in Settings. The time zone is an offset from UTC; daylight saving is not applied.

## Display

Settings has the brightness (10 to 100 percent) and the rotation in quarter turns. Standby uses 20 percent, or your
brightness if that is lower.

## API conventions

The endpoints are listed in the [README](../README.md#web-page-and-api).

- An unknown value, such as pressure with the Bookoo disconnected, is `null` in JSON and empty in CSV.
- JSON times come as seconds since 1970 (UTC) and as local ISO 8601 text. CSV has the local time only.
- Shots are listed newest first. Espresso shots carry `pressure_bar` and `pressure_offset_bar`; filter shots
  carry `flow_g_s`; ratio shots carry weight only.
- `mode` is `espresso`, `filter` or `ratio`. The shot `state` is `idle`, `ready`, `running`, `paused` or `done`.
- `format` accepts `json` (the default) or `csv`. Anything else returns status 400.

```bash
curl http://<board address>/api/live
```
