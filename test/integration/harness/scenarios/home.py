"""The BookOrbit Home theme: the tile's sync and the snapshot the page draws from, the
Library shelves and the sources they list, a download started from a shelf, and the
sleep sync's refresh of the snapshot."""

from __future__ import annotations

import hashlib
import json
import re
import struct
import urllib.error
import urllib.request
from pathlib import Path

from formats import (listings_by_key, read_bookmark_store, read_download_index, write_bob_store, write_bookmark_store,
                     write_download_index, write_progress_bin)
from kosync import partial_md5
from server import load_seed, rewrite_book_file, server_rewriting_requests, server_with_failing_progress, sim_device, want_to_read_epubs
from sim import (BOOKORBIT_SYNC_FAILED, HOME_TILE_SYNC, LIBRARY, SHORT_PWRBTN_BOOKORBIT_SYNC, UI_THEME_BOOKORBIT, SimFs,
                 file_transfer_portal, run_simulator, sd_card, sleep_sync, sync)

# /.crosspoint/bookorbit_home.bin, BookOrbitHomeSnapshot.
# BookOrbitHomeBook: int32 id, uint32 coverVersion, uint8 progress, bool hasCover, char[46].
HOME_BOOK = struct.Struct("<iIBB46s")
# BookOrbitHomeShelf: its BookOrbitHomeShelfSource (kind, char id[20], char name[46]), the
# book count, then its four books.
HOME_SHELF_SOURCE = struct.Struct("<B20s46s")
HOME_SHELF_HEAD = struct.Struct("<B20s46sB")
HOME_SHELF_SIZE = HOME_SHELF_HEAD.size + 4 * HOME_BOOK.size
HOME_SHELF_KIND = {"discover": 0, "recently_added": 1, "want_to_read": 2, "collection": 3, "smart_scope": 4}
# /.crosspoint/bookorbit_home_pages.bin (BookOrbitHomePagesStore.h): the page count, then
# five pages of template, flags, layout, a widget then a shelf per slot and a name; the
# customised pages' six shelves; five custom layouts of a tile count, sixteen tiles and a
# name.
HOME_PAGES_MAGIC = 0x50484242
HOME_PAGES_VERSION = 4
HOME_PAGE_SLOTS = 16
HOME_PAGE_NAME = 24
HOME_PAGE_SIZE = 3 + 2 * HOME_PAGE_SLOTS + HOME_PAGE_NAME
HOME_MAX_PAGES = 5
HOME_PAGE_SHELVES = 6
HOME_CUSTOM_LAYOUTS = 5
HOME_LAYOUT_RECORD = 1 + 4 * HOME_PAGE_SLOTS + HOME_PAGE_NAME
HOME_PAGES_SHELVES_AT = 8 + 1 + HOME_MAX_PAGES * HOME_PAGE_SIZE
HOME_PAGES_LAYOUTS_AT = HOME_PAGES_SHELVES_AT + HOME_PAGE_SHELVES * HOME_SHELF_SOURCE.size
HOME_PAGES_PAYLOAD = HOME_PAGES_LAYOUTS_AT + HOME_CUSTOM_LAYOUTS * HOME_LAYOUT_RECORD - 8
HOME_TEMPLATE = {"home": 0, "library": 1, "stats": 2, "empty": 3}
HOME_LAYOUT_HOME = 0
HOME_LAYOUT_LIBRARY = 1
HOME_LAYOUT_MOSAIC = 5
HOME_FIRST_CUSTOM_LAYOUT = 0x80
HOME_WIDGET = {"current_book": 1, "also_reading": 2, "streak": 3, "week": 4, "goal": 5, "shelf": 14,
               "bookorbit": 19}
# A Shelf slot past the six: the Library page's top and bottom shelves, from bookorbit.json.
HOME_DEFAULT_TOP_SHELF = HOME_PAGE_SHELVES
HOME_DEFAULT_BOTTOM_SHELF = HOME_PAGE_SHELVES + 1


def read_home_pages_file(fs: SimFs) -> bytes:
    raw = (fs.crosspoint / "bookorbit_home_pages.bin").read_bytes()
    magic, version, size = struct.unpack_from("<IHH", raw)
    assert (magic, version, size) == (HOME_PAGES_MAGIC, HOME_PAGES_VERSION, HOME_PAGES_PAYLOAD), \
        (magic, version, size)
    return raw


def read_home_page_entries(fs: SimFs) -> list[dict]:
    """The pages in use: template, flags, layout, name and (widget, shelf) of filled slots."""
    raw = read_home_pages_file(fs)
    entries = []
    for index in range(raw[8]):
        page = raw[9 + index * HOME_PAGE_SIZE:9 + (index + 1) * HOME_PAGE_SIZE]
        widgets, shelves = page[3:3 + HOME_PAGE_SLOTS], page[3 + HOME_PAGE_SLOTS:3 + 2 * HOME_PAGE_SLOTS]
        entries.append({"template": page[0], "flags": page[1], "layout": page[2],
                        "name": page[3 + 2 * HOME_PAGE_SLOTS:].split(b"\0")[0].decode(),
                        "slots": [(w, shelves[i]) for i, w in enumerate(widgets) if w]})
    return entries


def read_home_pages(fs: SimFs) -> list[tuple[int, int, list[int]]]:
    """Each page's (flags, layout, widgets of its slots) from bookorbit_home_pages.bin."""
    return [(flags, layout, [widget for widget, _ in slots]) for flags, layout, slots in read_home_page_slots(fs)]


def read_home_page_slots(fs: SimFs) -> list[tuple[int, int, list[tuple[int, int]]]]:
    """Each page's (flags, layout, (widget, shelf) of its filled slots)."""
    return [(e["flags"], e["layout"], e["slots"]) for e in read_home_page_entries(fs)]


def read_home_page_shelves(fs: SimFs) -> list[dict]:
    """The customised pages' shelves, after the pages in bookorbit_home_pages.bin."""
    raw = read_home_pages_file(fs)
    shelves = []
    for index in range(HOME_PAGE_SHELVES):
        kind, source_id, name = HOME_SHELF_SOURCE.unpack_from(raw, HOME_PAGES_SHELVES_AT
                                                              + index * HOME_SHELF_SOURCE.size)
        shelves.append({"kind": kind, "sourceId": source_id.split(b"\0")[0].decode(),
                        "name": name.split(b"\0")[0].decode()})
    return shelves


