# File Formats

EPUB cache paths are relative to `/.crosspoint/epub_<hash>/`, which also holds reading progress and per-book settings.
All POD fields are written in the ESP32 little-endian representation used by
`Serialization.h`; strings are length-prefixed UTF-8 unless a format notes a
fixed-size char buffer.

## Server reading streak

`/.crosspoint/server_streak_<source>.bin` caches the combined CrossPoint Sync
calendar. `<source>` is the MD5 of the server base URL, a newline, and sync
username; no password is stored. The version 1 payload is 99 bytes: version
(`uint8_t`), anchor day since 2000-01-01 (`uint32_t`), 92 history bytes (bit N is
anchor minus N days, LSB first), and longest streak (`uint16_t`). The shared
`SyncFiles` writer appends CRC32 for a total of 103 bytes, publishes through
`.tmp`, and retains `.bak` for interruption/corruption recovery.

This is a replaceable server snapshot. Streak displays combine it with local
history when Reading Stats sync is enabled for the matching account. It is never
merged into `global_stats.bin`, uploaded as device history, or exported through
Nearby. Existing stats/cache versions stay unchanged; no cache reset is needed.

## Bookmark file safety

Bookmark files under `/.crosspoint/bookmarks/` retain their existing binary
versions (2–5). No format bump or cache reset is required.

Writes go to `<file>.tmp`, are checked, synced and closed, then replace the
primary through the shared atomic-file publisher. `<file>.bak` retains the
previous primary until publication completes; reads recover it after an
interrupted publication. Header scans ignore temporary files and can recover
backup-only stores.

Home header scans reject title, author or book-path fields over 1024 bytes.
Direct loads stream unused metadata and compare the stored path in 64-byte
chunks. Record counts and remaining file bytes are checked before a fallible
record allocation. A failed complete load or legacy merge disables editing and
saving for that session, preserving both source files until a successful
reload. This also fails closed on corrupt canonical files rather than replacing
them with a potentially incomplete legacy subset.

### Bookmark sync ledger

For EPUBs with bookmark sync, `/.crosspoint/bookmark-sync/<path-crc32>`
is a separate atomic sync file. The checksum-protected version 2 record
contains the server/account and remote document fingerprints, a revision cursor,
a separate tombstone-scan cursor used at capacity, and up to 128
ID-to-local-position mappings. Each mapping keeps the opaque server ID and its
settled or pending exchange state. Upload and deletion intents are journaled
before the request; deletions also record the last observed server revision.
The receive cursor advances only after local changes are durable. A server
restart that rewinds revisions is not inferred from an empty response. Neither old-account IDs nor old-document deletions are sent to a
new scope. A different account is rejected rather than exporting the previous
account's imported bookmarks.

A bookmark move guards the destination with a durable
`<path-crc32>.moving` file before writing bookmarks there, and guards the
source before moving its ledger. These markers block network exchange but
not local reading. The destination guard is cleared only once the ledger
arrives or the copy is rolled back. The source guard remains until the old
snapshots and backups are removed. A failed move leaves any ambiguous path
guarded rather than treating previously synced bookmarks as fresh local data.

Intentional removal of the last bookmark retains a valid zero-record bookmark
file while a ledger exists. A missing or unreadable bookmark file is not treated
as a request to delete server bookmarks. Local deletion of the whole EPUB
clears its local ledger without sending remote bookmark tombstones.

## Settings: menu navigation

`menuNavigation` in `/.crosspoint/crossink-settings.json` selects Directional
(`0`, the default) or Classic (`1`) button navigation in global Settings and
the EPUB reader menu. This is a global preference, shared with the in-reader
Controls screen. Missing or invalid values retain the current value, which is
Directional on startup. The setting uses the existing JSON export/import and
support-preference paths; no binary cache change or cache reset is required.

## Settings: status bar visibility and text size

`statusBarTextSize` in the settings JSON selects Small (`0`, Inter 8), Medium
(`1`, Inter 10), or Large (`2`, Inter 12) for both reader status bars. Missing
values retain Small; invalid values fall back to the default. Larger sizes
reserve additional reading space through the existing layout dimensions, so
EPUB layout caches rebuild automatically when those dimensions change. No
binary cache format change or manual cache reset is required.

`displayStatusBarTextSize` uses the same three values independently for the
global header status lane, configured under Settings > Status Bar. Missing or
invalid values default to Small. Global header height and available menu space
follow this size; reader pagination is unaffected.

`readerStatusBars.top.hidden` and `readerStatusBars.bottom.hidden` are optional
booleans. Missing values default to `false`. Hiding a bar preserves all of its
slots and options, removes its text and progress lane from reader geometry, and
reflows EPUB/TXT around the saved text position. XTC preserves its fixed-layout
page and clears the displayed status strip. These fields round-trip through
settings export/import and the web status-bar editor.

`readerStatusBars.top.centered` and `readerStatusBars.bottom.centered` are
optional booleans (Center Status Bar). Missing values default to `false`. When
`true`, that bar draws every non-empty slot as one centered row in slot order.
`readerStatusBars.top.separator` and `readerStatusBars.bottom.separator` pick the
glyph between items: bullet `•` (`0`), en dash `–` (`1`), or `|` (`2`). Missing
or invalid values fall back to the bullet. Bar height and reader pagination are
unaffected. These fields round-trip through settings export/import and the web
status-bar editor.

`readerStatusBars.top.battery`, `readerStatusBars.bottom.battery`, and the root
`displayBatteryStyle` select how a Battery slot renders in that bar: Icon + %
(`0`), Icon Only (`1`), or % Only (`2`). Invalid values fall back to Icon + %.
When a key is missing, it is migrated once from the legacy
`hideBatteryPercentage` value (Never, In Reader, Always): Never keeps Icon + %
everywhere, In Reader uses Icon Only for reader bars only, and Always uses Icon
Only everywhere. `hideBatteryPercentage` is no longer written.

Word Spacing preserves saved values `0..4`. Values `5..8` encode levels `-1..-4`; sliders display levels `-4..4`. Negative levels reduce the natural word gap by 20% per step, retaining at least one pixel. Positive levels retain their existing 10-pixel increments. The byte layout and cache identity are unchanged.

## TXT `index.bin`

Version 9 rebuilds page offsets for ruled rows centered on the main letter body. Its binary layout matches version 8.

Version 8 rebuilds page offsets for the one-pixel shift in ruled text. Its binary layout matches version 7.

Version 7 rebuilds page offsets for the updated ruled baseline. Its binary layout matches version 6.

Version 6 appends two signed 32-bit values after the page count and before page offsets. Ruled pages store their viewport height and requested row height in pixels. Unruled pages store -1 and 0.

Version 5 adds signed `characterSpacing` (-5..5) after the source file size in the index header. A changed spacing value or older version rebuilds pagination around the stored text position. Home reads this same header before displaying reading progress.

## TXT `progress.bin`

Each TXT cache stores a six-byte progress record: a little-endian `u16` page
number followed by a little-endian `u32` source-file byte offset. The format is
unchanged. A save during font reindexing writes `0xFFFFFFFF` for an unknown
offset, retaining the page number and compatibility with older readers.

Reopening prefers an in-range offset to preserve text position when the status
bar geometry changed while the book was closed. Offset zero is valid only for
page zero; a zero offset with a later page, an out-of-range offset, or a legacy
short record falls back to the saved page number. The loader tolerates existing
two- and four-byte page records. The stored page is clamped to the rebuilt index.

## `epub_<hash>/links.bin`

The EPUB reader writes followed-link Back history on clean exit (Home, sleep,
or reader replacement for sync). The record has a one-byte depth (1–3), followed
by that many pairs of little-endian `u16` spine index and `u16` page number,
oldest first: 5, 9, or 13 bytes. Empty history removes the file. A transient
footnote preview resumes at its immediate origin and omits that final entry;
earlier full-section links remain in the record.

On open, the reader checks the exact length and each spine index, closes the
file, and deletes it before adopting the history. Malformed records are also
consumed. A later clean exit rewrites the current stack; an unclean shutdown
cannot revive history from a previous session. This new sidecar does not change
EPUB layout cache formats. As with in-memory Back history, changing font or
layout may shift the destination page.

## `epub_<hash>/finished_elsewhere.bin`

An empty file: its presence records that a BookOrbit sync marked the book finished
because the server lists it as read, read to the end on another device. While it
exists, later syncs do not mark the book finished again, so a book marked unfinished
on the reader stays unfinished; a sync that finds the book listed as anything but
read deletes it, and the next finish on the server applies again. It sits in the
cache folder beside the book's stats, so a move to /Read takes it along, and
clearing the cache forgets it.

## `/.crosspoint/bookorbit_changed.bin` (version 1)

