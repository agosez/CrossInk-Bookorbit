"""This fork's device features (spec Phase G), driven on the simulator: the Device PIN on a
wake, Search from the BookOrbit Home and the Library's Right button, and the Battery Use
record. None of them talks to the server; the seeded account only supplies the card's usual
setup and the library's books."""

from __future__ import annotations

import hashlib
import os
import struct
import time
from pathlib import Path

from server import FRESH_BOOK, load_seed
from sim import LIBRARY, UI_THEME_BOOKORBIT, SimFs, presses, run_simulator, sd_card

PIN_FILE = "device_pin.bin"
PIN_MAGIC = 0x4E495044  # "DPIN", DevicePinStore.cpp
PIN_ROUNDS = 1000
BATTERY_FILE = "battery_usage.bin"
BATTERY_MAGIC = 0x45535542  # "BUSE", BatteryUsage.cpp
BATTERY_HEADER = struct.Struct("<IBBBBIHH")
EVENT_WAKE, EVENT_SLEEP = 1, 2
SHORT_PWRBTN_LIBRARY = 33  # CrossPointSettings::SHORT_PWRBTN::LIBRARY
PIN_BOOK = FRESH_BOOK["device_pin"]
SEARCH_BOOK = FRESH_BOOK["library_search"]
RUN_TIMEOUT_S = 40


def write_pin(fs: SimFs, pin: str) -> None:
    """A Device PIN as DevicePinStore saves it: a salt and the iterated SHA-256."""
    salt = os.urandom(16)
    digest = hashlib.sha256(salt + pin.encode()).digest()
    for _ in range(PIN_ROUNDS - 1):
        digest = hashlib.sha256(salt + digest).digest()
    (fs.crosspoint / PIN_FILE).write_bytes(struct.pack("<IB", PIN_MAGIC, 1) + salt + digest)


def enter_pin(start_ms: int, pin: str, step_ms: int = 350) -> tuple[list[str], int]:
    """Input steps typing `pin` from all zeros: Up raises a box's digit, Confirm moves on
    (and submits from the last box). Returns the steps and the time after them."""
    steps: list[str] = []
    at = start_ms
    for digit in pin:
        steps += presses(at, "UP", int(digit), step_ms)
        at += int(digit) * step_ms
        steps.append(f"{at}:CONFIRM:120")
        at += step_ms
    return steps, at


def wake_in_book(fs: SimFs, script: str, timeout_s: int = RUN_TIMEOUT_S) -> str:
    _, library = load_seed()
    sim_path = fs.open_book(library[PIN_BOOK], progress=(1, 0, 10))
    fs.set_asleep_in_book(sim_path)
    return run_simulator(fs, script, choice="none", timeout_s=timeout_s, wake_into_reader=True)


def scenario_device_pin_locks_wake() -> None:
    """With a PIN set, a wake shows the PIN prompt instead of the book; the right PIN then
    opens the book the wake was going to."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        write_pin(fs, "2413")
        steps, end = enter_pin(6000, "2413")
        output = wake_in_book(fs, ";".join(steps + [f"{end + 5000}:QUIT"]))
        assert "Device PIN: locked" in output, f"the wake did not lock:\n{output[-3000:]}"
        locked_at = output.index("Device PIN: locked")
        assert "Boot route:" not in output[:locked_at], "the book opened before the PIN was asked"
        assert "Device PIN: unlocked" in output, f"the right PIN did not unlock:\n{output[-3000:]}"
        assert "Boot route: reader" in output, f"the unlock did not open the book:\n{output[-3000:]}"
        assert "Device PIN: wrong" not in output, "the right PIN was refused"


def scenario_device_pin_wrong_tries_wait() -> None:
    """Five wrong PINs in a row start the 30-second wait, during which the prompt takes no
    entry; the book stays closed."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        write_pin(fs, "1111")
        steps: list[str] = []
        at = 6000
        for _ in range(5):
            # 0000: four Confirms.
            for _ in range(4):
                steps.append(f"{at}:CONFIRM:120")
                at += 350
        # During the wait: the right PIN must not get in.
        right, end = enter_pin(at + 1000, "1111")
        output = wake_in_book(fs, ";".join(steps + right + [f"{end + 2000}:QUIT"]))
        assert output.count("Device PIN: wrong") == 5, f"not five wrong tries:\n{output[-3000:]}"
        assert "too many tries, waiting 30 s" in output, f"no wait after five tries:\n{output[-3000:]}"
        assert "Device PIN: unlocked" not in output, "the PIN was taken during the wait"
        assert "Boot route:" not in output, "the book opened while locked"


