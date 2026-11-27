# RyanMercerOS — custom firmware for the reTerminal Sticky

Apps: **Timer & Stopwatch · Alarms & Reminders · Morse Trainer · Logbook · To-Do · Audio Recorder · Stories · Reader · Climate · Settings · Power off** (WiFi time sync, time zones, browser access), plus a **sleep screen**.

The sketch folder and build files are still called `StickyOS`; only the name on screen changed.

## Folder layout

| Path | What it is |
|---|---|
| `StickyOS/` | Arduino sketch (open `StickyOS.ino`) |
| `sdcard/sticky/` | Optional: copy this to the microSD card root (the firmware also writes the stories there itself) |
| `tools/build_stories.py` | Checks every `.cyoa` story and re-embeds them into the firmware |
| `tools/patch_seeed_gfx2.py` | Makes the Seeed_GFX2 library build with ESP32 core 4.x |
| `tools/build.ps1` | One command to build, and optionally flash |

## Building and flashing

You need:
1. **[arduino-cli](https://arduino.github.io/arduino-cli/)**, or the Arduino IDE 2.x.
2. **The ESP32 board package** by Espressif, version 4.0.0. Add `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json` as a board-manager URL, then install `esp32:esp32`.
3. **The [Seeed_GFX2](https://github.com/Seeed-Studio/Seeed_GFX2) library**, placed in your Arduino `libraries` folder.
4. **Python 3**, for the two helper scripts.

Plug the Sticky in over USB-C. Find its COM port:

```powershell
.\tools\build.ps1 -List
```

Build and flash it, swapping in your COM port:

```powershell
.\tools\build.ps1 -Port COM5
```

`build.ps1` uses `arduino-cli` from your PATH and its default config. Point it elsewhere with `-Cli`, `-Config` and `-Library`, or with the environment variables `ARDUINO_CLI`, `ARDUINO_CONFIG` and `SEEED_GFX2_DIR`. For example:

```powershell
.\tools\build.ps1 -Port COM5 -Cli E:\Tools\ArduinoCLI\arduino-cli.exe -Config E:\Arduino15\arduino-cli.yaml
```

Build settings: board **XIAO_ESP32S3**, **PSRAM = OPI**, partition scheme **default_8MB** (3 MB app).

**ESP32 core 4.0.0:** Seeed_GFX2 doesn't build with core 4.0.0 out of the box. Nine type errors in its QSPI and RGB bus files stop it, and the Sticky uses neither bus. `tools/patch_seeed_gfx2.py` fixes them, and `build.ps1` runs it every time. That covers you if the library gets updated or reinstalled.

**Arduino IDE instead:** install the same core and library, run the patch script once, and choose the settings above in the Tools menu.

Use a **FAT32** microSD card. On first boot the firmware creates `/sticky/` and copies the fifteen stories onto it.

## Controls

The firmware works with the three buttons alone:

- **UP / DOWN**: move (hold to repeat)
- **OK**: select
- **Hold OK**: go back
- **Exception:** in Morse keying screens, **OK is the telegraph key**, **UP** replays, **DOWN** reveals or skips, and **hold UP** exits.

**Touch:** tap list rows, keyboard keys and story choices. Tap the black header bar to go back. The Sticky uses a Goodix GT911 touch chip at I2C address 0x14. Two details took some finding:
- **Reset sequence:** the chip only starts its firmware with Seeed's exact reset timing, including a 60 ms low pulse on its interrupt pin. Without it the chip answers on the bus but never reports touches.
- **Axes:** the chip reports in portrait, rotated 180° from the panel, so the firmware swaps and mirrors both axes. This was measured on the device.

If the chip ever comes up without a configuration, the firmware writes the 186-byte config from Seeed's factory firmware (`StickyOS/gt911_config.h`). *Settings → Touch* has a test screen.

**Auto-flip:** turn the Sticky upside down and the screen flips 180° within about a second. Touch follows. The current screen is redrawn in place, so you don't lose your spot. It uses the built-in accelerometer: in landscape, gravity on −X means right way up, which was measured on the device. Note that Seeed's board config starts the panel at rotation 2 but `display.getRotation()` reports 0, so the firmware reads the panel's own rotation at boot. Lying flat or held sideways, it keeps its current orientation. It won't flip during a recording, because the screen and the SD card share a bus.

**Auto-sleep:** after the idle time set in Settings (default 10 min) the device goes into light sleep. The e-ink keeps the last screen showing. Press any button to carry on exactly where you were; the wake-up press itself does nothing. Sleep never kicks in while a timer, stopwatch or recording is running.

## Apps

### Timer & Stopwatch
- **Stopwatch:** OK starts and stops, DOWN takes a lap (or resets when stopped), UP saves the laps to `/sticky/laps.txt`. Lap times come from the button interrupt, so a slow screen refresh doesn't make them less accurate.
- **Multi-stage presets:** Pomodoro, HIIT, tea, egg and others are included. During a run, OK pauses, DOWN skips the stage, UP adds 1 minute, and hold OK stops. In the last 3 seconds of each stage the buzzer ticks. Each stage end gets a triple beep, and the finish gets an alarm that repeats until you press a button (60 s at most).
- **Make presets** on the device (*+ New preset*) or by editing `/sticky/timers.txt`:
  `HIIT 40/20 | Work:40s, Rest:20s | 8`

### Morse Trainer
- **Learn:** shows each character in Koch order with a big glyph and its dots and dashes, and plays it.
- **Copy practice:** the buzzer plays a character, a 5-character group, a callsign or a word, and you answer by **keying it on the OK button** (or by tapping the screen). The decoder adapts to your speed. Characters you miss come up more often. Per-character stats are saved to `/sticky/morse_stats.txt`.
- **Callsigns:** random, realistic calls from about 80 prefixes worldwide, sometimes with /P or /M.
- **Send practice:** the screen shows a word or callsign; you key it and the device checks it.
- **Free keying decoder:** key anything and watch it decode, with an estimate of your speed in wpm.
- **Settings:** character speed, Farnsworth spacing, tone pitch, Koch level, and **screen flash**. E-ink needs about 0.3 s per flash, so flash mode slows the timing down to match. The buzzer sounds either way.

### Logbook
Timestamped notes, typed on an on-screen keyboard. UP/DOWN move along a row, hold UP/DOWN changes row, OK types, and hold OK saves. Each note is one line in `/sticky/logbook.txt`. You can read, edit and delete notes on the device.

### To-Do
OK ticks or unticks a task. There is also edit, reorder, delete and "clear completed". The tasks are stored in `/sticky/todo.txt` as `[ ] task` / `[x] task`, so you can edit the list on a computer too. **Reminders:** *Edit / move / delete… → pick a task → Remind me…* sets a one-off alarm, for example in 15 min, in 1 h, tonight, tomorrow morning, or a day and time you pick.

### Alarms & Reminders
- **Repeats:** once, daily, weekdays, weekends, or any days you pick.
- **When it rings:** a full-screen alarm shows. OK or a tap stops it; UP or DOWN snoozes it for 9 minutes.
- **Always on:** alarms ring from any screen, while a timer is running, and from the sleep screen.
- **Storage:** alarms are saved in `/sticky/alarms.txt`.
- **Needs the clock set:** set it with WiFi or by hand.

### Reader
Reads `.txt` books from `/sticky/books/`. Upload them with browser access, or copy them onto the card.
- **Turning pages:** DOWN, OK or a tap on the right two-thirds goes forward. UP or a tap on the left third goes back.
- **Hold OK** for a menu with text size (small, medium, large) and jump to a percentage.
- **Your place** is saved per book in `/sticky/books/positions.txt`.
- **Line breaks:** single line breaks inside paragraphs are joined, as in Project Gutenberg files.
- **Characters:** curly quotes and dashes are turned into plain characters, because the fonts are ASCII only.

### Climate
Shows the temperature and humidity from the built-in SHT40 sensor, the 24 h or 48 h range, and line graphs. UP or DOWN switches between 24 h and 48 h.
- **Logging:** a reading is logged every 10 minutes to `/sticky/climate.csv`, even while asleep, so it can be opened in a spreadsheet.
- **Accuracy:** readings taken while the device is awake and busy (WiFi, lots of refreshing) can run a degree or two warm from its own heat. The overnight readings from sleep are the most accurate.

### Sleep screen
When the device auto-sleeps, or you pick *Sleep now*, it shows a large clock and date, temperature, humidity, battery, your next alarm and next to-do item.
- **Updates:** once a minute, using almost no power.
- **Waking:** any button or a tap brings back exactly the screen you were on.
- **Turning it off:** *Settings → Sleep screen*.

### Power off
*Power off*, at the bottom of the main menu, leaves a "Powered off" screen on the display and puts the ESP32 into deep sleep, which draws a few microamps. Any button press starts it again. Alarms and the climate log stop while it is off.
- **Why not a real cut-off:** releasing the power latch (GPIO 45/46) does cut the battery, but then none of the three buttons can switch the board back on. Only plugging in USB and resetting it recovers it, so the firmware keeps the latch held.

### WiFi, time zone and time sync
*Settings → WiFi network → Scan and choose a network*, then type the password on the on-screen keyboard.
- **Clock:** after that it sets itself from the internet at boot and once a day. WiFi is switched off in between to save battery.
- **Password storage:** the password is stored in the ESP32's internal flash, not on the SD card.
- **Time zone:** pick it in *Settings → Time zone*. The hardware clock keeps UTC, and the screen shows local time, including daylight saving.

### Browser access
*Settings → Browser access* connects to WiFi and shows an address (`http://<ip>/` or `http://sticky.local/`) and a 6-digit PIN.
- **What you can do:** open the address on a computer or phone on the same network, enter the PIN, then browse `/sticky`. You can edit text files (logbook, to-do, timers, alarms, stories), upload books and stories, download recordings and the climate log, and delete files.
- **Limits:** a new PIN is made each session, and only `/sticky` is reachable. The Sticky's screen doesn't update until you stop, by holding OK or tapping the header.

### Audio Recorder
Records from the built-in PDM microphone to 16-bit mono WAV files at `/sticky/rec/REC_0001.wav`. A background task buffers 10 s of audio in PSRAM, so a slow SD write doesn't drop samples. Gain (x1–x32) and sample rate (8 to 44.1 kHz) are adjustable. After each recording the device reports the peak level, so you can tune the gain. **Playback:** the Sticky only has a buzzer, no speaker, so play the files on a computer or phone.

### Stories
Fifteen original choose-your-own-adventure stories run on the device from the SD card:

| File | Title | Nodes | Endings |
|---|---|---|---|
| `space_opera.cyoa` | The Lantern of Ise | 36 | 7 |
| `fantasy.cyoa` | The Moth Who Ate Names | 39 | 9 |
| `steampunk.cyoa` | The Severance of Quillhaven | 40 | 9 |
| `vampire.cyoa` | The Portrait at Greyvale | 34 | 6 |
| `detective.cyoa` | Snowbound on the Northern Comet | 33 | 8 |
| `pirates.cyoa` | The Ember Crown of Lantern Isle | 41 | 10 |
| `western.cyoa` | Sundown at Bitterroot Flats | 39 | 9 |
| `cyberpunk.cyoa` | Neon Cradle | 42 | 9 |
| `spy.cyoa` | The Heron of Prague | 36 | 9 |
| `lighthouse.cyoa` | The Keeper of Corran Head | 36 | 9 |
| `wasteland.cyoa` | The Road to Greenhold | 40 | 11 |
| `deepsea.cyoa` | The Hadal Light | 39 | 9 |
| `tomb.cyoa` | The Sunstone of Queen Ashaya | 35 | 10 |
| `samurai.cyoa` | The Ronin of Hinoura | 38 | 10 |
| `timetravel.cyoa` | The Skiff Out of Time | 39 | 8 |

Earlier choices set flags that open or close later options. In the detective story, for example, which accusations you can make depends on the clues you found. Your place is saved after every choice to `/sticky/stories/saves/`, and the game counts the endings you have found.

**Writing your own:** drop any `.cyoa` file into `/sticky/stories/` and it shows up in the library. The format is in `sdcard/sticky/stories/FORMAT.txt`. Run `python tools/build_stories.py` to check a story for dead ends and unreachable nodes, and to embed it in the firmware.

## SD card files (`/sticky/`)

```
settings.txt     timers.txt     laps.txt      morse_stats.txt   alarms.txt   climate.csv
logbook.txt      todo.txt       rec/*.wav     stories/*.cyoa    stories/saves/*.sav
books/*.txt      books/positions.txt
```

## Restoring Seeed's stock firmware

**Easiest:** use Seeed's web flasher at https://www.seeedstudio.com/sticky/playground/official-firmware/ (Chrome or Edge). Choose **"Erase flash + flash"** when coming back from custom firmware.

**With esptool:** download the factory image from Seeed's releases:
- **File:** https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky/releases/download/firmware-official-v1.2.0/reterminal_sticky_1_2_0.bin
- **SHA-256:** `5cd55031ddee26cf32ed9e01dd89ed8d820bdbfe752d0140b136177fab26a2a2`

Erase the flash, swapping in your COM port:

```powershell
esptool --chip esp32s3 -p COM5 erase-flash
```

Write the stock image:

```powershell
esptool --chip esp32s3 -p COM5 -b 460800 write-flash --flash-mode dio --flash-size 32MB --flash-freq 80m 0x0 reterminal_sticky_1_2_0.bin
```

`esptool` comes with the ESP32 board package, under `packages/esp32/tools/esptool_py`, or you can get it with `pip install esptool`. To go back to this firmware afterwards, run `.\tools\build.ps1 -Port COM5` again.

## Debug log

The USB-serial chip is wired to UART1 (GPIO43/44), so the log goes there at 115200 baud. Each boot reports the display chip, PSRAM, SD card, clock, battery, touch chip and accelerometer.

## Known limits
- **WiFi:** 2.4 GHz networks only, which is all the ESP32-S3 supports.
- **Alarms:** the device must be on (awake or asleep) for them to ring; they can't ring if the battery runs flat.
- **Browser access:** it has no HTTPS. The PIN keeps casual visitors on your network out, but it's meant for a home network.
- There's no live screen update during a recording. The SD card and the display share one SPI bus, and refreshing could cause gaps in the audio.
- E-ink partial refreshes leave faint ghosting. The firmware does a full refresh every 40 partial updates, or about every 150 s while a timer is running. You can also run *Settings → Clean screen* by hand.

## License

Public domain under **The Unlicense** (see `LICENSE`; the one exception is described in `NOTICE`): copy it, remix it, expand it, sell it, with no permission or credit needed.

The one exception is `StickyOS/gt911_config.h`, a 186-byte touch-controller table copied from Seeed Studio's factory firmware, which remains Seeed's.

The fifteen stories in `sdcard/sticky/stories/` are original and covered by the same dedication.