def read_home_custom_layouts(fs: SimFs) -> list[list[tuple[int, int, int, int]]]:
    """Each custom layout's tiles as (column, row, columns, rows); a free one has none."""
    raw = read_home_pages_file(fs)
    layouts = []
    for index in range(HOME_CUSTOM_LAYOUTS):
        base = HOME_PAGES_LAYOUTS_AT + index * HOME_LAYOUT_RECORD
        layouts.append([tuple(raw[base + 1 + 4 * i:base + 5 + 4 * i]) for i in range(raw[base])])
    return layouts


def read_home_custom_layout_names(fs: SimFs) -> list[str]:
    """Each custom layout's own name; empty for one called by its number."""
    raw = read_home_pages_file(fs)
    names = []
    for index in range(HOME_CUSTOM_LAYOUTS):
        at = HOME_PAGES_LAYOUTS_AT + index * HOME_LAYOUT_RECORD + 1 + 4 * HOME_PAGE_SLOTS
        names.append(raw[at:at + HOME_PAGE_NAME].split(b"\0")[0].decode())
    return names


def write_home_pages(fs: SimFs, pages: dict[int, tuple[int, list[int | tuple[int, int]]]]) -> None:
    """Saves the default three pages, those given by index customised. A slot is a widget,
    or a (widget, shelf) pair for a Shelf."""
    payload = bytes([3])
    templates = [HOME_TEMPLATE["home"], HOME_TEMPLATE["library"], HOME_TEMPLATE["stats"]]
    for index in range(HOME_MAX_PAGES):
        flags, (layout, slots) = (1, pages[index]) if index in pages else (0, (0, []))
        slots = [slot if isinstance(slot, tuple) else (slot, 0) for slot in slots]
        slots += [(0, 0)] * (HOME_PAGE_SLOTS - len(slots))
        template = templates[index] if index < len(templates) else HOME_TEMPLATE["empty"]
        payload += bytes([template, flags, layout]) + bytes(w for w, _ in slots) + bytes(s for _, s in slots)
        payload += bytes(HOME_PAGE_NAME)
    payload += bytes(HOME_PAGE_SHELVES * HOME_SHELF_SOURCE.size + HOME_CUSTOM_LAYOUTS * HOME_LAYOUT_RECORD)
    header = struct.pack("<IHH", HOME_PAGES_MAGIC, HOME_PAGES_VERSION, len(payload))
    (fs.crosspoint / "bookorbit_home_pages.bin").write_bytes(header + payload)


def write_home_page_list(fs: SimFs, pages: list[tuple[str, str]],
                         layouts: list[tuple[list[tuple[int, int, int, int]], str]] = ()) -> None:
    """Saves these pages, none customised, as (template, name), and these custom layouts as
    (tiles, name)."""
    payload = bytes([len(pages)])
    for index in range(HOME_MAX_PAGES):
        template, name = pages[index] if index < len(pages) else ("empty", "")
        payload += bytes([HOME_TEMPLATE[template], 0, 0]) + bytes(2 * HOME_PAGE_SLOTS)
        payload += name.encode().ljust(HOME_PAGE_NAME, b"\0")
    payload += bytes(HOME_PAGE_SHELVES * HOME_SHELF_SOURCE.size)
    for index in range(HOME_CUSTOM_LAYOUTS):
        tiles, name = layouts[index] if index < len(layouts) else ([], "")
        record = bytes([len(tiles)]) + b"".join(bytes(tile) for tile in tiles)
        payload += record.ljust(1 + 4 * HOME_PAGE_SLOTS, b"\0") + name.encode().ljust(HOME_PAGE_NAME, b"\0")
    header = struct.pack("<IHH", HOME_PAGES_MAGIC, HOME_PAGES_VERSION, len(payload))
    (fs.crosspoint / "bookorbit_home_pages.bin").write_bytes(header + payload)


def home_snapshot_header(fs: SimFs) -> tuple[int, int] | None:
    """The Home snapshot's (version, stored struct size), or None without a snapshot."""
    path = fs.crosspoint / "bookorbit_home.bin"
    if not path.exists():
        return None
    magic, version, size = struct.unpack_from("<IHH", path.read_bytes())
    assert magic == 0x484F4242, f"unexpected Home snapshot magic {magic:#x}"
    return version, size


def home_snapshot_continue_total(fs: SimFs) -> int:
    """The snapshot's continueTotal: the eighth 4-byte field of BookOrbitHomeSnapshot."""
    return struct.unpack_from("<i", (fs.crosspoint / "bookorbit_home.bin").read_bytes(), 8 + 7 * 4)[0]


# BookOrbitHomeSnapshot's shelfCount, after its counts, dates and lastSevenDays.
HOME_SNAPSHOT_SHELF_COUNT_OFFSET = 56
HOME_SNAPSHOT_SHELVES = 6


def home_snapshot_shelves(fs: SimFs) -> list[dict]:
    """The shelves the snapshot lists, in use from the first: the last fields of
    BookOrbitHomeSnapshot."""
    raw = (fs.crosspoint / "bookorbit_home.bin").read_bytes()
    _, version, size = struct.unpack_from("<IHH", raw)
    assert version == 4, f"unexpected Home snapshot version {version}"
    count = raw[8 + HOME_SNAPSHOT_SHELF_COUNT_OFFSET]
    assert count <= HOME_SNAPSHOT_SHELVES, f"the snapshot claims {count} shelves"
    shelves = []
    for index in range(count):
        base = 8 + size - (HOME_SNAPSHOT_SHELVES - index) * HOME_SHELF_SIZE
        kind, source_id, name, count = HOME_SHELF_HEAD.unpack_from(raw, base)
        ids = [HOME_BOOK.unpack_from(raw, base + HOME_SHELF_HEAD.size + i * HOME_BOOK.size)[0]
               for i in range(count)]
        shelves.append({"kind": kind, "sourceId": source_id.split(b"\0")[0].decode(),
                        "name": name.split(b"\0")[0].decode(), "ids": ids})
    return shelves


