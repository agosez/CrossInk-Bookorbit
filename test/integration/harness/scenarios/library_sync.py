"""Books to Sync on All Books: after the open book, the other books with something to send or
to receive, from BookOrbit Sync and from Sync on Sleep. Each scenario has books of its own,
outside every seeded range, so runs never contaminate each other."""

from __future__ import annotations

import functools
import re
import time
from pathlib import Path

from formats import (read_change_journal, read_clipping_store, read_progress_bin, read_skipped_books,
                     write_change_journal, write_progress_bin, write_skipped_books)
from kosync import KosyncDevice
from scenarios.highlights import add_peer_highlights, server_highlight
from scenarios.home import write_recent_books
from server import FRESH_BOOK, load_seed, peer_device, sim_device
from sim import LIBRARY, POWER_PRESS, SIM_DEVICE_ID, SimFs, run_simulator, sd_card, sleep_sync, sync

# BookOrbitSyncEngine::Outcome, as "Library sync: <path> (outcome=N)" logs it.
OUTCOME_ALREADY_SYNCED = 3
OUTCOME_APPLIED = 4
OUTCOME_UPLOADED = 5

EARLY_XPATH = "/body/DocFragment[2]/body/p[1]/text().0"  # spine 1
LATE_XPATH = "/body/DocFragment[4]/body/p[1]/text().0"  # spine 3


def place(fs: SimFs, book: dict, progress: tuple[int, int, int]) -> str:
    """A library book under /books, at `progress` (spine, page, page count)."""
    sim_path = f"/books/{Path(book['file']).name}"
    fs.place(LIBRARY / book["file"], sim_path)
    write_progress_bin(fs.progress_file(sim_path), *progress)
    return sim_path


def peer_reads(peer: KosyncDevice, book: dict, xpath: str, percentage: float) -> int:
    """The other device's position for the book; returns the date the server gives it."""
    peer.put_progress(book["hash"], xpath, percentage)
    return int(peer.get_progress(book["hash"])["timestamp"])


def synced(output: str, sim_path: str, outcome: int) -> bool:
    return f"Library sync: {sim_path} (outcome={outcome})" in output


def leaves_unread(*keys: str):
    """The scenario's books go back to unread on the server once it ends: Continue Reading
    keeps to one page however often the suite runs on one server, which the catalog
    scenarios check. The next progress push marks a book reading again."""
    def wrap(scenario):
        @functools.wraps(scenario)
        def run() -> None:
            try:
                scenario()
            finally:
                manifest, library = load_seed()
                hashes = {library[FRESH_BOOK[key]]["hash"] for key in keys}
                server = sim_device(manifest)
                for item in server.catalog_manifest():
                    if any(f["fileHash"] in hashes for f in item["files"]):
                        server.set_read_status(item["id"], "unread")
        return run
    return wrap


def catalog_id(manifest: dict, book: dict) -> int:
    return next(item["id"] for item in sim_device(manifest).catalog_manifest()
                for f in item["files"] if f["fileHash"] == book["hash"])


def skip_others(manifest: dict, fs: SimFs, keep: list[int]) -> None:
    """The books other scenarios left in progress on the server would be offered for download
    too: skipped already, as the user would have. The firmware reads the newest 18 of them."""
    items = sim_device(manifest).catalog_page(sort="recently_read", readStatus="reading", format="epub",
                                              size=30)["items"]
    write_skipped_books(fs.crosspoint / "bookorbit_skipped.bin", [i["id"] for i in items if i["id"] not in keep])


def downloaded_path(output: str, book_id: int) -> str:
    match = re.search(rf"Library sync: downloading book {book_id} to (.+?) \(free=", output)
    assert match, f"book {book_id} was not downloaded"
    return match.group(1)


