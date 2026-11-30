"""This fork's reading features (spec Phase B), driven through the reader on the simulator:
the "Previously..." recap card after time away, Peek Page and its shortcut, and Sleep at
Chapter End. None of them talks to the server; the seeded account only supplies the card's
usual setup and the library's books."""

from __future__ import annotations

import struct
import time

from formats import read_progress_bin
from server import FRESH_BOOK, load_seed
from sim import SimFs, presses, run_simulator, sd_card

SHORT_PWRBTN_PEEK_PAGE = 42  # CrossPointSettings::SHORT_PWRBTN::PEEK_PAGE
PEEK_MAGIC = 0x4B454550  # "PEEK", PeekPage.cpp
PEEK_FILE = "peek_page.bin"
RECAP_SEEN_FILE = "recap_seen.bin"
DAY_S = 24 * 60 * 60
# These runs never sync, but a book of their own keeps their per-book state apart from
# every other scenario's.
READING_BOOK = FRESH_BOOK["reading"]
RUN_TIMEOUT_S = 40
# Rows above Sleep at Chapter End on the More tab, for a book with no dictionary: Select
# Chapter, Go to %, Auto Page Turn. The X4 Classic's menus move between rows with the side
# buttons, Left and Right, and between tabs with Up and Down.
SLEEP_ROW = 3


def reader_run(fs: SimFs, script: str, timeout_s: int = RUN_TIMEOUT_S) -> str:
    """Wakes straight into the open book and plays `script`, which ends with a QUIT."""
    return run_simulator(fs, script, choice="none", timeout_s=timeout_s, wake_into_reader=True)


def open_asleep(fs: SimFs, book: dict, spine: int, page: int) -> str:
    sim_path = fs.open_book(book, progress=(spine, page, 10))
    fs.set_asleep_in_book(sim_path)
    return sim_path


def write_peek_pin(fs: SimFs, book_hash: str, spine: int, progress: float = 0.0) -> None:
    state_dir = fs.state_dir(book_hash)
    state_dir.mkdir(parents=True, exist_ok=True)
    (state_dir / PEEK_FILE).write_bytes(struct.pack("<IHHf", PEEK_MAGIC, spine, 0xFFFF, progress))


def scenario_recap_after_time_away() -> None:
    """Reopening a book five days after its last save shows the "Previously..." card with the
    time away, once: the card records the save it was shown for, and any button closes it."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    saved_at = int(time.time()) - 5 * DAY_S
    with sd_card(manifest) as fs:
        open_asleep(fs, book, 3, 1)
        fs.write_save_time(book["hash"], saved_at)

        output = reader_run(fs, "9000:CONFIRM:120;12000:QUIT")
        assert "Recap due" in output, f"no recap was due:\n{output[-3000:]}"
        assert "Recap card: away=known days=5" in output, f"the card did not say five days away:\n{output[-3000:]}"
        assert "Recap card dismissed" in output, "a button did not close the card"
        seen = (fs.state_dir(book["hash"]) / RECAP_SEEN_FILE).read_bytes()
        assert struct.unpack("<q", seen)[0] == saved_at, f"the card did not record the save it showed: {seen!r}"

        # The same save again, as after a wake with no page turned: no second card.
        open_asleep(fs, book, 3, 1)
        output = reader_run(fs, "9000:QUIT")
        assert "Recap card:" not in output, "the card came back for a save it was already shown for"


def scenario_recap_not_after_short_break() -> None:
    """A book put down yesterday reopens straight on its page, and a book with no save time
    (last read before this firmware) never gets a card."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    with sd_card(manifest) as fs:
        open_asleep(fs, book, 3, 1)
        fs.write_save_time(book["hash"], int(time.time()) - DAY_S)
        output = reader_run(fs, "9000:QUIT")
        assert "Recap due" not in output, "a one-day break brought the recap card"

        (fs.state_dir(book["hash"]) / "saved_at.bin").unlink()
        open_asleep(fs, book, 3, 1)
        output = reader_run(fs, "9000:QUIT")
        assert "Recap due" not in output, "a book with no save time got the recap card"