def scenario_home_theme_refresh() -> None:
    """The BookOrbit Home's tile refreshes its snapshot, from a boot with no open book,
    and decodes every cover it fetched. The JPEGs stay, so a page changed afterwards draws
    its covers at their new size without a sync."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        assert home_snapshot_header(fs) is None
        run_simulator(fs, input_script=HOME_TILE_SYNC, choice="none", timeout_s=14)
        assert home_snapshot_header(fs) is not None, "the tile wrote no Home snapshot"
        covers = fs.crosspoint / "bookorbit_home"
        decoded = {path.name for path in covers.glob("*.bmp")}
        assert decoded, "the refresh decoded no cover"
        kept = [path.stem for path in covers.glob("*.jpg")]
        assert kept, "the refresh kept no fetched cover"
        undecoded = [stem for stem in kept if not any(name.startswith(stem + "_") for name in decoded)]
        assert not undecoded, f"covers stayed undecoded with Wi-Fi off: {undecoded}"

        # The Library page in two-by-two tiles: its shelves at a size no page drew yet.
        write_home_pages(fs, {1: (HOME_LAYOUT_MOSAIC, [(HOME_WIDGET["shelf"], HOME_DEFAULT_TOP_SHELF),
                                                      (HOME_WIDGET["shelf"], HOME_DEFAULT_BOTTOM_SHELF)])})
        output = run_simulator(fs, input_script="6000:QUIT", choice="none", timeout_s=20)
        assert "Silent restart" not in output, "Home restarted into the network for its covers"
        added = {path.name for path in covers.glob("*.bmp")} - decoded
        assert added, "Home decoded no cover at the shelves' new size"
        assert all(any(name.startswith(stem + "_") for stem in kept) for name in added), sorted(added)
        sizes = {name.rsplit("_", 1)[1] for name in added}
        assert len(sizes) == 1, f"the two-by-two shelves drew their covers at {sorted(sizes)}"


# Back opens the menu on its first tile; Customize sits just before Settings, the last one.
TO_CUSTOMIZE = ["3000:BACK:120", "4000:UP:120", "4600:UP:120", "6000:CONFIRM:120"]


def scenario_home_customize_page() -> None:
    """Menu > Customize > Edit this page: the next layout and another widget in the second
    slot, saved by Back; then Reset this page brings today's Home back."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        edit = [*TO_CUSTOMIZE, "7600:CONFIRM:120",  # Edit this page
                "9600:RIGHT:120",  # Home's layout, then Library's
                "11000:DOWN:120", "11600:CONFIRM:120",  # the second slot's widgets, Streak chosen
                "13200:DOWN:120", "13800:CONFIRM:120",  # the next one: This week
                "15600:BACK:120", "18000:QUIT"]
        output = run_simulator(fs, input_script=";".join(edit), choice="none", timeout_s=30)
        assert "Saving Home page 1: layout 1" in output, "the edit saved no page"
        flags, layout, widgets = read_home_pages(fs)[0]
        expected = [HOME_WIDGET[name] for name in
                    ("current_book", "week", "week", "goal", "bookorbit", "also_reading")]
        assert (flags, layout, widgets) == (1, HOME_LAYOUT_LIBRARY, expected), (flags, layout, widgets)

        # The popup now offers Reset this page, after Edit.
        reset = [*TO_CUSTOMIZE, "7600:DOWN:120", "8400:CONFIRM:120", "11000:QUIT"]
        output = run_simulator(fs, input_script=";".join(reset), choice="none", timeout_s=20)
        assert "Ignoring unreadable Home pages" not in output
        flags, _, _ = read_home_pages(fs)[0]
        assert flags == 0, f"the page stayed customised (flags {flags})"


def timed(*steps: str | tuple[str, int], start: int = 3000, gap: int = 900) -> list[str]:
    """Input script steps a gap apart: a button, or (button, extra wait before it)."""
    script, at = [], start
    for step in steps:
        button, wait = step if isinstance(step, tuple) else (step, 0)
        at += wait
        script.append(f"{at}:{button}:120")
        at += gap
    return [*script, f"{at + 2000}:QUIT"]


