#!/usr/bin/env python3
"""The computer side of the media remote.

Reads the playing track from the desktop's media players over MPRIS (the
D-Bus interface that browsers and music apps on Linux announce themselves
on), sends it to the board over Bluetooth, and carries out the commands the
board sends back: play/pause, next, previous and volume.

    python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
    .venv/bin/python media_remote.py
    .venv/bin/python media_remote.py --install    # start at every login

Linux only. Volume uses `wpctl` (PipeWire) when it is installed. The protocol
is described in ../src/link.h, the whole project in ../README.md.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import logging
import re
import shutil
import signal
import subprocess
import sys
import time
import unicodedata
from dataclasses import dataclass
from pathlib import Path

from bleak import BleakClient, BleakScanner
from dbus_fast import BusType, Message, MessageType
from dbus_fast.aio import MessageBus

NAME = "Media Remote"
SERVICE_UUID = "7a1d0001-5c3b-4f0e-9d2a-6b8e4c1f0a55"
RX_UUID = "7a1d0002-5c3b-4f0e-9d2a-6b8e4c1f0a55"
TX_UUID = "7a1d0003-5c3b-4f0e-9d2a-6b8e4c1f0a55"

MPRIS_PREFIX = "org.mpris.MediaPlayer2."
MPRIS_PATH = "/org/mpris/MediaPlayer2"
PLAYER_IFACE = "org.mpris.MediaPlayer2.Player"

POLL_S = 1.0          # how often the players are read
HEARTBEAT_S = 10.0    # an unchanged state is still re-sent this often
SEEK_DRIFT_S = 3      # position off by more than this: someone moved it
TITLE_MAX = 90        # the board's buffers (link.h) are 96 and 64 bytes
ARTIST_MAX = 60
VOLUME_STEP = 5       # percent per '+' or '-'
SCAN_RETRY_S = 5      # wait this long when Bluetooth is off or not ready

UNIT_NAME = "media-remote.service"

log = logging.getLogger("media-remote")

PUNCTUATION = str.maketrans({
    "‘": "'", "’": "'", "“": '"', "”": '"',
    "–": "-", "—": "-", "…": "...", "×": "x",
})


def ascii_text(text: str, limit: int) -> str:
    """The board's font is ASCII: drop accents, mark what is left as '?'."""
    text = unicodedata.normalize("NFKD", text.translate(PUNCTUATION))
    text = "".join(c for c in text if not unicodedata.combining(c))
    text = text.encode("ascii", "replace").decode()
    text = re.sub(r"\?{2,}", "?", text)
    text = " ".join(text.split())
    return text if len(text) <= limit else text[: limit - 3].rstrip() + "..."


@dataclass
class Player:
    bus_name: str
    status: str          # "Playing", "Paused" or "Stopped"
    title: str
    artist: str
    url: str
    position_s: int
    duration_s: int


