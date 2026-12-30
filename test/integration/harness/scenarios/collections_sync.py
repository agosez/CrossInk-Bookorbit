"""BookOrbit collection sync: the picker, and the card following the chosen collections and
SmartScopes."""

from __future__ import annotations

import hashlib
import json
import re
import struct
import time
from contextlib import contextmanager
from pathlib import Path

from formats import (read_bookmark_store, read_collection_members, read_download_index, read_skipped_books,
                     write_bob_store, write_bookmark_store, write_download_index, write_progress_bin)
from kosync import partial_md5, request_json
from scenarios.home import home_snapshot_header
from server import admin_book, load_seed, rewrite_book_file, server_rewriting_requests, sim_device, unreachable_server
from sim import (HOME_TILE_SYNC, LIBRARY, SHORT_PWRBTN_BOOKORBIT_COLLECTIONS, SHORT_PWRBTN_BOOKORBIT_SYNC,
                 UI_THEME_BOOKORBIT, run_simulator, sd_card, sleep_sync, sync)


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
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)
        shortcut = "3000:POWER:120"
        for first, switch in (("", "DOWN"), ("1000:DOWN:120;", "UP")):
            requested.clear()
            # Return through the root and enter the other checklist on the same visit.
            output = run_simulator(fs, shortcut, choice="none", timeout_s=13,
                                   after_reboot_script=first + "1700:CONFIRM:120;4000:BACK:120;"
                                                       + f"4700:{switch}:120;5400:CONFIRM:120;6600:QUIT")
            assert requested == ["collections", "smart-scopes"], requested
            assert output.count("Entering activity: WifiSelection") == 1


def scenario_collection_picker_keeps_each_change() -> None:
    """No row saves the choices: each is on the card as soon as it is made, and Back only leaves."""
    manifest, _ = load_seed()
    with collection_card(manifest, lambda path: path) as card:
        choices = card.folder / "sources.json"
        assert not choices.exists(), "the card starts with a choice"
        # Into the collections, tick the first, back to the root.
        tick = "1700:CONFIRM:120;4000:CONFIRM:120;4700:BACK:120;"
        run_simulator(card.fs, SHORTCUT, choice="none", timeout_s=13, after_reboot_script=tick + "5400:QUIT")
        saved = json.loads(choices.read_text())
        assert len(saved["sources"]) == 1 and not saved["deleteOnRemoval"], saved
        choices.unlink()  # or the shortcut would sync instead of opening the picker
        # The same, then Delete on Removal and Sync Automatically, and straight out.
        run_simulator(card.fs, SHORTCUT, choice="none", timeout_s=15,
                      after_reboot_script=tick + "5400:DOWN:120;6000:DOWN:120;6600:CONFIRM:120;"
                                                 "7200:DOWN:120;7800:CONFIRM:120;8500:QUIT")
        saved = json.loads(choices.read_text())
        assert len(saved["sources"]) == 1 and saved["deleteOnRemoval"] and saved["automatic"], saved


SHORTCUT = "3000:POWER:120"
# Logged once the run has written everything it had to.
RUN_OVER = "Collection sync over"


class CollectionCard:
    """A card whose collection sync is set up, on the seeded server seen through `rewrite`."""

    def __init__(self, fs, url: str, manifest: dict) -> None:
        self.fs, self.url, self.manifest = fs, url, manifest
        user = manifest["kosync"]["username"]
        self.folder = fs.crosspoint / ("collections_" + hashlib.md5(f"{url}\n{user}".encode()).hexdigest())
        self.snapshot = self.folder / "members.bin"

    def choose(self, *sources: dict, delete: bool, automatic: bool = False) -> None:
        self.folder.mkdir(exist_ok=True)
        (self.folder / "sources.json").write_text(json.dumps({
            "version": 1, "server": self.url, "user": self.manifest["kosync"]["username"],
            "deleteOnRemoval": delete, "automatic": automatic,
            "sources": [dict(kind=s.get("kind", "collections"), id=str(s["id"]), name=s["name"])
                        for s in sources]}))

    def run(self, timeout_s: int = 60) -> str:
        output = run_simulator(self.fs, SHORTCUT, choice="none", timeout_s=timeout_s, until=RUN_OVER)
        assert RUN_OVER in output, "the collection sync never ended"
        return output

    def members(self) -> dict[int, dict]:
        return read_collection_members(self.snapshot)