def scenario_home_pages_and_layouts() -> None:
    """Customize adds a page after the one on screen, named from the keyboard and opened
    in the editor when it starts empty; renames it; draws a custom layout from the page's
    own, which the editor then offers after the built-in ones; refuses to delete a layout
    a page uses; deletes the page, then the layout."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        # Add a page > Empty page; the keyboard's OK (Up, then Left from the first key)
        # keeps "Page 2"; the editor opens on it: the current book in its first slot.
        add = timed("BACK", "UP", "UP", ("CONFIRM", 500), ("DOWN", 600), "CONFIRM", ("CONFIRM", 400),
                    ("UP", 1000), "LEFT", "CONFIRM", ("CONFIRM", 1200), ("DOWN", 600), "CONFIRM", ("BACK", 1000))
        output = run_simulator(fs, input_script=";".join(add), choice="none", timeout_s=40)
        assert "Adding Home page 2 (template 3)" in output, "Add a page added no empty page"
        assert "Saving Home page 2: layout 5" in output, "the new page did not open in the editor"
        pages = read_home_page_entries(fs)
        assert [p["template"] for p in pages] == [HOME_TEMPLATE[t] for t in ("home", "empty", "library", "stats")], \
            pages
        added = pages[1]
        assert (added["flags"], added["layout"], added["name"]) == (1, HOME_LAYOUT_MOSAIC, ""), added
        assert added["slots"] == [(HOME_WIDGET["current_book"], 0)], added

        # On that page: Rename types "1" (the first key) after "Page 2"; then Layouts, after
        # Edit, Rename, Reset, Move this page right, Add a page and Delete: New layout
        # copies its mosaic, whose first tile becomes a 1x1 (four rows up the size list,
        # from 2x2).
        rename = timed("RIGHT", ("BACK", 600), "UP", "UP", ("CONFIRM", 500), ("DOWN", 600), "CONFIRM",
                       ("CONFIRM", 1000), "UP", "LEFT", "CONFIRM",
                       ("BACK", 1500), ("CONFIRM", 500), ("DOWN", 600), "DOWN", "DOWN", "DOWN", "DOWN", "DOWN",
                       "CONFIRM",
                       ("CONFIRM", 400), ("CONFIRM", 1000), ("UP", 600), "UP", "UP", "CONFIRM", ("BACK", 800))
        output = run_simulator(fs, input_script=";".join(rename), choice="none", timeout_s=50)
        assert read_home_page_entries(fs)[1]["name"] == "Page 21", read_home_page_entries(fs)[1]
        assert "Saving custom layout 1: 6 tiles" in output, "the new layout was not saved"
        layouts = read_home_custom_layouts(fs)
        assert layouts[0][:2] == [(0, 0, 1, 1), (2, 0, 2, 2)], layouts[0]
        assert not any(layouts[1:]), layouts

        # Edit this page: six layouts on from the mosaic, Custom 1 follows Compact. Then
        # deleting Custom 1 (Layouts, the seventh choice of the page's Customize; Delete
        # this layout comes after Edit its tiles and Rename this layout) is refused.
        apply = timed("RIGHT", ("BACK", 600), "UP", "UP", ("CONFIRM", 500), ("CONFIRM", 600),
                      ("RIGHT", 1000), "RIGHT", "RIGHT", "RIGHT", "RIGHT", "RIGHT", ("BACK", 600),
                      ("BACK", 1500), ("CONFIRM", 500), ("DOWN", 600), "DOWN", "DOWN", "DOWN", "DOWN", "DOWN",
                      "CONFIRM",
                      ("CONFIRM", 400), ("DOWN", 400), "DOWN", "CONFIRM", ("CONFIRM", 400))
        output = run_simulator(fs, input_script=";".join(apply), choice="none", timeout_s=50)
        assert "Saving Home page 2: layout %d" % HOME_FIRST_CUSTOM_LAYOUT in output, "the page left its layout"
        assert "Keeping custom layout 1: a page uses it" in output, "Delete this layout was not refused"
        assert "Deleting custom layout" not in output, "a layout in use was deleted"
        assert read_home_custom_layouts(fs)[0], "the layout in use is gone"

        # Delete this page (the sixth choice; Cancel is selected first). The Stats page
        # takes its place on screen, and its Customize deletes the layout: Edit, Rename,
        # Add a page, Delete, Layouts.
        delete = timed("RIGHT", ("BACK", 600), "UP", "UP", ("CONFIRM", 500), ("DOWN", 600), "DOWN", "DOWN", "DOWN",
                       "DOWN", "CONFIRM", ("UP", 400), "CONFIRM",
                       ("BACK", 1500), ("CONFIRM", 500), ("DOWN", 600), "DOWN", "DOWN", "DOWN", "CONFIRM",
                       ("CONFIRM", 400), ("DOWN", 400), "DOWN", "CONFIRM")
        output = run_simulator(fs, input_script=";".join(delete), choice="none", timeout_s=50)
        assert "Deleting Home page 2" in output, "the page was not deleted"
        assert "Deleting custom layout 1" in output, "the layout no page uses was not deleted"
        pages = read_home_page_entries(fs)
        assert [p["template"] for p in pages] == [HOME_TEMPLATE[t] for t in ("home", "library", "stats")], pages
        assert not any(read_home_custom_layouts(fs)), read_home_custom_layouts(fs)


def scenario_home_move_rename_restore() -> None:
    """Customize moves the page on screen past the next one and opens again on the move,
    so Confirm moves it on; renames a layout, numbering a name another layout has; and
    restores the default three pages, once confirmed, without the layouts."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        centred = [(0, 0, 1, 1), (1, 0, 2, 1), (3, 0, 1, 1), (0, 1, 4, 2)]
        write_home_page_list(fs, [("home", ""), ("empty", "Alpha"), ("empty", "Beta"), ("empty", "Gamma")],
                             [(centred, ""), ([(0, 0, 4, 2)], "Custom 11")])
        # On Alpha: Edit, Rename, Move this page right, Add a page, Delete, Layouts, Restore.
        # Move right twice: the popup comes back on it; then Back closes it.
        move = timed("RIGHT", ("BACK", 600), "UP", "UP", ("CONFIRM", 500), ("DOWN", 600), "DOWN", "CONFIRM",
                     ("CONFIRM", 1200), ("BACK", 1200))
        output = run_simulator(fs, input_script=";".join(move), choice="none", timeout_s=40)
        assert "Moving Home page 2 to 3" in output and "Moving Home page 3 to 4" in output, \
            "Move this page right did not move Alpha twice"
        assert [e["name"] for e in read_home_page_entries(fs)] == ["", "Beta", "Gamma", "Alpha"], \
            read_home_page_entries(fs)

        # On Home: Edit, Add a page, Layouts > Custom 1 > Rename this layout. The keyboard
        # types "1" (its first key) after "Custom 1", which Custom 2 is called: a number then
        # sets it apart. OK is Up, then Left from the first key.
        rename = timed("BACK", "UP", "UP", ("CONFIRM", 500), ("DOWN", 600), "DOWN", "CONFIRM",
                       ("CONFIRM", 500), ("DOWN", 600), "CONFIRM", ("CONFIRM", 1200), "UP", "LEFT", "CONFIRM")
        output = run_simulator(fs, input_script=";".join(rename), choice="none", timeout_s=40)
        assert "Renaming custom layout 1" in output, "the layout was not renamed"
        names = read_home_custom_layout_names(fs)
        assert names[:2] == ["Custom 11 2", "Custom 11"], names
        assert read_home_custom_layouts(fs)[0] == centred, read_home_custom_layouts(fs)[0]

        # On Home: Restore the default pages, the fourth choice; Cancel is selected first.
        restore = timed("BACK", "UP", "UP", ("CONFIRM", 500), ("DOWN", 600), "DOWN", "DOWN", "CONFIRM",
                        ("UP", 600), "CONFIRM")
        output = run_simulator(fs, input_script=";".join(restore), choice="none", timeout_s=40)
        assert "Restoring the default Home pages" in output, "the default pages were not restored"
        entries = read_home_page_entries(fs)
        assert [(e["template"], e["flags"], e["name"]) for e in entries] == \
            [(HOME_TEMPLATE[t], 0, "") for t in ("home", "library", "stats")], entries
        assert not any(read_home_custom_layouts(fs)), read_home_custom_layouts(fs)


def post_home_pages(url: str, body: dict, path: str = "/api/home-pages") -> tuple[int, str, bytes]:
    """POSTs pages as the portal's Home Screen page does: (status, content type, body)."""
    request = urllib.request.Request(url + path, data=json.dumps(body).encode(), method="POST",
                                     headers={"Content-Type": "application/json"})
    try:
        response = urllib.request.urlopen(request, timeout=30)
    except urllib.error.HTTPError as error:
        response = error
    with response:
        return response.getcode(), response.headers.get("Content-Type", ""), response.read()


