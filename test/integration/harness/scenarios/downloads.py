"""Downloads on the PSRAM boards: Download Missing Books in the sleep sync, the new books'
preparation after it, and its "Just downloaded" shelf, catalog downloads that run in the
background while the catalog stays usable, a Home shelf's book downloaded behind Home,
and the end-of-book screen's next in series, on the card or fetched from BookOrbit."""

from __future__ import annotations

import json
import re
import struct
import time
import zipfile

from formats import book_listings, write_progress_bin
from server import (FRESH_BOOK, admin_book, delayed, load_seed, request_json, server_cutting_downloads,
                    sim_device)
from sim import HOME_TILE_SYNC, LIBRARY, UI_THEME_BOOKORBIT, SimFs, needs, run_simulator, sd_card, sleep_sync

from .catalog import TO_ALL_BOOKS
from .home import home_snapshot_shelves
from .home_wifi import HOME_WIFI_SIM_ENVS, booted, wait_for_page

# The profiles built with CROSSINK_APP_BACKGROUND_DOWNLOADS and CROSSINK_APP_NEW_BOOKS_SHELF
# (!FREEINK_MCU_C3).
PSRAM_SIM_ENVS = HOME_WIFI_SIM_ENVS
SHELF_NEW_ON_READER = 5  # BookOrbitHomeShelfKind::NEW_ON_READER
SEEN_FILE = "bookorbit_auto_download.bin"
NEW_BOOKS_FILE = "bookorbit_new_books.bin"
AUTO_DOWNLOAD_LOG = re.compile(r"Download Missing Books: (\d+) listed, (\d+) downloaded, stopped for (.+?) \(")
PREPARED_LOG = re.compile(r"Prepared (\d+) new book\(s\)")
INDEX_REBUILT_LOG = "Library index rebuilt"
SERIES = "Orbit Saga"


def library_epub_ids(manifest: dict) -> list[int]:
    """Every EPUB the catalog lists, newest first, as Download Missing Books walks them."""
    server = sim_device(manifest)
    ids: list[int] = []
    page = 1
    while True:
        listing = server.catalog_page(format="epub", sort="recently_added", size=100, page=page)
        ids += [item["id"] for item in listing["items"]]
        if not listing["items"] or len(ids) >= listing["total"]:
            return ids
        page += 1


def write_seen(fs: SimFs, ids: list[int]) -> None:
    """The books Download Missing Books already saw on the card (BOA1)."""
    ids = sorted(set(ids))
    (fs.crosspoint / SEEN_FILE).write_bytes(b"BOA1" + struct.pack("<I", len(ids)) +
                                            b"".join(struct.pack("<q", i) for i in ids))


def read_new_books(fs: SimFs) -> list[int]:
    """The "Just downloaded" list (BON2), newest added to BookOrbit first."""
    raw = (fs.crosspoint / NEW_BOOKS_FILE).read_bytes()
    assert raw[:4] == b"BON2", f"unexpected {NEW_BOOKS_FILE} header {raw[:4]!r}"
    count = raw[4]
    return [struct.unpack_from("<i", raw, 5 + i * 54)[0] for i in range(count)]


def write_new_books(fs: SimFs, ids: list[int]) -> None:
    """An older "Just downloaded" list (BON1, no dates), as build 18 and before wrote it."""
    entries = b"".join(struct.pack("<i", i) + f"Old {i}".encode().ljust(46, b"\0") for i in ids)
    (fs.crosspoint / NEW_BOOKS_FILE).write_bytes(b"BON1" + bytes([len(ids)]) + entries)


