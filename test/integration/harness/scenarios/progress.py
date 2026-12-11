"""Reading position: the Smart sync started from the home screen, and Sync on Sleep, which
syncs from behind the sleep screen and leaves to the user what it cannot settle alone."""

from __future__ import annotations

import json
import struct
import time

from formats import (local_highlight, read_boa_store, read_bob_store, read_progress_bin, write_download_index,
                     write_progress_bin)
from kosync import BASE_URL
from scenarios.bookmarks import add_peer_bookmarks
from server import (FRESH_BOOK, bookmark_adds, device, indexed_downloads, load_seed, open_in_web_reader, peer_device,
                    reset_sim_bookmarks, server_with_sync_failure, sim_device, web_session)
from sim import LIBRARY, POWER_PRESS, SIM_DEVICE_ID, run_simulator, sd_card, sleep_sync, sync


def scenario_sync_progress_pull() -> None:
    """A further server-side position (seeded by the synthetic peer) reaches the
    simulator through a Smart sync triggered from the home screen, and lands in both
    of its local progress homes."""
    manifest, _ = load_seed()
    seeded = manifest["progress"][0]

    with sd_card(manifest) as fs:
        # Local progress: the very beginning, clearly behind the seeded 40%.
        other = manifest["progress"][1]
        fs.place(LIBRARY / other["file"], "/books/other.epub")
        sim_path = fs.open_book(seeded)
        # A first sync of a book has no history, so Smart sync shows the Apply/Upload choice.
        output = sync(fs, "apply")
        assert "Library sync finished:" not in output and f"/syncs/progress/{other['hash']}" not in output

        for home, progress in (("path-keyed", read_progress_bin(fs.progress_file(sim_path))),
                               ("content-keyed",
                                read_progress_bin(fs.book_state_dir(LIBRARY / seeded["file"]) / "progress.bin"))):
            assert progress is not None, f"{home} progress.bin missing after sync"
            assert progress["spine"] > 0, f"{home} progress did not advance: {progress}"


def scenario_sync_progress_push() -> None:
    """A further local position reaches the server under the simulator's device id."""
    manifest, _ = load_seed()
    seeded = manifest["progress"][1]

    with sd_card(manifest) as fs:
        # Local progress in the last chapter (the fixture has 5 spine items;
        # an out-of-range spine would be clamped back to 0): clearly ahead of
        # the seeded 40%.
        fs.open_book(seeded, progress=(4, 0, 1))
        sync(fs, "upload")

    remote = device(manifest, manifest["peer_device_id"]).get_progress(seeded["hash"])
    assert float(remote.get("percentage", 0)) > 0.5, f"server progress not advanced: {remote}"
    assert remote.get("device_id") == SIM_DEVICE_ID, f"unexpected device id: {remote}"


def scenario_sleep_sync_push() -> None:
    """With Sync on Sleep on, putting the device to sleep uploads the local position
    from behind the sleep screen: sleep hands over to the sleep sync's network boot,
    which joins the saved network on its own and follows the smart rules. Its sync
    marker is the 12-byte one earlier releases wrote, so those are proven to still read."""
    manifest, _ = load_seed()
    seeded = manifest["progress"][2]
    book_hash = seeded["hash"]
    peer = peer_device(manifest)
    # Put the peer's 40% back, so every run has a position of its own to push.
    peer.put_progress(book_hash, seeded["progress"], seeded["percentage"])

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.open_book(seeded, progress=(4, 0, 1))
        # This device last synced after the peer's upload, so only the local side has
        # moved since: the smart rules upload instead of leaving it to a manual sync.
        fs.write_sync_marker(book_hash, int(time.time()) + 3600)

        output = sleep_sync(fs)
        assert "Restarting into the BookOrbit sleep sync" in output, "sleep did not hand over to the sleep sync"
        assert "sync scenario finished" in output, "sleep sync never reached its end marker"

    remote = peer.get_progress(book_hash)
    assert float(remote.get("percentage", 0)) > 0.5, f"server progress not advanced: {remote}"
    assert remote.get("device_id") == SIM_DEVICE_ID, f"unexpected device id: {remote}"


