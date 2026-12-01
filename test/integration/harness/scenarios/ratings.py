"""Book ratings and dog-ears (spec Phase O). The end-of-book screen's star row, and Rate Book
in the Library's book menu (hold Select), save a rating in half stars on the card
(/.crosspoint/book_ratings.txt, "<hash> <stars> <pending> <bookId>[ <pathHash>]" per line;
stars such as "4.5")
and the sleep sync sends it to BookOrbit (PUT /plugin/catalog/books/:id/rating); the same
sync brings BookOrbit's ratings of the books on the card down (POST /plugin/book-states) for
the lists and the end screen. BookOrbit keeps half stars, but its reader API gives them
rounded half up (3.5 is 4). Ratings are built for the PSRAM boards only. Dog-ears:
long-press Confirm toggles the page's bookmark by default, and the reader menu's Location
tab jumps to the next or previous bookmarked page."""

from __future__ import annotations

from pathlib import Path

from formats import read_progress_bin
from server import FRESH_BOOK, admin_book, load_seed, request_json, sim_device
from sim import LIBRARY, UI_THEME_BOOKORBIT, SimFs, needs, presses, run_simulator, sd_card, sleep_sync

from .downloads import PSRAM_SIM_ENVS, finished

RATINGS_FILE = "book_ratings.txt"
RUN_TIMEOUT_S = 40
SHORT_PWRBTN_LIBRARY = 33  # CrossPointSettings::SHORT_PWRBTN::LIBRARY
LIBRARY_SORT_TITLE = 1


def only_book_path(fs: SimFs) -> str:
    """The SD path of the card's one EPUB, wherever the device scan filed it."""
    books = [p for p in fs.fs.rglob("*.epub") if ".crosspoint" not in p.parts]
    assert len(books) == 1, f"expected one book on the card: {books}"
    return "/" + books[0].relative_to(fs.fs).as_posix()