@contextmanager
def collection_card(manifest: dict, rewrite):
    with sd_card(manifest) as fs, server_rewriting_requests(rewrite) as url:
        fs.update_bookorbit(serverUrl=url)
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)
        yield CollectionCard(fs, url, manifest)


def shelf_books(manifest: dict) -> list[int]:
    """The seeded collection's EPUBs, in the order a sync takes them: by id."""
    page = sim_device(manifest).catalog_page(size=50, format="epub", collectionId=manifest["collection"]["id"])
    return sorted(book["id"] for book in page["items"])


@contextmanager
def scope_of(manifest: dict, book_id: int):
    """A SmartScope listing that one book, gone with the scenario."""
    admin, _ = admin_book(manifest, seeded_file(manifest, book_id))
    name = "Removal Scope"
    # Through a collection: titles and authors are indexed too late after the seed.
    shelf_id = admin.ensure_collection(name, "book", [book_id])
    scope_id = admin.ensure_smart_scope(
        name, "sparkles", [{"type": "rule", "field": "collection", "operator": "includesAny", "value": [name]}])
    try:
        yield {"kind": "smart-scopes", "id": scope_id, "name": name}
    finally:
        for path in (f"/smart-scopes/{scope_id}", f"/collections/{shelf_id}"):
            request_json("DELETE", admin.api(path), admin._headers(), ok=(200, 204))


