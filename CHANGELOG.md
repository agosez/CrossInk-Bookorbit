# Changelog

This repository is a fork of [CrossInk](https://github.com/uxjulia/CrossInk) and
records only its own additions. Each release states the CrossInk version it is based
on; for everything inherited from upstream, see the
[CrossInk changelog](https://github.com/uxjulia/CrossInk/blob/main/CHANGELOG.md).

## [Unreleased]

Little Library build for the Xteink X4 Classic. Based on CrossInk-Bookorbit v2.0.0+bookorbit.1 (CrossInk v2.0.0).

### Added

- Every change merged into this repository now publishes a numbered X4 Classic build, `v2.0.0+bookorbit.1.build.N`. Settings > System > Check for Updates installs it over the air, and only offers a build whose number is higher than the installed one. The first rebuilt firmware has to be installed by SD Card Firmware Update, because the reader's old firmware looks for updates in a repository that no longer exists.
- **Wi-Fi at Home** (Settings > System, on by default). On Home, the Library, Browse Files, File Transfer and Settings, the reader joins your saved Wi-Fi in the background, with no connecting screen, and a Wi-Fi icon appears next to the battery. While it shows, the web page, the Calibre plugin and WebDAV answer at http://library.local/ and at the reader's address, and catalog downloads and other Wi-Fi features start straight away. Wi-Fi turns off when you open a book, when the reader sleeps, and after 10 minutes without a button press; any press brings it back. A file still uploading keeps the reader awake. If no network answers, it tries again after 30 seconds, then less and less often.

- **Sync on open.** With Wi-Fi at Home connected, opening a book first pulls its BookOrbit position and opens there when that save is the newer one.
- **Download Missing Books** (Settings > BookOrbit Sync, off by default). Each sleep sync goes through your whole BookOrbit library, newest first, and downloads every book that is not on the card, into the folders BookOrbit names. It stops when the card would drop below 512 MB free, the battery is under 15% without a charger, memory runs low, or you wake the reader, and carries on at the next sleep. A book you delete from the reader stays deleted: the reader remembers every book it has seen on the card. The catalog still downloads it if you ask. Turning the setting off and on again forgets that list.
- **Just downloaded** shelf on the BookOrbit Home's Library page, in place of Recently added: the last 8 books Download Missing Books brought to the card, newest first. Press a cover to open the book. A book you delete leaves the shelf. Settings > BookOrbit Sync > Home offers it as the second shelf choice, and a shelf you had set to Recently added now shows it.
- **Background catalog downloads.** Download in the BookOrbit catalog no longer shows a downloading screen: the book downloads while you keep browsing, and its row shows how far it has got. Up to 8 books can wait their turn. Leaving the catalog or opening a book before they finish shows "Finishing downloads" until they do; Back cancels them.
- A book on a BookOrbit Home shelf that is not on the card yet now downloads behind Home while Wi-Fi at Home is connected, with a short "Downloading..." notice, instead of opening the catalog's download screen.
- **Next in series** at the end of a book. When the next book of the series is on the card, the end screen offers "Next in series: <title>" and opens it. When it is not, "Get the next in series from BookOrbit" finds the book numbered after the one you finished, downloads it and opens it, or says the series has nothing after it.
- **Sync on Sleep covers your recent books.** After the open book, up to 10 of the books on Home have their positions brought up to date, newest save winning, before the BookOrbit Home refreshes. Books that did not move on either side are skipped without being opened.
- **"Previously…" recap.** Opening a book after 3 or more days away first shows a card with the chapter, how long the book was put down and the last lines read before your page. Any button closes it. It shows once per time away, only for books read on this firmware, and leaves out the time away when the clock is not known. Change the days, or turn it off, in Settings > Reader > Recap After Time Away.
- **Peek Page.** Pin a page you keep going back to (a map, a cast list) from the reader menu's Location tab, then jump to it and back to exactly where you were. Set **Peek Page** as a power-button action to do both with one press. Each book keeps its own pin.
- **Sleep at Chapter End**, in the reader menu's More tab: after 1, 2 or 3 chapters, turning into the next chapter saves that page and puts the reader to sleep, so it wakes at the start of the new chapter.
- **Device PIN** (Settings > System > Device). A 4-digit PIN asked every time the reader is turned on or woken, before your book or Home shows. Up or Right raises the digit, Down or Left lowers it, Confirm moves to the next box, Back steps back. Set it by typing it twice; the same row changes it or turns it off after asking for the current one. Five wrong tries mean a 30-second wait. A forgotten PIN is removed by deleting `.crosspoint/device_pin.bin` from the SD card on a computer: the PIN locks the screens, it does not encrypt the card.
- **Search** from the BookOrbit Home: a search button sits in the Home page's title row (press Up from the current book to reach it) and opens the Library on its keyboard.
- **Battery Use** (Settings > System > Device): how much battery the reader uses asleep (per day), awake (per hour) and for each sleep sync, from your recent use. Time on the charger is left out.
- **Performance Mode** (Settings > System, on by default). The reader no longer slows its processor down after a minute without a button press, so the first page turn or menu after a pause is as quick as the rest. Turn it off to save a little battery.
- **Instant Wake** (Settings > System > Device, 60 minutes by default). After the reader goes to sleep, it waits in a light sleep for the chosen time, so a Power press brings it back in about a second, in your book or on Home, with the Device PIN first when one is set. Once that time runs out untouched, the sleep finishes as before: Sync on Sleep runs, then deep sleep, and a Power press during that sync still wakes the reader. Choose Off, or 15 to 180 minutes in steps of 15. Shorter times use less battery.
- **Update popup.** Each sleep sync now also checks quietly for a newer build, after the BookOrbit Home and the device scan and before Download Missing Books. When it finds one, the next time Home shows (never over a book; waking into a book waits until you go Home) a small popup says "New update available! Build N is ready to download and install." **Download** installs it straight away, with no second question; **Later** closes it. It shows once per build and comes back only when an even newer build appears. Settings > System > Check for Updates still works as before.
- **Rate this book.** With BookOrbit set up, the end-of-book screen of an EPUB shows five stars above the next-book list. Press Up (or Left) from the first row to reach them, Left and Right to pick, Confirm to save; on a touch screen, tap a star. The rating is saved on the card at once and reaches BookOrbit straight away when Wi-Fi is on, otherwise with the next sleep sync. A book that already has a rating asks "You rated this book. Keep it?": Confirm on those stars keeps them, or pick other stars and Save. BookOrbit leaves a rating unchanged when the book's rating field is locked in its metadata.
- **Rate a book from the Library or Browse Files.** Hold Select on a book: **Rate Book** is the first item of its menu. Pick No rating or anything from half a star to 5 stars. The rating is the same one the end-of-book screen uses, saved on the card and sent to BookOrbit straight away when Wi-Fi is on, otherwise with the next sleep sync.
- **Stars in the lists.** Every EPUB shows five stars at the right of its row in the Library and in Browse Files: empty until you rate it, then filled to its rating (in Browse Files they take the place of the file extension; a pinned file keeps its pin mark).
- **Half stars.** Ratings now go in half stars, as BookOrbit keeps them. A half star shows as a half-filled star everywhere stars show. On the end-of-book screen, Left and Right move half a star at a time; hold the button to move a whole star (and another every half second). On a touch screen, tapping the left half of a star gives half of it. Rate Book in the Library and Browse Files lists every step from 0.5 to 5 stars. A half star you give on the reader reaches BookOrbit exactly. BookOrbit only sends whole stars to readers (it rounds 3.5 up to 4), so a half star given on the BookOrbit website shows rounded up on the reader; one you gave on the reader stays as you gave it.
- **Ratings sync both ways.** Each sleep sync now also brings down BookOrbit's ratings for every book on the card, not just the open one, so a book you rate in BookOrbit shows its stars on the reader, and a rating you clear there is cleared here. A rating you gave on the reader that has not reached BookOrbit yet always wins. The first sync after the update reads each book once to identify it (up to 400 books per sync), so it can take a little longer on a big card.
- **Sync While Asleep** (Settings > BookOrbit Sync, every 4 hours by default). Once a sleep sync has run, the reader now wakes itself behind the sleep screen every few hours, runs the sleep sync again (Download Missing Books included) and goes back to sleep, so books you add to BookOrbit come down while the reader lies asleep instead of waiting until the next time you put it to sleep. Choose Off, or every 2, 4, 8, 12 or 24 hours. It skips its next wake when the battery is under 20% with no charger, and pressing Power wakes the reader as usual. X4 Classic only.
- **Dog-ears.** A bookmarked page shows a small folded corner at its top right. **Next Dog-Ear** and **Previous Dog-Ear** in the reader menu's Location tab, beside View Bookmarks, jump to the nearest bookmarked page either way.

### Changed

- Library search now covers the whole Library, even from Recently Opened, and also matches series names. On the X4 Classic, Right in the Library opens Search straight away; Settings and Refresh Library moved to the end of the Left list.
- Sync on Sleep no longer leaves a book's position for a manual sync when its rules cannot decide: the newest save wins, comparing BookOrbit's timestamp with the time the reader last moved the position (a new `saved_at.bin` beside the book's progress). A never-synced book with a time missing on one side takes the further position. A position the web reader only re-dated still never pulls the reader back.
- Sync on Sleep also runs with no book open when the BookOrbit Home theme is in use, so its tile, shelves and stats stay fresh, and when Download Missing Books is on.
- Joining Wi-Fi at Home sets the clock from the internet each time.
- Holding Confirm in a book now toggles the page's bookmark by default (Settings > Controls > Front Buttons > Long-press Menu). A reader updated with it set to Off gets the new default once; choosing Off again keeps it.
- Check for Updates now reads only this repository's releases, never agosez/CrossInk-Bookorbit or upstream CrossInk.
- What's New now points to this repository's releases page for the full changelog.
- The messages for a book that cannot be opened, or a chapter with broken markup, now name Little Library instead of CrossInk.
- The reader is now **Little Library**: the boot screen and the plain built-in sleep screen show that name with an open-book logo instead of CrossInk and its drop. Your own boot and sleep pictures are untouched.
- Screens that need Wi-Fi reuse a connection that is already up, and joining a saved network no longer shows a "connecting" page.
- Joining a network by hand in Settings > System > WiFi Networks now leaves Wi-Fi on when Wi-Fi at Home is on.
- File Transfer lists **OPDS Browser** only once an OPDS server is saved.
- The web page is titled Little Library, shows the open-book logo, and answers at **http://library.local/** instead of crosspoint.local. Routers list the reader as **LittleLibrary-&lt;MAC&gt;**. The hotspot name stays CrossPoint-Reader.
- **Faster reading and Home.** While you rest on a page, the reader draws the next page ahead of time and, after a moment, lays out the next three chapters a little at a time, so turning into a new chapter does not stop on "Indexing". Any button press pauses this work.
- The letters drawn while reading are kept across sleep (in `.crosspoint/glyph_cache.bin`), and the reader keeps eight times as many in memory, so the first pages after waking draw as quickly as the rest.
- Each sleep sync gets the five newest downloaded books ready to open (their layout data and Home covers) and brings the Library up to date with the books it downloaded, so neither stops on a "Loading" or "Reading card" screen later.
- The BookOrbit Home no longer shows a "Loading" popup for covers: a cover it has not made yet shows the book icon and appears once ready, one at a time, and covers already shown come back instantly. A book you are reading gets its Home covers made after a few seconds on a page. A book whose cover picture cannot be read keeps the book icon instead of being tried again.
- Book covers decode at a smaller size when the thumbnail is small, which makes new covers several times faster to make.
- Joining your saved Wi-Fi is quicker: the reader remembers the channel and access point it last joined and goes straight to them, falling back to a full scan if that fails.
- The card's used and free space shown on Home is remembered across sleep and only measured again when the card's books change.
- Scanning the card for the Library is quicker: the folder walk keeps each folder open instead of reopening it for every book (from CrossInk `0168bcc5`).
- Two speed-ups from CrossInk: page drawing does less work on the X4 Classic, and opening a book for the first time reuses the open EPUB file instead of reopening it for every part.
- **Back returns to the Home menu.** With the BookOrbit Home, Back from a screen opened from the Home menu (Library, Browse Files, BookOrbit, Plugins, File Transfer or Settings) now lands on the menu with that entry still selected instead of on Home, also after the restart some of these screens make on the way out. Back again goes Home. Leaving a book still goes straight Home.

### Fixed

- The **Just downloaded** shelf now lists the books most recently added to your BookOrbit library first. Before, it kept the last 8 books downloaded, so while Download Missing Books worked through the rest of a big library, older books pushed the new ones off the shelf (and a night's new books showed oldest first).
- The **Just downloaded** shelf now picks up the night's downloads even when the open book's own sync failed.
- **Download Missing Books** now actually downloads during the sleep sync. It asked for more free memory than the reader has left once Wi-Fi and the rest of the sync have run, so every pass stopped before its first book while the other sync steps went through. It now uses the same memory check as the rest of the sync. It also joins Wi-Fi again if the open book's sync had turned it off, and writes how its last pass went to `.crosspoint/bookorbit_auto_download_last.txt` on the card.

### Removed

- The Include Release Candidates setting. This repository publishes no release candidates.
- **Join a Network** and **Calibre Wireless** in File Transfer while Wi-Fi at Home is on: the web page and the Calibre plugin already work in the background.
- The Sync Server rows (Sync Books, Reading Stats, Clippings) in File Transfer. A KOReader account saved before v2 used to bring them back.
- The BookOrbit catalog's root now lists only **Continue Reading, All Books, Series, Authors and Want to Read**, in that order. On device, In progress, Search, Recently added, Libraries, Collections and SmartScopes are gone from it, and opening the catalog no longer counts the books on the card first. Search from the BookOrbit Home, and the Home shelves for collections and SmartScopes, stay.

### Fixed

- Rated books now show their stars in the Library. A rating given before the update (on the end-of-book screen) did not know where its book sits on the card, so the Library could not place it. Opening the Library now finds those books among your recently opened ones (any others at the next sleep sync), remembers where they are, and shows their stars from then on. The Library's cover view (Recently Opened as a grid) also shows a rated book's stars on a small white tag at the foot of its cover.
- Books copied to the card by hand, such as fresh BookOrbit downloads put back after deleting everything, are recognised again by the sleep sync and the Home tile's card scan. They used to show as deleted and not downloaded: a book at a path the reader had seen before, with a new size, was never checked again. Every sleep sync now rebuilds the Library index and checks every book the download list does not already hold at its current size.
- A damaged recent-books, Wi-Fi or reader state file on the SD card no longer crashes the reader or leaves it restarting at boot. Saved text that is too long or cut short is now rejected, and the reader carries on without that file.
- Number settings that can go above 127, such as Line Spacing, now wrap back to their lowest value after the highest. Stepping them used to skip past the top and land on a wrong, very low value.
- A settings file that cannot be opened for saving is now reported in the log.
- The dog-ear no longer covers the battery. On a bookmarked page, the top status bar's right-hand items (the battery, usually) now move left of the folded corner.
- The front Left and Right buttons now move through the end-of-book screen. They used to turn the page on the press instead, so only the side buttons reached the list.
- A bookmark keeps its chapter title intact when the title is too long for the reader to store in full (past about 23 letters in Cyrillic or Greek, or 15 characters in Chinese or Japanese). The cut could fall in the middle of a character, which the bookmark list showed as a stray symbol and BookOrbit stored as `�`. Bookmarks saved before this update show correctly on the reader too (from CrossInk-Bookorbit `6e12c188`).
- Custom SD fonts whose files carry wrong style information now get the right regular, bold and italic faces: the file name decides when it says which style it is (from CrossInk `fe3f579d`). The font list is rebuilt once after the update.
- The settings list no longer takes twice the memory it needs: Recap After Time Away and Performance Mode were missing from its size, so it grew to double when built.
- Syncing from the reader menu while the chapter is still being laid out, or while later chapters are being prepared, now closes those half-written files first, so the restart that follows cannot leave a damaged chapter cache.

## [v2.0.0+bookorbit.1] - 2026-11-26

Based on CrossInk v2.0.0.

### Added

- Releases now include a firmware for the BOOX Picco. It installs over USB into the reader's application slot and leaves the factory recovery software untouched; see [Installation](docs/installation.md#boox-picco). As on upstream CrossInk, Picco has no Wi-Fi or SD card firmware update.

### Changed

- Interface languages other than English are no longer built into the firmware: CrossInk v2.0.0 moved them out to make room. This fork publishes its own language packs, so **Settings > System > Device > Download Languages** installs them over Wi-Fi, and after the update What's New offers to download the language you were using. Upstream's packs cannot be used here: they lack this fork's screens. Each release also carries `crossink-languages-<version>.zip` for installing them from the SD card instead.
- The BookOrbit screens, sync messages and Home theme are now translated into the 34 languages CrossInk v2.0.0 offers besides English, not only the 8 this fork covered before. Each language pack must stay under 64 KB on the reader, so Bulgarian, whose pack is nearly full with CrossInk's own text, gets the Home theme and the main menus only, and a few long messages stay in English in Ukrainian, Kazakh, Russian and Belarusian: the clock prompt and some rare server errors.
- The OPDS browser moves from Home to File Transfer, as in CrossInk v2.0.0, to make room for Plugins. The BookOrbit catalog stays on Home; on the Cover Grid home screen its tab now sits next to Plugins.
- The Xteink X3 and X4 no longer have an OPDS browser: CrossInk v2.0.0's latest changes no longer fit on them alongside BookOrbit, and the BookOrbit catalog covers the same need. Its File Transfer entry, its settings and its section of the web settings page are gone on these two readers; saved OPDS servers stay on the SD card. The X4 Pro, X4 Classic, Sticky, Picco and EEGO A4 keep it.
- A book download from the BookOrbit catalog now reserves room for the largest piece of secure data the way CrossInk v2.0.0 does for OPDS books: once the request is sent, while memory is still in one piece. A server that agrees to small pieces, as most nginx and Apache setups do, no longer costs that reservation at all ([#96](https://github.com/agosez/CrossInk-Bookorbit/issues/96)).
- A BookOrbit book download that loses its connection now picks up where it stopped instead of starting over, with BookOrbit 3.4.0 or later, and only gives up after three attempts in a row that bring nothing more of the book. It used to give up after three failed attempts, even when each one had got further, and every new attempt downloaded the whole book again. What a failed download received also stays on the card, and so does what a reset or a flat battery interrupted: the next download of that book continues from there. The card keeps this for one book at a time, and cancelling a download discards it. This covers the catalog, Home's shelves and the book updates a sync offers. If the book changes on the server in the meantime, the download starts over rather than mixing the two versions.
- On the X3 and X4, the BookOrbit catalog now remembers where up to 2048 downloaded books landed, up from 512, as the X4 Pro and reTerminal Sticky already did. Beyond 512, older books filed in the server's series folders used to lose their on-device dot and drop out of "On device"; they now keep both. The reader no longer holds that list in memory while you browse the catalog: each page, Home's shelves and each step of the card scan look their books up on the SD card, all at once.
- KOReader Sync, which CrossInk v2.0.0 renames Sync Server and extends to reading stats and clippings, stays out of this fork, and so do its new Sync Book, Sync Folder and Sync Books actions. A KOReader account saved before this fork removed it keeps them.

### Fixed

- Shortcuts set to BookOrbit Sync keep working after this update. CrossInk v2.0.0 gives the numbers they were saved under to Back Home and Home/Reader, so they are carried over the first time the device starts, on every button that offers BookOrbit Sync, the Home key and Quick Actions included.
- BookOrbit Sync no longer sends a guessed position when the device cannot place the page within the book's structure: the sync stops with an error instead. A guessed position could send another reader to the wrong place, or to the start of the book.
- Download Languages and Hyphenation Packs work on the X3 and X4. The download failed every time after a minute of waiting: with Wi-Fi on, the reader had too little memory left for the secure connection it opened. It now uses the lighter one that BookOrbit Sync and font downloads already use, as CrossInk v2.0.0-RC also fails there ([CrossInk#927](https://github.com/uxjulia/CrossInk/issues/927)).

### Security

- Language and hyphenation catalogs are now signed by this fork's release workflow, and the reader refuses one whose signature does not hold. The signature also covers the license and source indexes each pack comes with, so every file a language or hyphenation download writes to the SD card is checked against it, whatever the connection it arrived over.

## [v1.6.1+bookorbit.9] - 2026-11-22

Based on CrossInk v1.6.1.

### Added

- With the BookOrbit theme, the reader now recognises the BookOrbit books that reached the card without the catalog (copied over USB, sent by another app such as Apogee, downloaded by another reader), including books never opened. At each sleep sync and each sync of Home's BookOrbit tile, it looks at the books the Library has seen arrive since the previous sync and recognises them by their content, the way KOReader sync does, so whatever the file is called and even when your server has since rewritten the book's metadata. Each one moves where a catalog download would have put it, following your KOReader file naming template under the download folder, with its reading position, bookmarks and highlights. It then has its on-device dot in the catalog, shows under "On device" and counts on the Library page's card tile. A second copy of a book already in place is deleted; the reading position and highlights stay with the copy that is kept. Books in /Read stay where they are, and so does a book whose place is taken by a different file. Files BookOrbit does not recognise are left alone and listed in its KOReader Books to Review, under the title and author the Library shows, where you can link them to a book by hand; a later sync then files them too. The first syncs after updating do this for the books already on the card, 200 at a time on the X3 and X4. The sync of Home's BookOrbit tile shows each step with a count and a progress bar, looking for the new books on the card, then filing them, and ends on how many books it recognised and moved and how many copies it deleted.
- When a BookOrbit sync finds that the library's file of the open book changed after it reached the reader, it now offers to update the copy on the reader. BookOrbit rewrites a book's file when its details are edited, and from then on (BookOrbit 3.6.0 and later) it takes no highlights or bookmarks from the older copy. Update downloads the library's file over it and reopens the book, with its highlights, bookmarks, reading position and sync state; the highlights and bookmarks then go to the server again, including any an earlier release counted as sent. A highlight in a chapter the new file changed stays in the book's highlights, marked as such, but is no longer drawn in the book, opened at its place or synced. Not now goes back to the book. The sync behind the sleep screen never asks; the next manual sync does. A book copied to the card works too: the server finds it from its older file.

### Changed

- The BookOrbit catalog now remembers where up to 512 downloaded books landed (2048 on the X4 Pro and reTerminal Sticky), up from 128. Beyond 128 downloads, older books filed in the server's series folders used to lose their on-device dot and drop out of "On device"; they now keep both, and the BookOrbit count on the Library page's card tile (BookOrbit theme) no longer stops at 128. The existing record is converted automatically the first time it is read.
- Selecting a book in the BookOrbit catalog, or on a BookOrbit theme shelf, that is already on the card where your server's file naming template puts it, sent there by another app or copied over USB, now opens that copy instead of downloading it again, and the catalog marks it as on the device from then on. The file there must have the size of the library's file; a different one is downloaded over as before (based on a contribution by MasonNight).

### Fixed

- Bookmarks received from BookOrbit now each land at their own place in the chapter, with their percentage, instead of all at the chapter's start, where each one replaced the bookmarks already there and left a single bookmark per chapter. The next sync then deleted the replaced bookmarks on the server as well, for every reader. The first sync of each book after updating asks BookOrbit for all its bookmarks again (BookOrbit 3.5.0 and later): those the reader lost come back, and those left at 0% move to their place. A bookmark deleted on the reader since that book's last sync comes back once with them. Bookmarks the server already deleted cannot be brought back.
- The BookOrbit catalog's "On device" list now shows every book instead of stopping at 200, and its count on the catalog's first page no longer stops there either. The list is sorted on the SD card and read a page at a time, as the server's listings are, so a long one no longer takes the reader's memory (based on a contribution by MasonNight).
- A BookOrbit sync no longer counts highlights and bookmarks as sent for a book whose copy on the reader differs from the library's file. BookOrbit rewrites a book's file when its details are edited, and from then on (BookOrbit 3.6.0 and later) it takes no highlights or bookmarks from the older copy. v1.6.1+bookorbit.7 counted them as sent anyway, so they never went again; v1.6.1+bookorbit.8 kept them on the reader without saying why. The sync now keeps them for later and says "Your library has a newer copy".
- Downloading a book again from the BookOrbit catalog, over a copy that differs from the new one, no longer leaves its highlights, bookmarks and BookOrbit sync state behind with the old copy.
- Moving a book with the file transfer page or over WebDAV now keeps its reading position, reading stats, reader settings and place in recent books, as renaming it already did.
- With the BookOrbit theme, the message shown while Home's BookOrbit tile syncs no longer runs off the screen when it is longer than one line, as "Fetching your BookOrbit stats..." is in French. It now wraps onto the next line, on a screen titled BookOrbit Sync like a book's sync.

## [v1.6.1+bookorbit.8] - 2026-11-13

Based on CrossInk v1.6.1.

### Added

- With the BookOrbit theme, the two shelves at the top of the Library page, Discover and Recently added, can each show something else: Discover, Recently added, Want to Read, one of your BookOrbit collections or one of your SmartScopes. Pick them in Settings > BookOrbit Sync > Home. Its Refresh lists row fetches your collections and SmartScopes from the server, so one created since is there to pick. Each shelf's header names what it shows, with an icon to match: a folder for a collection, an aperture for a SmartScope, a bookmark for Want to Read. A collection or SmartScope shelf shows its most recently added books. Leaving the screen after a change syncs Home, so the new shelves are there when it opens. After updating, Home shows only the device's own data until its next sync.
- With the BookOrbit theme, "All (N) >" in the header of Home's Also Reading tile now opens the BookOrbit catalog's Continue Reading list, where every book you are reading shows, not only the few that fit on Home. On the X3 and X4, Up and Down select it after the BookOrbit tile; on touch devices, a tap anywhere on the tile's header opens it. Without a BookOrbit account, it opens the Library.

### Changed

- With the BookOrbit theme, the number in "All (N)" on Home's Also Reading tile is now how many books that Continue Reading list holds, counted on the server at each sync. It used to count the recent books on the device, so it could read "All (0)" above books being read elsewhere. Without a BookOrbit account, it still counts the recent books on the device. After updating, Home shows only the device's own data until its next sync.
- The Home menu of the BookOrbit, Minimal and Dashboard themes is now a grid of tiles in the BookOrbit Home's style, each with an icon and its name, and the selected tile is circled as on Home. The grid starts right under the title, where Home's tiles start, and its size follows the number of entries; with the BookOrbit theme's two extra entries, the old list sat well below the middle of the screen, close to the button hints. The menu now reopens on the entry you last opened from it, until the reader restarts.
- A BookOrbit sync now brings down every highlight added or deleted on the web, then sends every new highlight of the book, as it already did for reading sessions. It used to move 8 each way per sync, so a book highlighted offline, or on the web, took several syncs to catch up. The sync screen shows each direction on its own: "Receiving highlights from the server", then "Sending highlights to the server", each with a count ("16 / 100") above a progress bar.
- The summary at the end of a BookOrbit sync now counts highlights both ways: those received from the server, added or deleted on the reader, and those sent, added or deleted on the server. A highlight deleted on the reader that the sync also deleted on the server was not counted before, and a deletion from the web counted even when the reader no longer had that highlight.

### Fixed

- Deleting a highlight on the reader now also deletes it in BookOrbit for a book with more than 64 highlights. Past that number the reader stopped telling the server which highlights it still held, for lack of memory, so deletions on such a book never left the reader. That list now takes about half the memory, and it is left out only when memory is short.
- On the X3 and X4, a BookOrbit sync no longer restarts the reader when the server holds many highlights for the book that the reader has not received yet, as it does for every book after a BookOrbit upgrade. The server sends up to a hundred of them in each reply, and reading that reply whole could run out of memory. The reader now reads the reply as it arrives and keeps only the highlights it takes.
- On the X3 and X4, a BookOrbit sync no longer restarts the reader for a book that holds many highlights, around a hundred. The sync read the book's highlight positions up to three times over while connected, and making room for the first highlight received doubled the book's list of highlights in memory; either could leave the reader out of memory. It now reads the positions once and sets room aside for what it receives when it opens the list, and if memory is still short it leaves the highlights on the server for the next sync instead of restarting.
- With the BookOrbit theme and Sync on Sleep, the BookOrbit tile on Home no longer counts a failed sync as done. When the sync behind the sleep screen could not exchange the book's progress with the server, Home still refreshed from the server, and the tile showed that sync as having just happened. Home now stays as it was, and the tile keeps the time of the last sync that worked.
- With the BookOrbit theme and Sync on Sleep, Home now also refreshes after a sleep sync that sent the book's progress to the server. Sending it turned Wi-Fi off, so Home could not reach the server afterwards and the tile kept the time of an earlier sync.

## [v1.6.1+bookorbit.7] - 2026-11-08

Based on CrossInk v1.6.1.

### Changed

- On the X3 and X4, a book picked on a BookOrbit theme shelf now downloads after one restart and one Wi-Fi connection instead of two. The reader used to connect, announce the download, then restart and connect again before it started.

### Fixed

- With the BookOrbit theme, Home no longer stalls at each start when the SD card is formatted as FAT32: a few seconds on a typical card, several minutes on a slow one, with the screen stuck on "Loading". Home counted the card's used space for the Library page's storage bar, which on FAT32 means reading the whole file allocation table. The storage bar now only appears on exFAT cards, where the same count takes a fraction of a second ([#110](https://github.com/agosez/CrossInk-Bookorbit/issues/110)).
- Book downloads from the BookOrbit catalog and OPDS no longer wait for that same count before they start on a FAT32 card. A card that runs out of space is still reported as full once the download fails ([#110](https://github.com/agosez/CrossInk-Bookorbit/issues/110)).

## [v1.6.1+bookorbit.6] - 2026-11-07

Based on CrossInk v1.6.1.

### Fixed

- With the BookOrbit theme, closing the panel pulled down from the top of the Home screen no longer freezes the X4 Pro and Sticky until a restart. The panel stayed on screen and the reader stopped responding to touch and buttons ([#107](https://github.com/agosez/CrossInk-Bookorbit/issues/107)).
- On the X3, the frame around the selected book on the BookOrbit theme's Library page no longer runs into the frame of its shelf. The shelf covers are a little smaller to make room, and the next sync downloads them again at their new size ([#108](https://github.com/agosez/CrossInk-Bookorbit/issues/108)).

## [v1.6.1+bookorbit.5] - 2026-11-06

Based on CrossInk v1.6.1.

### Added

- A BookOrbit catalog book list can be sorted and filtered by reading status. Sort offers the Library's orders that BookOrbit supports (date added, title, author by last name, recently read, series), with A-Z or Z-A first in the list as in the Library; Filter shows all books, or only unread, reading or finished ones. On the X3 and X4, Left sorts and Right filters while Up and Down move through the list, as in the Library; on touch devices, two buttons in the header do the same. The server sorts and filters, so a long list still pages exactly, and the header shows the filter and how many books match. The choice applies to the list you are in, and comes back after a download on the X3 and X4.
- BookOrbit catalog book lists are split into sections, as the Library is when its List View is Expanded: by first letter when sorted by title or author, by day when sorted by date added, and by series when sorted by series. The sort picker can switch the List View between Expanded and Compact, the same setting the Library uses.
- The BookOrbit catalog lists your Want to Read shelf, the books you most recently marked as want to read in BookOrbit, as its KOReader plugin shows them. It appears when your server offers that shelf, which holds a dozen books at most.
- Settings > System > Include Release Candidates lets Check for Updates offer this fork's release candidates, the test builds published ahead of a release. It is off by default. When on, the reader is offered whichever is newer, the latest candidate or the latest release, so it moves from one candidate to the next and then to the final release. Turning it back off keeps the installed candidate until a newer release comes out, as the updater never installs an older version.
- A new **BookOrbit** theme turns Home into pages of tiles modeled on BookOrbit's dashboard: the current book, your streak, the week's reading, your yearly goal and your other books; then the catalog's Discover and Recently Added shelves; then a year of reading, a finish forecast and your totals. Confirm resumes your book in one press. Opening Home never waits on the network: Sync on Sleep or the BookOrbit tile refresh the server's data, and your reading on the device counts on Home straight away until the server's numbers include it. Without an account the theme runs on your own numbers.
- Reading time per day is now recorded on the X4 as well, once its clock has been set over Wi-Fi. The X4 has no clock chip, so its streak and calendar statistics used to stay empty.

### Fixed

- Downloading a book from the BookOrbit catalog or an OPDS server no longer fails after about 100 KB with "Download failed" on the X3 and X4 when the server sits behind Caddy, Traefik or another proxy written in Go. These servers start with small pieces of secure data and send larger ones as the transfer goes on, and the reader made room for each new size until no large enough block of memory was left. It now sets aside room for the largest piece as the connection opens ([#96](https://github.com/agosez/CrossInk-Bookorbit/issues/96)).
- Browsing past the second page of a BookOrbit catalog listing, or opening a book found there, no longer fails with "Could not reach BookOrbit" on the X3 and X4. Every page shown used to stay in memory until too little was left for a secure connection. The catalog now keeps only the pages around the one on screen and reloads the others from the SD card, and on the X3 and X4 it opens after a quick restart, as the OPDS browser does ([#96](https://github.com/agosez/CrossInk-Bookorbit/issues/96)).

### Changed

- Back from a book list opened from Authors, Series, Collections, Libraries or SmartScopes returns to the entry you opened it from, instead of the top of that list.

## [v1.6.1+bookorbit.4] - 2026-10-30

Based on CrossInk v1.6.1.

### Fixed

- Downloading a book from the BookOrbit catalog no longer fails partway with "Download failed" on the X3 and X4. Browsing the catalog left too little memory in one piece for the secure connection, so the transfer stopped after a few percent, every time. The reader now restarts before each download, downloads the book, and comes back to the same list on the same book, after a success, a failure or a cancel. Each download takes a few seconds longer while the reader restarts and reconnects to Wi-Fi. The X4 Pro, X4 Classic and Sticky have the memory to spare and download as before ([#96](https://github.com/agosez/CrossInk-Bookorbit/issues/96)).
- BookOrbit syncs and catalog downloads, and OPDS browsing and downloads, ask the server to send its secure data in small pieces. A server that agrees, as most nginx and Apache setups do, no longer makes the reader find a large block of free memory for each piece, which is what made these transfers fail on a reader short of memory.

## [v1.6.1+bookorbit.3] - 2026-10-25

Based on CrossInk v1.6.1.

### Added

- With BookOrbit 3.5.0 or later, a book whose highlights or bookmarks were all lost on the device, with a wiped SD card for instance, gets them back from the server at its next sync. They used to stay on the server without ever coming back.

### Fixed

- Highlights and bookmarks sync correctly with BookOrbit 3.5.0, which changed how the server keeps track of what each device holds:
  - Deleting every synced highlight, or every synced bookmark, of a book on the device deletes them on the server too. BookOrbit 3.5.0 took that sync for a lost copy of the book: it kept them all and sent them back to the device.
  - A highlight that came from the server is never sent back to it. BookOrbit 3.5.0 would have read the note and style that the device does not show as removed: a note written on the web was erased, the highlight turned plain, and its range on the server shrank to nothing.
  - The first sync of each book after the server moves to BookOrbit 3.5.0 offers every highlight of the book back to the device, its own included. A highlight longer than about 2,000 characters is no longer added a second time then.
  - The sync summary counts only the highlights and bookmarks it actually added, not those the server sent again while they were already on the device.
- When two highlights for the same paragraph arrive from the server in the same sync, the second one now waits for the next sync. Both used to land, but the first one was left out of every later sync, and the book stopped sending the deletions made on the device.

## [v1.6.1+bookorbit.2] - 2026-10-13

Based on CrossInk v1.6.1.

### Added

- A BookOrbit server published behind Cloudflare Access can now be reached. Enter a Cloudflare service token — its Client ID and Client Secret — under BookOrbit Sync in the web settings, and the device presents it with every sync and catalog request (contributed by chaos2007).

### Fixed

- Opening a book in BookOrbit's web reader between two syncs no longer holds back the device's progress. The web reader saves the position it opens at, so the server's position got a new date although nobody had read a page. Sync on Sleep took that date for reading on another device, saw a conflict with the pages read on the device since, and left the progress for a manual sync without saying so; Smart sync showed the choice screen. The device now also remembers the position its last sync left both sides at, and a server position found in that chapter, at or before that page, no longer counts as the server having moved. A real conflict is still left for you to settle: someone having read further elsewhere, or having gone back to an earlier chapter, while the device read on too. A book already held back this way needs one manual sync, after which it syncs on its own again ([#91](https://github.com/agosez/CrossInk-Bookorbit/issues/91)).

## [v1.6.1+bookorbit.1] - 2026-10-05

Based on CrossInk v1.6.1.

### Added

- The Cover Grid home screen, new in CrossInk v1.6.1 on devices with PSRAM, has a BookOrbit tab once an account is set up, next to Library and OPDS.
- The date can be shown on devices without a clock chip, like the clock already could. CrossInk v1.6.1 lets you place a clock and a date in the status bars; both are offered on every device, and the date appears once the device has set its time over Wi-Fi.

### Changed

- When BookOrbit Sync asks which position to keep, it now shows this device and the server as two cards, each with its percentage, a progress bar, the page and the chapter, and marks the one that is further along as "Ahead". This is the layout CrossInk v1.6.1 gave its KOReader sync.
- A book downloaded from the BookOrbit catalog only takes its place on the card once the download is complete and the file opens as an EPUB. Until then it is kept aside, so an interrupted download no longer leaves a truncated book behind, and a download the card has no room for stops before it starts, with "Insufficient SD card space".
- Books downloaded or deleted from the BookOrbit catalog show up in the new Library right away, without rebuilding its index by hand.
- BookOrbit Sync is on the Location tab of the new reader menu on devices with buttons, and stays in Sync & Transfer on touch devices.
- Turning reading stats off for a book, new in CrossInk v1.6.1, also stops recording its reading sessions for BookOrbit.
- On devices without a clock chip, the offer to keep the clock running through sleep now appears when you add a clock or a date to a status bar, since the Hide Clock setting it used to follow is gone.

### Fixed

- Check for Updates no longer crashes and restarts the X4 Pro while it connects to Wi-Fi ([#88](https://github.com/agosez/CrossInk-Bookorbit/issues/88)).
- Once this version is installed, Check for Updates says the device is up to date instead of offering the version it already runs. Since v1.5.0+bookorbit.1 an up-to-date device was told its own release was a new version, and could install it again.
- Shortcuts set to BookOrbit Sync keep working after this update. CrossInk v1.6.1 reuses the numbers they were saved under for its Library shortcut, so they would have opened the Library instead; they are carried over the first time the device starts.
- BookOrbit Sync no longer restarts the device when the server answers with something far larger than expected, such as an error page from a proxy. The sync stops with an error instead.
- A re-download from the BookOrbit catalog can no longer cost you the book when the very last step fails: the copy you had is put back.
- Reading sessions recorded for BookOrbit are no longer lost when the reader is left through a restart, for instance when starting File Transfer from a book.
- Renaming a book from the web file manager keeps it marked as on the device in the BookOrbit catalog, as renaming it on the device already did.
- A book that has highlights can be renamed again, from the File Browser and from the web file manager. Since v1.6.0+bookorbit.1 the rename was refused with an error, because the highlights are stored under the book's contents rather than its name and the rename tried to move them.

## [v1.6.0+bookorbit.2] - 2026-10-01

Based on CrossInk v1.6.0.

### Added

- **Sync on Sleep**: with this new BookOrbit option turned on, the device syncs the book you last had open each time it goes to sleep (progress, highlights, bookmarks and reading sessions). The sync runs behind the sleep screen, which is drawn again once it is over because it loses some contrast meanwhile, then the device finishes going to sleep. Waking the device during the sync cancels it. Progress is resolved the way Smart sync resolves it, and a conflict is left for your next manual sync ([#74](https://github.com/agosez/CrossInk-Bookorbit/issues/74)).
- BookOrbit Sync can now be assigned to the Power + Up combo, and to the Up + Down combo on devices that have it, like the other sync actions. It was only offered for the power button's short and long presses ([#85](https://github.com/agosez/CrossInk-Bookorbit/issues/85)).

### Fixed

- Highlights made in text outside a regular paragraph now sync to BookOrbit. That covers books whose text sits in blockquotes, and also highlights in headings, list items and other blocks. They were saved on the device but never sent. Highlights skipped this way are sent once you reopen their chapter, one per visit to the chapter ([#84](https://github.com/agosez/CrossInk-Bookorbit/issues/84)).

## [v1.6.0+bookorbit.1] - 2026-09-25

Based on CrossInk v1.6.0.

### Added

- The BookOrbit catalog now shows the server's SmartScopes section, alongside Collections, Libraries, Authors and Series. The section is badged with how many scopes you have, the way the other sections are, and an account with no scopes simply shows an empty section.
- Holding a book in the BookOrbit catalog (holding Confirm, or a long press on touch devices) opens a menu for it. A book not yet on the device offers Download; a book already on it offers Open, Re-download and Delete. Re-downloading replaces the book where it is, so its reading progress is kept, and the copy you had stays in place until the new one has fully arrived.

### Changed

- Selecting a book in the BookOrbit catalog that is already on the device (marked with a dot) now opens it, instead of downloading it again.
- BookOrbit settings are now read from the SD card the first time something needs them rather than on every start, the way CrossInk already defers its KOReader and OPDS settings. Waking straight back into a book skips that read entirely.

### Fixed

- "Re-download", used by the new catalog menu and by the SD font manager, is now translated in French and 17 other languages that showed it in English. "Delete" is now translated in Finnish.
- The BookOrbit catalog no longer lists books that have no EPUB, such as audiobook-only records, in browsing and search. They looked the same as the ebook of the same title and failed with "No EPUB format available" once chosen. Books that come in both formats are still listed. The "All books", "Recently added" and "Continue reading" counts on the catalog's first screen now count only those EPUBs.
- The BookOrbit catalog's "Continue reading" now lists only the books you are reading, as its count says. It used to list the whole library, most recently read first.
- Choosing BookOrbit Sync from the reader menu without an account set up now opens the BookOrbit settings, instead of doing nothing. The shortcut already did this; the menu entry now behaves the same.
- A book downloaded from the BookOrbit catalog stays marked as on the device, and listed under "On device", after you rename it in the File Browser (new in CrossInk v1.6.0) or move it, including the end-of-book move to a read folder. The catalog used to lose track of it and offer it for download again.
- Bookmarks and highlights sent to BookOrbit now point at the exact character they start on. The position written for the server was one character past it, and a bookmark on the very first character of a paragraph fell back to the whole paragraph.
- Reading positions coming from BookOrbit, including those a KOReader device synced to it, now land on the right words in paragraphs that contain HTML comments. Such a comment splits the text around it in two, as KOReader counts it, and positions after it were previously read from the start of the paragraph.

### Security

- The BookOrbit login is no longer sent to another server when a BookOrbit request is redirected. The catalog authenticates with its own headers rather than a password prompt, and those headers used to follow a redirect wherever it led; they now stay with your BookOrbit server, while the redirect itself is still followed.

## [v1.5.1+bookorbit.2] - 2026-09-21

Based on CrossInk v1.5.1.

### Changed

- Catalog downloads now follow the file naming you configured on the server, under Settings > Koreader > File Naming in BookOrbit, instead of always landing flat as `Title - Author.epub`. A per-device override set on the server is honoured too, since the catalog already identifies this reader by name. Two consequences worth knowing: an account that never set a template gets BookOrbit's own default, which files books under `Series/` and `Standalone/` rather than flat, and books downloaded before this version stay where they are — nothing is moved or renamed: Servers too old to send a path keep the previous naming.

### Fixed

- Opening a book from the BookOrbit catalog's "On device" or "In progress" listings now opens it, instead of dropping you on the home screen. Leaving the catalog while Wi-Fi is up reboots the reader to reclaim the memory a network session fragments, and these two listings started the book the ordinary way — so the reboot tore the reader down before it had recorded which book was open, and the restart landed on home. The catalog now saves the book as the one to open and reboots straight into it, the way coming back to a book from the file transfer and Calibre screens already does. Books downloaded from the catalog were never affected.

## [v1.5.1+bookorbit.1] - 2026-09-14

Based on CrossInk v1.5.1.

### Added

- The BookOrbit catalog now shows the server's Collections and Libraries sections, next to Authors and Series: pick a collection or a library to browse its books, sorted by title, and download them like any other listing. Only the libraries your account can access are listed. SmartScopes remain outside the catalog's scope.
- Every section of the BookOrbit catalog now shows how many entries it holds — books in progress, total books, libraries, collections, authors, series, and the two offline categories — the way BookOrbit's own KOReader plugin badges its Browse tiles. The server-side numbers come from one dashboard request, cached with the listings for the visit, so returning to the catalog root costs nothing; an older server without that endpoint simply shows the sections without counts.
- On the X4 Pro and the Sticky, BookOrbit Sync is available from the control center CrossInk v1.5.1-rc-5 adds to touch boards: its Sync & Transfer dialog offers BookOrbit Sync first, from the home screen and from inside a book. The KOReader entry that dialog has upstream follows this fork's build switch, so it stays hidden as long as KOReader Sync is out of the firmware.
- A new Sync Behavior choice in the BookOrbit settings, on the device and in the web settings: "Ask every time" (the default, what every sync did until now) or "Smart sync". Smart sync applies the server's progress or uploads yours without showing the choice screen — but only when the two sides tell the same story: the further position must also be the more recent one, judged against the last time this device synced the book. Equal positions just say "Already synced" and return to the book. A genuine conflict (both sides moved since your last sync), a first sync of a book, or a server that sends no dates still shows the choice screen. Every sync, manual or smart, records its passage, so the history smart sync relies on starts building before you ever enable it.
- BookOrbit Sync can now be picked as a Quick Action, and on the X4 Pro assigned to the Home key (tap, long press or double tap). It used to be offered only on the power button and on long-press Menu/Back — the other pickers each kept their own list of actions, and the fork's action had never been added to them. Wherever it is triggered from, it behaves like the power-button shortcut already did: it syncs the book you have open, the last EPUB you opened when you are outside the reader, and opens the BookOrbit settings screen when there is no book to sync.
- A BookOrbit sync now shows what its reading-session upload is doing: "Uploading reading sessions...", a count and a progress bar. A long backlog goes up 25 sessions at a time, so the screen used to hold one unchanging line for a minute and looked stalled. The bar advances every tenth of the queue rather than on every batch — a panel refresh costs about as much as a batch does, so repainting on each would have spent more time on the screen than on the upload.
- The screens this fork adds are now translated into French, Spanish, German, Italian, Portuguese (Brazil and Portugal), Dutch and Polish: the BookOrbit settings, catalog and sync screens, the prompt that offers to keep the clock running in sleep, and the lines a sync shows while it uploads highlights, bookmarks and reading sessions. Each language follows the wording it already uses for KOReader sync, so the two integrations read the same. The remaining languages keep showing these strings in English, as they already do for hundreds of the strings CrossInk itself has not translated.
- The BookOrbit catalog now downloads into a folder of your choice instead of always using the SD root. The folder is set in the BookOrbit settings, exactly like the OPDS download folder, and is created on the first download. The catalog's dot next to books already on the device keeps working wherever downloads land: the device now remembers where each catalog download went and checks that the file is still there, falling back to looking the book up by filename — in the configured folder, the SD root and the Read folder — for books downloaded before this version. The catalog's On device listing includes the configured folder too.
- Releases of this fork now also carry an X4 Pro build, alongside the X3/X4 and Sticky ones. CrossInk had dropped that device from its release builds in 1.5.0 and brings it back in 1.5.1; the fork's release workflow follows, building each device in parallel instead of one after the other. With the rc-6 alignment the Xteink X4 Classic build CrossInk introduced joins the release too.

### Changed

- On the X4 Pro and the Sticky, the home menu of the Lyra and Lyra Extended themes can be scrolled by swiping. Those themes show seven rows at a time and turn the page by moving the selection past the last row, which is a button motion; on a touchscreen there was no way to reach the rows beyond the first page — Settings, the ninth entry, among them. A vertical swipe that starts in the menu now turns the page, up for the next and down for the previous, stopping at either end rather than wrapping around.
- On the X3 and X4, the built-in reading fonts no longer carry their emoji, symbol and Chinese/Japanese/Korean fallback glyphs; regular text in every supported language is untouched. Those fallbacks cost 292 KB of a 6.5 MB partition that upstream growth keeps squeezing — more than any feature this fork weighed removing — for glyphs most books never use. A reader who needs them keeps a full-coverage path: fonts installed on the SD card are complete. The variant comes from CrossInk itself (its `OMIT_EMOJI_FONTS` build option), the S3 devices keep the complete fonts, and every book re-paginates once on first open after the update because the font identities change.
- The BookOrbit password is now shown while you type it, matching what CrossInk 1.5.1 does for the Wi-Fi, OPDS and KOReader passwords, and the web Settings page no longer sends the saved BookOrbit password back to the browser — it is write-only there, like KOReader's.
- Closely related languages now share their wording instead of each carrying its own copy of it, and a string a language has not translated falls back to its closest relative rather than to English. A translation file can name another as its base — Valencian's is Catalan, Brazilian Portuguese's is European Portuguese — and stores only what it genuinely spells differently; until now a language could share only what it had in common with English. Two things follow. The translation tables shrink by 7 KB even after adding all the translations above, on a firmware that had 1.4 KB left before its partition was full. And 87 strings CrossInk has never translated into Brazilian Portuguese now read in Portuguese, 19 in Valencian now read in Catalan, where both used to fall back to English. Every other language, and every string either of those two translates itself, is untouched.
- A power-button or long-press-menu shortcut set to BookOrbit Sync has to be picked again, once, after this update. Shortcut choices are stored as numbers, and CrossInk 1.5.1 gave its own new actions (Quick Actions, Quick Lock, frontlight and touchscreen toggles) the numbers this fork had used for BookOrbit Sync; the fork's action moved above them rather than change the meaning of what CrossInk persists. A shortcut left pointing at the old number now runs one of CrossInk's actions instead.

### Removed

- KOReader Sync is gone from this fork, on every device: its three screens, its settings and its shortcut. The reason is space, not preference. The X3/X4 firmware has a 6.5 MB partition to fit in, and CrossInk v1.5.1-rc-3 put this fork 9,904 bytes over it; dropping KOReader Sync returned 24,240. Repartitioning the flash would have cost no feature at all, but it would have stranded every reader whose USB access is locked — those can only be updated over the air or from an SD card, and neither path can rewrite a partition table. Removing it from the S3 boards too, which had room, is a choice for consistency: one firmware, one sync provider, the same behaviour whichever reader you own.
- What remains in every build is the KOReader wire format, because BookOrbit is built on it: the same binary partial-MD5 book hash, the same progress payload, and the document-matching setting, which still drives Nearby Position Sync. Credentials you had saved stay on the SD card, untouched and unread. A power-button or long-press shortcut pointing at KOReader Sync now finds the action unavailable, the way a frontlight toggle is unavailable on a reader without a frontlight — nothing is renumbered, so every other shortcut keeps its meaning.

### Fixed

- The BookOrbit catalog no longer traps you on the "No entries" screen when a listing is genuinely empty — an empty Collections section, a collection with no books, a search with no matches. That screen's Back button was built for one situation (rebuilding the list a failed download had freed) and applied it to every empty listing, reloading the same empty page forever; Back now climbs back up to the previous list, exactly as it does from a non-empty one.
- A BookOrbit sync now keeps the book's on-screen orientation whichever way it is started. The sync reboots the device into a minimal network session, and a per-book orientation only exists while the reader is open, so a sync launched from the book's menu or a shortcut used to come back up in the global orientation — portrait sync screens over a landscape book. The orientation the book was displayed in now rides that reboot, the same way CrossInk v1.5.1-rc-6 carries it for its KOReader sync screens; a sync started outside a book follows the global setting, as before.
- The BookOrbit sync screens pick up the fixes CrossInk v1.5.1-rc-5 gave its KOReader sync screens: Wi-Fi can no longer doze off in the middle of a sync; the choice prompts answer to touch even when the reader's tap controls are turned off; the "no progress on the server yet" screen has real Upload and Cancel buttons on touch boards; and a sync started over a book that overrides the global orientation keeps that orientation on screen through the sync.
- Moving or renaming a book on the SD card no longer loses its highlights and bookmarks — and no longer erases them from the BookOrbit server on the next sync. Highlights, bookmarks and the book's BookOrbit sync state (minted positions, upload watermarks, queued reading sessions, the Smart sync marker) used to live in files named after the book's path, so any move made outside the reader's own "move to Read folder" action — over USB, WebDAV or from a computer — orphaned all of them. Worse, the server recognises the book by its content and the reader by its device id, so the moved book showed up at the next sync as the same book, from the same device, with nothing in hand — and the server read that emptiness as "everything was deleted on the device" and trashed the lot. All of this state is now named after the book's content — the same partial-MD5 hash BookOrbit sync itself uses — so it follows the book wherever the file goes; existing files migrate to the new names the first time each book is opened or synced. Reading progress follows the book too, with one difference: it is written to both its old and new homes on every (already debounced) save, so flashing back to stock CrossInk keeps the position of every book. Highlights and bookmarks have no such mirror: on stock firmware they are invisible (not deleted — everything returns when the fork is reflashed), and bookmarks created during a stock session are merged back on return while highlights created there stay tied to stock. Per-book statistics still follow the book's path.
- BookOrbit no longer pads the reading log with sessions the reader never reported. Recent BookOrbit servers, when a device pushes progress without ever announcing that it uploads its own reading sessions, estimate a session out of the time between two pushes — a feature meant for plain KOReader installs, which have nothing better to offer. CrossInk uploads its real sessions but had never made that announcement, so every sync's progress push also added an estimated session next to the measured ones, wrongly timed at the sync rather than at the reading, and the server never cleaned them up. Each sync now records its passage the way BookOrbit's own KOReader plugin does, before any progress is pushed; the server then stops estimating for this reader and, on that same record, retires the duplicate estimates earlier syncs left behind. Older servers without this behavior are unaffected — the announcement just isn't listened for.
- BookOrbit sync now behaves with the Incremental indexing method. A position received from another device landed pages behind: the reader turned it into a page number from an estimate of the chapter's length and, with the chapter opening before its layout was finished, could not correct it. The sync now also records the position as a character count into the chapter, as CrossInk's own KOReader sync does, and the reader lays out until it reaches it. And working out a highlight's or bookmark's position for BookOrbit while a chapter is still being indexed could restart the X3/X4: that work borrows the screen buffer and redraws the page afterwards, on a heap the indexing leaves nearly empty. The reader now checks its free memory first and postpones the work to a later page turn when it is short, and the redraw gets the same memory the regular one had. The home screen's progress for the book is also updated by the sync itself.
- Two CrossInk readers on the same BookOrbit account no longer erase each other's highlights. Every CrossInk reader used to introduce itself to the server under the same identifier, `crossink-device`, and the server tells devices apart by that identifier alone — the name shown in its device list only rides along with reading progress. So a highlight made on the X4 and synced was, to the server, a highlight the "one" device already knew about; when the X3 synced the same book without it, the server read that as a deletion and moved the highlight to the trash, with the same confusion over reading sessions, device retirement and progress resets. Each reader now identifies itself as `crossink-` followed by the twelve hex digits of its chip's factory address, fixed at manufacture, so nothing is stored and nothing changes on a firmware update. On the server, a reader updated to this version shows up as a new device beside its old `crossink-device` entry, which can be retired; highlights already synced are matched back by their content and position, so nothing is re-uploaded or lost.
- Starting a BookOrbit sync from the book's menu no longer risks restarting the device. The menu action saved the reading position, which closes the chapter's indexing file, while the reader's screen task could be saving that same position on its own — and the two could touch that one file at the same instant, in the wrong order, which trips a hard assertion. The whole hand-off to the sync now runs with the screen task held off, the way the reader already releases the chapter. On the same path, the position sent to BookOrbit is now worked out with the reader's screen buffer lent as workspace, as highlights are: on a full heap that computation used to fail silently and fall back to the start of the chapter, so another device syncing next would land pages behind.
- A highlight or bookmark made on the X3/X4 now reaches BookOrbit on the very next sync, instead of on the one after. Its position in the book is worked out the moment it is created, by reading the chapter back out of the EPUB, and that read needs about 45 KB of working memory in one piece. When it did not, the position was quietly never recorded; the sync had nothing to send, and only the next reading session, on a fresh start, filled it in. The reader now lends the chapter walk its own screen buffer as workspace, the way it already does when indexing a chapter, so the position is recorded even on a fragmented heap. As a side effect, deleting a highlight on the reader also reaches the server on the next sync in that situation — the sync only reports deletions once every local highlight has a position.
- The download progress bar on the BookOrbit Catalog view was refreshed way too often leading to a blinking screen effect on some devices. The screen is now refreshed after a delay or when the progress value has increased enough.
- A position pushed by KOReader (say, a Kindle running its BookOrbit-compatible sync) now lands on the right page instead of several pages ahead. KOReader and CrossInk will never compute the same book percentage — two engines, two models — which is why the protocol also carries the position as an XPath; but the streaming matcher that resolves an incoming XPath treated XML comments, `<!DOCTYPE>` and `<?xml?>` declarations as elements that never close, so on any real book (calibre scatters comments through its output) the walk lost its footing and the position silently degraded to a byte estimate. The matcher now skips those nodes the way a real XML parser does, decodes numeric character references as the single character they stand for instead of counting their raw text, and when the sender counts its character offset across a paragraph's flattened text — KOReader's convention — it no longer insists on CrossInk's text-node-exact reading before accepting the position. Verified against a Kindle: the incoming position now resolves to within a page. For the same reason, the sync screen and Smart sync stop ranking the two sides by their raw percentages — a KOReader position used to read as "further" even after reading past it here. Both now order the positions in local pages, and the remote line shows a percentage computed the same way as the local one, so the two numbers on screen can actually be compared.
- Syncing the same book between two devices no longer shifts the reading position when indexing method is set to Incremental. Progress pushed to BookOrbit now uses the same estimated chapter total the page footer shows, and the position an upload carries is refined to the exact character, so two readers on the same passage now report the same progress no matter how their fonts, orientation or indexing settings paginate it. Full-section indexing was never affected.
- A BookOrbit sync on the X3/X4 no longer fails on the memory floor its own connections must clear. Every step of a sync used to open its own encrypted connection, and each new connection requires 55 KB of free memory before it may even try; on those readers, bringing Wi-Fi up from the reader leaves almost exactly that. The sync now restarts the device first, on every reader, the way KOReader sync always did, so Wi-Fi starts from a fresh boot's memory instead of a reading session's leftovers; your place in the book is saved before the restart and the sync picks it up after. And the whole sync shares one connection, opened when memory is at its highest and kept through the choice screen, so everything that follows needs only the small per-request floor — which also makes a sync two to three handshakes faster.
- The two-finger swipe settings no longer appear on the X3 and X4. The rows existed on every device while the gestures only work on multi-touch hardware, so on those readers they were four settings that could never do anything.
- Launching BookOrbit Sync from the Quick Actions menu or from the Home key now actually starts the sync; it used to drop you straight back to the book. The reader answers shortcuts through four separate dispatchers, and the action had been wired into the power-button pair only — the Quick Actions and Home-key pair fell through to "not handled". Triggering it from the power button or the book's menu always worked.
- A BookOrbit sync no longer restarts the device when a book has a long backlog of reading sessions waiting to be uploaded — one report had 967 of them queued. Draining the queue held every queued session in memory at once and then assembled a single request for a hundred of them; the memory check that guards a request only accounts for the connection it needs, not for the body being built, so on a connection already open the device could pass that check and then run out of memory while assembling the upload — which restarts it rather than reporting a failure. The queue is now read and sent 25 sessions at a time, and every request body is allocated as one measured block, so an upload that no longer fits reports a memory error and is retried on the next sync. No reading session is lost: a queue that fails to upload is kept.
- The BookOrbit screens now answer to touch on the devices that have it. Tapping a line opens it in Settings > BookOrbit Sync and in the catalog, swiping scrolls the catalog — loading the next page when you reach the end of what is loaded, as the buttons already did — the sync screen's two choices ("Apply remote" / "Upload local") are real buttons you can press, and every one of these screens, authentication included, carries a back button in its title bar. They all drew with the older painter, which puts rows on the panel without registering anything to tap; the authentication screen, having no list at all, offered a finger nothing whatsoever. Physical buttons work exactly as before.
- The X4 never actually powered off in sleep since v1.5.0+bookorbit.1, whatever "Keep Clock While Asleep" was set to: the code gating the battery-latch release on that setting was undefined behavior the compiler was entitled to drop, so the latch was never released, the board stayed powered in deep sleep with its clock running, and the battery drained on standby. With the setting off, going to sleep now cuts the power as CrossInk does and the clock is lost until the next WiFi connection; with it on, the board stays powered and keeps the time, which is what the setting always promised.
- With "Keep Clock While Asleep" on, a brief tap on the power button no longer wakes the X4: the button has to be held about half a second, as it does when the device is powered off. A board that stays powered through sleep skips the slow part of a cold boot, so a tap that a powered-off device never notices used to pass the wake check. A tap that fails the check now returns to sleep the same way it came, keeping the clock running, instead of powering the device off.

## [v1.5.0+bookorbit.2] - 2026-08-12

Based on CrossInk v1.5.0.

### Fixed

- A BookOrbit sync no longer skips part of its work when memory is merely ordinary rather than plentiful — the symptom was reading sessions or bookmarks that only reached the server on the second sync. Every request checked for enough free memory to open a secure connection, even when it was about to reuse the one already open, whose cost is precisely what the check found missing: the first request of a sync could pass and the next ones fail by a couple hundred bytes. Requests riding an established connection now check only for what they actually allocate.
- Finishing a download in the BookOrbit catalog returns you to the exact spot you left, instead of to a list that looks like the top of the catalog. The listing is freed while the download runs, to leave the memory a secure connection needs; rebuilding it only restored the last batch of books fetched from the server, so the pages you had scrolled through were gone, the selection was back on the first line and the scrollbar agreed. The whole listing is now rebuilt — from the pages kept on the SD card, so usually without asking the server again — and the selection returns to the book you just downloaded, now marked as present on the device. Cancelling a download, or backing out of a failed one, restores the listing the same way.

## [v1.5.0+bookorbit.1] - 2026-08-10

Based on CrossInk v1.5.0.

### Added

- Bookmarks now sync with BookOrbit too, alongside highlights, on each BookOrbit sync of a book: bookmarks placed on the device appear in the web reader, bookmarks created on the web land in the book (at the right page when that chapter's cache exists, at the chapter start otherwise, refined on jump), and deletions propagate both ways. Bookmarks placed before this release gain sync identities progressively as you read. The sync screen reports the exchange ("Bookmarks: N sent, N added, N removed").
- Highlights now sync with BookOrbit, in both directions, on each BookOrbit sync of a book. Highlights made on the device appear in BookOrbit's web reader at their exact position; highlights created on the web come down and are drawn in the book; deletions propagate both ways. The sync screen reports what the exchange did ("Highlights: N sent, N added, N removed"). New highlights upload in batches of 8 per sync — this hardware bounds the payload that can share a TLS session — so a large backlog drains over a few syncs, and highlights made before this feature gain sync positions progressively as you read (one per chapter visited). A highlight's stored text is capped at 2048 bytes, so the drawn span of an extremely long web highlight ends where that cap cuts its text.

### Changed

- The BookOrbit catalog browser now draws its lists with the active theme (contextual title in the header, author under each book title, on-device marker right-aligned), and scrolling past the bottom of a listing loads the next page in place of the previous "Previous page"/"Next page" entries. Listings already fetched during the session are kept on the SD card, so navigating back up re-opens them instantly instead of asking the server again (contributed by CaptainFrito).
- A clipping saved with BookOrbit sync configured now stores the book's exact source text for the highlighted span (including the French non-breaking spaces before punctuation, kept as plain spaces). Clipping text used to be rebuilt from the rendered words, whose justified spacing could differ from the source ("mot ." for "mot.") -- visible in the clippings list and exports, and rejected by BookOrbit's text verification.
- Saved highlights and clippings keep up to 2048 bytes of text (previously 512), so long web-created highlights survive sync in full. Downgrading to an older release after saving a longer one makes that older firmware treat the book's clippings file as corrupt and drop it.

### Fixed

- The power-button sync shortcut (BookOrbit or KOReader) is now ignored while a highlight selection, dictionary lookup or another reader screen is open on top of the book. It used to start the sync on top of everything the reader still held in memory — book, chapter and selection included — which left far too little for WiFi and crashed the device. The same shortcut from the book itself or outside the reader works as before.
- Turning WiFi on with very little free memory no longer crashes the device: the WiFi driver needs a large burst of RAM to start, and when that allocation failed halfway through, the network stack's own error cleanup crashed instead of reporting the failure. Connection attempts now check the available memory first and show "Memory error" instead — going back to the book and retrying the sync then works.
- Starting a BookOrbit or KOReader sync no longer crashes the device. Both ask an internet time server for the current time before syncing, and they did so from the wrong thread — harmless on earlier firmware, but the network stack CrossInk 1.5.0 builds against checks for this and aborts on the spot. It only happened when the time server's address was not already known, which is why a sync could work one minute and crash the next.
- Reopening a book returns to the page you left instead of the one before it. CrossInk 1.5.0 restores your position from a position in the text rather than a page number, so it survives a change of font or margins that repaginates the chapter — but the lookup stopped one page short whenever that position fell exactly on a page boundary, which is every time, since what gets saved is the start of the page you were on. Applying a position received from KOReader Sync was affected the same way.
- BookOrbit sync, statistics and the catalog work again against servers whose certificate chain has grown. Both had started failing at the TLS handshake: the certificate authorities now used by most hosts issue longer chains than this hardware can parse with the previous TLS library, whatever the free memory. All BookOrbit requests now use the same TLS transport CrossInk 1.5.0 introduced for its own downloads, which handles those chains comfortably — the catalog is also noticeably faster for it.
- Saved highlights are drawn again after a font or layout change in real-world text. The reader re-finds a highlight by matching its text word-by-word against the page, but the layout splits punctuation and hyphens into words of their own ("toilettes", ".") and hyphenation splits words at line breaks ("Bi-", "zarre"), so any highlight containing punctuation — in French, nearly all of them — silently stopped being drawn. A character-level match that ignores whitespace and hyphens on both sides now takes over when the word-by-word one fails, and it also draws highlights that span a page turn on both of their pages.

### Security

- BookOrbit connections no longer verify the server's certificate. The TLS transport that can complete these handshakes has no access to the root-certificate store the previous one used, so it cannot confirm that the server answering is really yours. Your credentials and reading data are still encrypted in transit; what is no longer checked is the identity at the other end, which matters on a network you do not control — a café or airport hotspot rather than your home WiFi. The same limitation applies to the OPDS catalog since CrossInk 1.5.0, and has always applied to KOReader Sync. It will be lifted once the SDK exposes a certificate store to that transport; until then, sync from a network you trust.

## [v1.4.1+bookorbit.3] - 2026-08-02

Based on CrossInk v1.4.0.

### Fixed

- Firmware updates from the device work again. Every release of this fork carries its number in the part of the version string semver reserves for build metadata, which is defined to carry no precedence, so the updater read two consecutive releases as the same version and reported "Update failed" instead of offering the update. Devices already running an earlier build still need one manual install to pick this up; updates from the device work from there on.
- The last entry of the home menu can be selected again on the Classic and Lyra themes. Navigation wrapped using a count maintained separately from the menu itself, and that count was never updated when the BookOrbit entry was added, so it stopped one position short — leaving Settings, which comes last, impossible to reach.

## [v1.4.1+bookorbit.2] - 2026-08-02

Based on CrossInk v1.4.0.

### Added

- The clock in the top status bar now works on devices without a clock chip (the X4), reading the system clock. The clock is refreshed from NTP on every WiFi connection on those devices. Hide Clock, Clock Format and Clock UTC Offset are all reachable now — they were hidden without a real RTC, which made the clock impossible to enable or configure.
- Reading activity is now uploaded to BookOrbit's reading-statistics dashboard on each BookOrbit sync, as per-page reading events like BookOrbit's own KOReader plugin sends — feeding its reading time, streaks, pace and reading-DNA stats with full granularity (BookOrbit's API is upload-only, so stats flow from CrossInk to BookOrbit).
- Reading-session timestamps are corrected retroactively at sync time, using the clock error each sync measures. When the clock ran continuously since the previous sync, the error is drift and is spread across the sessions in proportion to when they happened; when the clock had been lost and restored, the whole block of sessions is shifted instead, keeping the gaps between them intact. Either way, sessions land at the right moment in BookOrbit's dashboard instead of at the moment they were uploaded.
- "Keep Clock While Asleep" (Settings > System > Device, only shown on devices without a clock chip): keeps the board powered during sleep so wall-clock time keeps running instead of being lost at every sleep. Off by default, because it trades standby battery life for that: with it enabled the device no longer powers off completely when it sleeps and keeps drawing a small current, so it slowly discharges even when unused. Watch your own battery for a few days before relying on it. Turning the setting off restores the previous behaviour exactly.

### Fixed

- BookOrbit authentication now releases the settings screens it was opened from before connecting. Those screens hold 15-20 KB, and on this hardware a TLS handshake completes with only a few KB to spare, so authentication could fail outright while the same server answered fine from the catalog — which already worked this way. Nothing changes on screen: authenticating brought WiFi up, and that has always ended in a silent restart to the home screen.
- The clock's NTP refresh no longer leaves the SNTP client running once it has read the time. On devices without a clock chip that refresh happens on every WiFi connection, immediately before whatever request you connected for, and the idle client held a socket and its buffers for the rest of the session — memory the following HTTPS connection needs on hardware this tight.
- Settings is reachable again from the home menu. The home menu held at most eight entries and silently dropped anything beyond that; adding BookOrbit made nine on devices that also have OPDS servers, reading stats and bookmarks, and Settings — pushed last — was the one dropped. It was missing from the list entirely, which is why scrolling never reached it.
- The reader's top clock and the first line of book text no longer touch: the text now keeps a few pixels of clearance below the clock band.
- The BookOrbit stats upload no longer builds its `pluginVersion` from the firmware version string: the server caps that field at 20 characters and rejected the whole upload from `xlarge` and dev builds (finding adopted from the samfoy/CrossInk fork, verified against a live server).
- BookOrbit servers that predate the page-stats endpoint no longer cause queued stats to retry forever: the queue self-heals (drops with a log) on HTTP 404/405/501.

## [v1.4.1+bookorbit.1] - 2026-07-31

Based on CrossInk v1.4.0.

### Added

- BookOrbit Sync, an alternative reading-progress sync provider alongside KOReader Sync: configure your account under Settings > BookOrbit Sync, then sync a book from the reader menu. It can also be assigned to the power button (short or long press) or to long-press Menu/Back in the reader, like KOReader's Sync Progress.
- A BookOrbit catalog browser for finding and downloading EPUBs from your server, reachable from Settings > BookOrbit Sync > Browse Catalog or from a BookOrbit entry in the home menu. It lists the server's own sections, browses books by author or by series, searches the library, and adds two offline categories: "On device" (EPUBs already in the download and /Read folders) and "In progress" (recent books you haven't finished) — picking one of those opens the book in the reader. Books already present on the device are marked with a dot at the end of the line.

### Fixed

- Downloads (BookOrbit and OPDS) allocate their transfer buffer before the TLS handshake instead of at the post-handshake heap low point, so they no longer fail to start when memory is tight, and pressing Back during the connection phase now cancels instead of being ignored until the first bytes arrive.