def path_hash(sd_path: str) -> str:
    """The Library index's key for a path (64-bit FNV-1a), as the ratings file writes it."""
    value = 14695981039346656037
    for byte in sd_path.encode():
        value ^= byte
        value = (value * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"{value:016x}"


def ratings_line(fs: SimFs, book_hash: str) -> str | None:
    path = fs.crosspoint / RATINGS_FILE
    if not path.exists():
        return None
    for line in path.read_text().splitlines():
        if line.lower().startswith(book_hash.lower() + " "):
            return line
    return None


def set_server_rating(manifest: dict, book_id: int, stars: float | None) -> None:
    dev = sim_device(manifest)
    request_json("PUT", dev.api(f"/plugin/catalog/books/{book_id}/rating"), dev._headers(),
                 {"rating": stars}, ok=(200, 201, 204))


def server_rating(manifest: dict, book: dict) -> float | None:
    """The exact rating BookOrbit keeps, half stars included, as its web API shows it (the
    reader API rounds it)."""
    admin, book_id = admin_book(manifest, book)
    detail = request_json("GET", admin.api(f"/books/{book_id}"), admin._headers(), ok=(200,))
    rating = detail.get("ratingExact")
    if rating is None:
        rating = detail.get("rating")
    return None if rating is None else float(rating)


@needs(*PSRAM_SIM_ENVS)
def scenario_book_rating_saved_and_sent() -> None:
    """On the end-of-book screen, Left reaches the star row above the list; Right held moves a
    whole star and a press half a star, so three holds and a press pick 3.5 stars, and Confirm
    saves them on the card, waiting for BookOrbit. The next sleep sync finds the book by its
    hash and sends the rating, which BookOrbit then keeps exactly; its rounded 4 coming back
    leaves the card's 3.5 alone."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_sent"]]
    _, book_id = admin_book(manifest, book)
    set_server_rating(manifest, book_id, None)
    try:
        with sd_card(manifest) as fs:
            fs.enable_sync_on_sleep()
            sim_path = fs.open_book(book)
            finished(fs, sim_path)
            script = ";".join(["9000:LEFT:120", *presses(9600, "RIGHT:800", 3, 1300), "13600:RIGHT:120",
                               "14600:CONFIRM:120", "17000:QUIT"])
            output = run_simulator(fs, script, choice="none", timeout_s=RUN_TIMEOUT_S, wake_into_reader=True)
            assert "Rate this book: 0 stars on the card" in output, \
                f"the end screen showed no star row:\n{output[-3000:]}"
            assert f"Rating saved: 3.5 stars for {book['hash']}" in output, \
                f"the star row did not save 3.5 stars:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:3] == ["3.5", "1"], \
                f"unexpected rating on the card: {line!r}"

            fs.set_open_book(sim_path)
            output = sleep_sync(fs)
            assert f"Rating sent: book {book_id}, 3.5 stars" in output, \
                f"the sleep sync did not send the rating:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:4] == ["3.5", "0", str(book_id)], \
                f"the sent rating was not marked sent: {line!r}"
            assert server_rating(manifest, book) == 3.5, \
                f"BookOrbit does not keep the exact rating: {server_rating(manifest, book)}"
    finally:
        set_server_rating(manifest, book_id, None)


@needs(*PSRAM_SIM_ENVS)
def scenario_book_rating_prefilled_from_bookorbit() -> None:
    """A book already rated 3.5 in BookOrbit: the sleep sync brings the open book's rating down
    as BookOrbit's reader API gives it (4, rounded half up), and its end-of-book screen starts
    from those stars and asks whether to keep them; Confirm on the star row keeps them without
    sending anything."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_prefill"]]
    _, book_id = admin_book(manifest, book)
    set_server_rating(manifest, book_id, 3.5)
    try:
        with sd_card(manifest) as fs:
            fs.enable_sync_on_sleep()
            sim_path = fs.open_book(book, progress=(2, 0, 10))
            output = sleep_sync(fs)
            assert (f"Rating from BookOrbit: {book['hash']}, 4 stars" in output
                    or f"Rating from BookOrbit: book {book_id}, 4 stars" in output), \
                f"the sleep sync did not read the open book's rating:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:3] == ["4", "0"], \
                f"the rating was not kept on the card: {line!r}"

            finished(fs, sim_path)
            output = run_simulator(fs, "9000:LEFT:120;10500:CONFIRM:120;12500:QUIT", choice="none",
                                   timeout_s=RUN_TIMEOUT_S, wake_into_reader=True)
            assert "Rate this book: 4 stars on the card" in output, \
                f"the end screen did not start from BookOrbit's rating:\n{output[-3000:]}"
            assert "Rate this book: kept 4 stars" in output, \
                f"Confirm on the unchanged stars did not keep the rating:\n{output[-3000:]}"
            assert "Rating saved:" not in output, "keeping the rating saved it again"
    finally:
        set_server_rating(manifest, book_id, None)