def scenario_recap_setting_off() -> None:
    """Recap After Time Away set to Off keeps the card away whatever the time away."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    with sd_card(manifest) as fs:
        fs.update_settings(recapAfterDays=0)
        open_asleep(fs, book, 3, 1)
        fs.write_save_time(book["hash"], int(time.time()) - 30 * DAY_S)
        output = reader_run(fs, "9000:QUIT")
        assert "Recap due" not in output, "the card showed with the setting off"


def scenario_peek_page_shortcut_round_trip() -> None:
    """With Peek Page on the power button, one press opens the book's pinned page, the next
    returns exactly where reading was, and the reading position never moved to the peek page."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    with sd_card(manifest) as fs:
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_PEEK_PAGE, recapAfterDays=0)
        sim_path = open_asleep(fs, book, 1, 0)
        write_peek_pin(fs, book["hash"], 4)

        output = reader_run(fs, "8000:POWER:120;11000:POWER:120;14000:QUIT")
        assert "Peek page opened: spine=4 from spine=1 page=0" in output, \
            f"the shortcut did not open the peek page:\n{output[-3000:]}"
        assert "Back from the peek page: spine=1 page=0" in output, \
            f"the second press did not return to the reading spot:\n{output[-3000:]}"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress and progress["spine"] == 1, f"the reading position moved: {progress}"


def scenario_peek_page_left_open_saves_reading_spot() -> None:
    """Leaving the book while the peek page is open saves the reading spot under it, not the
    peek page: Back goes Home from the reading spot only after it returns there."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    with sd_card(manifest) as fs:
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_PEEK_PAGE, recapAfterDays=0)
        sim_path = open_asleep(fs, book, 1, 0)
        write_peek_pin(fs, book["hash"], 4)

        # Peek, then Back (returns), then the quit while on the reading spot.
        output = reader_run(fs, "8000:POWER:120;11000:BACK:120;14000:QUIT")
        assert "Peek page opened" in output, f"the shortcut did not open the peek page:\n{output[-3000:]}"
        assert "Back from the peek page: spine=1 page=0" in output, "Back did not return from the peek page"

        # Peek and quit while it is open: the saved position is still the reading spot.
        fs.set_asleep_in_book(sim_path)
        output = reader_run(fs, "8000:POWER:120;12000:QUIT")
        assert "Peek page opened" in output, "the second run did not open the peek page"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress and progress["spine"] == 1, f"the peek page was saved as the position: {progress}"


def scenario_peek_page_shortcut_without_pin() -> None:
    """The Peek Page shortcut on a book with no pin says so and stays on the page."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    with sd_card(manifest) as fs:
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_PEEK_PAGE, recapAfterDays=0)
        sim_path = open_asleep(fs, book, 1, 0)
        output = reader_run(fs, "8000:POWER:120;11000:QUIT")
        assert "No peek page pinned" in output, f"the shortcut did not report the missing pin:\n{output[-3000:]}"
        assert "Peek page opened" not in output, "a peek opened without a pin"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress and progress["spine"] == 1, f"the position moved: {progress}"


def scenario_sleep_at_chapter_end() -> None:
    """Sleep at Chapter End set to one chapter from the reader menu: turning pages into the
    next chapter saves its first page as the position and puts the reader to sleep."""
    manifest, library = load_seed()
    book = library[READING_BOOK]
    with sd_card(manifest) as fs:
        fs.update_settings(recapAfterDays=0)
        sim_path = open_asleep(fs, book, 1, 0)
        script = ";".join([
            "8000:CONFIRM",                        # the reader menu, on its More tab
            *presses(9000, "RIGHT", SLEEP_ROW + 1),  # the first press only focuses the list
            "11000:CONFIRM",                       # Off -> 1 chapter
            "12000:BACK", "12500:BACK",            # out of the list, then back to the page
            *presses(13500, "RIGHT", 12, 900),     # on through the end of the chapter
            "26000:QUIT",
        ])
        output = reader_run(fs, script)
        assert "Sleep at Chapter End: 1 chapter(s)" in output, f"the menu did not set it:\n{output[-3000:]}"
        assert "Sleep at Chapter End: sleeping once spine 2 shows" in output, \
            f"crossing the chapter end was not counted:\n{output[-3000:]}"
        assert "Sleep at Chapter End: new chapter reached, sleeping" in output, \
            f"the reader did not sleep at the new chapter:\n{output[-3000:]}"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress and progress["spine"] == 2 and progress["page"] == 0, \
            f"the new chapter's first page was not saved: {progress}"