def scenario_home_portal_pages() -> None:
    """The portal's Home Screen page: GET /api/home-pages lists the pages and what the editor
    offers; a POST that breaks a rule is refused with the reason, two pages or layouts of
    the same name included; one that holds is saved, a page and a named layout added and
    the pages reordered; and the preview is the device's own drawing of a page, a 1-bit BMP
    of the panel, which Home then shows. A hotspot cannot refresh the collections and
    SmartScopes; joined to a network, the portal fetches and saves them itself."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        with file_transfer_portal(fs) as url:
            with urllib.request.urlopen(url + "/api/home-pages", timeout=20) as response:
                offered = json.load(response)
            assert offered["theme"] and offered["preview"], offered
            assert [p["template"] for p in offered["pages"]] == [0, 1, 2], offered["pages"]
            assert len(offered["builtIn"]) == 11 and len(offered["layouts"]) == HOME_CUSTOM_LAYOUTS, offered
            assert HOME_WIDGET["shelf"] not in [w["id"] for w in offered["widgets"]], offered["widgets"]
            assert not offered["refresh"], "a hotspot offers to refresh the lists"
            status, _, reason = post_home_pages(url, {}, "/api/home-pages/refresh-lists")
            assert status == 503, (status, reason)

            weekend = {"template": HOME_TEMPLATE["empty"], "custom": True, "name": "Weekend",
                       "layout": HOME_FIRST_CUSTOM_LAYOUT,
                       "slots": [{"w": HOME_WIDGET["streak"]},
                                 {"w": HOME_WIDGET["shelf"], "s": {"k": 3, "i": "c-12", "n": "Holidays"}}]}
            pages = [{"template": 0, "custom": False}, weekend, {"template": 2, "custom": False},
                     {"template": 1, "custom": False}]
            bands = [[0, 0, 4, 2], [0, 2, 4, 2]]
            status, _, reason = post_home_pages(url, {"pages": pages,
                                                      "layouts": [{"tiles": [[0, 0, 4, 2], [2, 1, 2, 2]]}]})
            assert (status, reason) == (400, b"A layout's tiles overlap"), (status, reason)
            status, _, reason = post_home_pages(url, {"pages": pages, "layouts": [{"tiles": [[3, 0, 2, 1]]}]})
            assert (status, reason) == (400, b"A layout's tile is out of place"), (status, reason)
            # Names read the same whatever their case; an unnamed Library page is "Library".
            twins = [pages[0], dict(weekend, name="library"), pages[2], pages[3]]
            status, _, reason = post_home_pages(url, {"pages": twins, "layouts": [{"name": "", "tiles": bands}]})
            assert (status, reason) == (400, b"Two pages have the same name"), (status, reason)
            for taken in ["Mosaic", "custom 2"]:
                status, _, reason = post_home_pages(url, {"pages": pages, "layouts": [{"name": taken, "tiles": bands}]})
                assert (status, reason) == (400, b"Two layouts have the same name"), (taken, status, reason)
            # The preview draws what a save would refuse.
            status, kind, _ = post_home_pages(url, {"pages": twins, "layouts": [{"name": "", "tiles": bands}]},
                                              "/api/home-pages/preview?page=1")
            assert (status, kind) == (200, "image/bmp"), (status, kind)
            crowded = dict(weekend, layout=10, slots=[{"w": HOME_WIDGET["shelf"], "s": {"k": 3, "i": f"c-{i}",
                                                                                        "n": "x"}}
                                                       for i in range(6)])
            status, _, reason = post_home_pages(url, {"pages": [pages[0], crowded, pages[3]], "layouts": []})
            assert (status, reason) == (400, b"At most six different shelves"), (status, reason)

            # A two-wide tile starts on any column it fits from: 1x1, 2x1, 1x1 in a row.
            centred = [[0, 0, 1, 1], [1, 0, 2, 1], [3, 0, 1, 1], [0, 1, 4, 2]]
            body = {"pages": pages, "layouts": [{"name": "Two bands", "tiles": bands}, {"name": "Lost", "tiles": []},
                                                {"name": "Centred", "tiles": centred}]}
            status, _, reason = post_home_pages(url, body)
            assert status == 200, (status, reason)
            status, kind, image = post_home_pages(url, body, "/api/home-pages/preview?page=1")
            assert (status, kind) == (200, "image/bmp"), (status, kind, image[:80])
            # 800 rows of 480 pixels, 60 bytes each, after the 62-byte header and palette.
            assert image[:2] == b"BM" and len(image) == 62 + 800 * 60, len(image)

        entries = read_home_page_entries(fs)
        assert [e["template"] for e in entries] == [0, 3, 2, 1], entries
        saved = entries[1]
        assert (saved["flags"], saved["name"], saved["layout"]) == (1, "Weekend", HOME_FIRST_CUSTOM_LAYOUT), saved
        assert [w for w, _ in saved["slots"]] == [HOME_WIDGET["streak"], HOME_WIDGET["shelf"]], saved
        shelf = read_home_page_shelves(fs)[saved["slots"][1][1]]
        assert (shelf["kind"], shelf["sourceId"], shelf["name"]) == (3, "c-12", "Holidays"), shelf
        layouts = read_home_custom_layouts(fs)
        assert layouts[0] == [(0, 0, 4, 2), (0, 2, 4, 2)], layouts
        assert layouts[2] == [tuple(tile) for tile in centred], layouts
        # A layout without tiles is free, and nameless.
        assert read_home_custom_layout_names(fs) == ["Two bands", "", "Centred", "", ""], \
            read_home_custom_layout_names(fs)

        output = run_simulator(fs, input_script="3000:RIGHT:120;5000:QUIT", choice="none", timeout_s=20)
        assert "Ignoring unreadable Home pages" not in output and "unknown layout" not in output, \
            "Home did not read the pages the portal saved"

        with file_transfer_portal(fs, join=True) as url:
            with urllib.request.urlopen(url + "/api/home-pages", timeout=20) as response:
                offered = json.load(response)
            assert offered["refresh"], "a joined portal does not offer to refresh the lists"
            assert offered["layouts"][0] == {"name": "Two bands", "tiles": bands}, offered["layouts"][0]
            status, kind, answer = post_home_pages(url, {}, "/api/home-pages/refresh-lists")
            assert (status, kind) == (200, "application/json"), (status, answer)
        options = {(o["k"], o["i"]) for o in json.loads(answer)["options"]}
        expected = {(HOME_SHELF_KIND["collection"], str(manifest["collection"]["id"])),
                    (HOME_SHELF_KIND["smart_scope"], str(manifest["smart_scope"]["id"]))}
        assert expected <= options, (expected, options)
        assert (fs.crosspoint / "bookorbit_home_shelves.bin").exists(), "the refreshed lists were not saved"


def scenario_home_download_returns_home() -> None:
    """A book downloaded from a BookOrbit Home shelf ends on Home, not on a catalog listing."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        run_simulator(fs, input_script=HOME_TILE_SYNC, choice="none", timeout_s=14)
        assert home_snapshot_header(fs) is not None, "the tile wrote no Home snapshot"

        # Library page, then its first stop: the first Discover cover, not on the card yet.
        output = run_simulator(fs, input_script="3000:RIGHT:120;4500:CONFIRM:120", choice="none", timeout_s=60)
        assert "Restarting into the download of book" in output, "the shelf book did not start a download"
        downloaded = output.index("Downloading file")
        after = output[downloaded:]
        assert "Card space read" in after, "Home did not open after the download"
        assert "Listing page" not in after, "the download went back to a catalog listing"
        assert not (fs.crosspoint / "bookorbit_download.json").exists(), "the download was left to resume"


