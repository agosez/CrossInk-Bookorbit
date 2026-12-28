# BookOrbit Home

The **BookOrbit** theme turns the Home screen into pages of tiles, modeled on BookOrbit's
own dashboard. Out of the box it has three pages: **Home**, **Library** and
**Statistics**. Every page can be rearranged. You can add pages, draw your own layouts,
and pick what each tile shows, either on the reader or from the web portal.

![The three default pages on an Xteink X4: Home, Library and Statistics](images/bookorbit-home/overview.png)

_Screenshots taken in the simulator, with invented books, covers and reading data._

- [Turning it on](#turning-it-on)
- [Getting around](#getting-around)
- [The default pages](#the-default-pages)
- [Customizing on the reader](#customizing-on-the-reader)
- [Customizing from the web portal](#customizing-from-the-web-portal)
- [Layouts](#layouts)
- [Widgets](#widgets)
- [Limits](#limits)
- [Where the data comes from](#where-the-data-comes-from)
- [Troubleshooting](#troubleshooting)

## Turning it on

Go to **Settings > Display > UI Theme** and choose **BookOrbit**. The theme works
without a BookOrbit account. The tiles that need the server then use the reading done on
the device. With an account (see
[Setting up your BookOrbit account](../README.md#setting-up-your-bookorbit-account)),
you also get the catalog's shelves, the yearly goal, the next badge, the highlight of the
day and the reading from your other devices.

## Getting around

| | Buttons | Touch |
| --- | --- | --- |
| Change page | **Left** / **Right** | Swipe left or right |
| Move between tiles | **Up** / **Down** | — |
| Open a tile | **Confirm** | Tap the tile |
| Menu (Settings, Customize…) | **Back** | Swipe up |
| Settings | Menu > Settings | Swipe down |

The dots at the top right show which page you are on. On Home, **Confirm** first opens
the current book, so a single press resumes reading.

## The default pages

- **Home** shows:
  - the current book, with its chapter, progress and time left;
  - your streak and this week's reading;
  - your yearly goal;
  - the BookOrbit tile, which refreshes everything;
  - the other books you are reading, on this device or another one.
- **Library** shows:
  - the catalog's Discover and Recently Added shelves;
  - links to the catalog, its authors and its series;
  - what is on the card: how many books, how many came from BookOrbit, and how full the
    card is.

  A book that is not on the card yet downloads when you select its cover, then Home
  comes back. The page needs a BookOrbit account and appears after the first sync.
- **Statistics** shows:
  - a year of reading, one square a day;
  - when you will finish the current book;
  - when and on which days you read;
  - your all-time records;
  - the next badge and the highlight of the day.

  The page is hidden while **Track Reading Stats** is off.

Without reading statistics, Home shows the current book, the BookOrbit tile, the other
books you are reading and what is on the card instead.

## Customizing on the reader

Open the menu (**Back**, or swipe up) and choose **Customize**. Its choices act on the
page on screen, so turn to the page you want to change first. Choices that do not apply
there are left out. For example, Home cannot be renamed, moved or deleted.

![Customize opened over a page, listing Edit this page, Rename this page, Reset this page, Move this page left and right, Add a page, Delete this page, Layouts and Restore the default pages](images/bookorbit-home/customize-menu.png)

### Editing a page

1. Choose **Customize > Edit this page**. The page stays in view, with a frame around
   each slot. The layout's name and number show at the top.
2. **Left** and **Right** go through the layouts: the eleven built-in ones, then yours.
   On touch devices, tap the arrows at the bottom.
3. **Up** and **Down** select a slot. **Confirm** (or a tap) opens the widget list. Pick a
   widget, or **Empty** to leave the slot blank.
4. **Back**, or **Done** at the bottom on touch devices, saves the page.

![Editing a page: the selected slot framed, the layout's name at the top, and the widget list](images/bookorbit-home/edit-page.png)

Any widget fits any slot: a bigger slot shows more of it. Changing layout keeps the
widgets in their order. If you come back to the first layout before saving, the page is
as it was. **Customize > Reset this page** brings back the page's original tiles.

### Choosing a shelf

The widget list has five kinds of shelf:

- **Discover**, **Recently added** and **Want to Read** list those shelves of your
  BookOrbit library.
- **Collection** and **SmartScope** open the list of your collections or SmartScopes, as
  **BookOrbit Sync > Home > Refresh lists** last fetched them. With an account, **Refresh
  lists** at the end of that list fetches them again.

The pages can list six different shelves at most, hidden pages included: that is what one
sync fetches. When you save a page with a shelf the reader has not fetched yet, Home
syncs straight away.

### Adding, renaming, moving and deleting pages

- **Add a page** puts a new page after the one on screen, up to five pages in all. It
  can start empty (it then opens in the editor), or like the original Library or
  Statistics page. The keyboard names it first; **Back** on the keyboard adds nothing.
- **Rename this page** opens the keyboard on the page's name. Clear the name to go back
  to the default one, which follows the reader's language.
- **Move this page left** / **Move this page right** put the page before or after the
  next page you can see. Customize then opens again on the same choice, so pressing
  **Confirm** again moves the page one more step. Home always stays first.
- **Delete this page** removes the page once you confirm (Cancel is selected first). A
  deleted Library or Statistics page can come back with **Add a page**.

Two pages cannot have the same name, whatever the case of the letters. A name another
page already has gets a number: a second "Library" becomes "Library 2". An unnamed empty
page is called "Page" and its number.

### Drawing your own layouts

**Customize > Layouts** lists the layouts you drew, up to five, then **New layout**,
which starts from the layout of the page on screen.

1. The page becomes the grid of 24 cells, 4 across and 6 down, with your layout's tiles
   drawn on it.
2. Move over the cells with the four buttons, or tap a cell.
3. **Confirm** opens the tile sizes: 1×1, 2×1, 4×1, 2×2 and 4×2, plus **Remove the tile**
   when the cell has one.
4. The new tile starts on the selected cell and replaces the tiles it overlaps. It moves
   back inside the grid if it would pass the right or bottom edge.
5. **Back**, or **Done** on touch devices, saves the layout.

![Drawing a layout: a row of a 1×1, a 2×1 and a 1×1 above larger tiles, with the tile sizes list open](images/bookorbit-home/draw-layout.png)

A tile can start on any column it fits from, so a row can hold a 1×1, a 2×1 and another
1×1. Cells can stay empty, and a layout holds up to 16 tiles. Your layouts come after the
eleven built-in ones in **Edit this page**. If you change a layout that pages use, those
pages lose the widgets of the slots it no longer has.

Selecting one of your layouts in **Layouts** offers:

- **Edit its tiles** opens it in the grid again.
- **Rename this layout** opens the keyboard. A layout is called "Custom" and its number
  until you name it. A name that a built-in layout or another of yours already has gets
  a number, for example "Mosaic 2".
- **Delete this layout** frees its place. It refuses while a page uses the layout.

### Restoring the default pages

**Customize > Restore the default pages** brings back Home, Library and Statistics as
they first were, and deletes your layouts. It asks first, with Cancel selected, and only
shows once something has changed.

## Customizing from the web portal

The web portal edits the same pages from a computer or phone, with a bigger view and a
preview drawn by the reader itself.

1. On the reader, open **File Transfer** and choose **Join a Network** (or **Create
   Hotspot** when no Wi-Fi network is at hand).
2. Open the address the reader shows, for example `http://crosspoint.local/`, in a
   browser on the same network.
3. Open the **Home Screen** tab.

![The Home Screen tab: page tabs, the drawn layouts to choose from, a list per slot, and the reader's preview of the page](images/bookorbit-home/portal.png)

- **Pages**: the tabs at the top select a page. **Add page** adds one after it, from the
  template and name next to the button.
  - Next to the selected page's **Name** field, **←** and **→** move it, and **Delete
    page** removes it.
  - **Reset to …** brings back its original tiles.
- **Layout**: every layout is drawn, so you can see its tiles before choosing it.
- **Widgets**: one list per slot. Shelves show your collections and SmartScopes by name.
  **Refresh lists** fetches them from the BookOrbit server again. It needs the reader to
  have joined a Wi-Fi network; a hotspot cannot reach the server.
- **Preview**: a moment after each change, the reader draws the page with its own data
  and sends it to the browser.
- **Your layouts**: **New layout** starts from an empty grid.
  - Select a cell, then the size of the tile that starts there. **Remove the tile**,
    **Clear** and **Delete layout** take tiles away.
  - Name the layout in the **Name** field.

![Drawing a layout in the portal: the grid with its tiles, the size buttons and the layout's name](images/bookorbit-home/portal-layouts.png)

Nothing changes on the reader until you press **Save**, which writes every page and layout
at once. Home shows them the next time it opens.

**Restore defaults**, next to Save, puts the editor back to the default three pages
without your layouts. Save to keep that.

A name another page or layout already has turns its field red, and the message says
which page or layout has it. Save refuses until you rename one of them. The preview still
draws the page, so you can try names out.

## Layouts

Eleven layouts come with the theme. The first three are those of the default pages.
**Statistics, wide** is the Statistics layout without the badge slot.

![The eleven built-in layouts: Home, Library, Statistics, Reading, Statistics wide, Mosaic, Dashboard, Magazine, Columns, Bands and Compact](images/bookorbit-home/layouts.png)

## Widgets

Every widget comes in five sizes: 1×1, 2×1, 4×1, 2×2 and 4×2. A small tile keeps the
essentials, and a large one adds details: a cover, a chart, more books.

| Widget | Shows |
| --- | --- |
| Current book | The book being read: its cover and progress, then its title, author and time left as the tile grows. |
| Also reading | The other books being read, on the card first, then those the server knows you are reading elsewhere. |
| Finish by | When the current book should be finished, at your pace of the last two weeks. |
| Highlight of the day | The server's highlight of the day and its book. |
| Streak | The days read in a row: the last seven as dots, the last weeks as a calendar. |
| This week | The minutes read on each of the last seven days. |
| Yearly goal | Your BookOrbit yearly goal and the pace toward it, or the books finished on the device without one. |
| Year in reading | The year as one square a day, darker for more reading. |
| Moments | When in the day you read: morning, afternoon, evening and night. |
| Days | On which days of the week you read. |
| Records | Your all-time reading time, pages, books finished and best streak. |
| Activity | How you read: sessions, their length, your pace and the days read. |
| Next badge | The server's next badge and how far along you are. |
| Discover, Recently added, Want to Read, Collection, SmartScope | A shelf of your BookOrbit library, with its covers. |
| Catalog | The server's catalog, with links to its authors and series in the larger sizes. |
| Authors / Series | The catalog's authors or series, to browse. |
| On card | The books on the card, how many came from the catalog, and how full the card is. |
| BookOrbit | When the reader last synced; selecting it syncs. Without an account, it opens the Library. |

The statistics widgets use the reading recorded on the device, and the server's numbers
once a sync has brought them. The server-only widgets (Highlight of the day, Next badge,
shelves, Catalog, Authors, Series) need a BookOrbit account.

## Limits

| | At most |
| --- | --- |
| Pages | 5, Home included |
| Layouts of your own | 5 |
| Tiles in a layout | 16 |
| Different shelves on all pages together | 6 |
| Page or layout name | 23 bytes (fewer characters with accents or non-Latin scripts) |

The web portal's **Home Screen** tab has English labels, but the reader supplies the
names of pages, widgets and shelves in its own language. On the reader, the Customize
menus follow the reader's language, except in Belarusian, Bulgarian, Kazakh, Persian,
Russian and Ukrainian. Their language packs are at the reader's 64 KB limit, so the menus
behind the **Customize** entry are in English. In Ukrainian that entry is in English too,
and in Bulgarian the whole Home theme is.

## Where the data comes from

Opening Home never uses the network. It draws from what is on the SD card:

- the books you read;
- the statistics recorded on the device;
- a snapshot of your BookOrbit data.

**Sync on Sleep**, **BookOrbit Sync** or selecting the BookOrbit tile refreshes the
snapshot: the goal, the badge, the highlight, the shelves and their covers, and reading from
your other devices. All three run the same sync: the book you last had open first, then the
snapshot. If the book could not be synced, the snapshot stays as it was until the next sync,
so the tile's age still tells you when a sync last went through. The tile then brings you
back to Home, and BookOrbit Sync to the book. Reading on
the device counts straight away. Once a sync has sent it to BookOrbit, the next refresh shows
the server's own numbers.

The same sync marks as finished the books of your history, downloaded from the catalog,
that BookOrbit lists as read: books you finished on another device. Each is treated as if
you had finished it on the reader: Home shows it at 100%, and **Clear Finished Books from
History** and **Move Finished Books to Read Folder** apply to it. It counts toward the
finished books of the device you read it on, not the reader's. A book you then mark
unfinished on the reader stays unfinished until you finish it again, on any device.

Covers drawn at a new size are prepared when you save a page, without the network. A
cover the reader has not fetched yet comes with the next sync.

The pages and layouts are saved in `/.crosspoint/bookorbit_home_pages.bin` on the SD card.
Deleting that file has the same effect as **Restore the default pages**. See
[File Formats](./file-formats.md) for its layout.

## Troubleshooting

- **The Library page is missing.** It needs a BookOrbit account and a first sync: select
  the BookOrbit tile on Home.
- **The Statistics page is missing.** Turn on **Track Reading Stats**.
- **A shelf shows no covers.** The shelf has not been fetched yet. Select the BookOrbit
  tile, or wait for the next Sync on Sleep.
- **A collection or SmartScope is not in the list.** Use **Refresh lists**, at the end of
  that list on the reader, or in the portal while the reader has joined a Wi-Fi network.
- **"At most 6 different shelves".** Your pages already list six different shelves.
  Replace one, or delete a page that lists one.
- **"A page uses this layout".** Give that page another layout first, then delete the
  layout.
- **The portal says the device uses another theme.** The pages are still saved, but they
  only show once **Settings > Display > UI Theme** is BookOrbit.
- **The portal's preview says there is not enough memory.** Try again in a moment. The
  reader draws the preview while its Wi-Fi is on, with little memory to spare on the X3
  and X4. Saving does not need the preview.