@needs(*PSRAM_SIM_ENVS)
def scenario_sleep_sync_downloads_missing_books() -> None:
    """With Download Missing Books on, the sleep sync downloads every library book the card
    lacks, after the device scan, and lists them on the Home's "Just downloaded" shelf,
    newest first. A book deleted from the card afterwards is not downloaded again. The card
    starts having seen all but three books, so the run downloads only those."""
    manifest, _ = load_seed()
    ids = library_epub_ids(manifest)
    wanted = ids[:3]

    with sd_card(manifest, download_folder="/Downloads") as fs:
        fs.enable_sync_on_sleep()
        fs.update_bookorbit(autoDownload=True)
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
        write_seen(fs, ids[3:])
        # A list from before the dates: its books stay, below the new ones (these two are not
        # on the card, so the shelf leaves them out).
        old_list = [900002, 900001]
        write_new_books(fs, old_list)

        output = sleep_sync(fs, timeout_s=180)
        match = AUTO_DOWNLOAD_LOG.search(output)
        assert match, f"Download Missing Books did not run:\n{output[-3000:]}"
        assert (int(match.group(1)), int(match.group(2)), match.group(3)) == (len(ids), 3, "done"), \
            f"unexpected pass: {match.group(0)}"
        assert output.index("Device scan") < match.start(), "the downloads ran before the device scan"
        # Behind the sleep screen, after the downloads: the Library index takes them in and
        # the new books get their first-open work done (book.bin, CSS, Home thumbs).
        assert INDEX_REBUILT_LOG in output[match.end():], "the Library index was not rebuilt after the downloads"
        prepared = PREPARED_LOG.search(output, match.end())
        assert prepared and int(prepared.group(1)) == 3, \
            f"the new books were not prepared: {prepared and prepared.group(0)}"
        index = {book_id: path for book_id, path, _ in fs.read_download_index()}
        assert set(wanted) <= set(index), f"the missing books are not in the download index: {index}"
        for book_id in wanted:
            assert fs.path(index[book_id]).exists(), f"book {book_id} is not on the card at {index[book_id]}"
        # Listed by when BookOrbit added them, newest first, ahead of the older list's
        # undated books.
        assert read_new_books(fs)[:3] == wanted, f"the Just downloaded list: {read_new_books(fs)}"
        assert read_new_books(fs)[3:] == old_list, f"the older list's books: {read_new_books(fs)}"
        shelves = home_snapshot_shelves(fs)
        assert shelves[1]["kind"] == SHELF_NEW_ON_READER, f"the bottom shelf is not Just downloaded: {shelves}"
        assert shelves[1]["ids"] == wanted, f"Just downloaded shows {shelves[1]['ids']}"

        # Deleted from the card: it stays deleted.
        fs.path(index[wanted[0]]).unlink()
        output = sleep_sync(fs, timeout_s=120)
        match = AUTO_DOWNLOAD_LOG.search(output)
        assert match and int(match.group(2)) == 0, f"a deleted book came back: {match and match.group(0)}"
        assert not fs.path(index[wanted[0]]).exists(), "the deleted book was downloaded again"


