# SoundCloud monitor

A media remote for the Waveshare ESP32-C6-Touch-AMOLED-2.16. It shows the track
that plays on your computer and controls it: play and pause, next, previous
and volume. It works with every player that your Linux desktop knows, for
example SoundCloud in a browser tab. The screen takes the look of the service
that plays: SoundCloud, YouTube or Spotify.

The app goes in the second app slot of the board, next to
[Clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter). The board shows
its name as "Media Remote".

![The screen while a track plays](docs/preview.png)

The image comes from the preview build of the screen, not from a photo of the
board.

## Template

This project uses [Clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter)
by Hermann Björgvin as its template. Clawdmeter is a usage monitor for Claude
Code on the same board. The board setup in `src/board.cpp` (the pins and the
start sequence) and the flash layout in `platformio.ini` come from Clawdmeter.
The board must have Clawdmeter in its first app slot, because this app uses
the bootloader and the partition table of Clawdmeter.

## What you need

- The board, with a Clawdmeter firmware that has the `slot` serial command.
- [PlatformIO](https://platformio.org/install/cli), to build the board app.
- A Linux computer with Bluetooth and Python 3, for the helper.
- PipeWire with `wpctl`, for the volume buttons.

To make sure that the firmware has the `slot` command, send `slot` to the
board over serial (115200 baud). The reply looks like this:

```json
{"slot":"app0","other":"app1","other_offset":"0x650000","other_size":6553600,"other_app":true}
```

When the other slot holds an app, `other_app` is `true`. `"other":null` means
that the board has one slot and cannot hold this app.

## Parts

| Part | Location | Function |
| --- | --- | --- |
| Board app | `src/` | Shows the track and sends your commands. |
| Helper | `helper/media_remote.py` | Runs on the computer. Reads the track and does the commands. |
| Browser extension | `extension/` | Runs in a Chromium browser. Tells the helper which site makes sound. |

SoundCloud gives no interface to control playback from another device. Thus
the helper uses MPRIS (the Linux desktop interface for media players), and
the board talks only to the helper, over Bluetooth LE. The helper needs
Linux. The board needs no Wi-Fi and no pairing.

## How the two apps share the board

The flash of the board is divided into partitions (fixed regions). Two of them
are app slots, `app0` and `app1`. Each slot is 6.4 MB on this board.
Clawdmeter is in `app0` and does not use `app1`. The media remote goes in
`app1`, which starts at offset `0x650000`.

A small record in flash, `otadata`, tells the bootloader which slot to start.
A switch writes the other slot to that record and restarts the board. Before
the write, the firmware reads the full app image in the other slot. If the
image is missing or damaged, the firmware refuses the switch and changes
nothing.

The media remote uses the bootloader and the partition table that the
Clawdmeter flash wrote. It does not change the pairing or the device
configuration that Clawdmeter keeps in flash.

## Install the board app from a release

If you do not want to build the app, use the image from the
[releases page](https://github.com/wahidnory/soundcloud-monitor/releases).

1. If the board does not have Clawdmeter, flash Clawdmeter first.
2. Download `soundcloud-monitor-<version>-esp32c6-app1.bin`.
3. Install esptool 5 or later (the flash tool of the chip maker):

   ```bash
   python3 -m pip install esptool
   ```

4. Connect the board over USB.
5. Write the image to `app1`:

   ```bash
   python3 -m esptool --chip esp32c6 write-flash 0x650000 soundcloud-monitor-<version>-esp32c6-app1.bin
   ```

Do not use another offset. The offset `0x650000` is the start of `app1`.
`SHA256SUMS` in the release has the checksum of the image.

## Build and install the board app

Run the commands from this folder.

1. If the board does not have Clawdmeter, flash Clawdmeter first.
2. Connect the board over USB.
3. Write the app to `app1`:

   ```bash
   pio run -t upload
   ```

4. In Clawdmeter, swipe left or right across the screen.

The upload writes the app image to `0x650000` and nothing else. Do not write
this app with another upload command. A normal upload also writes the
bootloader, the partition table and `app0`, and it replaces Clawdmeter.

## Go to the media remote

| Method | Steps |
| --- | --- |
| Touch | In Clawdmeter, swipe left or right across the screen. The swipe must be quick and must cover a third of the screen width. |
| Buttons | Hold the PWR button (the middle button) for 2 seconds. While you hold PWR, press the right button. |
| Serial | Send `slot switch`. `{"slot_switch":false}` means that the firmware refused the switch. |

The board restarts into the media remote. If `app1` holds no valid app, the
board stays in Clawdmeter.

## Start the helper

```bash
cd helper
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python media_remote.py
```

The helper finds the board by its Bluetooth service and connects. When the
link drops, the helper searches again. Then play a track in the browser.

| Option | Function |
| --- | --- |
| `--player NAME` | Use only players whose name contains `NAME`, for example `firefox` or `chromium`. |
| `--verbose` | Show more messages. |
| `--install` | Start the helper at every login. |
| `--uninstall` | Remove the helper from the login. |

## Start the helper at every login

The board connects only while the helper runs. After a restart of the
computer, the helper does not run until you start it. To let the computer
start it, install the helper as a systemd user service (a program that
systemd starts at login):

```bash
.venv/bin/python media_remote.py --install
```

The command writes `~/.config/systemd/user/media-remote.service`, enables it
and starts it. The service uses the `--player` and `--verbose` options that
you give with `--install`. If the helper stops, systemd starts it again after
5 seconds. If you move this folder, run the command again.

| Task | Command |
| --- | --- |
| Read the messages | `journalctl --user -u media-remote.service` |
| Stop the helper until the next login | `systemctl --user stop media-remote.service` |
| Remove the service | `.venv/bin/python media_remote.py --uninstall` |

If Bluetooth is off, the helper waits and tries again every 5 seconds. If an
earlier run of the helper ended without a disconnect, the helper ends that
connection first. The board does not advertise while it is connected, thus a
search does not find it.

If more than one player is active, the helper prefers a player that plays. If
more than one player plays, the helper shows the player that started last.
For example, if you start a YouTube video while the Spotify app plays, the
board shows the video.

## Looks

The screen has a look for each of three services. The name of the service is
above the title. When a track starts on another service, the screen changes
to the look of that service.

| Service | Look |
| --- | --- |
| SoundCloud | Orange. The text is in the center. The idle screen shows a waveform. |
| YouTube | Red. The text starts at the left edge. The progress bar has a knob, and the elapsed time and the length are together at the left. The idle screen shows a tile with a play symbol. |
| Spotify | Green, with a white progress bar. The text starts at the left edge. The idle screen shows an equalizer. |
| Other players | The SoundCloud look, without a name above the title. |

![The SoundCloud look, the YouTube look and the Spotify look](docs/looks.png)

![The idle screen of each look](docs/looks-idle.png)

The images come from the preview build of the screen.

The helper finds the service in one of three ways:

| Player | Method |
| --- | --- |
| The Spotify app | The name of the player. |
| Firefox | The address of the page. Firefox gives the address to the desktop. |
| Chrome, Brave, Edge and other Chromium browsers | The browser extension in `extension/`. These browsers give the title and the artist to the desktop, but not the address. |

Without the extension, a track in a Chromium browser gets the look for other
players.

### Install the browser extension

1. In the browser, open `chrome://extensions`. In Brave, open
   `brave://extensions`.
2. Set **Developer mode** to on.
3. Click **Load unpacked**.
4. Select the `extension` folder of this project.

The extension needs no configuration. Each time a tab starts to make sound,
the extension sends the host name of that tab to the helper, for example
`www.youtube.com`. The host name goes to port 47616 of your own computer and
does not leave the computer. The browser shows that the extension can read
your browsing history, because the extension reads the addresses of the tabs.
The extension does not run in private windows, unless you allow that in the
browser.

If you move the `extension` folder, load the extension again.

## Controls

| Control | Function |
| --- | --- |
| Buttons on the screen | Volume down, previous, play or pause, next, volume up. |
| **Clawdmeter** on the screen | Go back to Clawdmeter. |
| Swipe left or right | Go back to Clawdmeter. |
| Left button | Previous track. |
| Right button | Next track. Hold for 2 seconds to go back to Clawdmeter. |
| PWR button | Play or pause. |
| Serial `slot switch` | Go back to Clawdmeter. |

## Idle screen

After 30 seconds without a touch, a button press or a new track, the screen
becomes dim and shows the idle screen. The idle screen has no buttons:

![The idle screen while a track plays](docs/idle.png)

The image comes from the preview build of the screen.

| Part | Function |
| --- | --- |
| Picture | The picture of the look: a waveform, a tile with a play symbol, or an equalizer. The bars move while a track plays. When no track plays, the bars become small and the tile becomes gray. |
| Name of the service | SoundCloud, YouTube or Spotify. Other players show no name. |
| Title and artist | The track. |
| Progress bar | The position in the track, with the elapsed time and the length. |

The idle screen moves slowly up and down. The tile also moves from side to
side. Thus no pixel of the AMOLED display stays on for hours.

A touch, a button press or a new track brings back the controls. The touch
that ends the idle screen does not send a command. A swipe left or right goes
back to Clawdmeter from the idle screen too.

## Battery

The top right corner of the screen shows the battery of the board, next to
the Bluetooth state.

| Screen | Meaning |
| --- | --- |
| Battery symbol and a percentage | The battery level. The symbol has five fill levels. |
| Bolt and a percentage | The battery charges. |
| Red symbol and percentage | The level is 15 % or less and the battery does not charge. |
| Nothing | No battery is connected. |

The board reads the level every 2 seconds from its power chip (AXP2101). The
serial command `battery` (115200 baud) gives the same data:

```json
{"battery":93,"charging":true,"usb":true}
```

When no battery is connected, `battery` is -1. When power comes in over USB,
`usb` is `true`.

## Make a release

A tag that starts with `v` starts the workflow in
`.github/workflows/build.yml`. The workflow builds the app and publishes a
release with the image.

1. Add a section `## <tag>` for the new version to `CHANGELOG.md`. The
   workflow uses that section as the release text.
2. Commit and push.
3. Make the tag and push it:

   ```bash
   git tag v0.4.0
   git push origin v0.4.0
   ```

## Look at the screen without a board

The `preview` env builds the screen for the computer and writes some states
of it as 480×480 image files (PPM format):

```bash
pio run -e preview
.pio/build/preview/program /tmp
```

## Updates and recovery

A Clawdmeter update writes the bootloader, the partition table, `otadata` and
`app0`. It does not write `app1`, so the media remote stays in place. The
update also sets `otadata` back to `app0`, so the board starts Clawdmeter
after an update.

If the media remote has a fault and you cannot go back, flash Clawdmeter again
over USB. If the board does not show a serial port, hold BOOT and then connect
USB. This starts the download mode of the chip, which no app can block.

If you erase the full flash, you remove both apps, the pairing and the device
configuration of Clawdmeter.

## Limits

- The font of the board has ASCII characters only. The helper removes accents
  and shows other characters as `?`.
- The volume buttons change the system volume with `wpctl` (PipeWire).
- Next and previous need a player that supports them. SoundCloud does.
- Some players do not report a position. The app then hides the progress bar.
- The project has one env, for the C6 board. The S3 board needs other pins in
  `src/board.cpp` and the offset `0x340000`.

## Protocol

The helper writes one JSON object for each update. The board sends one byte
for each command. `src/link.h` has the service UUIDs.

| Key | Meaning |
| --- | --- |
| `t` | Title |
| `a` | Artist |
| `s` | State: 0 nothing, 1 playing, 2 paused |
| `p` | Position in seconds |
| `d` | Duration in seconds (0 = unknown) |
| `v` | System volume in percent (-1 = unknown) |
| `src` | Service: `sc` SoundCloud, `yt` YouTube, `sp` Spotify. Empty or absent: another player. |

| Byte | Command |
| --- | --- |
| `P` | Play or pause |
| `N` | Next |
| `B` | Previous |
| `+` | Volume up |
| `-` | Volume down |

The app uses a Bluetooth address of its own, a static random address made
from the address of the chip. Thus the computer sees the media remote and
Clawdmeter as two devices, and the Clawdmeter pairing stays as it is.
