"""BookOrbit collection sync: the picker, and the card following the chosen collections and
SmartScopes."""

from __future__ import annotations

import hashlib
import json
import re
import struct
from pathlib import Path

from formats import (read_bookmark_store, read_download_index, write_bob_store, write_bookmark_store,
                     write_download_index, write_progress_bin)
from kosync import partial_md5
from scenarios.home import home_snapshot_header
from server import load_seed, rewrite_book_file, server_rewriting_requests, sim_device
from sim import (HOME_TILE_SYNC, LIBRARY, SHORT_PWRBTN_BOOKORBIT_COLLECTIONS, SHORT_PWRBTN_BOOKORBIT_SYNC,
                 UI_THEME_BOOKORBIT, run_simulator, sd_card, sync)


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
        fs.write_settings(uiTheme=UI_THEME_BOOKORBIT, shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)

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
        assert f"{catalog_title} 2/{len(shelf)}" in output
        shelf_heading = re.escape(f"{sources[0]['name']} (1/2) ")
        positions = [int(n) for n in re.findall(shelf_heading + rf"[^\n]+ (\d+)/{len(shelf)}$", output, re.MULTILINE)]
        assert positions and positions[-1] == len(shelf) and positions == sorted(positions), positions
        fs.write_sync_marker(current_hash, 1700000000, (2, 1, 8))

        # Removing one of the overlapping sources leaves all books in the other.
        select(sources[1:])
        output = run()
        scope_heading = re.escape(f"{sources[1]['name']} (1/1) ")
        assert re.search(scope_heading + rf"[^\n]+ 1/{len(source_books[1])}$", output, re.MULTILINE)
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
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_BOOKORBIT_COLLECTIONS)
        fs.write_sync_marker(pending_hash, 1700000000, (4, 1, 10))
        select([])
        assert "0 downloaded · 1 removed · 1 deferred" in run()
        assert not pending.exists() and all(p.exists() for p in (replaced, progress, resume))