@needs(*PSRAM_SIM_ENVS)
def scenario_catalog_background_downloads() -> None:
    """In the catalog, Download queues the book and the listing stays usable: two books
    picked one after the other both land where the account's naming template puts them,
    without the download screen's restart. A third, picked just before leaving the catalog
    and slowed down by a stand-in for the server, finishes behind the "Finishing downloads"
    popup. On another card, Back on that popup cancels a slow download instead."""
    manifest, _ = load_seed()
    server = sim_device(manifest)

    with server_cutting_downloads([None, None, delayed(4)]) as (url, _), \
            sd_card(manifest, download_folder="/Downloads") as fs:
        fs.update_bookorbit(serverUrl=url)
        script = ";".join([
            *TO_ALL_BOOKS,
            "16000:CONFIRM",                      # first book -> queued
            "16600:DOWN", "17200:CONFIRM",        # second book -> queued
            "30000:DOWN", "30600:CONFIRM",        # third book -> queued, and at once
            "30700:BACK", "30900:BACK",           # All books -> root -> out of the catalog
            "60000:QUIT",
        ])
        output = run_simulator(fs, input_script=script, choice="none", timeout_s=90)
        assert "Restarting into the download of book" not in output, "a download restarted into its own boot"
        # The listing's first three rows, as the device listed them (All books' own order).
        listings = book_listings(fs.list_caches())
        assert listings and len(listings[0]["items"]) >= 3, "no book listing was cached"
        first_three = [item["id"] for item in listings[0]["items"][:3]]
        queued = [int(i) for i in re.findall(r"Queued book (\d+) for download", output)]
        assert queued == first_three, f"queued {queued}, the listing's first books are {first_three}"
        done = [int(i) for i in re.findall(r"Background download of book (\d+) done", output)]
        assert sorted(done) == sorted(first_three), f"downloads done: {done}"
        assert "Finishing 1 downloads" in output, "leaving the catalog did not wait for the third book"
        assert output.index(f"Background download of book {first_three[2]} done") < \
            output.index("Exiting activity: BookOrbitCatalogBrowser"), "the catalog closed before the third book was in"
        index = {book_id: path for book_id, path, _ in fs.read_download_index(url)}
        for book_id in first_three:
            device_path = next(f for f in server.catalog_book_detail(book_id)["files"]
                               if f["format"].lower() == "epub")["devicePath"]
            # As the firmware sanitizes it: a book with no author leaves an empty folder name
            # ("Catalog// - title.epub"), which it drops, trimming the spaces around each part.
            expected = "/Downloads/" + "/".join(part.strip() for part in device_path.split("/") if part.strip())
            assert index.get(book_id) == expected, \
                f"book {book_id} is at {index.get(book_id)}, not at the template's {device_path}"
            assert fs.path(index[book_id]).exists(), f"book {book_id} is not on the card"

    with server_cutting_downloads([delayed(8)]) as (url, _), sd_card(manifest, download_folder="/Downloads") as fs:
        fs.update_bookorbit(serverUrl=url)
        script = ";".join([
            *TO_ALL_BOOKS,
            "16000:CONFIRM",                      # first book -> queued, slow
            "16300:BACK", "16500:BACK",           # out of the catalog: "Finishing downloads"
            "18500:BACK",                         # cancels it
            "30000:QUIT",
        ])
        output = run_simulator(fs, input_script=script, choice="none", timeout_s=60)
        queued = re.search(r"Queued book (\d+) for download", output)
        assert queued and "Finishing 1 downloads" in output, "leaving the catalog did not wait for the book"
        assert "Background downloads cancelled" in output, "Back did not cancel the download"
        assert f"Background download of book {queued.group(1)} failed" in output, "the cancelled download finished"
        assert not fs.download_index.exists() or \
            int(queued.group(1)) not in [book_id for book_id, _, _ in fs.read_download_index(url)], \
            "the cancelled book was indexed"