def scenario_home_also_reading_link() -> None:
    """The BookOrbit Home's "All (N) >" link opens the catalog on Continue reading, over
    the root that Back returns to, and N is that listing's total as the sync counted it."""
    manifest, _ = load_seed()
    reading_total = sim_device(manifest).catalog_page(size=1, format="epub", readStatus="reading")["total"]
    with sd_card(manifest) as fs:
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT)
        run_simulator(fs, input_script=HOME_TILE_SYNC, choice="none", timeout_s=14)
        assert home_snapshot_header(fs) is not None, "the tile wrote no Home snapshot"
        assert home_snapshot_continue_total(fs) == reading_total, \
            f"snapshot counts {home_snapshot_continue_total(fs)} books in progress, the server {reading_total}"

        # Without books the link is the page's third stop, after the BookOrbit tile.
        script = ";".join(["3000:DOWN:120", "3500:DOWN:120", "4500:CONFIRM:120", "14000:QUIT"])
        run_simulator(fs, input_script=script, choice="none", timeout_s=40)

        caches = fs.list_caches()
        assert any("sections" in c for c in caches), "the catalog root was never loaded"
        listings = set(listings_by_key(caches, 2, 4))  # (sort, readStatus)
        assert listings == {("recently_read", "reading")}, f"the link did not open Continue reading: {listings}"


def scenario_home_shelf_sources() -> None:
    """The BookOrbit Home's shelves list their slots' sources. Before Customize, the Library
    page lists what bookorbit.json chose: a collection and the want-to-read shelf. Refresh
    lists, in BookOrbit Sync > Home, restarts into its own network boot and saves the
    server's collections and SmartScopes; Customize then makes the top shelf the SmartScope,
    picked from that list, and saving syncs the Home, whose snapshot lists the scope's books
    beside the want-to-read shelf."""
    manifest, _ = load_seed()
    server = sim_device(manifest)
    collection, scope = manifest["collection"], manifest["smart_scope"]

    def listing_ids(**params) -> set[int]:
        return {b["id"] for b in server.catalog_page(size=50, format="epub", **params)["items"]}

    collection_ids = listing_ids(collectionId=collection["id"])
    scope_ids = listing_ids(smartScopeId=scope["id"])
    want_ids = set(want_to_read_epubs(server))
    assert collection_ids and scope_ids and want_ids, "the seed has no books to shelve"

    with sd_card(manifest) as fs:  # no open book: Power opens BookOrbit Sync
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
        # Each shelf is "kind:id:name"; only a collection or SmartScope has an id and name.
        fs.update_bookorbit(homeShelfTop=f"{HOME_SHELF_KIND['collection']}:{collection['id']}:{collection['name']}",
                            homeShelfBottom=f"{HOME_SHELF_KIND['want_to_read']}::")

        run_simulator(fs, input_script=HOME_TILE_SYNC, choice="none", timeout_s=14)
        top, bottom = home_snapshot_shelves(fs)
        assert top["kind"] == HOME_SHELF_KIND["collection"] and top["sourceId"] == str(collection["id"]), \
            f"the top shelf does not list the collection: {top}"
        assert top["name"] == collection["name"], f"the collection shelf lost its name: {top}"
        assert set(top["ids"]) <= collection_ids and len(top["ids"]) == min(4, len(collection_ids)), \
            f"collection shelf {top['ids']} is not the collection's {collection_ids}"
        assert bottom["kind"] == HOME_SHELF_KIND["want_to_read"], f"the bottom shelf is not Want to read: {bottom}"
        assert set(bottom["ids"]) <= want_ids and len(bottom["ids"]) == min(4, len(want_ids)), \
            f"want-to-read shelf {bottom['ids']} is not the server's {want_ids}"

        # Power (BookOrbit Sync without a book) opens its settings; Up wraps to Home, the
        # last row, whose page holds Refresh lists alone: it restarts into the shelves'
        # boot, which fetches, and Back from there restarts to Home.
        script = "3000:POWER:120;4500:UP:120;5500:CONFIRM:120;6500:CONFIRM:120"
        output = run_simulator(fs, input_script=script, choice="none", timeout_s=30,
                               after_reboot_script="9000:BACK:120")
        assert "Saved 3 shelf options" in output, "Refresh lists did not save both collections and the scope"

        # The Library page's Customize > Edit this page: its top shelf's widget list opens
        # on Collection; Down to SmartScope, whose list opens on its first entry, the scope.
        # Back saves the page and syncs the Home for the new shelf.
        edit = ["3000:RIGHT:120", "4500:BACK:120", "5500:UP:120", "6100:UP:120", "7500:CONFIRM:120",
                "9000:CONFIRM:120",  # Edit this page
                "10500:CONFIRM:120",  # the top shelf's widgets
                "12000:DOWN:120", "12600:CONFIRM:120",  # SmartScope
                "14500:CONFIRM:120",  # the scope
                "16500:BACK:120"]
        output = run_simulator(fs, input_script=";".join(edit), choice="none", timeout_s=45)
        assert "Saving Home page 2: layout 1" in output, "the Library page was not saved"
        assert "Home shelves changed: syncing the Home" in output, "saving the new shelf did not sync the Home"

        flags, _, slots = read_home_page_slots(fs)[1]
        assert flags & 1, f"the Library page is not customised (flags {flags})"
        (top_widget, top_shelf), (bottom_widget, bottom_shelf) = slots[0], slots[1]
        assert (top_widget, bottom_widget) == (HOME_WIDGET["shelf"], HOME_WIDGET["shelf"]), slots
        assert bottom_shelf == HOME_DEFAULT_BOTTOM_SHELF, f"the bottom shelf left the settings' own: {slots}"
        saved = read_home_page_shelves(fs)[top_shelf]
        assert (saved["kind"], saved["sourceId"], saved["name"]) == \
            (HOME_SHELF_KIND["smart_scope"], str(scope["id"]), scope["name"]), f"the top shelf is not the scope: {saved}"

        shelves = home_snapshot_shelves(fs)
        assert len(shelves) == 2, f"the snapshot lists {len(shelves)} shelves: {shelves}"
        top, bottom = shelves
        assert top["kind"] == HOME_SHELF_KIND["smart_scope"] and top["sourceId"] == str(scope["id"]), \
            f"the Home sync did not follow the new top shelf: {top}"
        assert set(top["ids"]) <= scope_ids and len(top["ids"]) == min(4, len(scope_ids)), \
            f"scope shelf {top['ids']} is not the scope's {scope_ids}"
        assert bottom["kind"] == HOME_SHELF_KIND["want_to_read"], f"the bottom shelf changed: {bottom}"