The EPUBs whose reading data (position, reading stats, highlights, bookmarks)
changed on this device since their last BookOrbit sync, oldest first: what a
sync of all books starts from. Written with the crash-safe pattern and trailing
CRC32 of the [sync files](#sync-files).

| Field | Type | Notes |
| --- | --- | --- |
| version | `uint8` | `1` |
| entries | repeated | until the CRC, at most 64 |
| entry.path | `uint16` length + bytes | absolute book path, at most 1024 bytes |
| crc | `uint32` | |

A book is added whatever the KOReader sync account says, unlike
`sync_pending.bin`, and leaves the list once a BookOrbit sync has left nothing
of it to send. An in-app move or delete renames or removes its entry. A list
that reaches 64 books drops the oldest; one that cannot be read starts over.

## `/.crosspoint/bookorbit_skipped.bin` (version 1)

The catalog books a sync of all books no longer offers for download as books in
progress on another device, oldest first: the ones the user skipped, and the
ones last read on this device and since removed from the card, the collection
sync's own deletions included. Books Read Elsewhere set to Download does not download them either. Written with the
crash-safe pattern and trailing CRC32 of the [sync files](#sync-files).

| Field | Type | Notes |
| --- | --- | --- |
| version | `uint8` | `1` |
| entries | repeated | until the CRC, at most 64 |
| entry.bookId | `int64` | the book's catalog id |
| crc | `uint32` | |

A list that reaches 64 books drops the oldest; one that cannot be read starts
over.

## `/.crosspoint/collections_<hash>/`

The BookOrbit collection sync's files for one account. The hash is the MD5 of
the server URL, a line feed and the username, so another account starts from
nothing and finds its files again when it comes back.

### `sources.json`

The chosen collections and SmartScopes: `version` (`1`), `server`, `user`,
`deleteOnRemoval` (false when missing) and `sources`, a list of `kind`
(`collections` or `smart-scopes`), `id` (a decimal string) and `name`. A file
of another account or version is refused.

### `members.bin` (`BOC1`)

The books of those collections and their copies on the card, as the last sync
left them. It is read one record at a time and never held in RAM. The file is
rewritten whole at the end of a sync, one that stopped midway included: the
books it did not get to keep their record. A sync that cannot list every source
leaves it alone.

| Field | Type | Notes |
| --- | --- | --- |
| magic | `char[4]` | `BOC1` |
| count | `uint32` | |
| records | repeated `count` times | 31 bytes each |
| record.bookId | `int64` | the book's catalog id |
| record.fileId | `int64` | its EPUB's id |
| record.offset | `uint32` | of its strings, from the end of the records |
| record.downloaded | `uint8` | `1` when the sync put this copy on the card, and may delete it |
| record.lengths | `uint16[5]` | of its strings, in the order below |
| strings | bytes | path (at most 319), delivery variant (19), content version (39), hash of the copy on the card (32), hash of the server's file (32) |

The copy's hash is empty when an unrelated file holds the book's place. A copy
whose hash is no longer the recorded one is never deleted.

`plan.tmp` in the same folder is the listing of the sync under way.

## `/.crosspoint/home_carousel_cache_<index>.bin`

### Version 7

Lift the carousel artwork to leave room for the reading details above the menu.
Version 6 snapshots rebuild automatically; the binary layout is unchanged.

### Version 6

The v1.6.1 release normalizes development version 8 to version 6, one step
after v1.6.0. The new per-position filenames and artwork cache keys prevent
reuse of older combined snapshots.

Each Carousel position has a disposable snapshot containing only cover artwork,
titles and position dots. Progress, reading time, header, menu icons and button
hints are drawn live after restoration. Each file contains a `CarouselCacheHeader`
followed by one full framebuffer. The header's `frameCount` records the number of
recent books used to compose the artwork, rather than the number of stored frames.
The key tracks ordered book paths, titles, cover paths, thumbnail availability and
image polarity, rather than reading progress or statistics.

Frames are rendered and saved only when viewed; returning Home does not prepare
other positions in advance. The development version 7 combined
`home_carousel_cache.bin` is removed after the first successful write. Cache
regeneration is automatic; EPUB layout caches and reading history are unaffected.

## `/.crosspoint/ttf-rendering.json`

This user-owned JSON file stores only custom TTF families whose raster settings
differ from CrossInk's defaults. Each entry is keyed by the installed family name
and contains numeric hinting, raster, interpreter, weight, and slant choices plus
the stem-darkening toggle. Missing families use automatic hinting, grayscale
output, the default interpreter, and no outline adjustments. The file currently
keeps at most 24 modified family profiles to bound RAM use while settings are open.

## Publisher font extraction cache

Each book cache keeps at most two extracted unprotected publisher-font files per
face: `publisher-font-<face>.a` and `.b`, each paired with a `.meta` marker.
The marker is 52 bytes: `BKF1` magic, little-endian flags, source ZIP CRC-32,
compressed size, uncompressed size, extracted file size, the scalable-font
content fingerprint, a sequence number, the exact 16-byte Adobe obfuscation
key (zeroed when unused), and an FNV-1a checksum of bytes 0–47. Only flag bit 0
(Adobe-obfuscated) is defined; unknown flags invalidate the marker. The face is
reusable only when the source identity, extracted size, and Adobe key match and
the font parser returns the recorded fingerprint. Missing, truncated, corrupt,
or mismatched markers cause extraction to be rebuilt. Hidden `.tmp` files are
staging files and are not cache entries.

New output is written and parsed in a staging file before it replaces the older
of the two slots. That keeps the newest complete extraction available if an SD
write, close, or font parse fails. The next successful replacement removes the
older slot, so repeated EPUB updates do not grow the cache directory. Protected
AES/LCP-protected font resources are extracted to a session file and removed
when the reader closes because their content key is not exposed to the cache.
Adobe-obfuscated fonts can be reused because their public package-UUID-derived
16-byte transform key is recorded exactly; a changed identifier invalidates the
cached bytes even when the encrypted ZIP member is unchanged. These files are
disposable and rebuild automatically; no section-cache reset is needed.
Section pages retain the CSS family and point size per word. Cache replay checks
the saved face signature, then registers only the exact sizes requested when
those words are rendered.

## `/.crosspoint/sleep_<hash>.bmp`

Custom sleep images are converted to native 1-bit or 2-bit BMPs using the selected
Fit/Crop mode. The rebuildable cache key includes the source path, a streamed
content fingerprint, runtime screen dimensions, sizing mode, tone profile and
conversion version. The source is read once on each use to detect replacements
even when FAT timestamps and file sizes are unchanged on devices without a clock. Conversion writes a temporary `.bmp.tmp` file and renames it
only after a successful close. Removing these files forces conversion on next use.
No EPUB cache reset is needed.

## `/.crosspoint/sleep-image-index/<directory-hash>-{bmp,all}.idx`

### Version 2

`ImageFolderIndex` (`src/activities/boot_sleep/ImageFolderIndex.{h,cpp}`) keeps
a compact, rebuildable index per indexed folder. It backs both the sleep-image
folder and the boot-screen folder (`/bootscreen` or `/.bootscreen`); the
directory name predates the boot-screen use and was kept as-is so existing
sleep caches aren't orphaned by an unrelated rename. The index uses only one
fixed-size filename record at a time in RAM. `bmp` contains BMP files and `all`
contains BMP and PNG files (sleep's Page Overlay mode only; the boot screen is
BMP-only and always uses a `bmp` index). The `validated` header flag means BMP
headers were checked while rebuilding after a failed render.

Version 2 appends an ordered folder fingerprint to the packed header; version 1
indexes rebuild automatically. On each sleep-image selection, the firmware walks
the folder's direct children and fingerprints eligible filenames, file sizes and
modification times. Additions, deletions, renames, replacements and changes to
directory order refresh the index on the next selection, including direct SD
copies. This costs a metadata walk per sleep, without decoding every image.
Boot-screen selection retains its existing cached/random selection policy.

The index is disposable. File-transfer, file-browser and preferred-folder changes
invalidate indexes; USB Drive invalidates them before detaching the filesystem
for raw host access (normal filesystem access resumes after reboot).
Invalidation preserves the separate deck checkpoints for unchanged collections.
If index/selection I/O or allocation fails, sleep retains its older scan/random fallback;
the full-deck guarantee requires a writable cache and renderable images.

```c++
struct ImageFolderIndexHeader {
    char magic[4];       // "CSIX"
    u8 version;          // 2
    u8 flags;            // bit 0: BMP+PNG, bit 1: BMP headers validated
    u16 pathLength;
    u16 recordCount;
    u16 recordSize;      // sizeof(ImageFolderIndexRecord)
    u32 recordsOffset;   // sizeof(header) + pathLength
    u64 fingerprint;     // ordered eligible filename/size/modification-time hash
    char directory[pathLength];
};

struct ImageFolderIndexRecord {
    u16 nameLength;
    u8 flags;             // bit 0: PNG (otherwise BMP)
    u8 reserved;
    char name[256];      // zero-padded UTF-8 filename, max 255 bytes
};
```

### Sleep shuffled deck (`<index-path>.deck`), version 1

Sleep images are drawn uniformly from the remaining images, which is equivalent
to shuffling a deck and dealing every card once. A packed checkpoint stores one
bit per index record (least significant bit first; 1 = attempted/skipped) plus this header:

```c++
struct SleepImageDeckHeader {
    char magic[4];       // "CSDK"
    u8 version;          // 1
    u64 fingerprint;     // index fingerprint
    u16 count;           // number of indexed candidates
    u16 lastIndex;       // last displayed image, or 65535 before any display
    u8 hasDisplayed;     // a successful display in the current round (0 or 1)
    u64 checksum;        // FNV-1a over preceding header bytes and bitmap
    u8 drawn[(count + 7) / 8];
};
```

Numeric fields are little-endian, without padding. The checkpoint survives deep
sleep and restart. Once all cards are drawn the bitmap clears; with more than one
eligible image, the first successful display excludes the previous round's last
displayed image, even if earlier attempts in the new round failed. Changes to the
collection start a fresh deck; normal BMP and Page Overlay collections have
independent checkpoints. Hidden files and subfolders are excluded, as before.
Sleep retries retain the same index positions and deck: BMP validation and the
BMP-only retry after a PNG failure filter the remaining cards, without resetting
the round. Validation skips all known-malformed BMPs for the round; temporary
BMP-only filtering leaves untried PNGs available. An exhausted retry subset does
not bypass the deck through a random
scan. The existing root/default screen remains available when no retry can draw.

The bitmap needs `ceil(count / 8)` bytes of temporary heap (125 bytes for 1,000
images, capped at 8,192 bytes for 65,535 images), freed before rendering. Retry
filtering temporarily uses a second bitmap of the same size. After each render
attempt, the drawn bit is saved; only a successful render updates the last
displayed index. This consumes failed images without falsely counting them as
displayed for boundary protection. Each attempt writes a synced temporary
checkpoint and publishes it through the shared atomic
file helper, retaining `.bak` until publication succeeds. A remaining backup is
recovered before reading; a malformed or checksum-invalid checkpoint starts a
fresh deck. Deleting `/.crosspoint/sleep-image-index/` resets indexes and decks.

## `/.crosspoint/library.idx`

### Version 10

Version 10 keeps the version 9 layout and rebuilds the Library index to exclude
root-level `My Clippings.txt` and `crash_report.txt` case-insensitively. Files
with these names in other folders stay indexable. Version 9 remains readable
for reconciliation, preserving arrival history and metadata. No files are removed.

### Version 9

Version 9 keeps the release version 7 and development version 8 layout and
rebuilds the Library index to exclude
root resource folders (`fonts`, `dictionaries`, `plugins`, `sleep`, and
`sleep-overlay`) case-insensitively. Nested folders with those names remain
indexable. Versions 7 and 8 remain readable for reconciliation to preserve
arrival order and reuse metadata; no source files are removed. Version 8 is
reserved for the earlier development scan policy so those indexes also rebuild.

### Version 7 (2.0.0)

The release normalizes development versions 7–8 to one step after v1.6.1's
version 6. The binary layout is unchanged. Library rebuilds exclude `XTCache`
and `System Volume Information` directories regardless of FAT name casing,
and reparse EPUB3 series refinements by collection ID. Version 6 remains
readable for reconciliation, preserving first-seen history. The metadata
cache also advances from version 1 to 2 so stale series cannot be restored.
Development version 8 has the same layout and is also accepted for
reconciliation only, preserving its first-seen history while rebuilding to
release version 7. Rebuilding never deletes source books or system directories.

### Version 6

Each book's name blob now ends with a `uint32_t` series position after the
length-prefixed genre. The value is a sortable encoding of a finite signed
IEEE-754 single-precision number; `0xFFFFFFFF` means missing or invalid. Series
sorting compares folded series name, then this position, then title order. Missing
positions follow numbered books within a series. Calibre `series_index` and
EPUB 3 `group-position` supply the value. Version 5 and earlier indexes rebuild
on the next Library scan; EPUB metadata is reread when enabled to obtain the new
field, while `firstSeen` history survives reconciliation.

### Version 5

Date Added now uses the filesystem creation timestamp. A title-ordered array of
`uint32_t` packed FAT creation date/times follows the five `uint16_t` sort
permutations and precedes the aligned name section. A zero value means the
creation timestamp is unavailable; `firstSeen` orders books with equal or
missing timestamps, and zero sorts before dated values in ascending order. The
128-byte book record still stores modification time
separately for EPUB metadata freshness. Version 4 indexes rebuild on the next
Library scan, retaining metadata and `firstSeen` values from the old index.
Header flag bit 2 marks an arrival order that fell back to `firstSeen` because
sorting by creation time ran out of memory; the next scan retries it. Version 4
uses only bits 0 and 1, so its flags remain valid during reconciliation.

### Version 4

Two more `uint16_t` permutations follow arrival order: series order and genre
order. Both use folded EPUB metadata, place missing values last in ascending
order, and use title order to break ties. The header, records, and name blobs
remain compatible with version 3. During the one-time rebuild, version 3
metadata and `firstSeen` arrival history are reused for unchanged books.

### Version 3

The Library index adds two length-prefixed fields after source author in each
book's name blob: series and genre. The fixed-size header and record layout stay
the same. A version 2 index is read once during rebuilding so existing
`firstSeen` values survive; the new index is then written as version 3.
Series and genre are read only from EPUB metadata. The library treats the first
`dc:subject` value as genre, and reads Calibre or EPUB 3 series metadata.

### Version 2

Version 2 added EPUB title and author metadata, the file modification time,
and source-author spelling to the original Library index. Its header and
128-byte records are compatible with version 3 reconciliation; its name blobs
do not contain series or genre.

### Version 1

`LibraryIndexFile` (`lib/LibraryIndex/LibraryIndexFile.{h,cpp}`) reads the
`CLX1` on-disk index for the Library screen: one sorted, searchable
snapshot of up to 32,767 books on the card, built by `LibraryBuilder` so paging,
sorting, and searching the shelf cost a handful of seeks instead of a
directory walk per screen. The format itself (`lib/LibraryIndex/LibraryFormat.h`)
is free of `HalStorage` and Arduino so its layout and validation rules are
host-testable (`test/library_format`, `test/library_index_file`).
Builds keep RAM flat on every device: each sort holds a fixed buffer and spills
sorted runs to the card when a library outgrows it, and the previous index is
matched through a sorted file rather than an in-RAM table. While building, the
transient files `library.stage`, `library.stage.f`, `library.prior`,
`library.rename`, `library.order`, `library.authors`, `library.canon`, and
`library.runs` live in `/.crosspoint`; every build removes them when it ends. If
the scan finds another book beyond the limit, the rebuild fails and keeps the
previous index instead of publishing a partial shelf.

Every section starts on a 512-byte boundary. Records are a fixed 128 bytes
each, so record `k` always lives at `recordStart + 128*k` with no offset table
to load first, and 32 records exactly fill a 4096-byte scan buffer. Five
`uint16_t` permutation arrays (surname, first name, arrival, series, then genre
order) and one `uint32_t` creation-time array let those sorts page without
re-sorting on every open;
Title order needs no permutation because the record section is already
title-sorted.

The index is disposable: a bad magic, an unknown format/fold version, a size
mismatch (a build interrupted by power loss cannot pass, since `selfSize` is
checked against the real file size), or an inconsistent section layout all
cause a full rebuild rather than a crash or silently wrong output. A fold
version bump alone (the text-normalisation rules changed) can be handled by
reconciliation instead: `openForReconciliation()` accepts stale sort/search
keys so each book's `firstSeen` arrival order survives across the rebuild
even though its fold and permutations are regenerated.

CrossInk's format version is `6`; older indexes rebuild automatically. Versions
2 through 5 can be read for reconciliation so arrival history survives. The fold
version is `3`.

```c++
struct ClixHeader {            // 64 bytes, padded to the first 512-byte sector
    char magic[4];              // "CLX1"
    u8 formatVersion;           // 6
    u8 foldVersion;             // 3
    u8 flags;                   // bit0: ranks degraded, bit1: dedup degraded, bit2: arrival degraded
    u8 metadataEnabled;         // 0 or 1
    u16 bookCount;
    u16 folderCount;
    u16 nextFirstSeen;
    u16 padding1;
    u32 folderStart;
    u32 folderLen;
    u32 recordStart;
    u32 permStart;
    u32 nameStart;
    u32 nameLen;
    u32 selfSize;                // expected total file size; truncation guard
    u8 reserved[20];
};

struct ClixRecord {             // exactly 128 bytes; record k @ recordStart + 128*k
    u32 nameOff;                 // offset into the name blob, from nameStart
    u32 fileSize;                // captured while the dirent was open
    u16 firstSeen;
    u16 folderId;                // index into the folder table
    u8 nameLen;
    u8 foldLen;
    u8 authorKeyLen;
    u8 metadataStatus;           // 0 not attempted, 1 extracted, 2 failed
    char fold[96];               // folded sort/search key
    char authorKey[12];          // order-insensitive author identity
    u32 modificationTime;        // packed FAT date/time, or 0 if unavailable
};

struct ClixFolderHeader {        // one per indexed folder, back to back
    u8 pathLen;                  // 1..255; path bytes follow, no trailing '/'
};
```

The name blob for each record (found via `nameOff` into the `names` section)
holds, back to back: an 8-byte FNV-1a path hash of the book's complete path
(the identity used by rebuild reconciliation and by "is this book already in
the index" lookups), the filename, then five length-prefixed fields —
display author, title, the pre-spelling-harmonisation source author, series,
and genre. Version 6 appends the four-byte series position.

## `/.crosspoint/library.meta` and `/.crosspoint/library.metd`

### Version 2

Version 2 keeps the binary layout unchanged and rejects version 1 extraction
results so library scans rebuild series data using ID-based EPUB3 resolution.

Collection resolution accepts up to eight exact IDs in a shared 2048-byte arena;
oversized IDs and candidates exceeding the budget are ignored rather than joined
to the wrong title or position. Text fields retain the 512-byte UTF-8-safe limit,
Calibre series metadata takes precedence, and parser indexes remain strings.
The reader's `book.bin` version is unchanged: it stores no series fields, and
`Epub::loadMetadata` already bypasses it when series metadata is requested.

### Version 1

`LibraryMetadataCache` (`lib/LibraryIndex/LibraryMetadataCache.{h,cpp}`) keeps
EPUB metadata from the moment each book is parsed, independent of whether the
Library build that parsed it finishes. A later build looks a book up only when
the previous `library.idx` cannot supply reusable metadata, so a cancelled or
failed scan resumes without re-parsing what it already read. Failed parses are
not stored. A book is identified by its complete-path FNV-1a hash (the same
`clixPathHash` the index uses), file size, and packed FAT modification time;
books with no modification time are never cached.

`library.meta` holds a 32-byte header padded to 512 bytes, then 65,536 16-byte
slots of an open-addressing hash table (linear probing, at most 64 probes). An
all-zero slot is empty. A slot whose check does not match is skipped. There is
one slot per path; storing a changed book replaces its slot's payload offset.

`library.metd` is append-only. Each record is a 32-byte header followed by
title, author, series, and genre bytes (each at most 255 bytes, cut at a UTF-8
boundary). Payloads are written before the slot that points at them, and every
read verifies the record checksum, so a torn write costs a re-parse rather than
wrong metadata. The cache is discarded and recreated when the header does not
validate, more than 75% of slots are used, or the payload passes 64 MiB. Bump
the cache version whenever the set of extracted metadata fields changes.

```c++
struct CacheHeader {             // 32 bytes at offset 0
    char magic[4];               // "CLM1"
    u8 version;                  // 1
    u8 padding[3];
    u32 slotCount;               // 65536
    u32 usedSlots;               // slots ever claimed; written on close
    u8 reserved[16];
};

struct CacheSlot {               // slot i @ 512 + 16*i
    u64 pathHash;
    u32 payloadOffset;           // into library.metd
    u32 check;                   // FNV-1a of pathHash and payloadOffset, low bit set
};

struct PayloadHeader {           // 32 bytes, then the four strings back to back
    u32 magic;                   // "CLMP"
    u64 pathHash;
    u32 fileSize;
    u32 modificationTime;
    u32 seriesPosition;          // same encoding as library.idx version 6
    u8 titleLen;
    u8 authorLen;
    u8 seriesLen;
    u8 genreLen;
    u32 checksum;                // FNV-1a of this header (checksum zeroed) and the strings
};
```

## `book.bin`

### Version 10

`book.bin` stores EPUB metadata plus lookup tables for spine and TOC entries.
The current firmware writes this version from `BookMetadataCache`.
Version 10 rebuilds metadata with namespace-aware OPF parsing so optimizer-generated
XML prefixes do not leave an empty chapter list. The binary layout is unchanged.
Version 9 stores book and TOC title strings NFC-composed so decomposed
diacritics render correctly with device fonts. It also rebuilds metadata after
the EPUB guide start-reference handling changed.

ImHex pattern:

```c++
import std.mem;
import std.string;
import std.core;

#define EXPECTED_VERSION 10
#define MAX_STRING_LENGTH 65535

struct String {
    u32 length [[hidden, comment("String byte length")]];
    if (length > MAX_STRING_LENGTH) {
        std::warning(std::format("Unusually large string length: {} bytes", length));
    }
    char data[length] [[comment("UTF-8 string data")]];
} [[sealed, format("format_string"), comment("Length-prefixed UTF-8 string")]];

fn format_string(String s) {
    return s.data;
};

struct Metadata {
    String title [[comment("Book title")]];
    String author [[comment("Book author")]];
    String language [[comment("Book language code")]];
    String coverItemHref [[comment("Path to cover image")]];
    String textReferenceHref [[comment("Path to guided first text reference")]];
};

struct SpineEntry {
    String href [[comment("Resource path")]];
    u32 cumulativeSize [[comment("Cumulative uncompressed spine size through this entry")]];
    s16 tocIndex [[comment("Index into TOC, or inherited/previous TOC index when no direct entry exists")]];
};

struct TocEntry {
    String title [[comment("Chapter/section title")]];
    String href [[comment("Resource path")]];
    String anchor [[comment("Fragment identifier")]];
    u8 level [[comment("Nesting level")]];
    s16 spineIndex [[comment("Index into spine (-1 if none)")]];
};

struct BookBin {
    u8 version;
    if (version != EXPECTED_VERSION) {
        std::error(std::format("Unsupported version: {} (expected {})", version, EXPECTED_VERSION));
    }

    u32 lutOffset [[comment("Offset to lookup tables")]];
    u16 spineCount;
    u16 tocCount;

    Metadata metadata;

    u32 currentOffset = $;
    if (currentOffset != lutOffset) {
        std::warning(std::format("LUT offset mismatch: expected 0x{:X}, got 0x{:X}", lutOffset, currentOffset));
    }

    u32 spineLut[spineCount] [[comment("Spine entry offsets")]];
    u32 tocLut[tocCount] [[comment("TOC entry offsets")]];

    SpineEntry spines[spineCount];
    TocEntry toc[tocCount];
};

BookBin book @ 0x00;

u32 fileSize = std::mem::size();
u32 parsedSize = $;
if (parsedSize != fileSize) {
    std::warning(std::format("Unparsed data detected: {} bytes remaining at offset 0x{:X}", fileSize - parsedSize, parsedSize));
}
```

## `reader_settings.bin`

### Version 17

Each EPUB cache directory may contain `reader_settings.bin`. Missing files mean
the book uses global Reader settings and the default auto-page-turn interval.

Version 1 stored only:

- `u8 version`
- `u16 autoPageTurnSeconds`

Version 2 stores flags before the full reader-settings snapshot. Version 3 adds
the EPUB word-spacing level to that snapshot. Version 4 adds the EPUB indexing
method (`0` = incremental, `1` = full section). Version 5 appends a per-book
dictionary SD-font family name. Version 6 stores reader font sizes as physical
point sizes, version 7 appends the dictionary font's selected point size, and
version 8 splits the screen margin into vertical and horizontal values. Version
9 removes the obsolete per-book Dark Mode byte: Dark Mode is now a global
display setting. Version 10 appends a field mask so a book overrides only the
reader settings that differ from its current global defaults. Version 2-9
records with the custom-settings flag keep their full snapshot as an override
when migrated; they cannot distinguish past manual edits from automatic ones.
Version 11 appends the image-grayscale toggle after the mask and moves the SD-font
mask bit from 18 to 19. Older records retain their existing overrides and inherit
the global image-grayscale setting. This drawing-only setting does not invalidate
EPUB layout or image caches.
Version 17 appends `u8 wordHoldAction` when the book overrides the global
Long-press Text setting. Books that use the global setting are still saved as
version 16. Versions 1–16 inherit the global action. This setting does not
affect EPUB layout caches.

Version 16 appends `u8 ruledLines` (0 Off, 1 Light, 2 Medium, 3 Dark), with override bit 24. Older books inherit the global setting. Changing the shade redraws the page using its existing layout.

Version 15 appends `u8 twoToneTextAA` (0 off, 1 on), with override bit 23. Older records inherit the global EEGO text AA quality. Changing it preserves the EPUB layout cache.

Version 14 appends `u8 textDarkness` (0 Normal, 1 Dark, 2 Darker), with override bit 22. Older records inherit global text darkness. This affects glyph shading only; existing EPUB layout caches remain valid.

Version 13 appends `u8 publisherFonts` (0 Off, 1 Ignore Body Font, 2 All Text), with override bit 21. Versions 1–12 retain their previous fields and inherit the global publisher-font mode.

Version 12 appends `u8 characterSpacing` (0–10 encodes -5–+5, default 5), with override bit 20. Existing field bits, including the SD font at bit 19, stay unchanged. Older records inherit global character spacing. Each displayed step adjusts inter-character gaps by half a pixel; spaces keep their word-spacing behavior.

The file can preserve an auto-page-turn interval without forcing custom
font/layout settings for the book. It also stores a per-book EPUB render mode override,
which can be changed from book action menus before opening the book so a
problematic EPUB can be moved to Balanced or Light rendering without entering
the reader first. Safe Mode also uses this file to save Light rendering with
embedded styles, Focus Reading, and Guide Dots disabled after that final
fallback successfully opens a difficult book.

```c++
struct ReaderSettingsBin {
    u8 version; // 16 or 17
    u8 flags;   // bit 0 = at least one custom reader field, bit 1 = custom auto-page-turn interval, bit 2 = render mode override, bit 3 = dictionary font override, bit 4 = Safe Mode override
    u16 autoPageTurnSeconds;
    u8 renderMode; // 0 = CrossInk Default, 1 = Balanced, 2 = Light

    u8 fontFamily;
    u8 readerFontPointSize; // physical point size; versions 2-5 stored a size slot
    u8 lineHeightPercent;
    u8 wordSpacing; // 0 = natural; 1-4 add 10px per level; 5-8 encode -1..-4 (20% tighter per level)
    u8 orientation;
    u8 screenMarginVertical;
    u8 screenMarginHorizontal;
    u8 publisherPageNumbers;
    u8 paragraphAlignment;
    u8 embeddedStyle;
    u8 hyphenationEnabled;
    u8 textAntiAliasing;
    u8 imageRendering; // 0 = display, 1 = placeholder, 2 = hide
    u8 extraParagraphSpacing;
    u8 forceParagraphIndents;
    u8 focusReadingEnabled;
    u8 guideReadingEnabled;
    u8 snapshotRenderMode;
    u8 indexingMethod; // 0 = incremental, 1 = full section
    char sdFontFamilyName[64];
    char dictionarySdFontFamilyName[64]; // meaningful only when flag bit 3 is set
    u8 dictionaryFontPointSize; // 0 = follow reader size
    u32 readerSettingsOverrideMask; // bits 0-17 = snapshot fields excluding snapshotRenderMode; bit 18 = imageGrayscale; bit 19 = sdFontFamilyName
    u8 imageGrayscale; // 0 = BW only, 1 = grayscale (default)
    u8 characterSpacing; // 0..10 encodes -5..+5; override bit 20
    u8 publisherFonts; // 0..2; override bit 21
    u8 textDarkness; // 0 Normal, 1 Dark, 2 Darker; override bit 22
    u8 twoToneTextAA; // 0 off, 1 on; override bit 23
    u8 ruledLines; // 0 Off, 1 Light, 2 Medium, 3 Dark; override bit 24
    u8 wordHoldAction; // version 17 only: 0 Look Up, 1 Clip, 2 Ask
};
```

The Images UI combines `imageRendering` and `imageGrayscale` without changing
these stored fields or override bits. **Display** uses `(0, 1)` and
**Display (B&W)** uses `(0, 0)`. The global settings JSON retains the same pair;
web settings expose the combined choices in display order.

## Sync files

`sync_pending.bin`, `sync_state.bin` and each book's `sync.bin` share one
crash-safe pattern (`src/sync/SyncFiles.cpp`). A change writes `<name>.tmp`,
closes it, renames the current file to `<name>.bak`, then renames the temp file
into place. When there is no current file (first write, or recovering from the
backup) the temp file is renamed straight into place and `.bak` is kept. Every
file ends with a little-endian `uint32` CRC32 (`uzlib_crc32`) of all bytes
before it. A reader checks the CRC first. If the main file is missing but a
CRC-valid `.tmp` exists (power lost between the two renames), that newest copy
is renamed into place and used; otherwise it falls back to `.bak`. If nothing
valid remains the file starts fresh (see below). Integers are little-endian.

### `/.crosspoint/sync_pending.bin` (version 1)

Books whose local state changed since their last successful upload.

| Field      | Type                    | Notes                                          |
| ---------- | ----------------------- | ---------------------------------------------- |
| version    | `uint8`                 | `1`                                            |
| entries    | repeated                | until the CRC                                  |
| entry.mask | `uint8`                 | `1` progress, `2` reading stats, `4` clippings |
| entry.path | `uint16` length + bytes | absolute book path, at most 1024 bytes         |
| crc        | `uint32`                |                                                |

Entries are only added while a sync account exists, and stats/clippings bits
only while their What to Sync toggle is on. An entry is removed when its mask is
empty. The file is never deleted; an empty list is just the version byte. If it
and its backup are both unreadable after a catch-up has completed, the catch-ups
in `sync_state.bin` are reset so they run again.

### `/.crosspoint/sync_state.bin` (version 2)

| Field                    | Type                    | Notes                                                             |
| ------------------------ | ----------------------- | ----------------------------------------------------------------- |
| version                  | `uint8`                 | `1`                                                               |
| baseUrl                  | `uint16` length + bytes | account this state belongs to                                     |
| username                 | `uint16` length + bytes |                                                                   |
| flags                    | `uint8`                 | bit 0 stats caught up, bit 1 clippings caught up                  |
| statsCatchupId           | `uint32`                | non-zero while a stats catch-up is unfinished                     |
| clippingsCatchupId       | `uint32`                | same for clippings                                                |
| nextStampId              | `uint32`                | next catch-up/walk id; random start, never reused                 |
| scopes                   | repeated                | version 2: prepared sync scopes, until the CRC                    |
| scope.path               | `uint16` length + bytes | folder, or `/` for the whole card; at most 255 bytes              |
| scope.flags              | `uint8`                 | bit 0 prepared, bit 1 stats caught up, bit 2 clippings caught up  |
| scope.cursor             | `uint32`                | change feed cursor for this scope                                 |
| scope.lastSynced         | `uint32`                | stamp id of the last sync; the oldest is dropped beyond 32 scopes |
| scope.walkId             | `uint32`                | non-zero while the scope's first walk is unfinished               |
| scope.statsCatchupId     | `uint32`                | unfinished stats catch-up for this scope                          |
| scope.clippingsCatchupId | `uint32`                | unfinished clippings catch-up for this scope                      |
| crc                      | `uint32`                |                                                                   |

Version 1 files (no scopes) are read and rewritten as version 2. A different
base URL or username reads as a fresh state (catch-ups and first walks run
again). Scopes are streamed one at a time, so RAM use does not grow with the
list.

### `/.crosspoint/sync_ids.bin` (version 1)

Document id -> book path for books with saved progress, stats or clippings on
this reader, read by the progress pull. XTC books and finished books are never
recorded. Unlike the other sync files it is appended to, so each record carries
its own CRC and there is no trailing file CRC; rewrites (rename, removal,
compaction) still use the `.tmp` swap. A confirmed Document Matching change
deletes it, together with `sync_parked.bin` and every scope's cursor, first walk
and catch-ups in `sync_state.bin`.

| Field      | Type                   | Notes                                                                                  |
| ---------- | ---------------------- | -------------------------------------------------------------------------------------- |
| version    | `uint8`                | `1`                                                                                    |
| method     | `uint8`                | `DocumentMatchMethod`; another method reads as an empty map                            |
| generation | `uint32`               | changes whenever the file is created anew, compacted, or rebuilt after a corrupt entry |
| headerCrc  | `uint32`               | CRC32 of the 6 bytes above                                                             |
| entry.id   | 16 bytes               | raw KOReader document MD5                                                              |
| entry.path | `uint8` length + bytes | absolute book path, at most 255 bytes                                                  |
| entry.crc  | `uint32`               | CRC32 of the entry's id, length and path                                               |

A torn append only loses that entry: the next record finds the partial tail and
rewrites the file before appending. If the main file is missing after a crash
between the two renames, a `.tmp` with a valid header is promoted, else the
`.bak`. Copies of a file in binary mode share an id, so an id can map to several
paths.

### `/.crosspoint/sync_parked.bin` (slot version 1)

Remote positions from the change feed that the pull could not apply: books not
on this reader (or not in `sync_ids.bin`), books never opened here, failed
applies, and Ask on conflicts' Skip book. At most 32 fixed 384-byte slots; a
change sharing a hash with a parked one replaces it in place, else the first
empty slot is used, else the oldest (by remote timestamp) is overwritten. A slot
whose CRC does not match (torn write, or zeroed by a removal) is empty. There is
no file header or file CRC. Removing the last valid entry deletes the file, so
opening a book with nothing kept stops at the missing file.

| Offset | Field                         | Type         | Notes                                            |
| ------ | ----------------------------- | ------------ | ------------------------------------------------ |
| 0      | version                       | `uint8`      | `1`; `0` = empty slot                            |
| 1      | hashCount                     | `uint8`      | 1-4                                              |
| 2      | flags                         | `uint8`      | bit 0: rich position present                     |
| 3      | reserved                      | `uint8`      |                                                  |
| 4      | hashes                        | 4 x 16 bytes | raw document MD5s: canonical first, then aliases |
| 68     | percentage                    | `float`      |                                                  |
| 72     | timestamp                     | `int64`      | remote write time                                |
| 80     | pctQ                          | `uint32`     | rich position                                    |
| 84     | spine, page, pages, paragraph | 4 x `uint16` | rich position; paragraph 0 = none                |
| 92     | device                        | 32 bytes     | remote device name, NUL-padded                   |
| 124    | xpath length                  | `uint16`     | at most 252; longer positions are not parked     |
| 126    | xpath                         | 252 bytes    |                                                  |
| 380    | crc                           | `uint32`     | CRC32 of bytes 0-379                             |

### `<book cache>/sync.bin` (version 2)

In the book's `epub_<hash>/` or `xtc_<hash>/` folder; only written when that
folder already exists.

| Field          | Type     | Notes                                                                                |
| -------------- | -------- | ------------------------------------------------------------------------------------ |
| version        | `uint8`  | `1`                                                                                  |
| hasId          | `uint8`  | `1` when `id` is valid                                                               |
| method         | `uint8`  | `DocumentMatchMethod` the id was computed with                                       |
| id             | 16 bytes | raw KOReader document MD5                                                            |
| fileSize       | `uint32` | book size when `id` was recorded; binary matching samples the current file at lookup |
| statsStamp     | `uint32` | stats catch-up id that last sent this book                                           |
| clippingsStamp | `uint32` | clippings catch-up id that last sent this book                                       |
| walkStamp      | `uint32` | version 2: first-walk id that finished this book                                     |
| idsGeneration  | `uint32` | version 2: `sync_ids.bin` generation the book was recorded in; 0 = not recorded      |
| crc            | `uint32` |                                                                                      |

Version 1 records are read with both new fields 0.

Cache clears preserve `sync.bin` and its `.bak`/`.tmp` recovery files. File
replacements clear the cached document id and map generation in both the main
record and backup, retaining the catch-up and first-walk stamps. Saved data is
queued for sync again; the next document lookup recalculates the id even when
the replacement has the same file size. No binary format version changes.

## `/.crosspoint/clippings/<bookType>_<contentHash>.bin`

### Versions 1-7

Clipping files store the per-book EPUB clipping list used by the reader. A
saved clipping is also what CrossInk renders as an in-reader highlight; there is
no separate highlight file. The file lives in `/.crosspoint/clippings/` instead
of the EPUB render-cache directory so clearing/rebuilding layout cache does not
delete user clippings.

The current implementation only writes EPUB clipping files, so `bookType` is
`epub`. The suffix is the book's 32-hex partial-MD5 content hash — the same
identity BookOrbit sync reports to the server — so the file follows the book
through moves and renames. Files written by earlier releases used
`uzlib_crc32()` of the book's SD-card path as a decimal suffix; `loadForBook`
renames such a file to the content-keyed name the first time the book is
loaded, and keeps using the path-keyed name only when the book file itself
cannot be read. The same applies to bookmark files under
`/.crosspoint/bookmarks/`, which additionally retain their older
`std::hash`-suffixed tier as a merged-in legacy. Example:

```text
/.crosspoint/clippings/epub_8f14e45fceea167a5a36dedd4bea2543.bin
```

Binary layout:

- `[0]` version (`1`, `2`, `3`, `4`, `5`, `6`, or current version `7`)
- `[1-2]` clipping count (`uint16_t` LE, maximum `256`)
- book title (`String`)
- book author (`String`)
- book path (`String`)
- version 5: pending deletion count (`uint16_t` LE, maximum `256`), then that
  many server clipping IDs (`String`, 1–64 printable ASCII bytes each)
- version 6 uses the same deletion list with a 16-byte scope prefix on each ID
- repeated clipping records:
  - `spineIndex` (`uint16_t` LE)
  - `startPage` (`uint16_t` LE)
  - `endPage` (`uint16_t` LE)
  - `pageCount` (`uint16_t` LE, at least `1`)
  - `startWordIndex` (`uint16_t` LE)
  - `endWordIndex` (`uint16_t` LE)
  - `wordCount` (`uint16_t` LE)
  - `paragraphIndex` (`uint16_t` LE, `UINT16_MAX` when unavailable)
  - `timestamp` (`uint32_t` LE, Unix UTC seconds; `0` when no valid clock is
    available; older records may contain boot-relative seconds)
  - versions 3–7: reader layout signature (`uint32_t` LE; font, spacing,
    viewport, and other section-layout inputs)
  - versions 4–7: table selection (`uint16_t` LE; `UINT16_MAX` for non-table text)
  - version 7: `sourceStart`, `sourceEnd` (`uint32_t` LE each), a half-open
    source character range; both `UINT32_MAX` when not yet known. The pair
    `UINT32_MAX, 0` blocks whole-word migration for an ambiguous subword range
  - version 5: server clipping ID (`String`, maximum 64 bytes; empty for a
    local selection that has never been prepared for upload), then a local
    upload marker (`uint8_t`, `0` or `1`; imported records retain `0`)
  - versions 6–7 use the same ID and flag fields. Bit 0 marks a local upload and bit 1 indicates a 16-byte scope prefix on the stored ID.
  - `chapterTitle` (`char[48]`, null-terminated/truncated)
  - version 1: selected text (`String`; legacy files were written with a
    `512`-byte in-app limit)
  - versions 2–7: selected-text length (`uint16_t` LE) followed by that many
    UTF-8 bytes (the current in-app limit is `4096` bytes, defined by
    `CLIPPING_TEXT_MAX`; builds with a smaller historical cap treat a longer
    record as corrupt on read, so downgrading loses long highlights)

The clipping selector has a separate navigation bound: it exposes at most
`240` visible words from at most three pages. This is a bounded in-memory
selection window for low-memory devices, not a character-count limit. The
selected text is still stored separately and is limited to `4096` UTF-8 bytes.

Version 7 adds stable source ranges: zero-based Unicode codepoint positions in
that spine item's decoded body text. Head/style/script/title and ruby fallback
`rp` text do not count; CSS-hidden body text and ruby annotations do count.
Synthetic list markers and layout-inserted hyphens do not consume source
positions. NFC composition, removed soft hyphens/BOMs, and hidden inline runs
retain their original source character counts. Compact low-memory table tokens
with hidden inline gaps keep unknown coordinates rather than guessing them.
Rendered words retain these ranges through wrapping, bidi reordering, reading
aids, and both complete and partial page caches. Highlight rendering checks
source-range overlap, so matching phrases elsewhere cannot acquire a marker.
Clipping jumps verify source ranges in a bounded neighborhood of the estimated
page. The older visible-text progress coordinate remains separate and unchanged.

Versions 1–6 remain readable and rewrite as version 7 without discarding text,
IDs, or deletion scopes. An old clipping can gain source endpoints when its
saved page/word coordinates and layout signature are still verifiable, and
streamed comparisons confirm that the saved quote contains the complete outer
words. Simple dictionary subword selections use their exact character bounds;
interior bounds in a composed/stripped token without an exact map remain
unresolved instead of expanding onto neighboring text. Endpoints
are collected in memory and saved at the existing store save/unload boundary.
Ambiguous old layouts do not trigger text-based highlight guessing; restoring
the original layout and visiting the selected pages enables this migration.
Legacy clipping jumps can still use nearby quote searches.

The two new fields cost eight bytes per clipping record (up to 2 KiB for 256
records). Word source ranges share each rendered line's existing arena, at eight
bytes per word, and selection metadata carries the same two integers.

Version 6 binds each selection to its server, account and document when first
prepared for upload or imported. A new local selection gets a random 128-bit
ID before its first upload. The reader keeps the ID on SD alongside the text.
Two selections of identical text have independent IDs. A deletion travels only
to its original destination and stays queued across account switches and book
moves until that destination accepts it. A book can hold up to 256 pending deletions.

Versions 1–5 remain readable. For previously uploaded local selections,
migration preserves the recorded ID or the legacy timestamp/text hash. If
multiple old selections share that ID, the first keeps it and the others get
new IDs. An unscoped v5 import can be bound by a matching live ID and passage.
V5 deletion records contain no destination, so upgrading skips these entries.
A remote highlight deleted offline before the upgrade may reappear on replay.

Version 7 exchanges stable ranges through the existing optional `start_offset`
and `end_offset` API fields, preserving source positions across devices without
trusting another device's page layout. Missing offsets remain unknown.

Two-way sync exchanges these per-book records, including tombstones, through
`/api/v1/clippings/:document?cursor=…&limit=1&format=reader`. The v2 revision
cursor pages even changes made in the same second. Each applied page checkpoints a cursor in a CRC-protected
`/.crosspoint/clipping-sync/epub_<crc32(path)>.bin` sidecar (version `uint8_t=2`, 16 ASCII hex bytes of scope
fingerprint, `uint64_t` revision, trailing CRC32). Its scope hashes the server
URL, username and document ID; changed accounts/servers/documents or lost sidecars
restart at zero. Failed writes replay safely by ID; Back is checked between
requests. A full book defers additions and replays once after later deletions,
without skipping an unhandled addition. Sidecars are optional download caches;
losing one only repeats the merge. Bulk Sync Books,
Sync Folder and Sync Clippings check local EPUBs even if they have no clippings
yet. Downloads are applied one record at a time after TLS is released, retain
local selections, respect the 256 live-selection limit and resolve highlights
against saved text when device layouts differ. Imported selections are not
uploaded again, preserving server-only notes, colors and source offsets.

Creating a clipping also appends a Kindle-style export entry to
`/My Clippings.txt` on the SD-card root. That text export can keep up to `2000`
bytes of the selected text and is append-only. Removing a clipping from the
reader deletes or rewrites only the binary clipping file; it does not remove
previous entries from `/My Clippings.txt`. Downloading or deleting synced
clippings never reads, appends to, rewrites or imports that text export.

When CrossInk moves an EPUB through its built-in move-to-Read flow, it rewrites
the clipping file under the new path-derived name and removes the old one. If a
book is renamed or moved outside CrossInk, the path hash changes, so the old
clipping file may no longer be associated with the book until the file is moved
back or the clipping store is migrated.

## EPUB `progress.bin` and alternating save slots

EPUB progress uses `progress.bin` and `progress.bin.bak` as alternating slots.
The newest valid sequence wins. A save overwrites only the other slot, without
truncating an existing same-size file or rotating directory entries. A short
write or CRC failure leaves the preceding complete slot readable. Unchanged
progress is not written; existing progress-save debounce remains in effect.

Each new record is 20 bytes, little-endian:

| Offset | Bytes | Value                                             |
| ------ | ----- | ------------------------------------------------- |
| 0      | 2     | Spine index                                       |
| 2      | 2     | Page index                                        |
| 4      | 2     | Page count                                        |
| 6      | 4     | Visible-text offset, zero if absent               |
| 10     | 1     | Marker `0xC5`                                     |
| 11     | 1     | Flags: bit 0 means visible-text offset is present |
| 12     | 4     | Sequence, compared modulo 2^32                    |
| 16     | 4     | IEEE CRC-32 of bytes 0–15                         |

Legacy 4-, 6-, and 10-byte records remain readable. Migration writes the other
slot first so an interrupted first save cannot destroy the only legacy copy.
Versioned records take precedence over legacy records. Downgrading firmware
can expose a position one save behind; after a downgrade, legacy writes do not
override a surviving versioned slot on re-upgrade. Export or back up both slots
before switching firmware. This change does not invalidate EPUB layout caches.
TXT and XTC progress formats are unchanged.

This fork keeps a second pair of slots in the book's content-keyed state directory,
`/.crosspoint/book_<contentHash>/progress.bin` and its `.bak`, in the same format. Every
save writes both homes (each skips an unchanged position); on read, the further of the
two positions wins, so the content-keyed copy follows the book through moves and renames
while the path-keyed one keeps stock CrossInk working after a firmware swap.

When opening an EPUB with no CrossInk progress slots, CrossInk can also read
a legacy progress record from CrossPoint's
`epub_<legacy-path-hash>_<file-size>_<packed-FAT-modification-time>/progress.bin`.
Only the exact key for the current EPUB is used, and a missing timestamp
disables this fallback. CrossPoint's original files stay untouched; normal
reader saves go to CrossInk's own slots. A renamed, replaced, or re-timestamped
book may no longer match. Other files in the CrossPoint cache are not imported.

### EPUB `progress-path.bin`

This optional file in an EPUB cache lets progress sync find the book without
walking the SD card. It uses the SyncFiles format with a trailing CRC. The
payload is a one-byte version (1) and a length-prefixed absolute EPUB path
(`uint16` length followed by at most 1024 bytes). Progress is still validated
from the existing save slots. Sync checks that the stored path hashes to the
cache directory and that the EPUB exists.

CrossInk records the path on progress writes and updates it on in-app moves
and renames. When a usable older cache lacks a valid path, sync can rediscover
it by walking the card and repair the association for later runs. Orphan lookups are
remembered in retained memory until the card is reconciled, files change
through the reader, or the reader cold-boots after external card edits.

## Reading-stat device ownership

Reading stats now use device-qualified paths. The qualifier is the same hardware
identity used by stats uploads: `crossink-` followed by the twelve lowercase hex
MAC digits. Only the current reader's paths are read, updated, reset, or uploaded:

- `/.crosspoint/global_stats_<reader>.bin` (and `.bak`/`.tmp`).
- Per-book `stats_v10_<reader>.bin`, older versioned variants, and
  `stats_<reader>.bin` inside the book cache directory.
- `/.crosspoint/daily_reading_<reader>/` for daily counters.
- `/.crosspoint/reading_sessions_<reader>/` for the session outbox.

Ownership is carried by the path, including when just one device-qualified file is copied.
Copied files remain stored for their original reader; the receiving reader starts
its own local counters. This prevents stale copied totals from replacing or
adding to the original reader's totals on the server. Foreign pending sessions
are retained rather than uploaded under the receiving reader's identity.

For pre-ownership firmware, `stats_origin.bin` records the legacy owner at the
`.crosspoint` root, and in a book cache when its legacy stats are encountered.
Its SyncFiles payload is version 1 (`uint8_t`) followed by the zero-padded
32-byte reader ID and the standard trailing CRC32. The root claim protects legacy
books not opened yet; the per-book claim also survives a cache-folder-only copy.
Claims are committed before moving legacy files. The owner migrates primary,
backup, and temporary files by rename, or the whole daily/outbox directory.
An incomplete initial claim can retry before any legacy file has moved; read
errors and corrupt published claims remain protected. A failed or conflicting
migration blocks further stats writes until restart so
an empty failed load cannot overwrite recovered history. Cache cleanup preserves
all device-qualified stats and origin records; if the bounded preservation list
is full, cleanup fails before removing files.

Upgrade and open a book on the original reader before copying its card to another
reader. Old files copied before ownership was recorded cannot be attributed
reliably; their first upgraded reader claims them. This migration does not repair
existing duplicated server totals. Keep both slots and origin files in backups.
No EPUB layout-cache reset is required. Reset-aware uploads described below
require an updated Sync server.

## Reading-stat save slots

Local `global_stats.bin` (version 4) and per-book `stats_v10.bin` use the same alternating
primary/`.bak` policy. Their payloads are 175 and 105 bytes,
respectively; each slot appends a 4-byte sequence and a 4-byte IEEE CRC-32 of
the payload plus sequence. Thus stored records are 183 and 107 bytes. Readers
validate the entire record before choosing its sequence. The first migration
preserves the legacy primary. Previous per-book versions and recoverable
legacy `.tmp` files are still accepted by the migration loader.

Nearby sharing and stats backups export the payload without the slot trailer.
Updated readers can read older global payloads, including version 3; older readers
cannot read the new version 4 payload. Both local slots must be included
in raw SD backups. Reset deletes
older per-book fallback files before deleting the newest slot. Global reset
writes an empty newest snapshot through the same interruption-safe save path.

### Counter identities

Global version 4 appends a 16-byte opaque counter identity at offsets 159–174
to the version 3 layout. Per-book version 7 appends the same field at offsets
75–90 to version 6. Older supported payloads use sixteen zero bytes, the reserved
legacy identity. Upgrading a populated snapshot keeps that identity; a missing
snapshot or explicit local reset creates a fresh random identity. The ID and
counters are committed in the same checksum-protected slot. Keep the ID when
copying/restoring a snapshot; do not assign a fresh ID to existing totals.

Daily counters have their own identity because global/book resets do not reset
daily history. `daily_reading_<reader>/counter_id.bin` has SyncFiles payload
`u8 version=1`, 16 identity bytes and CRC32 (21 bytes total). It is immutable and
published before daily records. Existing nonempty directories without an ID
adopt the zero legacy identity. Unreadable, corrupt or newer markers block daily
recording/upload rather than inventing another identity for the same history.
Monthly counter payloads remain version 2 and their sequence field is unrelated
to the counter identity. Include this marker in daily-directory backups.

Uploads retain the hardware `device_id` and send `counter_id` as 32 lowercase
hex digits on each snapshot and each daily item. New firmware writes through
`/api/v1/stats/counters/global` and `/api/v1/stats/counters/books`, requiring
`counter_ids: 1` in acknowledgments. There is no fallback to legacy write URLs:
an old server cannot silently overwrite history after dropping an unknown ID.
The server combines lifetimes within each hardware reader, protects counters
against stale retries, and preserves separate daily lifetimes across card resets.
It does not download these combined totals into local upload counters.

Each book/global stats instance grows by 16 bytes. Daily identity caching uses
16 bytes plus a readiness flag; the two-slot scratch buffers grow by 32 bytes
in total. Upload buffers remain fixed at 1536 bytes, with a 33-byte stack buffer
for hex serialization and no new device heap allocation for identities.
The optional nearby-sharing activity also grows by 144 bytes (eight queued
snapshots and its local export); its existing activity allocation gate is unchanged.

## `stats_v10.bin`

Version 10 keeps the v8 fields through offset 94. It replaces v9's rounded
estimate with matched EPUB sample totals: words at offsets 95–98, active seconds
at offsets 99–102 (both `uint32_t` LE), and qualifying page count at offsets
103–104 (`uint16_t` LE, capped at 3). The payload is 105 bytes. Estimated WPM
appears after at least three qualifying pages and 300 sampled words. These
counters are local and use the existing saves; they are not synced.

Older versions retain their existing stats and counter identity, but start
with no WPM samples: an old rounded estimate has no word/time totals to merge.

## `stats_v9.bin`

Version 9 appends the last valid EPUB estimate in words per minute (4-byte
little-endian unsigned integer at offsets 95–98, 99 bytes total). Zero means
unavailable. The estimate uses the existing local stats save slots and is
not uploaded. Earlier snapshots load with an unavailable estimate and keep
their reading totals and counter identity.

## `stats_v8.bin`

Version 8 appends a 4-byte EPUB pace layout signature (`uint32_t` LE) at offsets
91–94, for a 95-byte payload. It uses the same render settings signature as EPUB
layout. A zero signature identifies older snapshots or formats without EPUB
layout data. An EPUB with a missing or changed signature learns its page pace
again and keeps its recorded reading history. The signature travels with the
pace through the local save slots. Stats uploads and EPUB layout caches use
their existing formats.

## `stats_v7.bin`

Version 7 is version 6 plus the 16-byte counter ID at offsets 75–90. Its total
payload size is 91 bytes. Reads retain version 6 checksum slots and all supported
older migration sources. Saves write version 7; reset publishes an empty version
7 snapshot with a new ID after removing fallback sources. EPUB caches are unchanged.

## `stats_v6.bin`

### Version 6

Version 6 extends the 73-byte version 5 layout below to 75 bytes:

- `[0]` version (`6`)
- `[1-72]` unchanged version 5 fields
- `[73-74]` `paceFractionMillis` (`uint16_t` LE, `0..999`)

Reading pace is `avgSecondsPerForwardPage * 1000 + paceFractionMillis`
milliseconds per forward page, capped at `65535000` ms. The fraction is zero
at that cap. Fractional precision is preserved across updates and reopen.
The whole-second field and sync payload retain their existing units.

When absent, reads try `stats_v5.bin`, `stats_v4.bin`, then legacy `stats.bin`.
Older payloads start with a zero fractional part. Saves write version 6 inside the checksum envelope described above;
older versioned snapshots remain migration sources. Reset removes
all supported versioned snapshots and recovery files to avoid restoring old
history. This stats-only change does not invalidate EPUB layout caches.

## `stats_v5.bin`

### Version 5

`stats_v5.bin` stores per-book reading statistics for stats schema version 5.
Versioned filenames let firmware branches with different stats schemas keep
their own per-book stats files without overwriting each other. Version 5 extends
version 4 with a cached live reader book time-left estimate so Home and Reading
Stats can show the same estimate the reader last computed.

When `stats_v5.bin` is missing, CrossInk can read the previous versioned stats
filename (`stats_v4.bin` for version 5, `stats_v5.bin` after a future version 6
bump) before falling back to legacy `stats.bin` files with compatible stats
payloads. Future changes are always saved to the current versioned filename.

Binary layout:

- `[0]` version (`5`)
- `[1-2]` `sessionCount` (`uint16_t` LE)
- `[3-6]` `totalReadingSeconds` (`uint32_t` LE)
- `[7-10]` `totalPagesTurned` (`uint32_t` LE)
- `[11]` `isCompleted` (`uint8_t`)
- `[12-13]` `avgSecondsPerForwardPage` (`uint16_t` LE)
- `[14-15]` `paceSampleCount` (`uint16_t` LE)
- `[16]` flags (`bit0=startDateManual`, `bit1=finishedDateManual`)
- `[17-20]` `startDate` (`year uint16_t` LE, `month uint8_t`, `day uint8_t`)
- `[21-24]` `finishedDate` (`year uint16_t` LE, `month uint8_t`, `day uint8_t`)
- `[25-40]` `timeOfDaySeconds[4]` (`uint32_t` LE each)
- `[41-68]` `dayOfWeekSeconds[7]` (`uint32_t` LE each)
- `[69-72]` `estimatedTimeLeftSeconds` (`uint32_t` LE, `0` means unavailable)

## `bookorbit_acked.bin` (version 1)

What the BookOrbit server has of a book's highlights and bookmarks, in the
book's content-keyed state directory (`/.crosspoint/book_<contentHash>/`). A
BookOrbit sync of the book writes it once it has sent everything, only when
collections to sync are configured. The collection sync reads it before it
deletes a book: a store whose bytes changed since holds something BookOrbit
does not have. Written with the crash-safe pattern and trailing CRC32 of the
[sync files](#sync-files).

| Field | Type | Notes |
| --- | --- | --- |
| version | `uint8` | `1` |
| highlights | `uint16` length + bytes | MD5 of the highlight store, in hexadecimal; empty for no store |
| bookmarks | `uint16` length + bytes | MD5 of the bookmark store, likewise |
| crc | `uint32` | |

A missing file stands for a book without either store; an unreadable one keeps
the book on the card.

## `bookorbit_annotations.bin`

### Version 1

`bookorbit_annotations.bin` lives in the book's content-keyed state directory,
`/.crosspoint/book_<contentHash>/`, together with `bookorbit_bookmarks.bin`,
`bookorbit_stats.bin` and `bookorbit_sync.bin`, so all of it follows the book through
moves and renames. Earlier releases kept these files in the book's path-keyed render
cache directory; the first sync or position mint after the update moves them over. The
file holds what BookOrbit needs to identify each highlight: the KOReader xpointer the
server keys on, plus the upload watermark.

The xpointers are minted when the highlight is created, not when it is synced. Building
them streams and parses the whole chapter (`ChapterXPathResolver`), which is nearly free
while the reader already has that chapter open but would mean parsing every affected
chapter with 55 KB already committed to a TLS handshake if it were left to sync time.
Minting once also keeps identity stable: the server keys annotations by
`md5(datetime | pos0)`, and a position rebuilt under a different layout would make every
highlight reappear as new.

`pos0` and `pos1` delimit the highlighted text, `pos1` exclusive, as KOReader does.
A paragraph-level position is not a usable substitute: a server that resolves the range
and reads the text back finds nothing in an empty range and flags the annotation as
repaired, which reads to the user as a failure. Offsets count codepoints in the
whitespace-collapsed view of a single text node -- the crengine convention BookOrbit
resolves against, where whitespace runs (Unicode spaces included) become one space --
so a highlight starting inside inline markup gets that element's node
(`/p[4]/em[1]/text()[1].3`) rather than the paragraph's.

Minting a precise position also replaces the clipping's stored text with the matched
span's exact source text: the clipping was built from rendered words, whose justified
spacing around detached punctuation differs from the source, and the server rejects an
upload whose text does not read back from its own copy.

When the stored text no longer matches the chapter -- hyphenation, an entity that decoded
differently, an edited book -- the reader falls back to a paragraph-level range and logs
it, rather than writing an offset it cannot justify.

Records join back to their `Clipping` by `timestamp` **plus** `spineIndex` and
`paragraphIndex`. `Clipping::timestamp` is `millis()/1000` — seconds since boot, not a date —
so two highlights made at the same offset in different sessions share it; the chapter and
paragraph make a remaining collision mean the same highlight in practice.

`identityEpoch` is the datetime the server hashes into the annotation's key, and it is a real
UTC epoch taken from `wallclock.bin`. It is deliberately *not* derived from `timestamp`:
seconds-since-boot dated every highlight 1970 on the server and made the upload watermark
non-monotonic, so a highlight created early in a session looked older than one from a previous
session and was skipped as already sent. For a highlight received *from* the server it holds
that server's own datetime, without which the server saw a foreign key, re-offered the
highlight on every sync, and never reported its deletion.

Kept separate from the clipping format because several screens read that one: highlight
sync can gain fields without any of them caring. A file whose magic does not match is
discarded on read and rewritten on the next write, costing only the minted xpointers,
which the reader re-stamps as chapters are opened. Capped at 256 records, matching
`CLIPPING_MAX_PER_BOOK`.

Binary layout (all little-endian):

The watermark also records whether the file has been through an exchange: it stays `0`
until the first exchange that goes through, which sets it to `1` when no upload moved it
further. `1` is 1970-01-01 00:00:01 and hides no highlight. A sync reports the key set of
a file that has been through an exchange as BookOrbit's `known` sidecar state, which
BookOrbit 3.5.0 needs to honour the deletion of every synced highlight of a book instead
of reading it as a lost copy. The mark lives in this file so that it is lost exactly
when the records are: a file started over by a new highlight is not `known` until it has
been through an exchange itself. Highlights received from the server are never uploaded
(their clippings have no word range), so the watermark only ever follows highlights made
on the device.

- `[0-3]` magic + version: ASCII `BOA1`
- `[4-7]` `watermark` (`uint32_t`, newest highlight timestamp the server has accepted; `1` after an exchange that sent nothing; `0` until the first exchange)
- Repeated variable-length records:
  - `[0-3]` `timestamp` (`uint32_t`, `Clipping::timestamp`, seconds since boot; part of the join key)
  - `[4-7]` `identityEpoch` (`uint32_t`, the datetime the server keys on, real UTC epoch seconds)
  - `[8-9]` `spineIndex` (`uint16_t`)
  - `[10-11]` `paragraphIndex` (`uint16_t`)
  - `[12-13]` `pos0Length` (`uint16_t`, 1-512)
  - `[14-15]` `pos1Length` (`uint16_t`, 1-512)
  - `[16…]` `pos0` then `pos1` (that many bytes each, KOReader xpointers, not null-terminated)

## `bookorbit_bookmarks.bin`

### Version 2

Version 2 has the layout of version 1 and only changes the magic. Builds writing version 1
placed every bookmark received from the server at its chapter's start, where each replaced the
bookmarks already there (issue #120): a version 1 file that has been through an exchange may
describe a copy that acknowledged bookmarks to the server and lost them since. Its next sync
asks the server for every bookmark of the book again (`sidecarState: "new"`, with an incomplete
key set) instead of reporting a key set that would delete them there, then moves the file to
version 2. A version 1 file never exchanged, or synced with a server that predates
`sidecarState`, moves on without that. Every other write keeps the version the file had, so a
position minted in the reader cannot cancel the recovery. Builds that only know version 1
discard a version 2 file as unreadable.

`bookorbit_bookmarks.bin` lives beside `bookorbit_annotations.bin` in the book's
content-keyed state directory (`/.crosspoint/book_<contentHash>/`) and holds what BookOrbit
needs to identify each bookmark: the KOReader xpointer the server keys on
(`md5(datetime | pos)`), plus the upload watermark. Positions are minted when the
bookmark is created, from the page's first visible codepoint (the layout-independent
coordinate the section cache stores per page), and never recomputed.

Records join back to their `Bookmark` by `timestamp` plus `spineIndex`; `timestamp` is a
real UTC epoch, stamped by `BookmarkStore::addBookmark` from WallClock (bookmarks from
older builds carry 0 and gain a timestamp through the reader's backfill). A bookmark received
from the server takes the latest second that no bookmark or record of the book holds, counting
back from now, so bookmarks received in one sync keep a record each. `identityEpoch`
is the datetime the server keys on: equal to `timestamp` for a bookmark made on the
device, and the identity this device MINTED at apply time for one received from the
server -- bookmarks invert the annotation convention, the device owns the identity and
reports it in the exchange acknowledgment.

Binary layout (all little-endian):

The watermark marks a file that has been through an exchange the same way as in
`bookorbit_annotations.bin`.

- `[0-3]` magic + version: ASCII `BOB2` (`BOB1` for version 1)
- `[4-7]` `watermark` (`uint32_t`, newest identityEpoch the server has accepted; `1` after an exchange that sent nothing; `0` until the first exchange)
- Repeated variable-length records:
  - `[0-3]` `timestamp` (`uint32_t`, the bookmark's creation epoch; part of the join key)
  - `[4-7]` `identityEpoch` (`uint32_t`)
  - `[8-9]` `spineIndex` (`uint16_t`)
  - `[10-11]` `posLength` (`uint16_t`, 1-512)
  - `[12…]` `pos` (`posLength` bytes, KOReader xpointer, not null-terminated)

## `bookorbit_kept.bin` (version 1)

The BookOrbit position of a catalog download that was read on another device and
never opened on this one, in the book's content-keyed state directory
(`/.crosspoint/book_<contentHash>/`). A sync with Books to Sync set to All Books
writes it, from the server's Continue Reading listing, rather than opening the
book, which would mean building its cache. The book's first opening reads it,
saves it as the book's position, records it in `bookorbit_sync.bin` and deletes
it; one that cannot be read or placed in the book is deleted as well. Written
with the crash-safe pattern and trailing CRC32 of the [sync files](#sync-files).

| Field | Type | Notes |
| --- | --- | --- |
| version | `uint8` | `1` |
| timestamp | `int64` | the server's progress timestamp, UTC epoch seconds |
| percentage | `float` | the server's progress, 0 to 1 |
| device | `uint16` length + bytes | the device that sent it, at most 64 bytes |
| xpath | `uint16` length + bytes | the server's KOReader position, at most 1024 bytes |
| crc | `uint32` | |

A later sync rewrites it only when the server's position is newer.

## `bookorbit_stats.bin`

### Version 1

`bookorbit_stats.bin` is a queue of per-page reading events in a book's
content-keyed state directory (`/.crosspoint/book_<contentHash>/`), waiting to
be uploaded to a BookOrbit server's page-stats endpoint
(the server clusters raw page events into the reading sessions that power its
time/streak/pace stats). The reader buffers one record per qualifying forward
page read in RAM and appends them as a single batch when the session ends;
BookOrbitSyncEngine uploads and deletes the file on the next successful
BookOrbit sync of that book. The queue is capped at 2000 records; on overflow
the oldest records are dropped.

Each record carries the WallClock power era its timestamp was taken in, plus a
flag marking the timestamp approximate (taken from the system clock rather than a
battery-backed RTC), so it can be corrected to real time at upload — see
`wallclock.bin`. A queue whose header does not match is discarded on read and
replaced on append.

Binary layout (all little-endian):

- `[0-3]` magic + version: ASCII `BOQ1`
- Repeated 16-byte records:
  - `[0-3]` `startTime` (`uint32_t`, page-read start as UTC epoch seconds, possibly approximate)
  - `[4-7]` `durationSeconds` (`uint32_t`, dwell seconds on the page)
  - `[8-9]` `page` (`uint16_t`, overall book position in basis points 0-10000)
  - `[10-11]` `totalPages` (`uint16_t`, the position denominator, `10000`)
  - `[12-13]` `era` (`uint16_t`, truncated WallClock power era the timestamp was taken in)
  - `[14]` `flags` (`uint8_t`, bit0 = clock was approximate / not NTP-confirmed)
  - `[15]` reserved

## `bookorbit_sync.bin`

`bookorbit_sync.bin` is BookOrbit Smart sync's memory of a book, in the book's
content-keyed state directory (`/.crosspoint/book_<contentHash>/`): what this device saw
at the end of its last successful sync of the book. Every sync that settles the progress
rewrites it (an upload, an applied server position, or both sides found at the same
place), whichever Sync Behavior is selected. A sync that leaves the choice to the user,
or that the sleep sync leaves for a manual sync, does not touch it.

The file carries no version field: the two layouts share their magic and differ by
length, the second being the first with a position appended. A release that only knows
the first layout reads its 12 bytes of a longer file and ignores the rest.

### Version 2

Adds the position the sync left both sides at, in local pages. It is what tells a server
position that only changed its date (BookOrbit's web reader saves the position a book
opens at) from one that moved: the next sync counts the server as not having moved when
its position, mapped into local pages, is in this spine item at or before this page, one
page of tolerance included.
`pageNumber` is a fraction of `pageCount`, so it still means the same place after the
chapter is laid out again with another page count.

Binary layout (all little-endian), 18 bytes:

- `[0-3]` magic (`uint32_t`, `0x424F5359`, ASCII `YSOB` on disk)
- `[4-11]` `timestamp` (`int64_t`, the server's progress timestamp in UTC epoch seconds:
  the one it reported for an applied or matching position, the one this device sent
  with an upload)
- `[12-13]` `spineIndex` (`uint16_t`)
- `[14-15]` `pageNumber` (`uint16_t`, zero-based page in that spine item)
- `[16-17]` `pageCount` (`uint16_t`, page count of that spine item when the position was
  recorded; `0` means no position, and the file reads as version 1)

### Version 1

Written up to v1.6.1+bookorbit.1: the first 12 bytes of version 2, the date alone. Still
read; until the book's next settled sync rewrites it, the server counts as having moved
whenever its timestamp is newer.

A file shorter than 12 bytes, with another magic or with a timestamp of 0 or less, is no
history at all: Smart sync then asks, and the sleep sync leaves the progress alone.

## `orphaned_clippings.bin`

### Version 1

`orphaned_clippings.bin` lives in the book's content-keyed state directory
(`/.crosspoint/book_<contentHash>/`) and lists the highlights a replacement of the book's
file orphaned (see `replaced_chapters.bin` below for how they are chosen). Orphaned
highlights stay in the clipping file and in the highlight list, but are never drawn in the
book, jumped to, given a position or synced.

The list is kept out of the clipping file on purpose: a new clipping version would make older
firmware read every rewritten clipping file as corrupt. The file only appears after such a
replacement; earlier marks are kept when a later one adds more. An entry whose highlight was
deleted is left in place and matches nothing.

Binary layout (all little-endian):

- `[0-3]` magic + version: ASCII `OCL1`
- `[4-5]` `count` (`uint16_t`, at most 256)
- Repeated `count` times, 8 bytes each: the clipping's identity, as
  `bookorbit_annotations.bin` joins on it
  - `[0-3]` `timestamp` (`uint32_t`, `Clipping::timestamp`)
  - `[4-5]` `spineIndex` (`uint16_t`)
  - `[6-7]` `paragraphIndex` (`uint16_t`)

A file whose magic or length does not match is ignored: no highlight is orphaned.

## `replaced_chapters.bin`

### Version 1

Written in the new copy's state directory (`/.crosspoint/book_<contentHash>/`) when a BookOrbit
catalog download replaced a book's file by a different copy, and removed once the reader has
compared it with the new copy (`src/util/BookUpdateMigration.cpp`). Only a book with highlights
gets one.

The download keeps the replaced file at `<book>.epub.old` (`DownloadOptions::keepReplaced`).
`BookUpdateMigration::begin` then moves the clipping file, the bookmark file and
`book_<contentHash>/` from the old copy's content hash to the new one's, writes this list of the
old copy's chapters, rewinds the upload watermarks of `bookorbit_annotations.bin` and
`bookorbit_bookmarks.bin` to 1 (every record goes up again), clears the render cache and removes
`<book>.epub.old`, last. A reset before that leaves `<book>.epub.old`, and the next open of the
book or the next download to its path runs it again. Right after the download the old spine is
read from the render cache, still the old copy's; when resuming it is read from the old file.

When the reader next opens the book, each spine slot of the old copy is compared with the same
slot of the new one: a slot whose ZIP entry has the same path and the same CRC-32 in both is
unchanged, and a highlight in any other slot is listed in `orphaned_clippings.bin`. An empty
list (the old copy could not be read) orphans every highlight.

Binary layout (all little-endian):

- `[0-3]` magic + version: ASCII `RCH1`
- `[4-5]` `count` (`uint16_t`): spine slots of the old copy
- Repeated `count` times, 15 bytes each:
  - `[0-7]` `pathHash` (`uint64_t`, FNV-1a 64 of the normalised ZIP entry path)
  - `[8-11]` `crc32` (`uint32_t`, from the ZIP central directory)
  - `[12-13]` `pathLength` (`uint16_t`)
  - `[14]` `found` (`uint8_t`, 0 when the entry was missing from the ZIP)

A file whose magic or length does not match reads as an empty list.

## `/.crosspoint/bookorbit_downloads.bin`

### Version 2

Remembers where BookOrbit catalog downloads landed on the SD card, keyed by the
server's book id, so the catalog can mark a book as already on the device even
when the download folder setting has since changed or the file was renamed
through a supported flow. It is also what the catalog's offline "On device"
category lists, which is how a download stays reachable however deeply the
server's file naming template filed it, without walking the card. It is a
best-effort convenience cache: entries are verified on lookup (the file must
still exist with its recorded size) and dropped when stale, and a missing or
discarded index costs the marker and the listing entry, leaving the filename
heuristic and a flat directory scan as fallbacks.

Nothing of the index stays in RAM. Each call reads the fixed-size records in one
pass, a few at a time, and reads a path back at its recorded offset only for a
record that matches; the stored path hash lets a path match skip the SD read
for every other entry. A catalog page, Home's shelves and each batch of the
card scan are asked about in one pass for all their books. Capped at 2048
entries on every device, oldest evicted first: the cap bounds the length of a
pass (45 KB of records) and of the "On device" listing, which opens every
recorded book. A file holding more records than the cap is read from its
newest ones, and the next rewrite drops the rest.

Book ids are only meaningful on the server that issued them, so the header
records a CRC32 of the configured server URL; the whole file is discarded when
it no longer matches, as it is when the magic is unreadable. The file is
rewritten through `bookorbit_downloads.tmp` and a `bookorbit_downloads.bak`
backup, so an interrupted write leaves the previous version in place.

Binary layout (all little-endian):

- `[0-3]` magic + version: ASCII `BOD2`
- `[4-7]` `serverCrc` (`uint32_t`, CRC32 of the configured BookOrbit server URL)
- `[8-11]` `count` (`uint32_t`, number of records)
- `count` fixed-size records of 22 bytes, oldest first:
  - `[0-7]` `bookId` (`int64_t`, the server's book id)
  - `[8-11]` `fileSize` (`uint32_t`, size of the downloaded file, for the replacement check)
  - `[12-15]` `pathHash` (`uint32_t`, 32-bit FNV-1a of the path bytes)
  - `[16-19]` `pathOffset` (`uint32_t`, absolute file offset of the path)
  - `[20-21]` `pathLength` (`uint16_t`, 1-256)
- Path area: each record's `path` (`pathLength` bytes, absolute SD path, not
  null-terminated), back to back in record order.

### Version 1

Variable-length records with the path inline, capped at 128 entries. Migrated
to version 2 the first time the index is loaded.

- `[0-3]` magic + version: ASCII `BOD1`
- `[4-7]` `serverCrc` (`uint32_t`, CRC32 of the configured BookOrbit server URL)
- Repeated variable-length records:
  - `[0-7]` `bookId` (`int64_t`, the server's book id)
  - `[8-11]` `fileSize` (`uint32_t`, size of the downloaded file, for the replacement check)
  - `[12-13]` `pathLength` (`uint16_t`, 1-256)
  - `[14…]` `path` (`pathLength` bytes, absolute SD path, not null-terminated)

## `/.crosspoint/bookorbit_recognition.bin`

### Version 1

What the BookOrbit theme's syncs keep between two passes of the device scan, which
recognises books copied to the card (see `src/BookOrbitDeviceScan.h`): the last Library
arrival handled, the server's library token, and the EPUBs the server did not recognise.
Books it recognises are not listed here: they join `bookorbit_downloads.bin`.

`watermark` is a `firstSeen` value of the Library index (`library.idx`): every book that
arrived before it has been handled, so a pass only looks at the books with a `firstSeen` at
or above it, and none at all while it equals the index's `nextFirstSeen`. Renames keep a
book's `firstSeen`. An index that starts over (a `nextFirstSeen` below the watermark) resets
it to 0.

The unrecognised files are asked about again, by bare hash so that the server does not list
them for review a second time, when the token the server sends with its answers
(`libraryVersion`) differs from the one recorded: a book was added or a hash linked by hand.
A sync with nothing new asks about the first few of them only, to learn the token. A file
that changed or went away is forgotten when it is asked about again. At most 1024 files
without PSRAM, 8192 with it. The file is discarded when the configured server changes, and
rewritten through `bookorbit_recognition.tmp`.

Binary layout (all little-endian, packed):

- `[0-3]` magic + version: ASCII `BOR1`
- `[4-7]` `serverCrc` (`uint32_t`, CRC32 of the configured BookOrbit server URL)
- `[8-9]` `watermark` (`uint16_t`)
- `[10-11]` reserved
- `[12-43]` `libraryVersion` (32 ASCII hex characters, the server's token; zeros until known)
- `[44-47]` `count` (`uint32_t`)
- `count` records:
  - `[0-31]` `hash` (KOReader partial MD5, 32 lowercase hex characters)
  - `[32-35]` `fileSize` (`uint32_t`)
  - `[36-39]` `pathHash` (`uint32_t`, 32-bit FNV-1a of the path, as in `bookorbit_downloads.bin`)
  - `[40-41]` `pathLength` (`uint16_t`, 1-256)
  - `[42]` `titleLength`, `[43]` `authorLength` (`uint8_t`, always 0 here)
  - then `path` (`pathLength` bytes, absolute SD path, not null-terminated)

## `/.crosspoint/bookorbit_scan.bin`

### Version 2

Temporary: the books one pass of the device scan found, from its offline half (before
Wi-Fi) to its online half, and removed by the latter. A header of 12 bytes (ASCII `BOS2`,
the `uint16_t` watermark the state takes once every record has been handled, 2 reserved
bytes, a `uint32_t` count) then `count` records laid out as in `bookorbit_recognition.bin`,
with the Library's title and author after the path (`titleLength` and `authorLength` bytes,
each cut to 255 bytes on a UTF-8 character boundary). Those label the book in the server's
"KOReader Books to Review" when it does not recognise it.

## `/.crosspoint/daily_minutes.bin`

### Version 1

Reading time per calendar day for the BookOrbit Home theme. Written whichever theme is
active, so the theme has a history from the moment it is chosen. Kept out of
`global_stats.bin` because that file is also the nearby stats sync's payload, and its
history and time buckets are only recorded on boards with a clock chip: this file also
runs on the system clock that a board without one sets over Wi-Fi. Entries are updated in
place. A file of another size or with another magic is replaced.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | Magic, `BODM` |
| 4 | 1 | Version |
| 5 | 3 | Reserved |
| 8 | 4 | `lastDay`: the newest day written, as days since 2000-01-01 |
| 12 | 16 | `uint32_t` seconds read in each time of day: morning, afternoon, evening, night |
| 28 | 742 | 371 `uint16_t` slots, indexed by `dayIndex % 371`, counting tens of seconds |
| 770 | 742 | 371 `uint16_t` pending slots, indexed the same way: the part of each day the BookOrbit Home snapshot does not hold yet |

Recording reading adds it to both slots of its days. Each new BookOrbit Home snapshot
clears the pending slots, then puts back what still waits in the books'
`bookorbit_stats.bin` upload queues, summed per local day; Home shows the server's
minutes plus the pending ones. Moving `lastDay` forward clears both slots of the days it
uncovers. All values are little-endian.

## `/.crosspoint/bookorbit_home.bin`

### Version 4

What the BookOrbit Home shows from the server, so that opening Home never touches the
network. A sync writes it to `bookorbit_home.tmp` and renames it into place. A file with
another magic, version or struct size is ignored until the next sync replaces it.

Version 2 adds `continueTotal` after `collections`: the total of the catalog's Continue
Reading listing (EPUBs being read), which Home's "All (N)" shows, or -1 when no sync has
counted it. A version 1 file is ignored, so Home shows no server data until the next sync.

Version 3 replaces the Library page's `discover` and `recent` lists, and their two counts
after `continueCount`, with `shelves`: two `BookOrbitHomeShelf` at the end of the struct,
top then bottom. Each starts with the `BookOrbitHomeShelfSource` it was fetched for (kind,
then the collection's or SmartScope's id and name, see `bookorbit_home_shelves.bin`), then
its book count and four books. A version 2 file is ignored, so Home shows no server data
until the next sync.

Version 4 holds six shelves, the different ones the pages list together in the order a
sync met them (`BookOrbitHomeCovers::forSync()`), and adds `shelfCount` after
`continueCount`: the shelves in use, from the first. A Shelf slot finds its shelf by
source, kind and id, so a shelf chosen in Customize since the last sync shows only its
title until the next one. A version 3 file is ignored, so Home shows no server data until
the next sync.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | Magic, `0x484F4242` |
| 4 | 2 | Version |
| 6 | 2 | `sizeof(BookOrbitHomeSnapshot)` |
| 8 | struct | `BookOrbitHomeSnapshot` (`src/BookOrbitHomeStore.h`), as laid out in memory: both MCU families are 32-bit little-endian with the same alignment |
| after | 2 each | `yearDayCount` `uint16_t` minutes per day, the first being `yearFirstDay` |

Covers live in `/.crosspoint/bookorbit_home/`: `<id>_<version>.jpg` is the cover a sync
fetched, and `<id>_<version>_<w>x<h>.bmp` is what Home draws, one file per size its pages
draw that cover at. The JPEG stays after decoding, so a page that draws the cover at a new
size decodes it on the next Home visit, without a sync. `<version>` hashes the server's
`updatedAt`, so a changed cover gets new files. A sync removes files nothing shows once
the folder holds more than 96.

## `/.crosspoint/bookorbit_home_shelves.bin`

### Version 1

The collections and SmartScopes the BookOrbit Home's shelves can be set to, as BookOrbit
Sync > Home > Refresh lists last fetched them (`BookOrbitHomeStore::refreshShelfOptions()`).
Customize picks from this file without the network. A refresh writes it to
`bookorbit_home_shelves.tmp`, the entries as each page arrives and the count at the end,
then renames it into place, so a failed refresh keeps the previous list.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | Magic, `0x53424248` |
| 4 | 2 | Version |
| 6 | 2 | Entry count, at most 64: collections first, then SmartScopes |
| 8 | 67 each | `BookOrbitHomeShelfSource` (`lib/BookOrbitSync/BookOrbitHomeShelfSource.h`): `uint8_t` kind (3 collection, 4 SmartScope), `char[20]` id, `char[46]` name, NUL-terminated |

`bookorbit.json` keeps the Library page's own top and bottom shelves, the ones it lists
until it is customised, as two strings, `homeShelfTop` and `homeShelfBottom`, each
`kind:id:name`: `kind` is 0 Discover, 1 Recently Added, 2 Want to Read, 3 collection or 4
SmartScope, and only a collection or SmartScope has an id and a name
(`3:12:Science fiction`, `2::`). The name runs to the end of the string, so it may hold
colons. A missing or unreadable value falls back to Discover over Recently Added. The
settings chose them before each slot had its own source; no screen changes them now.

## `/.crosspoint/bookorbit_home_pages.bin`

### Version 4

The BookOrbit Home's pages (`src/BookOrbitHomePagesStore.h`): one to five, Home first,
each one of the layouts of its grid of 4 columns by 6 rows with a widget in each of the
layout's slots, with its source for a shelf, and up to five layouts drawn on the device.
Without the file Home has its three default pages, Home, Library and Statistics, each
showing its template's screen. A write goes to `bookorbit_home_pages.tmp`, then is
renamed into place.

A file with another magic, version, payload size or a page count outside 1 to 5 is
ignored. A page naming a layout, widget or kind of shelf this firmware does not know is
its template's again, and a template it does not know is an empty page's, so a page saved
by a newer release never draws half a page. A custom layout whose tiles break the rules
below is freed, which sends the pages it laid out back to their templates.

Version 4 names the custom layouts. Version 3 let pages be added, named and deleted,
and added the custom layouts, without names; version 2 had three fixed pages, which
could be hidden; version 1 had a top and a bottom shelf widget, which followed the
BookOrbit settings. Any of them is ignored, so Home starts again from its default
pages.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | Magic, `0x50484242` |
| 4 | 2 | Version |
| 6 | 2 | Payload size, 1143 |
| 8 | 1 | Page count, 1 to 5 |
| 9 | 59 each | Five pages, Home first; those past the count are ignored |
| 304 | 67 each | Six `BookOrbitHomeShelfSource`, as in `bookorbit_home_shelves.bin` with kinds 0 to 4; an entry no saved Shelf slot names is free |
| 706 | 89 each | Five custom layouts |

Each page:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `BookOrbitHomePages::Template`: 0 Home (the first page's, and only its), 1 Library, 2 Statistics, 3 an empty page. A page that is not customised shows its template's screen; Reset returns to it. A Library page shows once there is a snapshot, a Statistics page while reading stats are tracked |
| 1 | 1 | Flags: bit 0 the page is customised (otherwise the layout, widgets and shelves are ignored) |
| 2 | 1 | `BookOrbitHomePages::Layout`: 0 to 10 a built-in layout, 128 to 132 a custom one |
| 3 | 16 | `BookOrbitHomePages::Widget` per slot, in the layout's reading order; 0 is an empty slot, and slots past the layout's count are 0 |
| 19 | 16 | Per Shelf slot, its source: 0 to 5 one of the six shelves, 6 and 7 the Library page's top and bottom shelves from `bookorbit.json`; 0 for another widget |
| 35 | 24 | Name, UTF-8, zero-terminated; empty for the template's own (Library, Statistics, or "Page" and its number), so it follows the language. Home's is always empty |

Each custom layout:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | Tile count, up to 16; 0 for a free layout |
| 1 | 4 each | Sixteen tiles of column, row, columns and rows; those past the count are 0 |
| 65 | 24 | Name, UTF-8, zero-terminated; empty for "Custom" and its number, so it follows the language, and for a free layout |

A tile is 1×1, 2×1, 4×1, 2×2 or 4×2 cells, starting on any column it fits from; tiles
do not overlap and come in reading order, top to bottom, then left to right. Cells no
tile covers stay empty.

The enums are saved by number and only ever grow at the end. The pages list at most six
different shelves together, which is what a sync fetches. Pages and layouts are named
apart: the web portal refuses a name another page or layout shows, and the reader numbers
a page's name that another page has ("Library 2").

## `/.crosspoint/wallclock.bin`

### Version 1

WallClock's persisted state for devices without a battery-backed RTC: the
clock-timeline counter ("era"), the last known-good time checkpoint used to
restore an approximate system clock after the clock is lost, and a ring of
NTP-measured corrections that let queued timestamps (see
`bookorbit_stats.bin`) be resolved to real time retroactively.

Eras are keyed to clock continuity — a boot with a plausible system time
continues the previous era — because RTC memory does not reliably survive deep
sleep on this hardware. A clock loss therefore always opens a new era, which is
what lets a correction tell drift apart from powered-off time.

Each correction carries its sync anchor pair, which makes it a drift ramp rather
than a flat offset: `delta` is the error measured at `syncDeviceEpoch`, and
`windowStartEpoch` is the real time of the previous sync in the same era — an
instant where the error was zero by construction, since that sync set the clock.
Timestamps between the two are interpolated. `windowStartEpoch` is 0 when the era
opened on a clock loss, because the error then starts at the unknown powered-off
duration and `delta` applies as a flat shift instead.

Only eras where NTP actually ran appear in the ring; it replaces its lowest-era
entry when full, so timestamps survive several clock losses between syncs.

Binary layout (all little-endian):

- `[0-3]` magic + version: ASCII `WCK1`
- `[4-7]` `era` (`uint32_t`, incremented once per clock-loss boot)
- `[8-11]` `checkpointEpoch` (`uint32_t`, UTC epoch of the last trusted checkpoint)

Then `ERA_HISTORY` (6) correction records of 24 bytes each:

- `[0-3]` `era` (`uint32_t`)
- `[4]` `used` (`uint8_t`, 1 when the slot holds a valid record)
- `[5-7]` reserved
- `[8-15]` `delta` (`int64_t`, seconds of clock error at `syncDeviceEpoch`)
- `[16-19]` `windowStartEpoch` (`uint32_t`, real time of the previous same-era
  sync, or 0 for a flat correction)
- `[20-23]` `syncDeviceEpoch` (`uint32_t`, the clock reading just before the
  sync that measured `delta`)

## EPUB decoded-image revision 2 (2.0.0)

Generated covers and thumbnails end in `_v2.bmp` (adaptive thumbnails use
`_fit_v2.bmp`); inline pixel caches end in `_v2.pxc`. This changes the cache
identity after the progressive JPEG decoder correction, so distorted pixels
from older firmware are not reused. Old thumbnail paths have no fallback.
Recent-book artwork references normalize to the current thumbnail pattern
on load, including legacy binary stores. Carousel's existing artwork key
includes those paths and thumbnail availability, invalidating old snapshots.
Images regenerate as needed; this does not change book paths, bookmarks,
clippings, progress or statistics. The PXC byte layout itself is unchanged.

Cover Grid uses separate `_grid_v1.bmp` thumbnails at the exact size of each
cover slot. The converter resizes before dithering. Older Home thumbnails
remain available to their original themes; Cover Grid regenerates as needed.

## SD bitmap content-size identity

SD `.cpfont` families with optional EPUB sizes include content-layout revision `1`
in their combined reader font identity. Secondary-size ligatures remain resident
through cache cleanup, so measurement and drawing use the same glyph substitutions.
The new identity rebuilds existing full and partial layouts for these families;
body-only and built-in font identities stay unchanged. No binary payload changes.

On X3 and X4, larger EPUB text uses the loaded bitmap. A larger SD font no
longer participates in the reader font identity, so cached layouts that used
one rebuild automatically.

## Inline EPUB image pixel cache (`.pxc`)

Inline images use separate target-sized Gray (`_gray_v4.pxc`) and monochrome
(`_mono_v1.pxc`) cache identities. Both use the existing 2-bit packed rows;
monochrome stores only black (0) and white (3), including in Night Mode. Older
pixel-cache names are ignored and can be regenerated without invalidating
chapter layout or reading progress. Optimizer sidecars are only usable for Gray
and at their exact dimensions; mismatches fall back to the source EPUB image.

## Prepared EPUB layout

Charging preparation writes `layout/prepared.bin` inside the book cache after all
chapters are complete. Version 1 is a 48-byte little-endian record with the EPUB
size and layout directory fingerprint as 64-bit values. The remaining fields are
32-bit values in this order. EPUB modification time in packed FAT format, receipt
version, section cache version, render settings signature, word layout identity,
spine count, publisher font mask, and publisher font signature.

The sibling file `charging-source-v1` in the book cache contains the 64-bit little-endian FNV-1a hash of the ZIP central directory, including each member’s CRC. A changed or missing fingerprint rebuilds derived files while preserving reading data. This also applies when a partial book has no receipt.

Replacing or deleting a section through the firmware invalidates the record.
A missing or mismatched record falls back to individual chapter cache checks.

## `section.bin`

### Version 135 (current development)

Inline ornaments respect their container width, paragraph indent and neighboring text.
Left floats use standalone image placement. PageImage uses bit 0 of its flags byte
for inline placement and bits 1–6 for its page link ID (zero for an unlinked
image). Complete sections use version 135 and suspended sections use `0xA1`.
Version 134 was used for suspended sections during ornament testing.

### Version 133

Publisher lowercase fixes rebuild complete sections at version 133 and
suspended sections at `0xA0`. Versions 130–132 are reserved for the old
suspended formats `0x82`–`0x84`. The page payload is unchanged.

### Version 129

Closing punctuation stays attached to an explicit hyphen or em dash, including
across inline formatting and in Focus Reading. Complete sections use version
129 and suspended sections use `0x84` so cached pages rebuild automatically.
The binary layout is unchanged.

### Version 128

EPUB layout accounts for positive kerning within words using SD-card fonts.
Complete sections use version 128 and suspended sections use `0x83` so
previously laid-out pages rebuild automatically. The binary payload is unchanged.

### Version 126

EPUB images with both CSS dimensions set now fit inside that box without
distorting their proportions. Complete sections use version 126 and suspended
sections use `0xEF` so previously laid-out pages rebuild automatically. The
binary payload is unchanged.

### Version 125

Inline publisher page markers no longer introduce a space inside a word.
Complete sections use version 125 and suspended sections use `0xEE` so
previously laid-out pages rebuild automatically. The binary payload is unchanged.

The stored word-layout identity also rebuilds older non-Light layouts on
bitmap-only devices and older publisher-styled, non-Light layouts on
scalable-font devices. The v2.0.0 release uses the same identity update with
its section version. The header and page payloads keep the same format.

### Version 124

Simple EPUB tables can measure widths for up to eight logical columns before
layout when they contain enough numeric values. Numeric cells after a spanning
row label receive enough width for their measured text when the viewport allows
it. Complex and nonnumeric wide tables keep the existing fallback layout.
Complete sections use version 124 and suspended sections use `0xED`; existing
pages rebuild automatically.

### Version 123

CrossInk Default preserves merged cells in EPUB tables during full and
incremental indexing. On C3 devices with an SD-card font, a dense table may
start a new page between rows to limit the number of text lines held in RAM.
Both indexing modes use the same page breaks. Previously indexed chapters
rebuild on open using the book's selected rendering mode. Complete sections
use version 123 and suspended sections use `0xEC`. Both use the existing
table-cell payload.

### Version 122

C3 uses compact-first table pagination. Complete sections use version 122 and
partials use `0xEB` so existing pages rebuild using the new layout policy. The
binary format and reading progress are unchanged.

The existing 32-bit hyphenation identity also includes the Focus Reading
layout identity when enabled. Older Focus Reading layouts rebuild on open, including
suspended partial layouts. Layouts with Focus Reading disabled keep their
existing identity.

### Version 121

Compact tables can carry optional content-proportional column geometry. A
table cell's two-byte geometry packs its colspan into bits 0–3, header flag
into bit 4 and its right edge relative to the table in pixels into bits 5–15.
A zero edge retains the default grid geometry. This replaces the former separate
header/span bytes without increasing the serialized cell size. Complete layouts
use version 121 and partial layouts use `0xEA`; reading progress is unchanged.

### Version 120

Native EPUB `<pre>` blocks preserve the book's spaces and hard line breaks.
Complete sections use version 120 and suspended sections use `0xE9`; the
page and reading-progress payloads are unchanged.

Complete and suspended sections can carry an optional 28-byte `SHR1` trailer
after the visible/reference text lookup tables and any partial-build watermark.
It records whether an equipped SD font fell back while shaping, up to two
face/script identities, and the relevant heap/flash retry conditions. A missing
or torn stamp does not invalidate the cached pages. A corrected layout is only
promoted from a temporary file after the failed face/script combinations shape
successfully. Earlier layouts are only retried automatically when the requested
cached page contains raw Indic text that the selected SD font can now shape.

### Version 119

Complete sections use version 119 and partial sections use `0xE8`. Block-styled spans can affect pagination. In the optional per-word font-size byte, bits 0–5 store the point size, bit 6 marks a black background on the preceding space, and bit 7 hides the glyphs while retaining their layout width.

### Version 118 (2.0.0 release)

The release branch uses version 118 and partial version `0xE7` for the same span layout and paint changes. Version 119 also includes the display forms introduced on development in version 117.

### Version 117

EPUB layout stores each shaped word beside its logical UTF-8 text in the existing line arena. The source-range flags byte uses bit 0 for source ranges and bit 1 for display forms. In a line with display forms, each word slot holds the NUL-terminated logical text and optionally a second NUL-terminated display string. Word offsets delimit each slot. Selection and search continue to use the logical text. Complete sections use version 117 and suspended sections use `0xE6`.

### Version 116

Blockquotes receive a default horizontal inset where publisher margins are absent or ignored. Complete and suspended sections rebuild so existing books use the new layout. Complete sections use version 116 and suspended sections use `0xE5`. The binary layout matches version 115.

### Version 115

Ruled prose centers the regular ascender-to-baseline band between rules. The binary layout matches version 114. Complete sections use version 115 and suspended sections use `0xE4`.

### Version 114

Ruled prose sits one pixel lower. Capital-only rows center their visible ink. A row can grow one pixel to retain clearance. The binary layout matches version 113. Complete sections use version 114 and suspended sections use `0xE3`.

### Version 113

Ruled prose uses a common font baseline. The binary layout matches version 112. Complete sections use version 113 and suspended sections use `0xE2`.

### Version 112

Each text block stores a signed 16-bit text offset after its row height so selections and rules share the centered layout. A boolean after Guide Dots records whether the page layout reserves space for ruled lines.
Changing between Off and a shade rebuilds the section. All three shades share one layout.
Complete sections use version 112 and suspended sections use `0xE1`.

### Version 111

Smaller publisher body-font declarations no longer shrink prose below the
reader-selected size. Complete section caches use `111`; suspended partial
caches use `0xE0`. Both previous layouts rebuild automatically, without deleting
reading progress or requiring a manual cache reset. CSS rule-cache data is unchanged.

### Version 110

Image-backed `<hr>` elements retain a visible fallback line when publisher CSS
hides their borders. Complete section caches use byte `110`; suspended partial
caches use `0xDF`. Earlier layouts rebuild automatically. CSS rule cache revision
`22` adds one background-image-presence byte after `initialLetter` and defined
bit 30, making the style payload 97 bytes. Image URLs and pixels are not cached;
the existing centered rule is used instead of decoding CSS background images.

### Version 109

Complete caches use `109` and suspended partial caches use `0xDE`. Both rebuild
automatically to restore drop caps marked only by an oversized opening span,
including initials inside nested bold or font-family spans. The binary payload
and saved reading progress are unchanged.

### Version 108

Complete caches use `108` and suspended partial caches use `0xDD`. Both rebuild
automatically because runtime TrueType/OpenType advances no longer round up
before the final pixel snap, which can change line breaks and word positions.
The scalable-font adapter revision advances to `10` so built-in and SD outline
font identities also reflect the changed metrics. Kerning, bitmap fonts and
`.cpfont` metrics are unchanged. The binary payload, book metadata and saved
reading progress are preserved.

### Version 107

Complete caches use `107` and suspended partial caches use `0xDC`. Both rebuild
to apply publisher spacing and subtitle alignment in chapter heading groups.
The binary payload is unchanged.

### Version 106

The post-RC development cache revisions are retained when merging the release
branch, so the first 2.0.0 RC's `84` / `0xC5` caches cannot bypass the newer
layout fixes below. CSS rules use the release-normalized revision `21`.

Complete caches use `106`; suspended partial caches use `0xDB`. Each TextBlock
header adds `u8 sourceRangesPresent` after `wordSizesPresent`, before
`characterSpacing`. When present, the existing arena starts with one pair of
`u32 sourceStart, sourceEnd` per word, before its 16-bit arrays. Equal endpoints
represent synthetic text; both `UINT32_MAX` represent unavailable coordinates.
Old complete and partial caches rebuild automatically to supply stable clipping
anchors; saved clippings live separately and are retained.

### Version 105

Complete caches use `105`; suspended partial caches use `0xDA`. CSS rules now
remain active below 48 KiB free heap. Both cache types rebuild automatically
so layouts previously cached without styles are corrected. The binary payload
is unchanged and reading progress is preserved.

### Version 104

Complete caches use `104`; suspended partial caches use `0xD9`. Chapter-wrapper
closing spacing now stays above the first body paragraph instead of leaking
below it. Both cache types rebuild automatically; the binary payload is
unchanged and reading progress is preserved.

### Version 84 (2.0.0)

The release normalizes development versions 84–103 to `84` for complete
caches and `0xC5` for suspended partial caches, exactly one step after
v1.6.1's `83` / `0xC4`. CSS rules similarly advance from `20` to `21`.
Both section types and CSS rules rebuild automatically; book metadata,
saved reading positions, bookmarks and reading history are preserved.

The new layout includes external hyphenation identity, character spacing,
bitmap heading sizes, publisher decorations and fonts, fieldsets, GIF images,
ornament alignment, corrected paragraph boundaries and SD-font advances.
Hyphen/dash wrapping and words below drop caps also use the corrected layout.
Unicode spaces retain font-relative blank advances in normal and scaled text,
so cached word positions and line wraps match rendering.

After the render-mode byte, the section header adds `u8 publisherFonts`,
`u32 publisherFontSignature` (face manifest identity), `u32 publisherFontFaces`
(requested face bitmask), `u32 publisherFaceSignature` (loaded face fingerprints
and fallback results), and `u32 publisherLoadedFaces` (admitted faces).
Reopening prioritizes previously loaded faces and rejects layouts whose face
availability or fingerprints changed. Signed `characterSpacing` (-5..5)
follows `wordSpacing` in the layout identity and text blocks.

TextBlock adds `wordSizesPresent` and `initialLetterBytes` bytes before
`textBytes`. Its arena optionally stores one point-size byte per word after
the whitespace bitset, before UTF-8 text; zero uses the block font. The initial
letter prefix (0–12 bytes) remains in the first logical word for lookups and
clippings, while ordinary text rendering skips it. After the packed arena,
a boolean byte enables one `u32` CSS family hash per word before the ruby count.
A zero family keeps the reader font.

Page tags `5` and `6` represent drop caps and border boxes. Drop caps contain
x/y (`int16` each), source point size (`u8`), Q8 scale (`u16`), style (`u8`),
family hash (`u32`), UTF-8 length (`u8`, 1–12), then text. Border boxes contain
x/y (`int16`), width/height (`u16`), four width/style pairs in top/right/bottom/left
order, and a shaded byte. Styles are none/solid/double/dotted/dashed (0–4);
border widths are capped at 8 pixels.

After the visible-text offset table, sections store normalized reference-text
page offsets (`u32[pageCount]`) and total normalized text length (`u32`, zero
while partial). The partial parse-watermark trailer follows. These coordinates
support stable-page reading pace without depending on provisional page counts.

CSS revision `21` uses a 96-byte style payload, including border masks and
width/style pairs, preserved whitespace, shading, float/initial-letter flags,
and a four-byte family hash. Defined bits 24–29 mark these added properties.
After descendant rules, an eight-bit face count (maximum 32) precedes faces
with a `u32` family hash, style flags (bold/italic), `u8` path length, and UTF-8
path relative to the EPUB root. A final `u32` points to the face count.
Validation checks this tail, including empty manifests; rules and font metadata
share atomic replacement.

### Version 83

Nested paragraphs and other blocks retain inherited CSS bold and italic styles,
including explicit child overrides. The payload is unchanged from version 82,
but glyph styles and wrapping can differ. Complete files use byte `83`;
suspended partials use `0xC4`. Older full and partial caches rebuild automatically
so previously cached regular text does not hide the corrected styling. The CSS
rule cache format is unchanged.

### Version 82

Scalable-font EPUB headings and whole text blocks carry a resolved point size
and line height. Each serialized `TextBlock` appends `u8 fontSize` (0 = reader
font, otherwise 8-44 pt) and `u16 lineHeight` after `directionDefined` in its
`BlockStyle` payload. The inherited Q8 font scale is layout-only and is not
serialized. Complete section files use byte `82`; suspended partials use `0xC3`.
Older full and partial caches rebuild automatically.

CSS cache revision `20` adds a five-byte font-size length (float value plus unit)
after `imageWidth` and uses defined-property bit 23. The fixed style payload is
76 bytes. Older CSS caches rebuild automatically.

On scalable fonts, headings default to 2, 1.5, 1.17, 1, 0.83, and 0.67 times the
inherited size, rounded to whole points and bounded to 8-44 pt. Enabled book
styles can override block sizes using em, rem, %, px, pt, and size keywords.
CSS 16px/12pt maps to the user's selected body size; em/% use the parent and
rem uses the HTML root. Inline span size changes and table-cell sizing remain
uniform in this phase. Light mode and bitmap fonts retain their existing sizes.

### Version 81

Version 81 carries `text-indent` from the HTML and body root styles into
descendant paragraph blocks. Existing full section caches (byte `80`) and
suspended partial caches (`0xC1`) rebuild so inherited paragraph indentation is
reflected in saved page positions. Complete files use byte `81`; suspended
partials use marker `0xC2`. The CSS rule cache format is unchanged.

### Version 80

Version 80 places small inline images within text lines while keeping larger
images as centered blocks. Page-image records add a one-byte inline flag after
their coordinates; older full and suspended partial section caches rebuild so
existing books receive the new layout. The CSS rule cache moves to version `19`
so `display: inline` rules retain their meaning.

The v1.6.1 release candidate used version `80` and partial marker `0xC1`: development
versions `78` and `79` used the older image payload, and earlier release
preparation used partial marker `0x80`. Reusing those identifiers could accept
incompatible saved pages. Version `81` and marker `0xC2` added the root-style
indentation change; the final v1.6.1 release uses version `83` and marker `0xC4`
for the further layout changes described above. All of those older caches rebuild
automatically.

### Version 79

Version 79 keeps the version 78 serialized layout. Korean words now wrap at
spaces by default; with hyphenation enabled, they can also split at a legal
CJK boundary at a line end without a visible hyphen. Justification stretches
word spaces only. Full caches (byte `79`) and suspended partial caches
(`0xF4`) both rebuild because earlier page positions are no longer valid.

### Version 78

Version 78 changed layout for inline CSS padding. Full and suspended partial
section caches rebuild together.

### Version 77

Version 77 keeps the serialized layout unchanged. It was bumped because ordered
lists now number their items, `list-style-type: none` suppresses markers, and
`<ul>`/`<ol>` margins and padding contribute to child insets. Complete files use
byte `77`; suspended partials use the previously unused sentinel `0xF3`.
The related CSS rule cache uses version `18`; version `17` already occurs in
local branch history.

### Version 75

Version 75 keeps the serialized layout unchanged but excludes EPUB elements with
the HTML `hidden` attribute. Complete files use byte `75`; suspended partials use
`0xF4`. Both older full and partial layouts rebuild automatically.
Versions 67–74 and partial sentinel 0xF5 already occur in other local branch
history; using fresh identifiers avoids accepting those experimental caches.

### Version 66

Version 66 keeps the version 63 serialized layout unchanged. It was bumped
because internal EPUB links now preserve CSS superscript and subscript styles,
changing their cached word-style flags and page layout. Complete files use
version byte `66`, and suspended partials use sentinel byte `0xF6`.

The stable v1.5.1 release retains these identifiers from RC6. Do not normalize
published RC versions to the previous stable version plus one: v1.5.0 used
`60` / `0xF9`, and RC4 already shipped `61` / `0xF8` with older layout output.
Reusing those identifiers could accept stale RC caches as current. Version 9
per-book reader settings and their version 7/8 migrations remain
readable. Version 10 adds a field-override mask so a book can inherit unrelated
global reader settings.

### Version 62

Version 62 stores one compact source-whitespace bit per word in serialized text
blocks. Touch reader previews use it to reflow words with the selected font
without inferring spaces from device-specific pixel advances. Full and
suspended section caches rebuild together; complete files use version byte
`62`, and suspended partials use sentinel byte `0xF8`.

### Version 61

Version 61 was an earlier v1.5.1 release-candidate cache update. It stores `protectedImageUnits`
(`uint32_t` LE) after `pageCount`, so image-heavy sections estimate their
remaining non-image pages accurately. It also updates table fragments and
geometry, oversized-word wrapping, inline-image margins, and ruby continuation
layout. Full and suspended section caches rebuild together; complete files use
version byte `61`, and suspended partials use sentinel byte `0xF8`.

Chapter layouts live in `layout/<bucket>/<spine>[suffix].bin`. Extracted chapter
HTML lives in `content/<bucket>/<spine>.html`. The bucket number is the spine
index divided by 32, rounded down. Layout invalidation preserves the HTML.
Older flat `sections/` and `html/` caches rebuild on demand and are removed
when the book cache is cleared. The section header is
also the cache-busting key: if any layout-affecting setting differs from the
current reader settings, the section is discarded and rebuilt.

Version 59 adds a compact page-start visible-text-offset lookup table. The
offset is a Unicode codepoint coordinate in the spine XHTML, so reader progress
and KOReader sync can return to the same content after a font, orientation, or
indexing-method change instead of relying on a page percentage. Suspended
incremental caches store the same table for their readable prefix; a target
beyond that prefix must continue indexing before it can be resolved.

Version 57 is binary-identical to version 56. The version was bumped because
word-gap suppression now applies only to tokens glued together in the source.
Older caches could collapse explicit spaces between Hangul words, so full and
suspended partial section caches rebuild together. Version 58 recalculates
Focus Reading split-run offsets with the renderer's combined advance and
kerning rounding, so old cached page positions rebuild.

Version 56 changes `<br>` layout: a line break after text no longer reapplies
the containing block's top or bottom spacing, while an empty `<br>` block keeps
the existing scene-break gap. Full and suspended partial section caches rebuild
together. Version 55 assigns compact IDs to internal EPUB links. The ID is
stored in the existing per-word flags byte and in each page's footnote entry so
touch devices can map tapped text to the existing fragment-navigation path
without retaining another per-word data structure. Version 54 adds compact
ruby-text annotations to serialized text blocks. Only words that begin a ruby
group store annotation text; continuation words use a dedicated style bit. This
keeps books without ruby markup unchanged apart from the cache version while
avoiding an empty string allocation for every word.
Version 53 stores each image's EPUB-internal source path so section indexing can
read only its header and defer full extraction until the page is shown. Version
52 keeps Guide Dots centered when extra word spacing is enabled. Version 51
preserves continuation state for oversized CJK word fragments. Version 50
paginates chapter-heading image runs within the reader viewport so they do not
overflow into the reserved status-bar area. Version 49 stores Focus Reading
split-run offsets in visual order so RTL word prefixes render on the right.
Version 48 changed Arabic contextual shaping and text measurement, so cached
word positions from version 47 no longer match what `drawText` renders.

Version 48 makes the EPUB word-spacing level widen the natural inter-word gap
(each level adds 10 pixels), which changes laid-out word positions, so
older sections must rebuild. Version 46 added the EPUB word-spacing level to the
cache-busting header. It retains the flat `TextBlock` arena and chapter-opener
anchor behavior introduced in version 45. It includes:

- cache-busting fields for font, line compression, extra paragraph spacing,
  forced paragraph indents, paragraph alignment, viewport size, hyphenation,
  embedded CSS, image rendering mode, Focus Reading, Guide Dots, word spacing,
  and EPUB render mode
- page offset LUT
- anchor-to-page map for fragment and footnote navigation
- paragraph and list-item LUTs used by KOReader sync page refinement
- visible-text-offset LUT used to resolve page positions across reflow and sync
- optional per-word Focus Reading split metadata
- optional per-word Guide Dot x-offset metadata
- optional per-word text flags for CSS backgrounds, layout-inserted hyphens,
  and internal-link IDs
- reading-aid layout that stores Focus Reading and Guide Dots as per-word metadata instead of temporary layout words
- publisher CSS page-break handling and adjusted justification spacing baked into page layout
- table fragments
- per-page footnote entries
- per-page publisher page markers
- serialized word style bits for underline, strikethrough, superscript, and
  subscript
- flat TextBlock word storage: per-word arrays plus one shared NUL-terminated
  text blob, replacing length-prefixed word strings and parallel vectors. The
  on-disk order mirrors the in-RAM arena so the firmware reads a whole block
  payload with a single allocation and a single SD read

ImHex pattern:

```c++
import std.mem;
import std.string;
import std.core;

#define EXPECTED_VERSION 86
#define MAX_STRING_LENGTH 65535
#define FOOTNOTE_NUMBER_LEN 32
#define FOOTNOTE_HREF_LEN 96

struct String {
    u32 length [[hidden, comment("String byte length")]];
    if (length > MAX_STRING_LENGTH) {
        std::warning(std::format("Unusually large string length: {} bytes", length));
    }
    char data[length] [[comment("UTF-8 string data")]];
} [[sealed, format("format_string"), comment("Length-prefixed UTF-8 string")]];

fn format_string(String s) {
    return s.data;
};

enum PageElementTag : u8 {
    TAG_PageLine = 1,
    TAG_PageImage = 2,
    TAG_PageTableFragment = 3,
    TAG_PageHorizontalRule = 4
};

enum WordStyle : u8 {
    REGULAR = 0,
    BOLD = 1,
    ITALIC = 2,
    BOLD_ITALIC = 3,
    UNDERLINE = 4,
    STRIKETHROUGH = 8,
    SUP = 16,
    SUB = 32
};

enum TextAlign : u8 {
    JUSTIFIED = 0,
    LEFT_ALIGN = 1,
    CENTER_ALIGN = 2,
    RIGHT_ALIGN = 3,
    NONE = 4
};

struct BlockStyle {
    TextAlign alignment;
    bool textAlignDefined;
    s16 marginTop;
    s16 marginBottom;
    s16 marginLeft;
    s16 marginRight;
    s16 paddingTop;
    s16 paddingBottom;
    s16 paddingLeft;
    s16 paddingRight;
    s16 textIndent;
    bool textIndentDefined;
    bool isRtl;
    bool directionDefined;
    u8 fontSize;
    u16 lineHeight;
};

struct TextBlock {
    u16 wordCount;
    u8 hasFocus;
    u8 hasGuideDots;
    u8 hasWordFlags;
    u16 textBytes [[comment("Total size of text[], including one NUL per word")]];

    if (wordCount > 0) {
        u16 textOff[wordCount] [[comment("Byte offset of word i's text within text[]")]];
        s16 wordXPos[wordCount];
        if (hasFocus != 0) {
            u16 wordFocusSuffixX[wordCount] [[comment("Suffix x offset from word start")]];
        }
        if (hasGuideDots != 0) {
            u16 wordGuideDotXOffset[wordCount] [[comment("Guide dot x offset from word start; 0 means no dot")]];
        }
        WordStyle wordStyle[wordCount];
        if (hasFocus != 0) {
            u8 wordFocusBoundary[wordCount] [[comment("UTF-8 byte boundary between bold prefix and suffix")]];
        }
        if (hasWordFlags != 0) {
            u8 wordFlags[wordCount] [[comment("bit 0 = black background, bit 1 = layout-inserted trailing hyphen")]];
        }
        char text[textBytes] [[comment("All words back to back, each NUL-terminated")]];
    }

    BlockStyle blockStyle;
};

struct ImageBlock {
    String imagePath;
    String sourcePath;
    s16 width;
    s16 height;
};

struct PageLine {
    s16 xPos;
    s16 yPos;
    TextBlock block;
};

struct PageImage {
    s16 xPos;
    s16 yPos;
    ImageBlock image;
};

struct PageHorizontalRule {
    s16 xPos;
    s16 yPos;
    u16 width;
    u8 thickness;
};

struct TableFragmentCell {
    u16 geometry; // bits 0..3 colspan, bit 4 header, bits 5..15 right edge
    u8 lineCount;
    TextBlock lines[lineCount];
};

struct TableFragmentRow {
    u16 height;
    bool headerSeparator;
    u8 cellCount;
    TableFragmentCell cells[cellCount];
};

struct PageTableFragment {
    s16 xPos;
    s16 yPos;
    u16 width;
    u8 columnCount;
    u8 cellPadding;
    u16 lineHeight;
    u8 rowCount;
    TableFragmentRow rows[rowCount];
};

struct PageElement {
    PageElementTag pageElementType;
    if (pageElementType == TAG_PageLine) {
        PageLine pageLine [[inline]];
    } else if (pageElementType == TAG_PageImage) {
        PageImage pageImage [[inline]];
    } else if (pageElementType == TAG_PageTableFragment) {
        PageTableFragment tableFragment [[inline]];
    } else if (pageElementType == TAG_PageHorizontalRule) {
        PageHorizontalRule horizontalRule [[inline]];
    } else {
        std::error(std::format("Unknown page element type: {}", pageElementType));
    }
};

struct FootnoteEntry {
    char number[FOOTNOTE_NUMBER_LEN];
    char href[FOOTNOTE_HREF_LEN];
    u8 linkId;
};

struct PublisherPageMarker {
    s16 yPos;
    char label[16];
};

struct Page {
    u16 elementCount;
    PageElement elements[elementCount] [[inline]];

    u16 footnoteCount;
    FootnoteEntry footnotes[footnoteCount];

    u8 publisherPageMarkerCount;
    PublisherPageMarker publisherPageMarkers[publisherPageMarkerCount];
};

struct AnchorEntry {
    String anchor;
    u16 page;
};

struct AnchorMap {
    u16 count;
    AnchorEntry entries[count];
};

struct ParagraphLut {
    u16 count;
    u16 paragraphIndex[count];
};

struct SectionBin {
    u32 magic; // 0x535843FF (bytes: FF, "CXS")
    u8 version;
    if (version != EXPECTED_VERSION) {
        std::error(std::format("Unsupported version: {} (expected {})", version, EXPECTED_VERSION));
    }

    s32 fontId;
    float lineCompression;
    bool extraParagraphSpacing;
    bool forceParagraphIndents;
    u8 paragraphAlignment;
    u16 viewportWidth;
    u16 viewportHeight;
    bool hyphenationEnabled;
    u32 hyphenationPatternIdentity;
    bool embeddedStyle;
    u8 imageRendering;
    bool focusReadingEnabled;
    bool guideReadingEnabled;
    u8 wordSpacing;
    u8 renderMode; // 0 = CrossInk Default, 1 = Balanced, 2 = Light

    u16 pageCount;
    u32 protectedImageUnits;
    u32 pageLutOffset;
    u32 anchorMapOffset;
    u32 paragraphLutOffset;
    u32 listItemLutOffset;
    u32 visibleTextLutOffset;

    Page pages[pageCount];

    u32 currentOffset = $;
    if (currentOffset != pageLutOffset) {
        std::warning(std::format("Page LUT offset mismatch: expected 0x{:X}, got 0x{:X}", pageLutOffset, currentOffset));
    }

    u32 pageLut[pageCount] [[comment("Page data offsets")]];

    if (anchorMapOffset != 0) {
        AnchorMap anchorMap @ anchorMapOffset;
    }

    if (paragraphLutOffset != 0) {
        ParagraphLut paragraphLut @ paragraphLutOffset;
    }

    if (listItemLutOffset != 0 && paragraphLutOffset != 0) {
        u16 listItemIndex[paragraphLut.count] @ listItemLutOffset;
    }
};

SectionBin section @ 0x00;

u32 fileSize = std::mem::size();
u32 parsedSize = $;
if (parsedSize != fileSize) {
    std::warning(std::format("Unparsed data detected: {} bytes remaining at offset 0x{:X}", fileSize - parsedSize, parsedSize));
}
```

## Optimizer image transport (PXC2 and COIX)

Optimizer images are optional EPUB sidecars. Original JPEG/PNG assets remain the
compatibility fallback. `META-INF/crossink/optimizer-v1.json`,
`META-INF/crossink/optimizer-images-v1.idx`, and all
`META-INF/crossink/pxc/*.pxc2` entries must use ZIP STORE. PXC2 has its own block
compression; the firmware rejects ZIP-deflated PXC2 before starting an inflater.
The manifest keeps `format: "crossink-optimizer"` and `version: 1`. Each image has
`href`, `pxc`, `width`, `height`, `pxcFormat: "pxc2"`, `pxcBytes` (complete transport
size), and `pixelCrc32`. Missing `pxcFormat` means legacy raw PXC1.

All integers below are unsigned little endian. Fields are serialized explicitly,
not by writing native C++ structures. CRCs use standard IEEE CRC32 (zlib).

### PXC2

The 32-byte header is:

| Offset | Bytes | Field                                                              |
| ------ | ----- | ------------------------------------------------------------------ |
| 0      | 4     | `PXC2`                                                             |
| 4      | 1     | Version 2                                                          |
| 5      | 1     | Pixel format 1: four 2-bit pixels per byte, most significant first |
| 6      | 2     | Header bytes: 32                                                   |
| 8      | 2     | Width                                                              |
| 10     | 2     | Height                                                             |
| 12     | 2     | Row bytes: `(width + 3) / 4`                                       |
| 14     | 2     | Block bytes: 2048                                                  |
| 16     | 2     | Block count: ceiling of raw bytes / 2048                           |
| 18     | 2     | Flags: zero                                                        |
| 20     | 4     | Raw pixel bytes                                                    |
| 24     | 4     | Raw pixel CRC32                                                    |
| 28     | 4     | Complete PXC2 file bytes                                           |

Dimensions are 1–1024, raw data is at most 128 KiB, and there are at most 64
blocks. Each block starts with a 12-byte header: codec (`u8`, 0 RAW, 1 raw DEFLATE,
2 PackBits), zero flags (`u8`), raw length (`u16`), encoded length (`u16`), sequence
(`u16`, starting at zero), decoded-block CRC32 (`u32`). Lengths are 1–2048. All
non-final blocks have 2048 raw bytes. Compressed blocks must be smaller than raw;
otherwise producers use RAW. Every block is independent. PackBits controls 0–127
copy the next control+1 bytes; 129–255 repeat the next byte 257-control times;
128 is rejected. Raw DEFLATE must terminate exactly, with no extra input/output.
Python uses zlib level 8 and `wbits=-15`; the browser uses PackBits/RAW.

The reader reuses a fallibly allocated session workspace (5928 bytes on the
64-bit host; firmware size is compile-time limited below 6500), verifies all
lengths/CRCs and resizes rows into `img_*.pxc.optimizer.tmp`. It checks size and
syncs/closes before publishing. On filesystems that cannot rename over an existing
file, `.optimizer.previous` retains the previous cache until publication succeeds;
failed rollback leaves that backup available for recovery on the next attempt. PXC2 never needs a full raw source temporary file.
The local raw PXC layout remains two `u16` dimensions plus packed rows. No section
cache version change is required. Hardware heap and visual results remain device
acceptance checks, not implied by host workspace accounting.

### COIX version 1

The local index is `/.crosspoint/epub_<hash>/optimizer-images.idx`. Its header is:

| Offset | Bytes | Field                            |
| ------ | ----- | -------------------------------- |
| 0      | 4     | `COIX`                           |
| 4      | 2     | Version 1                        |
| 6      | 2     | Header bytes: 32                 |
| 8      | 2     | Record bytes: 208                |
| 10     | 2     | Record count: 0–256              |
| 12     | 4     | Flags/reserved: zero             |
| 16     | 4     | Manifest central-directory CRC32 |
| 20     | 4     | Manifest uncompressed bytes      |
| 24     | 4     | CRC32 of all records             |
| 28     | 4     | CRC32 of header bytes 0–27       |

Each 208-byte record contains NUL-terminated `href[129]` (offset 0),
`pxcHref[65]` (129), width `u16` (194), height `u16` (196), format `u8` (198,
1 legacy or 2 PXC2), zero flags `u8` (199), complete sidecar bytes `u32` (200),
and pixel CRC32 `u32` (204). Paths are relative, bounded UTF-8; traversal,
backslashes, control characters, colons and percent escapes are rejected.
Sidecars must be beneath `META-INF/crossink/pxc/`. Duplicate image hrefs are invalid;
producers keep one optional sidecar per href and omit unsupported/over-limit
entries. Firmware can resize that sidecar for other layouts.

Reader setup validates a packaged index and copies it through a temporary local
file, or builds it from a legacy manifest while the framebuffer is loaned. Generic
`Epub::load()` does not build indexes. A lookup scans records on SD and retains
only one last hit. Manifest identity changes invalidate the local index. Per-page
preflight reuses local pixels first, then materializes just that page's sidecars,
then extracts original assets as fallback. Legacy ZIP inflation also runs under
the framebuffer loan. Sleep-page generation uses the same preflight. Temporary
index files are cleaned during setup and per-image temporaries during preflight.

Hardware acceptance: clear only the test book's cache, open legacy/PXC2 variants
with SD font and AA, visit/revisit image pages and sleep, compare portrait and
landscape output, and record internal free/largest heap blocks and low-water
marks. Repeat corrupt sidecars, full/read-only SD, interrupted writes and book
replacement at the same path on X3/X4, Sticky (SPI SD) and X4 Pro (SDMMC).

### CSS rules cache revision 18

Revision 18 adds the serialized `list-style-type` property used to number
ordered lists and suppress list markers. It also includes the PSRAM streamed
stylesheet path introduced in revision 16, which admits sources up to 512 KiB
on PSRAM readers while C3 retains its 128 KiB limit. Existing rule-count and
internal-memory guards still apply. Rebuilding an invalid CSS cache also
invalidates section caches through the existing EPUB-load path, so books that
previously cached zero rules can restore hidden content and layout rules.

## S3 scalable reader fonts

Static TTF support uses font-content and backend identities to invalidate
affected EPUB layouts. Section-cache serialization is unchanged. Existing
`.cpfont` files remain supported; see [scalable fonts](scalable-fonts.md) for
limits and lifecycle.

## `/.crosspoint/font-catalog.bin`

### Versions 1–4

Disposable font metadata cache, shared by reader, settings and web font controls.
The 24-byte little-endian header contains magic `0x46434931`, version, a 64-bit
inventory fingerprint, family count (maximum 128), and scalable-font build mode.
It is followed by 152-byte family summaries: a NUL-terminated 128-byte name,
32-bit detail offset/byte count/FNV-1a hash, 16-bit file count, minimum/maximum
point sizes, a scalable flag, three reserved zero bytes, and a 32-bit FNV-1a
checksum of the preceding summary bytes. Detail blocks follow the summaries.
Each detail is three bytes (point size, style, path length) followed by the
UTF-8 path bytes. Paths are at most 255 bytes; families contain at most 256
files. The whole cache is capped at 2 MiB.

Names/range labels load without retaining file paths. Only a requested family
hydrates its detail vector. Missing, incompatible or malformed summaries rebuild
the catalog by scanning names first and writing one family's paths at a time;
invalid detail blocks invalidate the cache for the next request.
Temporary memory failures preserve the font selection and cache for retry.
Writers finish and sync `font-catalog.tmp` before replacing the cache. An
interrupted replacement is safe because no user data is stored here.

On first font metadata access after boot or explicit invalidation, an inventory
walk checks names, directory kinds and file lengths in both font roots and their
immediate subdirectories. It reads no font contents on an index hit, and is not
repeated when catalog RAM is released and reloaded during the same session. This
detects externally added/removed files and changed lengths after restarting;
same-length content-only edits outside the firmware are not detectable by that
check. Firmware upload/delete/move/download paths invalidate explicitly,
including failed dedicated font uploads; USB Drive invalidates before handing
the card to the host. Manage Fonts performs a full rescan; alternatively remove
this cache to force reinspection after external same-length font changes.

The reader's font identity includes the selected faces and their styles, so a
change in the selected faces invalidates the affected EPUB layout cache.

Version 2 (2.0.0) normalizes development versions 2–3 into one release bump.
It rescans static `.ttf` and `.otf` files, including OpenType CFF faces rejected
by earlier firmware, without a manual font refresh. Version 4 rebuilds catalogs on
scalable-font builds to apply filename style selection. Bitmap-only builds stay
on version 2. The binary layout is unchanged.

### Daily reading counters (v2)

Device-local counters live in `/.crosspoint/daily_reading/YYYY-MM.a.bin` and
`YYYY-MM.b.bin`. Each month uses at most two 264-byte snapshots, regardless of
how many days were read (dates support 2000–2099). All integers are little-endian:

| Offset | Size | Meaning                                                          |
| ------ | ---- | ---------------------------------------------------------------- |
| 0      | 4    | Version 2, ASCII `D`, ASCII `R`, reserved zero                   |
| 4      | 4    | Month's first day index since 2000-01-01                         |
| 8      | 4    | Generation, incremented for each snapshot (wrap-safe comparison) |
| 12     | 248  | 31 pairs of uint32 cumulative seconds and acknowledged seconds   |
| 260    | 4    | FNV-1a checksum of bytes 0–259, initial hash 2166136261          |

Records after the month's last day must be zero. Acknowledged seconds must not
exceed cumulative seconds. Saves overwrite the older/invalid slot, sync and close
it, then reopen and validate it. Reads choose the newest valid generation. A torn
write falls back to the other slot. New months first establish an empty generation-0
`b` snapshot before creating `a`; a lone torn `b` is an unfinished initialization
and can be retried. Unknown newer formats and two corrupt copies
are preserved and rejected. Unchanged counters do not cause writes. A complete
write whose sync/close reports failure may be recovered on retry.

Tester v1 files (`NNNNN.bin`, `.bin.bak`, `.bin.tmp`) are converted when their month is first
accessed for reading or sync, using fixed memory. A damaged legacy month blocks
that month only; unrelated months can continue recording. Each v1 file is 13 bytes: version
1; uint32 cumulative seconds at offset 1; uint32 acknowledged seconds at offset 5;
uint32 FNV-1a checksum at offset 9, seeded with `2166136261 XOR day_index` over bytes
0–8. Conversion takes the maximum totals and acknowledgments across valid legacy
copies and existing monthly records. Both monthly slots are written and verified
before deleting any originals. Corrupt legacy siblings are deleted before valid
ones, so interrupted cleanup leaves a recoverable source. Failed conversion is
retried; unknown formats or wholly corrupt legacy days remain untouched. SD read
errors stop the operation rather than selecting older data or deleting sources. Once
converted, normal operation only reads/writes monthly snapshots. Do not downgrade
to firmware that only understands v1 after conversion.

Directory scans close before conversion or uploads. Months are visited in date
order by rescanning filenames, avoiding an unbounded file list and directory
cursor invalidation during migration. Checkpoint work uses one 256-byte month
buffer plus small serialized chunks, with no new heap allocation or retained
history buffer. The sync payload and server API are unchanged.

After successful daily stats sync, the reader removes fully acknowledged months
older than the previous calendar month. Current, previous, and future months stay,
as does any month with unuploaded seconds. Cleanup requires a valid local date,
flushes accepted in-memory time first, and validates every existing snapshot;
corrupt, unknown, or unreadable data is retained. The newest acknowledgments must
cover every total in either snapshot. Older snapshots are deleted first so an
interrupted cleanup retains the newest acknowledged copy for retry. Cleanup errors
are logged and retried on a later successful sync without marking the completed
upload as failed. This only removes local daily-time files: uploaded server history,
book progress, and separate global/book statistics are unchanged. Deleted local
history is not downloaded again, so it cannot be re-uploaded to a different server
or account later. Unsynced offline history has no age-based cutoff.

Only accepted page intervals in the existing EPUB/XTC stats paths contribute.
Idle intervals over the configured threshold are rejected in full; menus,
dictionary, input lock, overlays, and reader exit use the existing timer boundaries.
The existing ten-second session minimum applies. Durations remain whole seconds,
with the existing timer's per-interval millisecond remainder discarded. Each
accepted interval captures a fresh wall clock and the configured fixed UTC offset
at its start/end; midnight splits actual intervals, rather than placing accumulated
active time at session start. Missing/invalid time, changed offsets, or wall time
changes exceeding two seconds leave that interval undated. RTC readings are
uncached and reject oscillator-stop/I2C failures. RTC-less devices use valid system
UTC after NTP; this does not add background NTP or correct deep-sleep clock drift.
No historical duration is inferred from global totals, buckets, or history bits.

RAM is bounded: two day counters plus at most nine seconds of pending short-session
intervals per reader. Saves are debounced to 300 accepted seconds (five minutes),
with periodic checkpoints waiting for one second of quiet reader input/rendering.
Explicit global-stat saves, reader exits and sync still flush immediately. A sudden power loss can
lose uncheckpointed accepted seconds (normally under 300, but longer while paging), plus the current page
interval that has not yet been accepted. Normal sleep commits through reader exit.
Daily counters survive book/global-total resets and book moves/merges; they are
monotonic device history for sync, independent of those resettable totals. Deleting
this directory manually destroys that history; it cannot be reconstructed.

Stats sync extends `PUT /api/v1/stats/global` with an optional `daily` array:
`[{"date":"2026-10-01","seconds":61}]`. Dates are local calendar dates, not UTC
timestamps. Firmware streams one changed day per request in the existing 1536-byte
buffer; it marks that counter uploaded only after `accepted_daily: 1`. Old servers
can still accept aggregate stats, but cannot silently discard daily history and
acknowledge it. Failed requests remain eligible for retry, including recovered
`.tmp`/`.bak` records. Nearby-device snapshots are never uploaded as local history.
The global `history_b64` bitmap carries read-day flags only: it must not replace
existing page estimates or measured daily time on the server. A missing `daily`
field means no daily measurements in that request, not zero time for its flagged
dates. Old aggregate totals cannot recover unknown historical daily durations.

## Internal language cache (v1)

The last 128 KiB of the existing `spiffs` data partition contains two 64 KiB
slots. No application partition or partition-table entry changes. All integer
fields are explicitly serialized little-endian; no packed C++ structs are cast
onto flash bytes.

A slot begins with a 256-byte header: a 16-byte `CILANG` v1 ownership marker,
commit word at offset 16, 64-bit generation at 20, total used bytes at 28,
16-bit record count at 32, RTL flag at 34, and CRC32 at 36. Fixed NUL-terminated
UTF-8/ASCII metadata fields are code[32] at 40, name[96] at 72, and keyboard[32]
at 168. Reserved header bytes are zero. CRC32 covers bytes 20 through the end
of used data with the checksum field treated as zero. The commit word is
written last. The marker identifies language-cache contents; permission to use
the region comes from its firmware data-partition role. Applying a language may
replace previous filesystem contents in the target slot. Other partition bytes
and the pinned language slot remain unchanged. Interrupted initial provisioning
can be retried without needing an intact prior ownership marker.

Records follow sequentially: 64-bit FNV-1a key identity, 64-bit FNV-1a English
reference signature, 16-bit string length including NUL, then the UTF-8 string.
Only translated entries known at installation are stored. Firmware matches
stable identities/signatures at startup and builds a uint16_t offset per current
StrId; 0xffff means English fallback. Numeric StrId order is not an on-flash ABI.
Checksums, lengths, UTF-8, metadata, and current-key duplicates are validated
before a mapping is exposed. The mapping remains pinned until restart.

Settings keep the preferred code in the existing `language` JSON key and the
selected generation in `languageCacheGeneration`. A zero generation permits a
legacy preference to find the newest matching valid slot. Normal saves use a
synced `.tmp` and recoverable `.bak`; a remaining backup denotes an unfinished
publication and is restored before settings are loaded or saved.

### SD-backed cache on PSRAM devices

On PSRAM devices with a missing or undersized `spiffs` partition, including the
stock Picco layout, CrossInk uses `/.crosspoint/asset-cache.bin`. The image is
`0x360000` bytes. The two UI language slots occupy its last 128 KiB. Two
equal-sized hyphenation banks occupy the preceding bytes.

Until the SD image exists, startup reads existing slots and banks from compatible
flash and treats unused space as erased. The first pack change copies these
regions into a temporary SD image, fills the extra space with `0xff`, then
syncs, closes and renames the image. An interrupted copy can be retried from
flash. Flash I/O errors and truncated SD images fail validation.

Startup validation and mapping share a scoped read-only SD handle per consumer.
Consecutive chunks read at the current file position without seeking; bank/slot
changes seek only when necessary. The handle closes on every return path before
normal reader or USB activity, and writes are rejected while a read session is
active. No additional PSRAM buffer is needed for this read optimization.

Each selected mapping is copied to a fallible PSRAM allocation and kept immutable
until reboot, without retaining an SD file handle. Language slots are 64 KiB;
the active hyphenation mapping uses only the bank's used bytes, bounded by
`0x1a0000`. There is no internal-RAM allocation fallback. Missing/corrupt data or
allocation failure leaves the built-in language/patterns available.

## SD hyphenation packs and flash banks

SD path: `/.crossink/hyphenation/hyph-<code>.cphyph`. The upstream CPHY v1
header is 24 bytes, with all multibyte integers little-endian:

- 0: magic `CPHY` (4 bytes)
- 4: version `1` (u8)
- 5: primary language code (2 lowercase ASCII bytes)
- 7, 8: minimum prefix/suffix characters (u8 each; currently 2/2)
- 9: flags (u8; currently zero)
- 10: reserved (u16; zero)
- 12: root offset into payload (u32)
- 16: payload size (u32)
- 20: payload CRC32 (u32, IEEE/zlib)

The payload is the existing Hypher trie with its original four-byte root prefix
removed, unchanged from the firmware table. The root offset excludes that prefix.
The header language must match the filename chosen by the manager.

CrossInk bank format is independent of upstream's internal flash bank format.
Two 64 KiB-aligned banks occupy the partition before the UI-language slots.
For the current 0x360000-byte partition they begin at 0 and 0x1a0000 and each
hold 0x1a0000 bytes. Only the inactive bank is erased/written; language slots at
0x340000 and 0x350000 are never touched.

Each bank starts with a 256-byte header. Bytes 0-7 are `CIHP`, version byte 1,
and three zero bytes. Little-endian u32 fields at offsets 8, 12, 16 and 20 hold
generation, entry count, used size and header CRC32. Offset 24 is the commit
marker `0x50485950`, written last. Offset 28 is reserved zero. The header CRC
covers bytes 0-23 (checksum field treated as zero) and 28-255; it excludes the
commit marker. Unused header bytes are zero.

Up to ten 20-byte entries begin at offset 32: language code (2 bytes), prefix
and suffix (one byte each), bank-relative payload offset, payload size, root
offset and payload CRC32 (four u32 values). Payloads start at offset 4096 and
are packed in entry order with four-byte alignment. Duplicate/unsupported
languages, invalid bounds, uncommitted banks and bad header/payload checksums
are rejected. Boot selects the highest fully valid generation. Generations do
not wrap; exhausting u32 rejects a further update. A successful update requires
a restart before another operation or activation of its new mapping.

Local-only packs use an optional 256-byte header at bank offset 256. It shares
the entry format, generation, and CRC rules of the first header, but uses
`CIHX` version 1 and has zero at offset 24. Its entries begin immediately after
the ordinary payloads, and both headers together describe at most ten packs.
The legacy `CIHP` header describes only the ordinary prefix. Installing either
kind writes and verifies all payloads before programming the original `CIHP`
commit marker. If the optional header or its data fails validation, only the
legacy prefix is exposed. Older firmware can still read the prefix; rewriting
the bank with older firmware drops the extension without deleting its SD sources.

## OPDS server filenames

Each server in `/.crosspoint/opds.json` stores `filenameFormat` (`author_title` or
`title_author`) and `useServerFilename` (boolean, default `false`). When enabled,
a safe server filename takes precedence; otherwise the selected format is used.
Legacy `filenameFormat: "server_filename"` loads as `author_title` with the toggle
on. Missing fields in web API updates preserve existing values. No EPUB cache or
binary settings version change is required.

## OPDS server download folders

`/.crosspoint/opds.json` stores an optional `downloadFolder` string on each entry in `servers`. Missing or empty means inherit the global `opdsDownloadFolder` setting; `/` explicitly selects SD root. Other values are normalized absolute SD folder paths (at most 63 UTF-8 bytes). Existing files need no migration. No EPUB cache or settings binary format change is required.

### KOReader server configuration v3

`/.crosspoint/koreader.json` adds `serverType` (0: CrossPoint, 1: KOSync, 2: Other) and up to two `headers` entries with `name` and device-obfuscated `value_obf`. Version 2 configurations retain their URL and opt-ins; the hosted default maps to CrossPoint and custom URLs to KOSync. The pre-v2 legacy-server migration remains separate. No EPUB cache layout changes.

### EPUB explicit-dash wrapping

Section cache version 96 (partial version `0xD1`) adds breakable, space-free token boundaries after visible hyphens and dashes. Both complete and suspended caches from earlier versions rebuild automatically.

Section cache version 97 (partial version `0xD2`) prevents justification from stretching boundaries inside hyphenated words. Complete and suspended layouts from earlier versions rebuild automatically; the binary payload is unchanged.

## Reading session outbox

New measured sessions supplement the existing book/global counters and daily
history; no existing stats file or EPUB cache format changes. Each tracking
session keeps a random 128-bit ID and cumulative active seconds, checkpointed
after another 300 accepted reading seconds (five minutes) and on normal reader
exit or tracking disable. Periodic writes wait until reader input/rendering have been quiet for
one second; explicit saves bypass that delay. Matching previews of the existing book/global counters are saved without
consuming the live session, including temporary overlays and restart handoffs. A checkpoint excludes idle page intervals using the existing timer.
Intervals with an unavailable/corrected clock remain in the existing counters
but do not produce fabricated dated sessions. The outbox is independent of book
cache cleanup and follows the configured KOReader document identity at capture.

`/.crosspoint/reading_sessions/<32-lowercase-hex-id>.bin` uses SyncFiles atomic
writes, CRC validation, and `.tmp`/`.bak` recovery. Fields are written separately
in the firmware's little-endian integer representation, without struct padding:

| Field                                     | Bytes |
| ----------------------------------------- | ----: |
| Format version (1 or 2)                   |     1 |
| Session ID, ASCII hex without terminator  |    32 |
| Document ID, ASCII hex without terminator |    32 |
| UTC start timestamp, seconds             |     8 |
| UTC end timestamp, seconds               |     8 |
| Cumulative active reading seconds         |     4 |
| Signed UTC offset, minutes                |     2 |
| Start progress, signed permille (v2 only) |     2 |
| End progress, signed permille (v2 only)   |     2 |
| CRC32 over preceding bytes                |     4 |

Version 2 stores the displayed book progress of the first and last accepted reading intervals.
Values range from 0 to 1000 (100%), or -1 when unavailable. The end may precede the start
when reading backwards. A jump alone contributes no reading time. Version 1 has no endpoints.
Session uploads include `start_progress_permille` and `end_progress_permille` as integers or JSON null.
Older servers may acknowledge the session without storing its positions.

Session IDs remain unchanged as checkpoints grow and across upload retries.
Uploads use the existing stats credentials and privacy switches. Manual stats sync
drains the outbox. Sync on Sleep processes a bounded batch. A specific
`accepted_session_ids` acknowledgment is
required before deleting the local file and its recovery copies. An older server
without `/api/v1/stats/sessions` leaves the outbox intact and does not invalidate
support for the older stats endpoints. Corrupt/unreadable records and failed
uploads are retained. Reading fragments under ten seconds are not exported,
matching the current BookOrbit minimum; existing counters keep their own rules.

This adds future session detail only. Old totals, daily time, and streak history
are retained without guessing historical sessions. Clock/offset changes and gaps between accepted active intervals start a
new session identity, so a paused reader does not spread reading time across
unread hours or dates. Future-dated records are retained after clock correction
while other valid sessions continue to upload. Device display continues to use the existing counters;
imported aggregate stats never enter this local measured-session outbox.

Automatic BookOrbit export requires a resolved book match. EPUB progress normally
supplies the matching metadata. XTC's stats-only protocol currently supplies no
title/author, so its sessions require an existing or manually established match
to the corresponding EPUB in BookOrbit.

## Protected EPUB `<book>.key`

Version 2 stores `FIBK` (4 bytes), version `2` (1 byte), content-key length
(1 byte: 16 or 32), expiry (8-byte little-endian UTC epoch seconds; zero means
no expiry), random IV (12 bytes), wrapped content key (16 or 32 bytes), and
AES-GCM tag (16 bytes). The complete 14-byte header is authenticated as additional
data. The wrapping key is SHA-256 of `book-key:` followed by the 32-byte internal
NVS device secret. The file is 58 or 74 bytes; unexpected lengths are rejected.
Version 1 remains readable and has a 13-byte header without the key-length byte,
with a fixed 16-byte content key.

Writes use `.tmp` staging and `.old` recovery. The device secret is not stored on
the SD card. Existing EPUB cache formats are unchanged; those caches may contain
decoded content and are usable by the reader only after its book-open access check.

## Optional battery diagnostic log (CSV v3)

Turn on **Settings > System > Advanced > Battery Logging** to append one row
on wake and sleep to `battery_log.csv` at the root of the SD card. It is off by
default. Turning it off stops new samples and keeps the existing file.
Picco also appends a `charge_complete` row when a USB poll first observes charger
completion. It checks once a minute while awake and every 30 seconds when entering
USB sleep from an awake session. Cable-only boots that return straight to sleep
don't load the setting or record a sample. A confirmed return to
charging or a disconnect allows a later completion to be logged again. On the
sleep screen, this row’s `display_soc` is the last percentage the overlay
successfully painted. While awake it comes from the status bar in the last
completed foreground render. The field is empty when that source has no
numeric battery readout.
The v3 header is:

```text
timestamp,uptime_ms,soc,mv,charging,event,version,git_sha,git_dirty,device,wake_route,display_soc,usb,charge_done,charger_status,estimate_state,settle_ms,sample_age_ms,resumed
```

`soc` is a fresh backend estimate; `display_soc` is the most recent displayed
estimate and may be empty before the first UI sample. Picco `mv` is the median
of three immediate ADC conversions. `usb` and `charge_done` report charger
observations, and `charger_status` is its raw status register in decimal.
`estimate_state` is 0 unknown, 1 battery, 2 charging, 3 external idle, or 4 full.
The percentage is an estimate: 100% can appear while the charger is topping
off. Only `charge_done=1` / `estimate_state=4` indicates observed charger completion.
`settle_ms` is the remaining transition settling interval. `sample_age_ms` is
the age of the UI sample, including sleep on Picco; `resumed` marks successful
restoration of its estimator from RTC memory. Unsupported/failed readings are
empty, not zero. Logging does not advance or force-refresh the UI estimate.

Existing v1/v2 files are preserved as `/battery_log_v1.csv` or
`/battery_log_v2.csv`, adding a numbered suffix if needed. Unknown headers are
left untouched. Appending stops at the existing 128 KiB cap. RTC estimate state
is versioned and validated in retained RAM; it adds no SD/NVS file format.

### Temporary bulk-sync preparation

`/.crosspoint/sync-prepared/` holds disposable version-1 records for one explicit Sync Books/Folder run. It is cleared before preparation and when the activity finishes. A path-CRC filename is checked against the full stored book path. Each record uses the SyncFiles trailing CRC, starts with a version byte and path string16, then the saved spine/page/page-count (u16), visible offset (u32), offset-present byte, document/XPath strings16, percentage (float), device string16, and optional metadata. Metadata has a presence byte, filename/title/authors/ISBN/ASIN/series strings16, and optional series index (presence byte plus float). Reading validates the saved-position fields against current progress; these files never replace pending flags or acknowledge an upload.

Clipping uploads use `/.crosspoint/clipping-sync/upload.tmp` as a disposable JSON body. It is fully written and closed before TLS, read in bounded chunks, and removed on every exit. Existing persistent progress and clipping formats are unchanged.

## Sync diagnostic logs

`/.crossink/sync.log` on the SD card records foreground sync request outcomes. Each line contains Unix UTC seconds, uptime in milliseconds, the HTTP method, a redacted API route, the HTTP status (0 before a response; negative for transport errors), and a fixed outcome label. UTC may be unset before the reader synchronizes its clock; uptime still orders the events within that boot. Credentials, server addresses, request/response bodies, book names, document IDs, and reading content are excluded.

The current log rotates before exceeding 64 KiB to `/.crossink/sync.previous.log`, replacing the older backup. Both files can be copied from the card, or downloaded in the File Transfer web portal after enabling Show Hidden Files and opening `.crossink`. There is no cache format change or cache reset requirement. A missing/full/read-only SD card can prevent logging; this does not change the sync result.

## Device screen calibration (NVS)

Namespace `screen-cal`, key `bounds`, stored on the device rather than SD.
Version 2 is ten bytes: `S`, `C`, version (`2`), four portrait edge insets
(top/right/bottom/left, 0–32 pixels), top and bottom portrait corner clearances
(0–96 pixels each), then XOR of the preceding nine bytes. Corner clearances
set horizontal bounds for status bars and headers; they do not move the bars
vertically or shrink the reading viewport. They rotate with the physical corners.
Save writes all six values together; Reset and Cancel only affect the working
copy until Save. Eight-byte version 1 records retain their four edges and inherit
the device's default corner clearances; the next saved adjustment writes version 2.
Older firmware does not understand version 2 and falls back to its defaults.

## Reading-stat backup recovery

New files in `/.crossink-stats-backup/` use the global-stats payload followed by
the existing alternating-slot trailer: little-endian `u32` sequence and IEEE
CRC-32 of payload plus sequence. The current payload is 175 bytes (version 4),
so a checked snapshot is 183 bytes. `<name>.bin` and `<name>.bin.bak` retain
alternating snapshots. Keep both when copying a backup. Existing raw version
1–4 snapshots remain readable for explicit recovery. No EPUB cache change is
required.

If neither local global-stat slot can be read, automatic saves, exports, resets
and backups are blocked for that boot. Settings → Reading Stats → Backup Now
offers recovery from a readable backup and displays its filename for confirmation.
Recovery preserves the original counter ID. Existing local slots are renamed
to `.damaged.0` through `.damaged.15` without replacing earlier archives.

`global_stats_<reader>.bin.recovery` is a one-byte recovery marker (value 1).
Any presence, including an interrupted empty marker, blocks ordinary saves. It
is written before archiving originals and removed only after the replacement
has been saved and read back. An interrupted recovery remains protected on the
next boot. A confirmed restore advances the same live-reader refresh revision
as an explicit statistics reset, so an open reader imports the recovered totals.

### CSS rules cache revision 23

The rule payload and offsets are unchanged from revision 22. Header flag bit 0
still marks partial CSS. Bit 1 additionally marks a parse stopped at the fixed
1500-rule cap (always also partial), not a memory or I/O failure. Older revisions
rebuild once. A terminal cache is reused on book reopen only with a matching
`css_terminal.source` sidecar: six little-endian u32 fields, magic `0x43535401`,
CSS cache version, source size low/high words, FAT modification time, and current
CSS source-size policy limit. Missing, truncated, unreadable, or stale identity
forces retry. Source timestamps of zero are not trusted. As with the in-memory
ZIP directory cache, changing bytes while preserving size and timestamp requires
clearing the book cache. This does not add content hashing or validate unrelated
metadata caches.

The marker is removed before cache replacement and written only after a successful
terminal cache save and unchanged source stat. Removal failure disables terminal
publication; partial marker writes cannot authorize reuse. Existing layouts remain
unchanged during unchanged terminal reuse or a retry that is still transiently
partial. Source/version invalidation rebuilds CSS and refreshes layouts under the
existing invalid-cache policy. Progress files are unaffected.

### CSS rules cache revision 27

A byte after text decoration stores the CSS text transformation. Older CSS and
complete or suspended layout caches rebuild; reading progress records are unchanged.

### CSS rules cache revision 26

Image width and height lengths can store viewport height (`vh`, unit 5),
viewport width (`vw`, unit 6), or an explicit automatic size (`auto`, unit 7).
The record size is unchanged. Older CSS and chapter layout caches rebuild on
book reopen so covers and illustrations use the corrected dimensions.

### CSS rules cache revision 25

The defined-property mask uses bit 31 for CSS visibility. In the background byte, bit 0 indicates black and bit 1 indicates hidden text. Older rules rebuild on reopen.

### CSS rules cache revision 24

Mixed-case selectors now use the same comparison when merging and matching
rules. Revision 24 rebuilds the rules and chapter layouts on book reopen so
cached pages pick up the corrected styling. The binary format is unchanged.

## `.cpfont` shaping section

A style that shapes an Indic script carries a shaping section after every
style's bitmap data. Its absolute file offset is the style TOC's last `u32`
(`shapingOffset`); 0 means the style has none. Readers that predate the
section never look past the bitmaps.

The section header is little-endian:

| Field | Type | Meaning |
|---|---|---|
| magic | `char[4]` | `CPSH` |
| version | `u16` | 2 (the layout font carries `CPpl`; firmware ignores version 1) |
| reserved | `u16` | 0 |
| ppem26_6 | `u32` | size the section was built for, in 26.6 pixels |
| blobLength | `u32` | bytes of layout font that follow |
| blobHash | `u32` | FNV-1a of the layout font; keys its flash slot and shared face |

The layout font that follows is an OpenType font holding only `head`, `hhea`,
`maxp`, `hmtx`, `cmap`, `GDEF`, `GSUB`, `GPOS`, `CPpl` and (when it fits the
128 KB flash slot) `CPac`. Its glyph order is the one the style's glyph tokens
(U+F0000 + glyph ID) index.

On the standard C3 flash layout, the shaper can map two 128 KiB blobs from the last 384 KiB of hyphenation bank 1. The first 128 KiB region holds the directory. Bank starts and language slots retain their addresses. If an existing pack occupies the tail, the cache leaves it alone. New pack installs reserve the tail when it is free.

### `CPac`: lookup filters

`CPac` lets `lib/OtShaper` skip lookups and subtables that cannot match
without computing filters on the device. A font without it (or whose counts
do not match its lookups) has them computed on the heap instead.

Every field is big-endian except the digest records:

| Field | Type | Meaning |
|---|---|---|
| version | `u16` | 1 |
| reserved | `u16` | 0 |
| gsubLookups, gposLookups | `u16` each | lookups in GSUB and GPOS |
| gsubSubtables, gposSubtables | `u32` each | subtables across those lookups |

Then, for GSUB and then GPOS:

1. one digest record per lookup: the glyphs any of its subtables can start at;
2. one `u32` per lookup: the index of its first subtable record;
3. one digest record per subtable.

A digest record is HarfBuzz's set digest: three 64-bit masks (bit
`(glyph >> shift) & 63`, shifts 4, 0 and 6), stored as little-endian `u64`s
so the device can copy them into memory as they are.

### `CPpl`: shaping plans

`CPpl` holds the plans `lib/OtShaper` would otherwise build from `GSUB` and
`GPOS` on the device (`ot::Plan`): which lookups run, in which stages, with
which masks. The converter (`shaping_blob.py`) stores one per script and pair
of language systems a request of up to three language tags can select;
identical plans are stored once. Firmware without TTF support reads plans
only from here. Every field is big-endian:

| Field | Type | Meaning |
|---|---|---|
| version | `u16` | 1 |
| planCount | `u16` | plan records that follow |

Each plan record is 14 bytes:

| Field | Type | Meaning |
|---|---|---|
| script | `u8` | `ot::Script` (0 Devanagari … 9 Sinhala) |
| reserved | `u8` | 0 |
| gsubKey, gposKey | `u32` each | the language system chosen in GSUB and GPOS: its tag, `dflt`, or 0 for the script's default |
| offset | `u32` | from the start of `CPpl` to the plan |

A plan:

| Field | Type | Meaning |
|---|---|---|
| chosenScript | `u32` | the GSUB script tag the plan follows (`dev2`, `deva`, …) |
| shaper | `u8` | 0 default, 1 Indic, 2 USE |
| reserved | `u8[3]` | 0 |
| globalMask | `u32` | mask of the features on by default |
| masks | `u32[10]` | glyph mask bit of `rphf pref blwf abvf half pstf init isol medi fina` (0 = absent) |
| wouldStages | `u8[5]` | GSUB stage of `rphf pref blwf pstf vatu`; 0xFF = absent |
| reserved | `u8[3]` | 0 |

Then, for GSUB and then GPOS: `stageCount` and `lookupCount` (`u16` each),
`stageCount` stages (`u16` lookups before the stage ends, `u8` `ot::Pause`
run after it, `u8` reserved) and `lookupCount` lookups (`u16` lookup index,
`u8` lookup flags, `u8` reserved, `u32` mask).