def scenario_sleep_sync_after_web_open() -> None:
    """Opening a book in BookOrbit's web reader between two device syncs must not hold
    back the next sleep sync (issue #91). The web reader saves the position it opens
    at, so the server's date moves while its position does not: the device's further
    position is uploaded instead of being left for a manual sync. Two runs on one
    card, so the second sync decides on the history the first one wrote."""
    manifest, _ = load_seed()
    seeded = manifest["progress"][4]
    book_hash = seeded["hash"]
    peer = peer_device(manifest)
    # The peer's 40% is the newest thing on the server again, whatever earlier runs left.
    peer.put_progress(book_hash, seeded["progress"], seeded["percentage"])

    with sd_card(manifest) as fs:
        # 1. A manual sync from chapter 4: a first sync has no history, so the choice
        # screen comes up and the device's position is uploaded.
        sim_path = fs.open_book(seeded, progress=(3, 0, 1))
        sync(fs, "upload", what="first sync")
        marker = fs.read_sync_marker(book_hash)
        assert marker and marker["position"] == (3, 0, 1), \
            f"the upload did not record the synced position: {marker}"

        # 2. The web reader opens the book where the device left it and saves the
        # start of its own page, here the start of that chapter. Guard on the fixture
        # itself: the server must now serve that save, dated after the device's sync.
        served: dict = {}
        for _ in range(10):
            open_in_web_reader(manifest, seeded, "/body/DocFragment[4]/body/p[1]/text().0", 45)
            served = peer.get_progress(book_hash)
            if int(served.get("timestamp", 0)) > marker["timestamp"]:
                break
            time.sleep(1)
        assert served.get("device_id") == "bookorbit-web", f"the web reader's save is not served: {served}"
        assert int(served["timestamp"]) > marker["timestamp"], \
            f"the web reader's save is not dated after the device's sync: {served} vs {marker}"

        # 3. Read on to the last chapter, then put the device to sleep.
        write_progress_bin(fs.progress_file(sim_path), 4, 0, 1)
        fs.enable_sync_on_sleep()
        fs.set_open_book(sim_path)
        output = sleep_sync(fs)
        assert "progress left for the next manual sync" not in output, \
            "a web reader that only opened the book held back the device's progress"

    remote = peer.get_progress(book_hash)
    assert remote.get("device_id") == SIM_DEVICE_ID, f"the device's position was not uploaded: {remote}"
    assert float(remote.get("percentage", 0)) > 0.5, f"server progress not advanced: {remote}"


def scenario_sleep_sync_conflict() -> None:
    """Another reader really read further since this device's last sync, and so did
    this device: nobody is there to arbitrate, so the sleep sync leaves both positions
    and its own history alone. The guard on sleep_sync_after_web_open, which must not
    turn into "the device always wins"."""
    manifest, _ = load_seed()
    seeded = manifest["progress"][5]
    book_hash = seeded["hash"]
    peer = peer_device(manifest)
    now = int(time.time())
    # The peer is in chapter 4 since a moment ago.
    peer.put_progress(book_hash, "/body/DocFragment[4]/body/p[1]/text().0", 0.70, timestamp=now)

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        # This device last synced an hour ago in chapter 3, and has reached chapter 5.
        fs.open_book(seeded, progress=(4, 0, 1))
        fs.write_sync_marker(book_hash, now - 3600, position=(2, 0, 1))

        output = sleep_sync(fs)
        assert "Sleep sync: progress left for the next manual sync" in output, \
            "the sleep sync settled a conflict on its own"
        marker = fs.read_sync_marker(book_hash)
        assert marker and marker["position"] == (2, 0, 1), f"an unsettled sync rewrote its history: {marker}"

    remote = peer.get_progress(book_hash)
    assert remote.get("device_id") == manifest["peer_device_id"], \
        f"the other reader's position was overwritten: {remote}"