def scenario_sleep_sync_refreshes_home() -> None:
    """Sync on Sleep also refreshes the Home snapshot, but only under the BookOrbit theme."""
    manifest, _ = load_seed()
    for theme, expected in ((UI_THEME_BOOKORBIT, True), (None, False)):
        with sd_card(manifest) as fs:
            fs.enable_sync_on_sleep()
            if theme is not None:
                fs.update_settings(uiTheme=theme)
            fs.open_book(manifest["progress"][2], progress=(4, 0, 1))
            sleep_sync(fs)
            refreshed = home_snapshot_header(fs) is not None
            assert refreshed == expected, f"theme {theme}: Home snapshot written={refreshed}, expected={expected}"


def scenario_sleep_sync_failure_keeps_home() -> None:
    """A sleep sync that fails for the book leaves the Home snapshot alone: the tile dates
    the snapshot as the last sync, so refreshing it would report the failed sync as done.
    The server's progress endpoint fails while its dashboard still answers."""
    manifest, _ = load_seed()

    with sd_card(manifest) as fs, server_with_failing_progress() as url:
        fs.enable_sync_on_sleep()
        fs.update_bookorbit(serverUrl=url)
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
        fs.open_book(manifest["progress"][2], progress=(4, 0, 1))

        output = sleep_sync(fs)
        assert "Restarting into the BookOrbit sleep sync" in output, "sleep did not hand over to the sleep sync"
        assert "Sleep sync over (state=%d)" % BOOKORBIT_SYNC_FAILED in output, "the sleep sync did not fail"
        assert home_snapshot_header(fs) is None, "a failed sleep sync wrote a Home snapshot"


def scenario_collection_picker_lazy_load() -> None:
    """Entering either checklist fetches both lists once for this visit."""
    manifest, _ = load_seed()
    requested = []

    def record(path):
        if "/plugin/catalog/sections/" in path:
            requested.append(path.split("/sections/")[1].split("?")[0])
        return path

    with sd_card(manifest) as fs, server_rewriting_requests(record) as url:
        fs.update_bookorbit(serverUrl=url)
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=42)
        shortcut = "3000:POWER:120"
        for first, switch in (("", "DOWN"), ("1000:DOWN:120;", "UP")):
            requested.clear()
            # Return through the root and enter the other checklist on the same visit.
            output = run_simulator(fs, shortcut, choice="none", timeout_s=13,
                                   after_reboot_script=first + "1700:CONFIRM:120;4000:BACK:120;"
                                                       + f"4700:{switch}:120;5400:CONFIRM:120;6600:QUIT")
            assert requested == ["collections", "smart-scopes"], requested
            assert output.count("Entering activity: WifiSelection") == 1