def seeded_file(manifest: dict, book_id: int) -> dict:
    title = sim_device(manifest).catalog_book_detail(book_id)["title"]
    return next(b for b in manifest["collection"]["books"] if title in (b["title"], Path(b["file"]).stem))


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
    requested_lists = []
    failure = None

    def rewrite(path):
        if "/plugin/catalog/sections/" in path:
            requested_lists.append(path.split("/sections/")[1].split("?")[0])
        if failure and failure in path:
            return None
        if "/plugin/catalog/manifest?" in path and ("collectionId=" in path or "smartScopeId=" in path):
            return path.replace("size=12&", "size=2&")
        return path

    with sd_card(manifest) as fs, server_rewriting_requests(rewrite) as url:
        fs.update_bookorbit(serverUrl=url)
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)

        def run(timeout=60, script=None, action=SHORTCUT, until=RUN_OVER):
            return run_simulator(fs, action, choice="none", timeout_s=timeout, after_reboot_script=script, until=until)

        # The root stays offline, and keeps the deletion toggle without a server to ask.
        output = run(12, script="3500:DOWN:120;4100:DOWN:120;4700:CONFIRM:120;5300:BACK:120", until=None)
        assert "Entering activity: BookOrbitSettings" in output and "Entering activity: WifiSelection" not in output
        selection, = fs.crosspoint.glob("collections_*/sources.json")
        saved = json.loads(selection.read_text())
        assert not requested_lists and not saved["sources"] and saved["deleteOnRemoval"], saved
        selection.unlink()

        # Select an entry in each group, then turn deletion on: no row saves, each choice is kept as it is made.
        events = ("CONFIRM", "CONFIRM", "BACK", "DOWN", "CONFIRM", "CONFIRM", "BACK", "DOWN", "CONFIRM")
        run(18, ";".join(f"{3500 + 600 * i}:{event}:120" for i, event in enumerate(events)), until=None)
        assert requested_lists == ["collections", "smart-scopes"], requested_lists
        snapshot = selection.with_name("members.bin")
        saved = json.loads(selection.read_text())
        assert [source["kind"] for source in saved["sources"]] == ["collections", "smart-scopes"]
        assert saved["sources"][1] == sources[1] and saved["deleteOnRemoval"] is True

        # Older selections and the rest of this scenario leave it to its default: off.
        del saved["deleteOnRemoval"]

        def select(entries):
            selection.write_text(json.dumps(dict(saved, sources=entries)))

        select(sources)
        sideload = fs.place(LIBRARY / manual["file"], "/Read/manual.epub")
        run(22, action=HOME_TILE_SYNC, until=None)
        assert home_snapshot_header(fs) is not None and not snapshot.exists(), "Home should refresh without collection sync"
        assert {book for book, _, _ in read_download_index(fs.download_index, url) if book in expected} == {shelf[0]}
        output = run()
        paths = {book: fs.path(path) for book, path, _ in read_download_index(fs.download_index, url) if book in expected}
        assert set(paths) == expected and sideload in paths.values()
        assert f"{len(expected) - 1} downloaded · 0 removed · 0 deferred" in output
        assert f"{sources[1]['name']} (2/2)" in output and "Already synced" not in output

        baseline, local = snapshot.read_bytes(), paths[changed_id]
        members = read_collection_members(snapshot)
        assert {book for book, member in members.items() if not member["downloaded"]} == {shelf[0]}, members
        assert set(members) == expected
        old_copy, old_hash = local.read_bytes(), partial_md5(local)
        write_progress_bin(fs.book_state_dir(local) / "progress.bin", 2, 1, 8)
        write_bookmark_store(fs.bookmarks_store(old_hash), changed["title"], changed["author"],
                             "/" + local.relative_to(fs.fs).as_posix(),
                             [{"spine": 2, "timestamp": 1700000000, "snippet": "Before the library rewrite"}])
        before = read_bookmark_store(fs.bookmarks_store(old_hash))
        rewrite_book_file(manifest, changed)

        for failure, outcome in (("cursor=", "0 deferred Sync failed"),
                                 ("/plugin/catalog/files/", f"1 deferred Download failed: {catalog_title}")):
            output = run()
            assert f"0 downloaded · 0 removed · {outcome}" in output
            assert "Getting progress:" not in output and all(path.exists() for path in paths.values())
            assert snapshot.read_bytes() == baseline and local.read_bytes() == old_copy
        failure = None

        assert "1 downloaded · 0 removed · 0 deferred" in run()
        current_hash = partial_md5(local)
        assert current_hash != old_hash
        assert (fs.book_state_dir(local) / "progress.bin").read_bytes() == struct.pack("<HHH", 2, 1, 8)
        assert read_bookmark_store(fs.bookmarks_store(current_hash)) == before
        # A stale USB copy depends on a batched match, even while later jobs can download immediately.
        # The seeded file: the server outdates it for good, but takes a copy from between two re-runs.
        snapshot.unlink()
        local.write_bytes((LIBRARY / changed["file"]).read_bytes())
        missing = paths[shelf[-1]]
        missing.unlink()
        output = run()
        assert "2 downloaded · 0 removed · 0 deferred" in output and partial_md5(local) == current_hash
        assert missing.is_file()
        assert f"{catalog_title} 2/{len(shelf)}" in output
        shelf_heading = re.escape(f"{sources[0]['name']} (1/2) ")
        positions = [int(n) for n in re.findall(shelf_heading + rf"[^\n]+ (\d+)/{len(shelf)}$", output, re.MULTILINE)]
        assert positions and positions[-1] == len(shelf) and positions == sorted(positions), positions

        # Removing one of the overlapping sources leaves all books in the other.
        select(sources[1:])
        output = run()
        scope_heading = re.escape(f"{sources[1]['name']} (1/1) ")
        assert re.search(scope_heading + rf"[^\n]+ 1/{len(source_books[1])}$", output, re.MULTILINE)
        assert "Already synced" in output and all(path.exists() for path in paths.values())
        baseline = snapshot.read_bytes()

        select([dict(sources[0], id="2147483647")])
        assert "Unavailable: " + sources[0]["name"] in run()
        assert snapshot.read_bytes() == baseline and all(path.exists() for path in paths.values())

        # A completed sync with deletion off forgets departures without removing their EPUBs.
        select([])
        assert "0 downloaded · 0 removed · 0 deferred" in run()
        assert not read_collection_members(snapshot)
        assert all(path.exists() for path in paths.values())


