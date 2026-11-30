"""Reading positions nobody syncs by hand: the recent books behind the sleep screen, and a
book opened while Wi-Fi at Home is up. The newest save of a position wins: the server's
timestamp against the time this device last moved it (saved_at.bin)."""

from __future__ import annotations

import time
from pathlib import Path

from formats import read_progress_bin, write_progress_bin
from server import load_seed, peer_device
from sim import LIBRARY, SIM_DEVICE_ID, UI_THEME_BOOKORBIT, SimFs, needs, sd_card, sleep_sync

from .home import home_snapshot_header
from .home_wifi import HOME_WIFI_SIM_ENVS, booted, wait_for_page

# The profiles built with CROSSINK_APP_SYNC_RECENT_BOOKS (!FREEINK_MCU_C3).
RECENT_SYNC_SIM_ENVS = HOME_WIFI_SIM_ENVS


def place_book(fs: SimFs, book: dict, progress: tuple[int, int, int]) -> str:
    """A library book on the card under /books at `progress`, not the open one."""
    sim_path = f"/books/{Path(book['file']).name}"
    fs.place(LIBRARY / book["file"], sim_path)
    write_progress_bin(fs.progress_file(sim_path), *progress)
    return sim_path


@needs(*RECENT_SYNC_SIM_ENVS)
def scenario_sleep_sync_recent_books() -> None:
    """Behind the sleep screen, each recent book goes the way of its newest save: one that
    another reader saved since this device last moved it takes the server's position, one
    this device moved since the server's save sends its own. Neither was ever synced."""
    manifest, _ = load_seed()
    open_book, pulled, pushed = manifest["progress"][7], manifest["progress"][8], manifest["progress"][9]
    peer = peer_device(manifest)
    now = int(time.time())
    peer.put_progress(pulled["hash"], "/body/DocFragment[5]/body/p[1]/text().0", 0.9, timestamp=now)
    # Dated now: the server keeps the newest save, and an earlier run left the device's there.
    peer.put_progress(pushed["hash"], "/body/DocFragment[1]/body/p[1]/text().0", 0.05, timestamp=now)

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        open_path = fs.open_book(open_book, progress=(1, 0, 1))
        pulled_path = place_book(fs, pulled, (0, 0, 1))
        fs.write_save_time(pulled["hash"], now - 7200)
        pushed_path = place_book(fs, pushed, (4, 0, 1))
        # Ahead of the server's save whatever date the server gives it.
        fs.write_save_time(pushed["hash"], now + 600)
        fs.write_recent_books([open_path, pulled_path, pushed_path])

        output = sleep_sync(fs)
        assert "Recent books: syncing 2 positions" in output, "the sleep sync skipped the recent books"
        assert f"Recent book {pulled_path}: took the server's newer position" in output, \
            "the newer server save did not come down"
        assert f"Recent book {pushed_path}: sent this device's newer position" in output, \
            "the newer local save did not go up"
        progress = read_progress_bin(fs.progress_file(pulled_path))
        assert progress and progress["spine"] == 4, f"the pulled book is not where the server is: {progress}"
        assert fs.read_save_time(pulled["hash"]) == int(peer.get_progress(pulled["hash"])["timestamp"]), \
            "the pulled position did not take the server's date as its save time"

    remote = peer.get_progress(pushed["hash"])
    assert remote.get("device_id") == SIM_DEVICE_ID, f"the device's position was not uploaded: {remote}"
    assert float(remote.get("percentage", 0)) > 0.5, f"server progress not advanced: {remote}"


@needs(*RECENT_SYNC_SIM_ENVS)
def scenario_sleep_sync_without_open_book() -> None:
    """With no book open, the sleep sync still runs under the BookOrbit theme: the recent
    books' positions, then the Home snapshot."""
    manifest, _ = load_seed()
    pulled = manifest["progress"][8]
    peer = peer_device(manifest)
    peer.put_progress(pulled["hash"], "/body/DocFragment[5]/body/p[1]/text().0", 0.9, timestamp=int(time.time()))

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
        pulled_path = place_book(fs, pulled, (0, 0, 1))
        fs.write_recent_books([pulled_path])

        output = sleep_sync(fs)
        assert "Restarting into the BookOrbit sleep sync" in output, "no book open: sleep did not sync"
        assert f"Recent book {pulled_path}: took the server's newer position" in output, \
            "the recent book was not synced"
        assert home_snapshot_header(fs) is not None, "the Home snapshot was not refreshed"
        assert output.index("Recent book ") < output.rindex("Sleep sync over"), "the order is off"


@needs(*RECENT_SYNC_SIM_ENVS)
def scenario_sync_on_open() -> None:
    """With Wi-Fi at Home up, opening a book first pulls its BookOrbit position: the
    server's newer save is where the book opens."""
    manifest, _ = load_seed()
    book = manifest["progress"][8]
    peer = peer_device(manifest)
    now = int(time.time())
    peer.put_progress(book["hash"], "/body/DocFragment[5]/body/p[1]/text().0", 0.9, timestamp=now)

    with sd_card(manifest) as fs:
        sim_path = fs.open_book(book, progress=(0, 0, 1))
        fs.write_save_time(book["hash"], now - 7200)
        fs.write_recent_books([sim_path])
        # Home's first item is the book being read: Confirm opens it once Wi-Fi is up.
        with booted(fs, input_script="9000:CONFIRM:120") as (url, log):
            wait_for_page(url, log)
            deadline = time.monotonic() + 20
            while "Sync on open" not in log():
                assert time.monotonic() < deadline, f"opening the book pulled nothing:\n{log()[-3000:]}"
                time.sleep(0.5)
            time.sleep(2)
            output = log()
        assert f"Sync on open {sim_path}: took the server's newer position" in output, \
            f"the server's newer save did not come down:\n{output[-3000:]}"
        opened_at = output.index("Sync on open")
        assert "-> off" in output[opened_at:], "Wi-Fi at Home stayed on in the book"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress and progress["spine"] == 4, f"the book did not open at the server's position: {progress}"