@leaves_unread("sync_all_open", "sync_all_moved", "sync_all_pending", "sync_all_quiet")
def scenario_sync_all_books_manual() -> None:
    """BookOrbit Sync under the default theme, with Books to Sync on All Books: once the open
    book is synced, a Recent Book read further here since its last sync uploads its position,
    and one with a highlight waiting on the server receives it. A Recent Book with nothing to
    send or receive is left alone."""
    manifest, library = load_seed()
    opened, moved, pending, quiet = (library[FRESH_BOOK[key]] for key in
                                     ("sync_all_open", "sync_all_moved", "sync_all_pending", "sync_all_quiet"))
    peer = peer_device(manifest)
    now = int(time.time())
    text = f"Peer highlight for All Books {now}"
    add_peer_highlights(manifest, pending, server_highlight(text, now))

    with sd_card(manifest) as fs:
        fs.update_bookorbit(syncAllBooks=True)
        open_path = fs.open_book(opened, progress=(2, 0, 10))
        # Synced at the server's position, then read on to the last chapter.
        moved_path = place(fs, moved, (4, 0, 1))
        fs.write_sync_marker(moved["hash"], peer_reads(peer, moved, EARLY_XPATH, 0.2), (1, 0, 10))
        # Both left where the last sync found them.
        pending_path = place(fs, pending, (1, 0, 10))
        fs.write_sync_marker(pending["hash"], peer_reads(peer, pending, EARLY_XPATH, 0.2), (1, 0, 10))
        quiet_path = place(fs, quiet, (1, 0, 10))
        fs.write_sync_marker(quiet["hash"], peer_reads(peer, quiet, EARLY_XPATH, 0.2), (1, 0, 10))
        write_recent_books(fs, [(open_path, opened), (moved_path, moved), (pending_path, pending),
                                (quiet_path, quiet)])

        output = sync(fs, "apply", timeout_s=150)
        assert f"Library sync: highlights wait for {pending_path}" in output, \
            "the server's pending highlights did not list the book"
        assert synced(output, moved_path, OUTCOME_UPLOADED), "the book read further here was not uploaded"
        assert synced(output, pending_path, OUTCOME_ALREADY_SYNCED), "the book with a pending highlight was not synced"
        assert f"Library sync: {quiet_path} (" not in output, "a book with nothing to sync was synced"
        assert f"Library sync: {open_path} (" not in output, "the open book was synced twice"

        texts = [c["text"] for c in read_clipping_store(fs.clippings_store(pending["hash"]))]
        assert text in texts, f"the pending highlight did not arrive; texts={texts}"

    remote = sim_device(manifest).get_progress(moved["hash"])
    assert float(remote.get("percentage", 0)) > 0.5, f"server progress not advanced: {remote}"
    assert remote.get("device_id") == SIM_DEVICE_ID, f"unexpected device id: {remote}"


@leaves_unread("sync_all_elsewhere", "sync_all_listed")
def scenario_sync_all_books_on_sleep() -> None:
    """Sync on Sleep with Books to Sync on All Books and no open book: a catalog download the
    other device read further since its last sync takes the server's position, and a book
    off the Recent Books that the change list holds uploads its own, then leaves the list."""
    manifest, library = load_seed()
    elsewhere, listed = (library[FRESH_BOOK[key]] for key in ("sync_all_elsewhere", "sync_all_listed"))
    peer = peer_device(manifest)
    book_id = next(item["id"] for item in sim_device(manifest).catalog_manifest()
                   for f in item["files"] if f["fileHash"] == elsewhere["hash"])

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_bookorbit(syncAllBooks=True)
        fs.set_open_book("")
        # Last synced at the start of chapter 2, then read on to chapter 4 elsewhere.
        elsewhere_path = place(fs, elsewhere, (1, 0, 10))
        fs.write_sync_marker(elsewhere["hash"], peer_reads(peer, elsewhere, EARLY_XPATH, 0.2), (1, 0, 10))
        time.sleep(1.1)  # the server dates positions to the second
        read_at = peer_reads(peer, elsewhere, LATE_XPATH, 0.7)
        fs.write_download_index([(book_id, elsewhere_path, fs.path(elsewhere_path).stat().st_size)], version=2)
        write_recent_books(fs, [(elsewhere_path, elsewhere)])
        # Read on here since its last sync, at the server's position.
        listed_path = place(fs, listed, (3, 0, 1))
        fs.write_sync_marker(listed["hash"], peer_reads(peer, listed, EARLY_XPATH, 0.2), (1, 0, 10))
        journal = fs.crosspoint / "bookorbit_changed.bin"
        write_change_journal(journal, [listed_path])

        output = sleep_sync(fs, timeout_s=150)
        items = sim_device(manifest).catalog_page(ids=book_id, format="epub")["items"]
        last_read = items[0].get("lastReadAt") if items else None
        assert f"Library sync: {elsewhere_path} was read elsewhere since its last sync" in output, \
            f"the catalog's last read date ({last_read}, pushed at {read_at}) did not list the book"
        assert synced(output, elsewhere_path, OUTCOME_APPLIED), "the server's position was not applied"
        assert synced(output, listed_path, OUTCOME_UPLOADED), "the listed book's position was not uploaded"

        progress = read_progress_bin(fs.progress_file(elsewhere_path))
        assert progress is not None and progress["spine"] == 3, f"the server's position did not land: {progress}"
        assert listed_path not in read_change_journal(journal), "the synced book stayed on the change list"

    remote = sim_device(manifest).get_progress(listed["hash"])
    assert remote.get("device_id") == SIM_DEVICE_ID, f"the listed book's position was not uploaded: {remote}"