@needs(*PSRAM_SIM_ENVS)
def scenario_book_rated_from_library_menu() -> None:
    """Holding Select on a book in the Library opens its menu, whose first item is Rate Book;
    picking 4.5 stars (Up from "No rating" wraps to 5, then down half a star) saves
    them on the card with the book's place, so the list shows them, and the next sleep sync
    sends them to BookOrbit."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_library"]]
    _, book_id = admin_book(manifest, book)
    set_server_rating(manifest, book_id, None)
    sim_path = f"/books/{Path(book['file']).name}"
    try:
        with sd_card(manifest) as fs:
            fs.place(LIBRARY / book["file"], sim_path)
            fs.update_settings(shortPwrBtn=SHORT_PWRBTN_LIBRARY, librarySortMethod=LIBRARY_SORT_TITLE)
            script = ";".join([
                "5000:POWER:120",        # the Library, sorted by title: the one book is selected
                "9000:CONFIRM:1500",     # held past 1 s: the book's menu, Rate Book first
                "12000:CONFIRM:120",     # Rate Book: the picker starts on "No rating"
                *presses(13000, "UP:120", 2, 400),
                "15000:CONFIRM:120",     # 5, then 4.5 stars
                "19500:QUIT",
            ])
            output = run_simulator(fs, script, choice="none", timeout_s=RUN_TIMEOUT_S)
            assert f"Rating saved: 4.5 stars for {book['hash']}" in output, \
                f"Rate Book did not save 4.5 stars:\n{output[-3000:]}"
            assert "List stars: 1 rated books" in output, \
                f"the Library did not reload the stars it shows:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1] == "4.5" and line.split()[-1] == path_hash(sim_path), \
                f"the rating does not name the book's place: {line!r}"

            # Sent at once when the Library had Wi-Fi up, else by the next sleep sync.
            fs.enable_sync_on_sleep()
            fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)  # no book open: the BookOrbit Home's sync
            output += sleep_sync(fs)
            assert f"Rating sent: book {book_id}, 4.5 stars" in output, \
                f"the Library's rating never reached BookOrbit:\n{output[-3000:]}"
            assert server_rating(manifest, book) == 4.5, "BookOrbit does not keep the half star"
    finally:
        set_server_rating(manifest, book_id, None)


@needs(*PSRAM_SIM_ENVS)
def scenario_older_rating_shows_in_the_library() -> None:
    """A rating saved before the lists showed stars names no place on the card. Opening the
    Library finds its book among the recently opened ones by content, records the place, and
    shows the stars; the next opening reads them straight from the file."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_library"]]
    sim_path = f"/books/{Path(book['file']).name}"
    with sd_card(manifest) as fs:
        fs.place(LIBRARY / book["file"], sim_path)
        fs.write_recent_books([sim_path])
        (fs.crosspoint / RATINGS_FILE).write_text(f"{book['hash']} 3 0 0\n")
        fs.update_settings(shortPwrBtn=SHORT_PWRBTN_LIBRARY)  # the Library opens on Recently Opened
        script = "5000:POWER:120;8000:QUIT"
        output = run_simulator(fs, script, choice="none", timeout_s=RUN_TIMEOUT_S)
        assert "List stars: found 1 rated books by their content" in output, \
            f"the Library did not place the older rating:\n{output[-3000:]}"
        assert "List stars: 1 rated books" in output, f"the Library shows no stars:\n{output[-3000:]}"
        line = ratings_line(fs, book["hash"])
        assert line is not None and line.split()[1] == "3" and line.split()[-1] == path_hash(sim_path), \
            f"the rating does not name the book's place: {line!r}"

        output = run_simulator(fs, script, choice="none", timeout_s=RUN_TIMEOUT_S)
        assert "found 1 rated books" not in output and "List stars: 1 rated books" in output, \
            f"the place was not kept:\n{output[-3000:]}"


@needs(*PSRAM_SIM_ENVS)
def scenario_ratings_pulled_for_books_on_the_card() -> None:
    """A book on the card, never opened, rated 4.5 in BookOrbit: the sleep sync hashes the
    Library's books offline and brings their BookOrbit ratings down (rounded half up to 5 by
    BookOrbit's reader API), so the Library shows the stars, and the rating follows the book
    when the device scan files it. A rating cleared in BookOrbit is cleared on the card at the
    next sync."""
    manifest, library = load_seed()
    book = library[FRESH_BOOK["rating_pull"]]
    _, book_id = admin_book(manifest, book)
    set_server_rating(manifest, book_id, 4.5)
    sim_path = f"/books/{Path(book['file']).name}"
    try:
        with sd_card(manifest) as fs:
            fs.place(LIBRARY / book["file"], sim_path)
            fs.enable_sync_on_sleep()
            # With no book open, the sleep sync runs for the BookOrbit Home.
            fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
            output = sleep_sync(fs)
            assert "Book hashes: 1 books, 1 newly hashed" in output, \
                f"the sleep sync did not hash the Library's book:\n{output[-3000:]}"
            assert f"Rating from BookOrbit: {book['hash']}, 5 stars" in output, \
                f"the sleep sync did not bring the rating down:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1:3] == ["5", "0"], f"the pulled rating was not kept: {line!r}"
            assert line.split()[-1] == path_hash(only_book_path(fs)), \
                f"the rating does not name the book's place ({only_book_path(fs)}): {line!r}"

            set_server_rating(manifest, book_id, None)
            output = sleep_sync(fs)
            assert "Book hashes: 1 books, 0 newly hashed" in output, \
                f"the book was hashed again:\n{output[-3000:]}"
            assert f"Rating from BookOrbit: {book['hash']}, 0 stars" in output, \
                f"the cleared rating did not come down:\n{output[-3000:]}"
            line = ratings_line(fs, book["hash"])
            assert line is not None and line.split()[1] == "0", f"the cleared rating stayed: {line!r}"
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