def scenario_sleep_sync_keeps_progress_reset() -> None:
    """The book's progress was reset in BookOrbit since this device's last sync. The
    server serves that as the start of the book, dated now and under the web reader's
    id, and holds back what a device uploads over it until that device has been to the
    start. The sleep sync must not take it for a web reader that only opened the book:
    the device is further on, and its position stays where it is, unsent; the reset is
    still served afterwards."""
    manifest, _ = load_seed()
    seeded = manifest["progress"][6]
    book_hash = seeded["hash"]
    peer = peer_device(manifest)
    last_sync = int(time.time()) - 3600

    try:
        admin, file_id = web_session(manifest, seeded)
        admin.reset_progress(file_id)
        served = peer.get_progress(book_hash)
        assert served.get("device_id") == "bookorbit-web" and float(served.get("percentage", 1)) == 0, \
            f"the server does not serve the reset: {served}"

        with sd_card(manifest) as fs:
            fs.enable_sync_on_sleep()
            # This device last synced an hour ago in chapter 4, and has reached chapter 5.
            fs.open_book(seeded, progress=(4, 0, 1))
            fs.write_sync_marker(book_hash, last_sync, position=(3, 0, 1))

            output = sleep_sync(fs)
            assert "Sleep sync: progress left for the next manual sync" in output, \
                "the sleep sync did not leave a progress reset to the user"
            # An upload would have rewritten the device's history.
            marker = fs.read_sync_marker(book_hash)
            assert marker == {"timestamp": last_sync, "position": (3, 0, 1)}, \
                f"the sleep sync settled a progress reset on its own: {marker}"

        served = peer.get_progress(book_hash)
        assert served.get("device_id") == "bookorbit-web" and float(served.get("percentage", 1)) == 0, \
            f"the reset is no longer served: {served}"
    finally:
        # Lift the reset for the next run: the server drops it once a device has pushed
        # the start position and then another one.
        peer.put_progress(book_hash, "/body/DocFragment[1]/body", 0.0)
        peer.put_progress(book_hash, seeded["progress"], seeded["percentage"])


def scenario_sleep_sync_cancel() -> None:
    """A Power press during the sleep sync cancels it and wakes the device the way a
    power-button wake would."""
    manifest, _ = load_seed()

    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.open_book(manifest["progress"][3], progress=None)
        # The 2500 ms press puts the device to sleep, which restarts it into the sleep
        # sync; the press of the second script lands inside that boot, while the sync
        # joins Wi-Fi. The simulator samples the button only when the sync checks for a
        # wake, first as the join ends, and the 20 ms hold completes at a later check, so
        # the press must be down before the sync's requests start: BookOrbit 3.7.0 answers
        # them all within the few hundred milliseconds an earlier press would leave.
        # Woken, the device stays on its home screen, so the run only ends at the timeout.
        output = run_simulator(fs, input_script="2500:POWER:120", choice="none",
                               timeout_s=14, after_reboot_script="100:POWER:600")
        assert "Restarting into the BookOrbit sleep sync" in output, "sleep did not hand over to the sleep sync"
        assert "Sleep sync cancelled: the device was woken" in output, "the press did not cancel the sleep sync"
        cancelled_at = output.index("Sleep sync cancelled")
        assert "Wake route: PowerButton" in output[cancelled_at:], "the cancel did not boot as a power-button wake"
        assert "Sleep sync over" not in output, "a sleep sync ran to its end despite the press"