@needs(*PSRAM_SIM_ENVS)
def scenario_home_shelf_background_download() -> None:
    """With Wi-Fi at Home up, a BookOrbit Home shelf's book not on the card downloads behind
    Home: no catalog, no restart, and Home stays where it was."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        run_simulator(fs, input_script=HOME_TILE_SYNC, choice="none", timeout_s=14)
        shelves = home_snapshot_shelves(fs)
        first = shelves[0]["ids"][0]
        # Library page, then its first stop: the top shelf's first cover, not on the card.
        with booted(fs, input_script="9000:RIGHT:120;10500:CONFIRM:120") as (url, log):
            wait_for_page(url, log)
            deadline = time.monotonic() + 40
            while f"Background download of book {first} " not in log():
                assert time.monotonic() < deadline, f"the shelf book never downloaded:\n{log()[-3000:]}"
                time.sleep(0.5)
            output = log()
        assert f"Queued book {first} for download" in output, "the shelf book was not queued"
        assert f"Background download of book {first} done" in output, f"the download failed:\n{output[-3000:]}"
        assert "Listing page" not in output, "the shelf book went through the catalog"
        assert "Restarting into" not in output, "the download restarted the device"
        assert first in [book_id for book_id, _, _ in fs.read_download_index()], "the book is not indexed"


# --- next in series ---------------------------------------------------------------


def series_copy(fs: SimFs, book: dict, sim_path: str, number: str) -> str:
    """A library book on the card under sim_path, its OPF naming it number `number` of
    SERIES, as Calibre writes it."""
    dest = fs.path(sim_path)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(LIBRARY / book["file"]) as src, zipfile.ZipFile(dest, "w") as out:
        for item in src.infolist():
            data = src.read(item.filename)
            if item.filename.endswith(".opf"):
                meta = (f'<meta name="calibre:series" content="{SERIES}"/>'
                        f'<meta name="calibre:series_index" content="{number}"/></metadata>')
                data = data.decode("utf-8").replace("</metadata>", meta, 1).encode("utf-8")
            compress = zipfile.ZIP_STORED if item.filename == "mimetype" else zipfile.ZIP_DEFLATED
            out.writestr(item, data, compress_type=compress)
    return sim_path


def finished(fs: SimFs, sim_path: str) -> None:
    """The book open on its end-of-book screen, as the device went to sleep there."""
    write_progress_bin(fs.progress_file(sim_path), 5, 0, 1)  # past the fixture's 5 spine items
    fs.set_asleep_in_book(sim_path)


def opened_book(fs: SimFs) -> str:
    return json.loads((fs.crosspoint / "state.json").read_text()).get("openEpubPath", "")


@needs(*PSRAM_SIM_ENVS)
def scenario_series_next_on_card() -> None:
    """The end-of-book screen offers the next book of the series when it is on the card, from
    the Library index, wherever it sits: Confirm on the first row opens it."""
    manifest, books = load_seed()
    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
        one = series_copy(fs, books[55], "/books/Saga/one.epub", "1")
        series_copy(fs, books[56], "/books/Other/three.epub", "3")
        two = series_copy(fs, books[57], "/books/Elsewhere/two.epub", "2")
        # The device scan files the library's books where the catalog puts them, then the
        # next sleep sync's rebuilds the Library index over their new places.
        moved = dict(re.findall(r"Moved (\S+) -> (.+)", sleep_sync(fs)))
        one, two = moved.get(one, one).strip(), moved.get(two, two).strip()
        sleep_sync(fs)
        finished(fs, one)
        output = run_simulator(fs, input_script="9000:CONFIRM:120;16000:QUIT", choice="none", timeout_s=40,
                               wake_into_reader=True)
        assert f'series "{SERIES}" #1, next on the card: {two}' in output, \
            f"the end screen did not find the next in series:\n{output[-3000:]}"
        assert opened_book(fs) == two, f"Confirm opened {opened_book(fs)!r}, not the next in series"


def put_on_server_series(manifest: dict, book: dict, number: str) -> int:
    admin, book_id = admin_book(manifest, book)
    request_json("PATCH", admin.api(f"/books/{book_id}/metadata"), admin._headers(),
                 {"seriesName": SERIES, "seriesIndex": number}, ok=(200,))
    return book_id


@needs(*PSRAM_SIM_ENVS)
def scenario_series_next_download() -> None:
    """With the next book of the series missing from the card, the end-of-book screen offers
    to get it from BookOrbit: the catalog lists the series, downloads the book numbered after
    this one and opens it."""
    manifest, books = load_seed()
    first, second = books[FRESH_BOOK["series_first"]], books[FRESH_BOOK["series_second"]]
    put_on_server_series(manifest, first, "1")
    second_id = put_on_server_series(manifest, second, "2")

    with sd_card(manifest, download_folder="/Downloads") as fs:
        one = series_copy(fs, first, "/books/one.epub", "1")
        finished(fs, one)
        output = run_simulator(fs, input_script="9000:CONFIRM:120;40000:QUIT", choice="none", timeout_s=70,
                               wake_into_reader=True)
        assert f'Next in series "{SERIES}" after #1: book {second_id}' in output, \
            f"the catalog did not pick the next in series:\n{output[-3000:]}"
        index = {book_id: path for book_id, path, _ in fs.read_download_index()}
        assert second_id in index and fs.path(index[second_id]).exists(), "the next in series was not downloaded"
        assert opened_book(fs) == index[second_id], f"the download did not open: {opened_book(fs)!r}"



@needs(*PSRAM_SIM_ENVS)
def scenario_series_end_of_series() -> None:
    """At the last book of the series, with nothing after it on the card or on BookOrbit,
    the end-of-book screen's "Get the next in series" says there is nothing after it, and
    Back returns to the finished book."""
    manifest, books = load_seed()
    first, second = books[FRESH_BOOK["series_first"]], books[FRESH_BOOK["series_second"]]
    put_on_server_series(manifest, first, "1")
    put_on_server_series(manifest, second, "2")

    with sd_card(manifest, download_folder="/Downloads") as fs:
        two = series_copy(fs, second, "/books/end/two.epub", "2")
        finished(fs, two)
        output = run_simulator(fs, input_script="9000:CONFIRM:120;20000:BACK:120;30000:QUIT", choice="none",
                               timeout_s=50, wake_into_reader=True)
        assert f'Series "{SERIES}" has nothing after #2' in output, \
            f"the end of the series was not reported:\n{output[-3000:]}"
        assert opened_book(fs) == two, f"Back did not return to the finished book: {opened_book(fs)!r}"
