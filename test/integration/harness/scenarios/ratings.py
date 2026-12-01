"""Book ratings and dog-ears (spec Phase O). The end-of-book screen's star row saves a rating
on the card (/.crosspoint/book_ratings.txt, "<hash> <stars> <pending> <bookId>" per line)
and the sleep sync sends it to BookOrbit (PUT /plugin/catalog/books/:id/rating); the same
sync brings the open book's BookOrbit rating down for its end screen. Ratings are built for
the PSRAM boards only. Dog-ears: long-press Confirm toggles the page's bookmark by default,
and the reader menu's Location tab jumps to the next or previous bookmarked page."""

from __future__ import annotations

from formats import read_progress_bin
from server import FRESH_BOOK, admin_book, load_seed, request_json, sim_device
from sim import SimFs, needs, presses, run_simulator, sd_card, sleep_sync

from .downloads import PSRAM_SIM_ENVS, finished

RATINGS_FILE = "book_ratings.txt"
RUN_TIMEOUT_S = 40


def ratings_line(fs: SimFs, book_hash: str) -> str | None:
    path = fs.crosspoint / RATINGS_FILE
    if not path.exists():
        return None
    for line in path.read_text().splitlines():
        if line.lower().startswith(book_hash.lower() + " "):
            return line
    return None


def set_server_rating(manifest: dict, book_id: int, stars: int | None) -> None:
    dev = sim_device(manifest)
    request_json("PUT", dev.api(f"/plugin/catalog/books/{book_id}/rating"), dev._headers(),
                 {"rating": stars}, ok=(200, 201, 204))


def server_rating(manifest: dict, book_id: int) -> int | None:
    rating = sim_device(manifest).catalog_book_detail(book_id).get("rating")
    return None if rating is None else round(rating)


@needs(*PSRAM_SIM_ENVS)
def scenario_book_rating_saved_and_sent() -> None:
    """On the end-of-book screen, Left reaches the star row above the list, Right picks four
    stars and Confirm saves them on the card, waiting for BookOrbit. The next sleep sync
    finds the book by its hash and sends the rating, which BookOrbit then shows."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_sent"]]
    _, book_id = admin_book(manifest, book)
    set_server_rating(manifest, book_id, None)
    try:
        with sd_card(manifest) as fs:
            fs.enable_sync_on_sleep()
            sim_path = fs.open_book(book)
            finished(fs, sim_path)
            script = ";".join(["9000:LEFT:120", *presses(9600, "RIGHT:120", 4, 400), "11800:CONFIRM:120",
                               "14000:QUIT"])
            output = run_simulator(fs, script, choice="none", timeout_s=RUN_TIMEOUT_S, wake_into_reader=True)
            assert "Rate this book: 0 stars on the card" in output, \
                f"the end screen showed no star row:\n{output[-3000:]}"
            assert f"Rating saved: 4 stars for {book['hash']}" in output, \
                f"Confirm on the star row did not save four stars:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:3] == ["4", "1"], f"unexpected rating on the card: {line!r}"

            fs.set_open_book(sim_path)
            output = sleep_sync(fs)
            assert f"Rating sent: book {book_id}, 4 stars" in output, \
                f"the sleep sync did not send the rating:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:] == ["4", "0", str(book_id)], \
                f"the sent rating was not marked sent: {line!r}"
            assert server_rating(manifest, book_id) == 4, "BookOrbit does not show the rating"
    finally:
        set_server_rating(manifest, book_id, None)


@needs(*PSRAM_SIM_ENVS)
def scenario_book_rating_prefilled_from_bookorbit() -> None:
    """A book already rated in BookOrbit: the sleep sync brings the open book's rating down,
    and its end-of-book screen starts from those stars."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_prefill"]]
    _, book_id = admin_book(manifest, book)
    set_server_rating(manifest, book_id, 3)
    try:
        with sd_card(manifest) as fs:
            fs.enable_sync_on_sleep()
            sim_path = fs.open_book(book, progress=(2, 0, 10))
            output = sleep_sync(fs)
            assert f"Rating from BookOrbit: book {book_id}, 3 stars" in output, \
                f"the sleep sync did not read the open book's rating:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:] == ["3", "0", str(book_id)], \
                f"the rating was not kept on the card: {line!r}"

            finished(fs, sim_path)
            output = run_simulator(fs, "12000:QUIT", choice="none", timeout_s=RUN_TIMEOUT_S, wake_into_reader=True)
            assert "Rate this book: 3 stars on the card" in output, \
                f"the end screen did not start from BookOrbit's rating:\n{output[-3000:]}"
    finally:
        set_server_rating(manifest, book_id, None)


@needs("x4-classic-simulator")
def scenario_dog_ear_long_press_and_jump() -> None:
    """Holding Confirm bookmarks the page (the new default), and the reader menu's Previous
    Dog-Ear, beside the bookmarks list, jumps back to it from a later page."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["dog_ears"]]
    with sd_card(manifest) as fs:
        fs.update_settings(recapAfterDays=0)
        sim_path = fs.open_book(book, progress=(1, 0, 10))
        fs.set_asleep_in_book(sim_path)
        script = ";".join([
            "8000:CONFIRM:900",                   # held: the page's bookmark, not the menu
            *presses(10000, "RIGHT", 3, 900),      # three pages on
            "13500:CONFIRM",                      # the reader menu, on its More tab
            "14500:DOWN",                         # the Location tab
            # The first press only focuses the list; then Bookmark, View Bookmarks, Next
            # Dog-Ear, Previous Dog-Ear.
            *presses(15500, "RIGHT", 4),
            "17500:CONFIRM",
            "21000:QUIT",
        ])
        output = run_simulator(fs, script, choice="none", timeout_s=RUN_TIMEOUT_S, wake_into_reader=True)
        assert fs.bookmarks_store(book["hash"]).exists(), f"holding Confirm left no bookmark:\n{output[-3000:]}"
        assert "Dog-ear previous: spine=1 progress=0.000" in output, \
            f"Previous Dog-Ear did not find the bookmark:\n{output[-3000:]}"
        progress = read_progress_bin(fs.progress_file(sim_path))
        assert progress and progress["spine"] == 1 and progress["page"] == 0, \
            f"the jump did not return to the bookmarked page: {progress}"