def scenario_sync_all_books() -> None:
    """Sync All exchanges indexed EPUBs including a nested sideload, skips a recognized but unindexed EPUB,
    and preserves unread and conflicting positions."""
    manifest, books = load_seed()
    unread = books[FRESH_BOOK["library_sync_unread"]]
    conflict = manifest["progress"][9]
    # More than the 16 bookmarks that fit beside TLS in one exchange.
    bookmarks = [f"/body/DocFragment[{spine}]/body/p[{p}]/text().0" for spine in (2, 3) for p in range(2, 11)]
    push, pull = manifest["progress"][7:9]
    peer = peer_device(manifest)
    for book in (push, pull, conflict):
        peer.put_progress(book["hash"], book["progress"], book["percentage"])
    reset_sim_bookmarks(manifest, conflict["hash"])
    now = int(time.time())
    add_peer_bookmarks(manifest, conflict["hash"], bookmarks, now)
    offered = {b["pos"] for b in bookmark_adds(sim_device(manifest), conflict["hash"])}
    assert len(offered) > 16, "setup: the server must offer more than one page"
    with sd_card(manifest) as fs:
        fs.update_bookorbit(syncBehavior=0)  # The batch always uses Smart Sync.
        fs.update_settings(shortPwrBtn=43)  # BookOrbit: Sync All
        push_path = "/books/nested/sideload.epub"
        fs.place(LIBRARY / push["file"], push_path)
        loose = manifest["progress"][6]
        fs.place(LIBRARY / loose["file"], "/Read/loose.epub")
        write_progress_bin(fs.progress_file(push_path), 4, 0, 1)
        fs.write_sync_marker(push["hash"], now + 3600)
        fs.write_local_highlights(push, push_path, [local_highlight("Library sync highlight", 4242, now)])
        queue = fs.state_dir(push["hash"]) / "bookorbit_stats.bin"
        queue.write_bytes(b"BOQ1" + struct.pack("<IIHHHBB", now - 60, 30, 5000, 10000, 0, 0, 0))
        loose_queue = fs.state_dir(loose["hash"]) / "bookorbit_stats.bin"
        loose_queue.parent.mkdir(exist_ok=True)
        pending = queue.read_bytes()
        loose_queue.write_bytes(pending)
        pull_path = fs.open_book(pull, progress=(0, 0, 1))
        fs.write_sync_marker(pull["hash"], 1)
        fs.place(LIBRARY / unread["file"], "/Read/unread.epub")
        conflict_path = "/Read/conflict.epub"
        fs.place(LIBRARY / conflict["file"], conflict_path)
        write_progress_bin(fs.progress_file(conflict_path), 4, 0, 1)
        paths = [(push, push_path), (pull, pull_path), (unread, "/Read/unread.epub"), (conflict, conflict_path)]
        entries = indexed_downloads(fs, peer, paths)
        # An outdated index entry points at a different, same-size EPUB. Both books are on the server.
        replacement_path = "/books/replaced.epub"
        replacement = fs.place(LIBRARY / manifest["progress"][5]["file"], replacement_path)
        loose_id = indexed_downloads(fs, peer, [(loose, "/Read/loose.epub")])[0][0]
        entries.append((loose_id, replacement_path, replacement.stat().st_size))
        fs.write_download_index(entries, version=2)
        fs.set_open_book("")
        output = run_simulator(fs, POWER_PRESS, choice="skip", timeout_s=40,
                               after_reboot_script="12000:QUIT")
        assert output.count("Getting progress:") == 5, "unexpected book or conflict review"
        assert f"Pausing library sync for {conflict['title']} (" in output
        assert f"Library sync: {conflict['title']} needs attention" in output
        assert sum("Getting progress:" in line and conflict["hash"] in line for line in output.splitlines()) == 2
        assert loose_queue.read_bytes() == pending, "consumed an unindexed book's queued reading data"
        assert "Library sync finished: 3 synced, 2 skipped, 0 failed" in output
        assert json.loads((fs.crosspoint / "state.json").read_text())["openEpubPath"] == ""
        assert not peer.get_progress(unread["hash"]).get("progress"), "invented a position for an unread book"
        assert peer.get_progress(conflict["hash"]).get("device_id") == manifest["peer_device_id"]
        assert read_progress_bin(fs.progress_file(conflict_path))["spine"] == 4
        _, records = read_bob_store(fs.bookmark_sync_store(conflict["hash"]))
        assert offered <= {r["pos"] for r in records}, "some conflict bookmarks stayed on the server"
        assert read_boa_store(fs.annotation_store(push["hash"]))[0] >= now, "highlight upload unacknowledged"
        assert not queue.exists() and "Uploaded 1 reading-session events" in output
        assert peer.get_progress(push["hash"]).get("device_id") == SIM_DEVICE_ID, "nested EPUB did not upload"
        position = read_progress_bin(fs.state_dir(pull["hash"]) / "progress.bin")
        assert position and position["spine"] > 0, f"remote progress did not land: {position}"
        assert not (fs.crosspoint / "bookorbit_home.bin").exists()