def scenario_collection_sync_removal() -> None:
    """With Delete on Removal, a book that leaves the collections takes the copy the sync had
    downloaded with it, on a server without the manifest too, and with a SmartScope chosen: the
    server cannot look one book up in it. The user's own copy, the open book, a file put in its
    place and reading the server does not have all stay."""
    manifest, _ = load_seed()
    shelf, empty = manifest["collection"], manifest["empty_collection"]
    books = shelf_books(manifest)
    own_id, open_id, unsent_id, replaced_id, gone_id = books[:5]
    legacy = refuse_bookmarks = False

    def rewrite(path):
        if legacy and "/plugin/version" in path:
            return "/api/v1/koreader/plugin/absent-version"
        return None if refuse_bookmarks and "/plugin/bookmarks/exchange" in path else path

    with scope_of(manifest, own_id) as scope, collection_card(manifest, rewrite) as card:
        fs = card.fs
        own = fs.place(LIBRARY / seeded_file(manifest, own_id)["file"], "/Read/manual.epub")
        # As the Home's scan of the card records it.
        write_download_index(fs.download_index, card.url, [(own_id, "/Read/manual.epub", own.stat().st_size)], version=2)
        card.choose(shelf, delete=True)
        assert f"{len(books) - 1} downloaded · 0 removed · 0 deferred" in card.run()
        members = card.members()
        assert [book for book in books if not members[book]["downloaded"]] == [own_id], members
        paths = {book: fs.path(member["path"]) for book, member in members.items()}
        sd_paths = {book: member["path"] for book, member in members.items()}

        fs.set_open_book(sd_paths[open_id])
        paths[replaced_id].write_bytes(own.read_bytes())
        unsent_hash, epoch = partial_md5(paths[unsent_id]), 1700000001
        bookmarks = fs.bookmarks_store(unsent_hash)
        progress = fs.book_state_dir(paths[unsent_id]) / "progress.bin"
        write_progress_bin(progress, 2, 1, 10)
        fs.write_sync_marker(unsent_hash, 1700000000, (2, 1, 10))
        write_bookmark_store(bookmarks, "", "", sd_paths[unsent_id],
                             [{"spine": 2, "timestamp": epoch, "paragraph": 1, "snippet": "Local bookmark"}])
        write_bob_store(fs.bookmark_sync_store(unsent_hash), 0, [{
            "timestamp": epoch, "identityEpoch": epoch, "spine": 2, "pos": "/body/DocFragment[3]/body/p[1]/text().0"}])

        card.choose(empty, scope, delete=True)
        legacy = True
        output = card.run()
        assert f"0 downloaded · {len(books) - 4} removed · 2 deferred Kept for reading" in output
        assert not paths[gone_id].exists()
        assert all(paths[book].exists() for book in (own_id, open_id, unsent_id, replaced_id))
        assert set(card.members()) == {own_id, open_id, unsent_id}
        skipped = read_skipped_books(fs.crosspoint / "bookorbit_skipped.bin")
        assert gone_id in skipped and unsent_id not in skipped, skipped

        # A sync the server refuses bookmarks from does not release the book; one that sends them does,
        # its file unknown to the download index included.
        write_download_index(fs.download_index, card.url,
                             [e for e in read_download_index(fs.download_index, card.url) if e[0] != unsent_id], version=2)
        acked = fs.state_dir(unsent_hash) / "bookorbit_acked.bin"
        fs.set_open_book(sd_paths[unsent_id])
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_SYNC)
        refuse_bookmarks = True
        sync(fs, "upload")
        digest = hashlib.md5(bookmarks.read_bytes()).hexdigest().encode()
        assert not acked.exists() or digest not in acked.read_bytes()
        refuse_bookmarks = False
        sync(fs, "upload")
        assert hashlib.md5(bookmarks.read_bytes()).hexdigest().encode() in acked.read_bytes()

        fs.set_open_book(sd_paths[open_id])
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)
        legacy = False
        marker = fs.read_sync_marker(unsent_hash)
        assert marker, "the book's sync left no marker"
        output = card.run()
        assert "0 downloaded · 1 removed · 1 deferred" in output
        assert not paths[unsent_id].exists() and bookmarks.exists(), "its bookmarks outlive the book"


def scenario_collection_sync_automatic() -> None:
    """With Sync Automatically, BookOrbit Sync goes on from the open book to the collections, then
    to the Home, and Back stops it there; Sync on Sleep does the collections without an open book
    or the BookOrbit Home too. Without the setting, a sync leaves them alone."""
    manifest, _ = load_seed()
    shelf, books = manifest["collection"], set(shelf_books(manifest))
    pause = 0

    def rewrite(path):
        if "/plugin/catalog/files/" in path:
            time.sleep(pause)
        return path

    with collection_card(manifest, rewrite) as card:
        fs = card.fs
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_SYNC)
        fs.open_book(manifest["progress"][2], progress=(4, 0, 1))
        card.choose(shelf, delete=False)
        output = sync(fs, "none")
        assert "Home refresh over (ok=1" in output and "Collections" not in output, "an unasked collection sync"
        assert not card.snapshot.exists()

        card.choose(shelf, delete=False, automatic=True)
        pause = 1.5
        output = run_simulator(fs, SHORTCUT, choice="none", timeout_s=60, after_reboot_script="4000:BACK:400")
        assert "Collection sync cancelled" in output and "Home refresh over" not in output, "Back did not stop the sync"
        assert set(card.members()) < books, "every book came down despite Back"

        pause = 0
        output = sync(fs, "none")
        steps = [output.find(step) for step in ("Book sync over", RUN_OVER, "Home refresh over (ok=1")]
        assert -1 not in steps and steps == sorted(steps), steps
        assert set(card.members()) == books

    with collection_card(manifest, rewrite) as card:
        card.fs.enable_sync_on_sleep()
        card.choose(shelf, delete=False, automatic=True)
        assert f"{len(books)} downloaded, 0 removed, 0 deferred" in sleep_sync(card.fs)
        assert set(card.members()) == books