@leaves_unread("sync_all_no_book")
def scenario_sync_all_books_without_book() -> None:
    """BookOrbit Sync with no open book, under the default theme: with Books to Sync on All
    Books it syncs the other books instead of opening the settings, then goes back Home."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["sync_all_no_book"]]
    peer = peer_device(manifest)

    with sd_card(manifest) as fs:
        fs.update_bookorbit(syncAllBooks=True)
        fs.set_open_book("")
        # Read on here since its last sync, at the server's position.
        sim_path = place(fs, book, (3, 0, 1))
        fs.write_sync_marker(book["hash"], peer_reads(peer, book, EARLY_XPATH, 0.2), (1, 0, 10))
        journal = fs.crosspoint / "bookorbit_changed.bin"
        write_change_journal(journal, [sim_path])

        output = sync(fs, "apply")
        assert synced(output, sim_path, OUTCOME_UPLOADED), "the listed book's position was not uploaded"
        assert "Simulator sync scenario finished (Library sync)" in output, "the sync did not end on its own"
        assert read_change_journal(journal) == [], "the synced book stayed on the change list"

    remote = sim_device(manifest).get_progress(book["hash"])
    assert remote.get("device_id") == SIM_DEVICE_ID, f"the book's position was not uploaded: {remote}"


@leaves_unread("sync_all_kept")
def scenario_sync_all_books_kept() -> None:
    """Sync on Sleep with Books to Sync on All Books: a catalog download on the card that was
    never opened here, but is in progress on the server, gets the other device's position
    kept without being opened. Its first opening then starts there, and records it as synced."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["sync_all_kept"]]
    peer = peer_device(manifest)
    book_id = next(item["id"] for item in sim_device(manifest).catalog_manifest()
                   for f in item["files"] if f["fileHash"] == book["hash"])

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_bookorbit(syncAllBooks=True)
        fs.set_open_book("")
        sim_path = f"/books/{Path(book['file']).name}"
        fs.place(LIBRARY / book["file"], sim_path)
        fs.write_download_index([(book_id, sim_path, fs.path(sim_path).stat().st_size)], version=2)
        read_at = peer_reads(peer, book, LATE_XPATH, 0.7)
        kept = fs.state_dir(book["hash"]) / "bookorbit_kept.bin"

        output = sleep_sync(fs, timeout_s=150)
        assert f"Library sync: {sim_path} was read elsewhere, never here" in output, \
            f"the books in progress on the server (read at {read_at}) did not list the book"
        assert synced(output, sim_path, OUTCOME_APPLIED), "the server's position was not kept"
        assert kept.exists(), "no position was kept for the book's first opening"
        assert not fs.progress_file(sim_path).exists(), "the book was given a position before its first opening"

        fs.set_asleep_in_book(sim_path)
        output = run_simulator(fs, input_script="8000:QUIT", choice="none", timeout_s=30, wake_into_reader=True)
        assert "Entering activity: EpubReader" in output, "the book never opened"
        assert "First opening at the position read on" in output, "the kept position was not applied"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress is not None and progress["spine"] == 3, f"the book did not open at the kept position: {progress}"
        assert not kept.exists(), "the kept position outlived the first opening"
        marker = fs.read_sync_marker(book["hash"])
        assert marker is not None and marker["timestamp"] == read_at, f"the opening was not recorded as synced: {marker}"