def scenario_sync_all_books_retry() -> None:
    """Reject credentials on the second document. The first upload survives, pending
    books keep their positions. A bookmark failure on retry still lets progress upload."""
    manifest, _ = load_seed()
    books = manifest["progress"][7:10]
    peer = peer_device(manifest)
    with sd_card(manifest) as fs:
        paths = []
        for book in books:
            peer.put_progress(book["hash"], book["progress"], book["percentage"])
            path = fs.open_book(book, progress=(4, 0, 1))
            paths.append((book, path))
            fs.write_sync_marker(book["hash"], int(time.time()) + 3600)
        entries = indexed_downloads(fs, peer, paths)
        fs.update_settings(shortPwrBtn=43)  # BOOKORBIT_SYNC_ALL

        def sync_at(url: str) -> str:
            fs.update_bookorbit(serverUrl=url)
            write_download_index(fs.download_index, url, entries, version=2)
            return run_simulator(fs, POWER_PRESS, choice="none", timeout_s=30, after_reboot_script="8000:QUIT")

        with server_with_sync_failure(500, endpoint="/plugin/match-check") as url:
            output = sync_at(url)
        assert "Library sync finished: 0 synced, 0 skipped, 0 failed" in output
        assert "Match check failed" in output and "Getting progress:" not in output

        with server_with_sync_failure(401, after_books=1) as url:
            output = sync_at(url)
        assert "Library sync finished: 1 synced, 0 skipped, 1 failed" in output
        assert sum(peer.get_progress(b["hash"]).get("device_id") == SIM_DEVICE_ID for b in books) == 1
        assert output.count("Getting progress:") == 2, "continued after credentials failed"

        with server_with_sync_failure(500, endpoint="/plugin/bookmarks/exchange") as url:
            output = sync_at(url)
        assert "Library sync finished: 0 synced, 0 skipped, 3 failed" in output
        assert "Silent restart (target=home)" not in output[output.index("Library sync finished:"):], \
            "review closed with unread issues"
        assert all(peer.get_progress(b["hash"]).get("device_id") == SIM_DEVICE_ID for b in books), \
            "a failed bookmark exchange blocked an independent progress upload"

        output = sync_at(BASE_URL)
        assert "Library sync finished: 3 synced, 0 skipped, 0 failed" in output
        assert "Silent restart (target=home)" in output[output.index("Library sync finished:"):]
        assert all(peer.get_progress(b["hash"]).get("device_id") == SIM_DEVICE_ID for b in books)


def scenario_sync_all_position_choices() -> None:
    """Resolve or skip a conflict before Sync All finishes. Skip preserves both positions."""
    manifest, _ = load_seed()
    conflict = manifest["progress"][9]
    peer = peer_device(manifest)
    for choice in ("apply", "upload", "skip"):
        peer.put_progress(conflict["hash"], conflict["progress"], conflict["percentage"])
        with sd_card(manifest) as fs:
            fs.update_settings(shortPwrBtn=43)
            path = fs.open_book(conflict, progress=(4, 0, 1))
            fs.write_download_index(indexed_downloads(fs, peer, [(conflict, path)]), version=2)
            fs.set_open_book("")
            # Local is ahead, so Upload is selected. Down selects the third row, Skip.
            physical_skip = choice == "skip"
            output = run_simulator(fs, POWER_PRESS, choice="none" if physical_skip else choice, timeout_s=30,
                                   after_reboot_script=("4000:DOWN:120;5000:CONFIRM:120;8000:QUIT" if physical_skip else "8000:QUIT"))
            if physical_skip:
                assert "Library sync finished: 0 synced, 1 skipped, 0 failed" in output
                assert peer.get_progress(conflict["hash"])["device_id"] == manifest["peer_device_id"]
                assert read_progress_bin(fs.progress_file(path))["spine"] == 4
            else:
                assert output.index(f"Simulator scripted choice: {choice}") < output.index("Library sync finished:")
                assert "Library sync finished: 1 synced, 0 skipped, 0 failed" in output
                if choice == "upload":
                    assert peer.get_progress(conflict["hash"])["device_id"] == SIM_DEVICE_ID
                else:
                    assert read_progress_bin(fs.progress_file(path))["spine"] != 4