def scenario_collection_sync_unreachable_server() -> None:
    """Back stops a collection sync, and the picker's lists, still trying to reach a server that is
    off. Left alone, the sync gives up by itself after 10 s, and the card keeps its books' record."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs, unreachable_server() as url:
        fs.update_bookorbit(serverUrl=url)
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)
        card = CollectionCard(fs, url, manifest)

        def stopped(script: str) -> str:
            output = run_simulator(fs, SHORTCUT, choice="none", timeout_s=20, after_reboot_script=script)
            assert "Stopped while reaching the server" in output, "Back did not stop the request"
            assert "not reached in" not in output, "the server was asked again after Back"
            return output

        # Nothing chosen yet: the shortcut opens the picker, whose first row asks for the lists.
        stopped("1700:CONFIRM:120;4000:BACK:120;7000:QUIT")

        card.choose(manifest["collection"], delete=True)
        output = stopped("3000:BACK:120;7000:QUIT")
        assert RUN_OVER in output and "Sync failed" not in output, "a cancelled sync ended as a failure"

        output = card.run(30)
        waits = [int(ms) for ms in re.findall(r"not reached in (\d+) ms", output)]
        # macOS gives up on a local address before the firmware does.
        assert len(waits) == 1 and 5000 < waits[0] < 12000, f"attempts to reach the server: {waits}"
        assert "Sync failed" in output and not card.snapshot.exists()


def scenario_collection_sync_failures() -> None:
    """A book that cannot be downloaded leaves the others alone and holds the deletions back; a
    server gone mid-run stops it without losing track of the copies already downloaded."""
    manifest, _ = load_seed()
    server = sim_device(manifest)
    shelf = manifest["collection"]
    books = shelf_books(manifest)
    broken_id, hidden_id = books[2], books[-1]
    detail = server.catalog_book_detail(broken_id)
    broken_file = f"/plugin/catalog/files/{detail['files'][0]['id']}/"
    broken = hidden = imported = False
    downloads_left = None

    def rewrite(path):
        nonlocal downloads_left, imported
        if downloads_left is not None:
            if "/plugin/catalog/files/" in path:
                downloads_left -= 1
            if downloads_left < 0:
                return None
        if broken and broken_file in path:
            return None
        if "/plugin/catalog/manifest?" in path and "collectionId=" in path:
            if hidden and f"ids={hidden_id}" in path:
                return path.replace(f"collectionId={shelf['id']}", f"collectionId={manifest['empty_collection']['id']}")
            path = path.replace("size=12&", "size=2&")
            if hidden and "ids=" not in path:
                path += "&ids=" + ",".join(str(book) for book in books if book != hidden_id)
            if "cursor=" in path and not imported:
                # The library changes between two pages of the listing, and its version with it.
                imported = True
                # Not the first book: the other scenarios need its seeded file current.
                rewrite_book_file(manifest, seeded_file(manifest, books[1]))
        return path

    with collection_card(manifest, rewrite) as card:
        card.choose(shelf, delete=True)
        # The server disappears after two books: what it did give is on record as the sync's.
        imported, downloads_left = True, 2
        output = card.run(90)
        assert "Collection sync stopped" in output and "2 downloaded · 0 removed · 2 deferred Sync failed" in output
        members = card.members()
        assert set(members) == set(books[:2]) and all(m["downloaded"] for m in members.values()), members

        imported, downloads_left, broken = False, None, True
        output = card.run(90)
        assert imported, "the listing never reached its second page"
        assert "removed · 1 deferred Download failed: " + detail["title"] in output
        members = card.members()
        assert set(members) == set(books) - {broken_id} and all(m["downloaded"] for m in members.values()), members

        # Out of the collection while another book fails: nothing goes. Then it does.
        hidden = True
        path = card.fs.path(members[hidden_id]["path"])
        assert "0 removed · 1 deferred" in card.run(90) and path.exists() and hidden_id in card.members()
        broken = False
        assert "1 downloaded · 1 removed · 0 deferred" in card.run() and not path.exists()
        assert set(card.members()) == set(books) - {hidden_id}