@leaves_unread("sync_all_download")
def scenario_sync_all_books_download() -> None:
    """BookOrbit Sync with Books to Sync on All Books and no open book: a book in progress on
    another device and missing from the card is offered for download. Taken, it downloads,
    gets the other device's position kept, and its first opening starts there."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["sync_all_download"]]
    book_id = catalog_id(manifest, book)
    peer_reads(peer_device(manifest), book, LATE_XPATH, 0.7)

    with sd_card(manifest) as fs:
        fs.update_bookorbit(syncAllBooks=True)
        fs.set_open_book("")
        skip_others(manifest, fs, [book_id])

        output = run_simulator(fs, POWER_PRESS, choice="apply", timeout_s=150,
                               extra_env={"CROSSINK_SIM_BOOKORBIT_DOWNLOAD": "1"})
        assert "sync scenario finished" in output, "the sync never reached its end marker"
        assert re.search(rf"Library sync: book {book_id} \(.*\) is read elsewhere, not on the card", output), \
            "the book read elsewhere was not offered"
        sim_path = downloaded_path(output, book_id)
        assert fs.path(sim_path).exists(), f"no book at {sim_path}"
        assert any(entry[0] == book_id for entry in fs.read_download_index()), "the download was not indexed"
        assert synced(output, sim_path, OUTCOME_APPLIED), "the downloaded book's position was not kept"
        assert (fs.state_dir(book["hash"]) / "bookorbit_kept.bin").exists(), "no position kept for its first opening"

        fs.set_asleep_in_book(sim_path)
        output = run_simulator(fs, input_script="8000:QUIT", choice="none", timeout_s=30, wake_into_reader=True)
        assert "First opening at the position read on" in output, "the kept position was not applied"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress is not None and progress["spine"] == 3, f"the book did not open at the kept position: {progress}"


@leaves_unread("sync_all_download_sleep", "sync_all_left_here")
def scenario_sync_all_books_download_on_sleep() -> None:
    """Sync on Sleep with Books to Sync on All Books and Books Read Elsewhere on Download: a book
    in progress on another device and missing from the card downloads behind the sleep screen,
    its position kept. One last read on this reader and gone from the card stays gone, and is
    never offered again."""
    manifest, library = load_seed()
    book, left = (library[FRESH_BOOK[key]] for key in ("sync_all_download_sleep", "sync_all_left_here"))
    book_id, left_id = catalog_id(manifest, book), catalog_id(manifest, left)
    peer_reads(peer_device(manifest), book, LATE_XPATH, 0.7)
    sim_device(manifest, auth=True).put_progress(left["hash"], EARLY_XPATH, 0.2)

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_bookorbit(syncAllBooks=True, downloadReadElsewhere=True)
        fs.set_open_book("")
        skip_others(manifest, fs, [book_id, left_id])

        output = sleep_sync(fs, timeout_s=150)
        assert f"Library sync: book {left_id} was last read here, then removed" in output, \
            "the book removed from this reader was offered again"
        assert left_id in read_skipped_books(fs.crosspoint / "bookorbit_skipped.bin"), \
            "the book removed from this reader was not remembered"
        sim_path = downloaded_path(output, book_id)
        assert output.count("Library sync: downloading book") == 1, "more than the one book was downloaded"
        assert fs.path(sim_path).exists(), f"no book at {sim_path}"
        assert synced(output, sim_path, OUTCOME_APPLIED), "the downloaded book's position was not kept"
        assert (fs.state_dir(book["hash"]) / "bookorbit_kept.bin").exists(), "no position kept for its first opening"