def scenario_device_pin_unreadable_file_no_lock() -> None:
    """A damaged device_pin.bin never locks the reader out: the wake goes straight on."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        (fs.crosspoint / PIN_FILE).write_bytes(b"not a pin")
        output = wake_in_book(fs, "8000:QUIT")
        assert "Device PIN: locked" not in output, "a damaged PIN file locked the reader"
        assert "Boot route: reader" in output, f"the wake did not reopen the book:\n{output[-3000:]}"


def place_library(fs: SimFs, library: list[dict], indices: list[int]) -> None:
    for index in indices:
        fs.place(LIBRARY / library[index]["file"], f"/books/{Path(library[index]['file']).name}")


def search_word(book: dict) -> str:
    """The last word of the book's title, its number in the generated library."""
    return book["title"].split()[-1].strip(".,:;!?'\"()")


def scenario_library_search_from_home() -> None:
    """The BookOrbit Home's Search button, one Up from the current book, opens the Library
    on its keyboard, and the search covers the whole Library: no book has been opened, so
    Recently Opened alone would list nothing."""
    manifest, library = load_seed()
    book = library[SEARCH_BOOK]
    word = search_word(book)
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        place_library(fs, library, [SEARCH_BOOK, PIN_BOOK, 0])
        output = run_simulator(fs, "4000:UP:120;5000:CONFIRM:120;14000:QUIT", choice="none", timeout_s=RUN_TIMEOUT_S,
                               extra_env={"CROSSINK_SIM_LIBRARY_QUERY": word})
        assert "Library search opened" in output, f"Search on Home did not open the search:\n{output[-3000:]}"
        marker = f'Library search: "{word}" matches='
        assert marker in output, f"the search did not run:\n{output[-3000:]}"
        matches = int(output.split(marker, 1)[1].split()[0])
        assert matches >= 1, f"the search found nothing in the whole Library for {word!r}"


def scenario_library_right_opens_search() -> None:
    """On a button board, Right in the Library opens Search straight away."""
    manifest, library = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(shortPwrBtn=SHORT_PWRBTN_LIBRARY)
        place_library(fs, library, [SEARCH_BOOK])
        output = run_simulator(fs, "5000:POWER:120;8000:RIGHT:120;12000:QUIT", choice="none",
                               timeout_s=RUN_TIMEOUT_S, extra_env={"CROSSINK_SIM_LIBRARY_QUERY": "zzzz"})
        assert "Library search opened" in output, f"Right did not open Search:\n{output[-3000:]}"
        assert 'Library search: "zzzz" matches=0' in output, f"the search did not run:\n{output[-3000:]}"


def battery_header(fs: SimFs) -> tuple | None:
    path = fs.crosspoint / BATTERY_FILE
    if not path.exists():
        return None
    return BATTERY_HEADER.unpack_from(path.read_bytes())


def scenario_battery_use_records_wake_and_sleep() -> None:
    """A wake and a sleep each leave an event in battery_usage.bin; a sleep two hours
    before the wake becomes an asleep interval unless the simulator reports a charger."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.update_settings(shortPwrBtn=1)  # Sleep
        two_hours_ago = int(time.time()) - 2 * 60 * 60
        (fs.crosspoint / BATTERY_FILE).write_bytes(
            BATTERY_HEADER.pack(BATTERY_MAGIC, 1, EVENT_SLEEP, 100, 0, two_hours_ago, 0, 0))
        output = run_simulator(fs, "6000:POWER:120;9000:QUIT", choice="none", timeout_s=RUN_TIMEOUT_S)
        assert "Battery use: wake" in output, f"the boot recorded no wake:\n{output[-3000:]}"
        assert "Battery use: sleep" in output, f"the sleep was not recorded:\n{output[-3000:]}"
        header = battery_header(fs)
        assert header is not None and header[0] == BATTERY_MAGIC, "battery_usage.bin was not written"
        _, version, last_event, _, charging, _, _, count = header
        assert version == 1 and last_event == EVENT_SLEEP, f"the last event is not the sleep: {header}"
        if "(charging)" not in output:
            assert count >= 1, f"the two hours asleep were not counted: {header}"