def scenario_collection_sync_membership() -> None:
    """The dedicated action reconciles selected sources and preserves the snapshot on failure.
    Refreshing Home scans the card without installing collection members."""
    manifest, _ = load_seed()
    server = sim_device(manifest)
    sources = [{"kind": kind, "id": str(manifest[key]["id"]), "name": manifest[key]["name"]}
               for kind, key in (("collections", "collection"), ("smart-scopes", "smart_scope"))]
    source_books = []
    for param, source in zip(("collectionId", "smartScopeId"), sources):
        page = server.catalog_page(size=50, format="epub", **{param: source["id"]})
        source_books.append(sorted(book["id"] for book in page["items"]))
    expected = set().union(*source_books)
    # The server assigns IDs during ingestion. Reserve distinct positions for the USB copy,
    # the old copy to update, and the missing download at the end of the collection.
    shelf = source_books[0]
    seed_books = {title: book for book in manifest["collection"]["books"]
                  for title in (book["title"], Path(book["file"]).stem)}
    manual = seed_books[server.catalog_book_detail(shelf[0])["title"]]
    changed_id = shelf[1]
    catalog_title = server.catalog_book_detail(changed_id)["title"]
    changed = seed_books[catalog_title]
    shortcut = "3000:POWER:120"
    requested_lists = []
    failure = None
    legacy = False

    def rewrite(path):
        if "/plugin/catalog/sections/" in path:
            requested_lists.append(path.split("/sections/")[1].split("?")[0])
        if failure and failure in path:
            return None
        if legacy and "/plugin/version" in path:
            return "/api/v1/koreader/plugin/absent-version"
        if "/plugin/catalog/manifest?" in path and ("collectionId=" in path or "smartScopeId=" in path):
            return path.replace("size=12&", "size=2&")
        return path

    with sd_card(manifest) as fs, server_rewriting_requests(rewrite) as url:
        fs.update_bookorbit(serverUrl=url)
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=42)

        def run(timeout=12, script=None, action=shortcut):
            return run_simulator(fs, action, choice="none", timeout_s=timeout, after_reboot_script=script)

        # The root stays offline, and Back discards the deletion toggle.
        output = run(script="3500:DOWN:120;4100:DOWN:120;4700:CONFIRM:120;5300:BACK:120")
        assert "Entering activity: BookOrbitSettings" in output and "Entering activity: WifiSelection" not in output
        assert not requested_lists and not list(fs.crosspoint.glob("collections_*/sources.json"))

        # Select an entry in each group, turn deletion off, then save.
        events = ("CONFIRM", "CONFIRM", "BACK", "DOWN", "CONFIRM", "CONFIRM", "BACK", "DOWN", "CONFIRM", "DOWN", "CONFIRM")
        run(18, ";".join(f"{3500 + 600 * i}:{event}:120" for i, event in enumerate(events)))
        assert requested_lists == ["collections", "smart-scopes"], requested_lists
        selection, = fs.crosspoint.glob("collections_*/sources.json")
        snapshot = selection.with_name("members.bin")
        saved = json.loads(selection.read_text())
        assert [source["kind"] for source in saved["sources"]] == ["collections", "smart-scopes"]
        assert saved["sources"][1] == sources[1] and saved["deleteOnRemoval"] is False

        def select(entries):
            selection.write_text(json.dumps(dict(saved, sources=entries)))

        select(sources)
        sideload = fs.place(LIBRARY / manual["file"], "/Read/manual.epub")
        run(22, action=HOME_TILE_SYNC)
        assert home_snapshot_header(fs) is not None and not snapshot.exists(), "Home should refresh without collection sync"
        assert {book for book, _, _ in read_download_index(fs.download_index, url) if book in expected} == {shelf[0]}
        output = run(22)
        paths = {book: fs.path(path) for book, path, _ in read_download_index(fs.download_index, url) if book in expected}
        assert set(paths) == expected and sideload in paths.values()
        assert f"{len(expected) - 1} downloaded · 0 removed · 0 deferred" in output
        assert f"{sources[1]['name']} (2/2)" in output and "Already synced" not in output

        baseline, local = snapshot.read_bytes(), paths[changed_id]
        assert struct.unpack_from("<4sI", baseline) == (b"BOC1", len(expected))
        old_copy, old_hash = local.read_bytes(), partial_md5(local)
        write_progress_bin(fs.book_state_dir(local) / "progress.bin", 2, 1, 8)
        write_bookmark_store(fs.bookmarks_store(old_hash), changed["title"], changed["author"],
                             "/" + local.relative_to(fs.fs).as_posix(),
                             [{"spine": 2, "timestamp": 1700000000, "snippet": "Before the library rewrite"}])
        before = read_bookmark_store(fs.bookmarks_store(old_hash))
        rewrite_book_file(manifest, changed)

        for failure, timeout in (("cursor=", 12), ("/plugin/catalog/files/", 18)):
            output = run(timeout)
            assert "Collection sync stopped" in output and "0 downloaded · 0 removed" in output
            assert "Getting progress:" not in output and all(path.exists() for path in paths.values())
            assert snapshot.read_bytes() == baseline and local.read_bytes() == old_copy
        failure = None

        assert "1 downloaded · 0 removed · 0 deferred" in run(22)
        current_hash = partial_md5(local)
        assert current_hash != old_hash
        assert (fs.book_state_dir(local) / "progress.bin").read_bytes() == struct.pack("<HHH", 2, 1, 8)
        assert read_bookmark_store(fs.bookmarks_store(current_hash)) == before
        # A stale USB copy depends on a batched match, even while later jobs can download immediately.
        snapshot.unlink()
        local.write_bytes(old_copy)
        missing = paths[shelf[-1]]
        missing.unlink()
        output = run(15)
        assert "2 downloaded · 0 removed · 0 deferred" in output and partial_md5(local) == current_hash
        assert missing.is_file()
        assert f"Book 2/{len(shelf)} · Updating... · {catalog_title}" in output
        assert f"Book {len(shelf)}/{len(shelf)} · Downloading... · " in output
        shelf_heading = re.escape(f"{sources[0]['name']} (1/2) Book ")
        positions = [int(n) for n in re.findall(shelf_heading + rf"(\d+)/{len(shelf)} ·", output)]
        assert positions and positions == sorted(positions), f"Collection book counter went backwards: {positions}"
        fs.write_sync_marker(current_hash, 1700000000, (2, 1, 8))

        # Removing one of the overlapping sources leaves all books in the other.
        select(sources[1:])
        output = run()
        assert f"{sources[1]['name']} (1/1) Book 1/{len(source_books[1])} · " in output
        assert "Already synced" in output and all(path.exists() for path in paths.values())
        baseline = snapshot.read_bytes()

        select([dict(sources[0], id="2147483647")])
        assert "Unavailable " + sources[0]["name"] in run()
        assert snapshot.read_bytes() == baseline and all(path.exists() for path in paths.values())

        # A completed sync with deletion off forgets departures without removing their EPUBs.
        select([])
        assert "0 downloaded · 0 removed · 0 deferred" in run()
        assert struct.unpack_from("<4sI", snapshot.read_bytes()) == (b"BOC1", 0)
        assert all(path.exists() for path in paths.values())

        # Restore membership and exercise the deletion default for older selections.
        del saved["deleteOnRemoval"]
        snapshot.write_bytes(baseline)
        resume = local
        replaced, pending, *owned = (path for path in paths.values() if path not in (sideload, resume))
        # A different book at the old path remains a collision. The identified USB copy is eligible.
        replaced.write_bytes(sideload.read_bytes())
        fs.set_open_book("/" + resume.relative_to(fs.fs).as_posix())
        progress = fs.book_state_dir(pending) / "progress.bin"
        write_progress_bin(progress, 4, 1, 10)
        legacy = True
        empty = manifest["empty_collection"]
        select([dict(kind="collections", id=str(empty["id"]), name=empty["name"])])
        output = run()
        assert f"0 downloaded · {len(owned) + 1} removed · 3 deferred" in output
        assert f"Delete · {sideload.name}" in output and "Already synced" not in output
        assert not sideload.exists() and all(p.exists() for p in (replaced, pending, progress, resume))
        assert all(not path.exists() for path in owned)

        # Per-book sync acknowledges new bookmarks even after the download index forgets the EPUB.
        pending_hash = partial_md5(pending)
        pending_path = "/" + pending.relative_to(fs.fs).as_posix()
        write_download_index(fs.download_index, url,
                             [entry for entry in read_download_index(fs.download_index, url) if entry[1] != pending_path],
                             version=2)
        epoch = 1700000001
        bookmarks = fs.bookmarks_store(pending_hash)
        write_bookmark_store(bookmarks, "", "", pending_path,
                             [{"spine": 2, "timestamp": epoch, "paragraph": 1, "snippet": "Local bookmark"}])
        write_bob_store(fs.bookmark_sync_store(pending_hash), 0, [{
            "timestamp": epoch, "identityEpoch": epoch, "spine": 2, "pos": "/body/DocFragment[3]/body/p[1]/text().0",
        }])
        fs.set_open_book(pending_path)
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_SYNC)
        sync(fs, "upload", timeout_s=22)
        assert hashlib.md5(bookmarks.read_bytes()).hexdigest().encode() in snapshot.read_bytes()

        # Once the pending progress is acknowledged too, an explicit clear can release its EPUB.
        fs.set_open_book("/" + resume.relative_to(fs.fs).as_posix())
        fs.update_settings(shortPwrBtn=42)
        fs.write_sync_marker(pending_hash, 1700000000, (4, 1, 10))
        select([])
        assert "0 downloaded · 1 removed · 1 deferred" in run()
        assert not pending.exists() and all(p.exists() for p in (replaced, progress, resume))