class Mpris:
    """The session bus's media players."""

    def __init__(self) -> None:
        self.bus: MessageBus | None = None

    async def connect(self) -> None:
        self.bus = await MessageBus().connect()

    async def _call(self, dest: str, path: str, iface: str, member: str,
                    signature: str = "", body: list | None = None) -> list:
        assert self.bus is not None
        reply = await asyncio.wait_for(
            self.bus.call(Message(destination=dest, path=path, interface=iface,
                                  member=member, signature=signature, body=body or [])),
            timeout=1.5)
        if reply is None or reply.message_type == MessageType.ERROR:
            raise RuntimeError(f"{member} on {dest}: {reply.error_name if reply else 'no reply'}")
        return reply.body

    async def players(self) -> list[Player]:
        names = (await self._call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                  "org.freedesktop.DBus", "ListNames"))[0]
        found = []
        for name in sorted(n for n in names if n.startswith(MPRIS_PREFIX)):
            try:
                props = (await self._call(name, MPRIS_PATH, "org.freedesktop.DBus.Properties",
                                          "GetAll", "s", [PLAYER_IFACE]))[0]
            except (RuntimeError, asyncio.TimeoutError) as err:
                log.debug("skipping %s: %s", name, err)
                continue
            meta = {k: v.value for k, v in props["Metadata"].value.items()} if "Metadata" in props else {}
            artist = meta.get("xesam:artist", "")
            if isinstance(artist, list):
                artist = ", ".join(str(a) for a in artist)
            found.append(Player(
                bus_name=name,
                status=str(props["PlaybackStatus"].value) if "PlaybackStatus" in props else "Stopped",
                title=str(meta.get("xesam:title", "")),
                artist=str(artist),
                url=str(meta.get("xesam:url", "")),
                position_s=int((props["Position"].value if "Position" in props else 0) // 1_000_000),
                duration_s=int(meta.get("mpris:length", 0) // 1_000_000),
            ))
        return found

    async def command(self, player: Player, member: str) -> None:
        try:
            await self._call(player.bus_name, MPRIS_PATH, PLAYER_IFACE, member)
        except (RuntimeError, asyncio.TimeoutError) as err:
            log.warning("%s failed: %s", member, err)


def pick(players: list[Player], last: str | None, only: str | None) -> Player | None:
    """The player to show: one that plays, else one that is paused. Among
    several, a SoundCloud tab first, then the one shown last."""
    if only:
        players = [p for p in players if only.lower() in p.bus_name.lower()]
    pool = [p for p in players if p.status == "Playing"] or [p for p in players if p.status == "Paused"]
    if not pool:
        return None
    for p in pool:
        if "soundcloud.com" in p.url:
            return p
    for p in pool:
        if p.bus_name == last:
            return p
    return pool[0]


def get_volume() -> int:
    if not shutil.which("wpctl"):
        return -1
    try:
        out = subprocess.run(["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"],
                             capture_output=True, text=True, timeout=2).stdout
    except (OSError, subprocess.SubprocessError):
        return -1
    match = re.search(r"Volume:\s*([\d.]+)", out)
    return round(float(match.group(1)) * 100) if match else -1


def change_volume(step: int) -> None:
    if not shutil.which("wpctl"):
        log.warning("volume needs wpctl (PipeWire)")
        return
    change = f"{abs(step)}%{'+' if step > 0 else '-'}"
    subprocess.run(["wpctl", "set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", change],
                   check=False, timeout=2)


class Session:
    """One connection to the board."""

    def __init__(self, client: BleakClient, mpris: Mpris, only: str | None) -> None:
        self.client = client
        self.mpris = mpris
        self.only = only
        self.current: Player | None = None
        self.last_name: str | None = None
        self.commands: asyncio.Queue[str] = asyncio.Queue()
        self.sent: dict | None = None
        self.sent_at = 0.0
        self.zero_polls = 0   # polls in a row with a playing track at position 0

    def on_notify(self, _char, data: bytearray) -> None:
        for byte in data:
            self.commands.put_nowait(chr(byte))

    async def run_command(self, command: str) -> None:
        log.info("board: %r", command)
        if command == "+":
            await asyncio.to_thread(change_volume, VOLUME_STEP)
        elif command == "-":
            await asyncio.to_thread(change_volume, -VOLUME_STEP)
        elif self.current is None:
            log.info("no player to control")
        elif command == "P":
            await self.mpris.command(self.current, "PlayPause")
        elif command == "N":
            await self.mpris.command(self.current, "Next")
        elif command == "B":
            await self.mpris.command(self.current, "Previous")

    async def state(self) -> dict:
        self.current = pick(await self.mpris.players(), self.last_name, self.only)
        volume = await asyncio.to_thread(get_volume)
        p = self.current
        if p is None:
            return {"t": "", "a": "", "s": 0, "p": 0, "d": 0, "v": volume}
        self.last_name = p.bus_name
        playing = p.status == "Playing"
        # Some players never report a position. A bar stuck at 0:00 is worse
        # than none: after a few such polls, send no duration.
        self.zero_polls = self.zero_polls + 1 if playing and p.position_s == 0 else 0
        duration = 0 if self.zero_polls > 5 else p.duration_s
        return {"t": ascii_text(p.title, TITLE_MAX), "a": ascii_text(p.artist, ARTIST_MAX),
                "s": 1 if playing else 2, "p": p.position_s, "d": duration, "v": volume}

    def worth_sending(self, state: dict) -> bool:
        if self.sent is None:
            return True
        now = time.monotonic()
        if any(state[k] != self.sent[k] for k in ("t", "a", "s", "d", "v")):
            return True
        # The board advances the position itself while a track plays.
        expected = self.sent["p"] + (int(now - self.sent_at) if self.sent["s"] == 1 else 0)
        if abs(state["p"] - expected) > SEEK_DRIFT_S:
            return True
        return now - self.sent_at >= HEARTBEAT_S

    async def run(self) -> None:
        await self.client.start_notify(TX_UUID, self.on_notify)
        while self.client.is_connected:
            state = await self.state()
            if self.worth_sending(state):
                data = json.dumps(state, separators=(",", ":")).encode()
                await self.client.write_gatt_char(RX_UUID, data, response=True)
                if self.sent is None or any(state[k] != self.sent[k] for k in ("t", "a", "s")):
                    log.info("now: %s", state)
                self.sent, self.sent_at = state, time.monotonic()
            try:
                command = await asyncio.wait_for(self.commands.get(), timeout=POLL_S)
            except asyncio.TimeoutError:
                continue
            await self.run_command(command)
            await asyncio.sleep(0.2)   # give the player a moment, then report at once


async def drop_stale_links() -> None:
    """End a link to the board that an earlier run left open.

    BlueZ keeps a link when the program that made it dies without a
    disconnect (a kill, a crash). The board does not advertise while it is
    connected, so no scan would find it again."""
    bus = await MessageBus(bus_type=BusType.SYSTEM).connect()
    try:
        reply = await asyncio.wait_for(bus.call(Message(
            destination="org.bluez", path="/", interface="org.freedesktop.DBus.ObjectManager",
            member="GetManagedObjects")), timeout=3)
        if reply is None or reply.message_type == MessageType.ERROR:
            return
        for path, interfaces in reply.body[0].items():
            device = interfaces.get("org.bluez.Device1")
            if not device or not ("Connected" in device and device["Connected"].value):
                continue
            name = device["Name"].value if "Name" in device else ""
            uuids = [u.lower() for u in device["UUIDs"].value] if "UUIDs" in device else []
            if name == NAME or SERVICE_UUID in uuids:
                log.info("ending a link that an earlier run left open (%s)", path.rsplit("/", 1)[-1])
                await asyncio.wait_for(bus.call(Message(
                    destination="org.bluez", path=path, interface="org.bluez.Device1",
                    member="Disconnect")), timeout=5)
    finally:
        bus.disconnect()


def unit_path() -> Path:
    return Path.home() / ".config/systemd/user" / UNIT_NAME


def systemd_quote(arg: str) -> str:
    """One argument of an ExecStart= line."""
    arg = arg.replace("\\", "\\\\").replace('"', '\\"').replace("%", "%%").replace("$", "$$")
    return f'"{arg}"'


def unit_text(extra_args: list[str]) -> str:
    # sys.executable, not its resolved path: the venv's python finds the
    # venv's packages, the interpreter it links to does not.
    command = [sys.executable, str(Path(__file__).resolve()), *extra_args]
    return ("[Unit]\n"
            "Description=Media remote helper (Clawdmeter second app)\n"
            "After=bluetooth.target\n"
            "\n"
            "[Service]\n"
            f"ExecStart={' '.join(systemd_quote(a) for a in command)}\n"
            "Restart=always\n"
            "RestartSec=5\n"
            "\n"
            "[Install]\n"
            "WantedBy=default.target\n")


def systemctl(*args: str) -> bool:
    return subprocess.run(["systemctl", "--user", *args], check=False).returncode == 0


def install_service(extra_args: list[str]) -> int:
    """Start the helper at every login, as a systemd user service."""
    path = unit_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(unit_text(extra_args))
    print(f"wrote {path}")
    if not (systemctl("daemon-reload") and systemctl("enable", UNIT_NAME)
            and systemctl("restart", UNIT_NAME)):
        print("systemctl failed, the service does not run", file=sys.stderr)
        return 1
    print(f"the helper runs now and starts at every login (journalctl --user -u {UNIT_NAME})")
    return 0


def uninstall_service() -> int:
    systemctl("disable", "--now", UNIT_NAME)
    unit_path().unlink(missing_ok=True)
    systemctl("daemon-reload")
    print("the helper no longer starts at login")
    return 0


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--player", help="only use players whose name contains this, such as firefox or chromium")
    parser.add_argument("--verbose", action="store_true")
    service = parser.add_mutually_exclusive_group()
    service.add_argument("--install", action="store_true",
                         help="start the helper at every login (systemd user service), with the other options given")
    service.add_argument("--uninstall", action="store_true", help="remove that service")
    return parser.parse_args()


async def main(args: argparse.Namespace) -> None:
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(message)s", datefmt="%H:%M:%S")
    logging.getLogger("bleak").setLevel(logging.WARNING)

    # A stop from systemd (SIGTERM) leaves through BleakClient's exit, which
    # disconnects, so the board advertises again for the next run.
    asyncio.get_running_loop().add_signal_handler(signal.SIGTERM, asyncio.current_task().cancel)

    mpris = Mpris()
    await mpris.connect()

    def is_board(device, adv) -> bool:
        return SERVICE_UUID in [u.lower() for u in adv.service_uuids] or adv.local_name == NAME

    announce = True   # one "looking" line for each search, not one for each scan
    scan_error = None
    while True:
        try:
            if announce:
                log.info("looking for the board (\"%s\")...", NAME)
                await drop_stale_links()
                announce = False
            device = await BleakScanner.find_device_by_filter(is_board, timeout=15.0)
        except Exception as err:   # Bluetooth is off, or not ready yet after a boot
            if str(err) != scan_error:
                scan_error = str(err)
                log.warning("cannot scan, trying again every %d s: %s", SCAN_RETRY_S, err)
            await asyncio.sleep(SCAN_RETRY_S)
            continue
        scan_error = None
        if device is None:
            continue
        try:
            async with BleakClient(device) as client:
                log.info("connected to %s", device.address)
                await Session(client, mpris, args.player).run()
        except Exception as err:   # a dropped link must not end the helper
            log.warning("link lost: %s", err)
        log.info("disconnected")
        announce = True
        await asyncio.sleep(0.5)


if __name__ == "__main__":
    cli = parse_args()
    if cli.uninstall:
        sys.exit(uninstall_service())
    if cli.install:
        passed = (["--player", cli.player] if cli.player else []) + (["--verbose"] if cli.verbose else [])
        sys.exit(install_service(passed))
    try:
        asyncio.run(main(cli))
    except (KeyboardInterrupt, asyncio.CancelledError):
        pass
