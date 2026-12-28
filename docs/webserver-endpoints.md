# Webserver Endpoints

This document describes the HTTP, WebSocket, WebDAV, and discovery endpoints
available while CrossInk is in File Transfer or Calibre Wireless mode.

- HTTP server: port 80
- WebSocket upload server: port 81
- UDP discovery listener: port 8134
- WebDAV: port 80, handled by the same HTTP server

Examples use `crosspoint.local`. If mDNS does not resolve on your network, use
the IP address shown on the device screen.

## HTTP Pages

| Method | Path | Purpose |
|--------|------|---------|
| `GET` | `/` | Home/status page |
| `GET` | `/files` | File manager page |
| `GET` | `/settings` | Web settings page |
| `GET` | `/plugins` | Installed plugins and browser settings |
| `GET` | `/plugins-run` | Plugin job runner (requires enabled plugins) |
| `GET` | `/js/plugin-host.js` | CrossPoint-compatible plugin host; `/plugin-host.js` remains an alias |
| `GET` | `/fonts` | SD-card font manager page |
| `GET` | `/home-pages` | BookOrbit Home pages and layouts editor |
| `GET` | `/js/jszip.min.js` | JavaScript asset used by the file manager |

## Device Status

### `GET /api/status`

```bash
curl http://crosspoint.local/api/status
```

Response:

```json
{
  "version": "1.0.0",
  "ip": "192.168.1.100",
  "mode": "STA",
  "rssi": -45,
  "freeHeap": 123456,
  "uptime": 3600,
  "device": "X4",
  "embeddedFonts": false,
  "serial": "Not found"
}
```

| Field | Type | Description |
|-------|------|-------------|
| `version` | string | Firmware version |
| `ip` | string | Device IP address |
| `mode` | string | `"STA"` for joined Wi-Fi or `"AP"` for hotspot mode |
| `rssi` | number | Wi-Fi RSSI in dBm; `0` in AP mode |
| `freeHeap` | number | Free heap in bytes |
| `uptime` | number | Seconds since boot |
| `device` | string | `"X3"` or `"X4"` hardware detection, or the board name |
| `embeddedFonts` | boolean | Whether the firmware supports EPUB publisher fonts. File Manager keeps embedded fonts by default only when this is true; a remembered or manual upload choice takes precedence. |
| `serial` | string | Device serial number from eFuse, or `"Not found"` when unavailable |

## File Management

### `GET /api/files`

Lists files and folders under a directory.

```bash
curl "http://crosspoint.local/api/files?path=/Books"
```

Query parameters:

| Parameter | Required | Default | Description |
|-----------|----------|---------|-------------|
| `path` | No | `/` | Directory to list |

Response:

```json
[
  {"name":"MyBook.epub","size":1234567,"isDirectory":false,"isEpub":true},
  {"name":"Notes","size":0,"isDirectory":true,"isEpub":false}
]
```

Hidden dotfiles are omitted unless the device setting `showHiddenFiles` is
enabled. `System Volume Information` and `XTCache` are always hidden/protected.

### `GET /download`

Downloads a file from the SD card.

```bash
curl -OJ "http://crosspoint.local/download?path=/Books/MyBook.epub"
```

Query parameters:

| Parameter | Required | Description |
|-----------|----------|-------------|
| `path` | Yes | File path to download |

Protected dotfiles, `System Volume Information`, and `XTCache` cannot be
downloaded. EPUB files are served as `application/epub+zip`; other files use
`application/octet-stream`.

### `POST /upload`

Uploads a file with HTTP multipart form data.

```bash
curl -X POST -F "file=@mybook.epub" "http://crosspoint.local/upload?path=/Books"
```

Query parameters:

| Parameter | Required | Default | Description |
|-----------|----------|---------|-------------|
| `path` | No | `/` | Destination directory |

Successful response:

```text
File uploaded successfully: mybook.epub
```

Notes:

- Existing files with the same name are overwritten.
- EPUB cache data for the uploaded path is cleared after a successful upload.
- HTTP upload uses a 4 KB write buffer before flushing to the SD card.

### `POST /mkdir`

Creates a folder.

```bash
curl -X POST -d "name=NewFolder&path=/" http://crosspoint.local/mkdir
```

Form parameters:

| Parameter | Required | Default | Description |
|-----------|----------|---------|-------------|
| `name` | Yes | - | New folder name |
| `path` | No | `/` | Parent folder |

### `POST /rename`

Renames a file.

```bash
curl -X POST -d "path=/Books/old.epub&name=new.epub" http://crosspoint.local/rename
```

Form parameters:

| Parameter | Required | Description |
|-----------|----------|-------------|
| `path` | Yes | Existing file path |
| `name` | Yes | New file name, not a path |

Only files can be renamed through this endpoint. The old EPUB cache path is
cleared before the rename.

### `POST /move`

Moves a file into an existing folder.

```bash
curl -X POST -d "path=/Books/mybook.epub&dest=/Read" http://crosspoint.local/move
```

Form parameters:

| Parameter | Required | Description |
|-----------|----------|-------------|
| `path` | Yes | Existing file path |
| `dest` | Yes | Existing destination folder |

Only files can be moved through this endpoint. The old EPUB cache path is
cleared before the move.

### `POST /delete`

Deletes one or more files or empty folders.

```bash
curl -X POST -d "path=/Books/mybook.epub" http://crosspoint.local/delete
curl -X POST -d 'paths=["/Books/old.epub","/OldFolder"]' http://crosspoint.local/delete
```

Form parameters:

| Parameter | Required | Description |
|-----------|----------|-------------|
| `path` | Yes, unless `paths` is provided | Single path to delete |
| `paths` | Yes, unless `path` is provided | JSON array of paths to delete |

Hidden and system items are protected while **Show Hidden Files** is off.
Non-empty folders are rejected. EPUB cache data for deleted files is cleared.

## Settings API

### `GET /api/settings`

Returns a streamed JSON array of editable settings. Each item contains common
fields plus type-specific fields.

```bash
curl http://crosspoint.local/api/settings
```

Example item:

```json
{
  "key": "fontSize",
  "name": "Font Size",
  "category": "Reader",
  "type": "enum",
  "value": 1,
  "options": ["10 pt", "12 pt", "14 pt", "16 pt"]
}
```

Types:

| Type | Extra fields |
|------|--------------|
| `toggle` | `value` (`0` or `1`) |
| `enum` | `value`, `options` |
| `value` | `value`, `min`, `max`, `step` |
| `string` | `value` |

The font-family setting includes SD-card font families when they are installed.
For enum settings, `value` is the selected option's display index in the
returned `options` array. It is not necessarily the raw firmware enum value.

### `POST /api/settings`

Applies a partial settings update from a JSON object.

```bash
curl -X POST \
  -H "Content-Type: application/json" \
  -d '{"fontSize":2,"showHiddenFiles":1}' \
  http://crosspoint.local/api/settings
```

Successful response:

```text
Applied 2 setting(s)
```

## Font Management API

### `GET /api/fonts`

Lists installed SD-card font families.

```bash
curl http://crosspoint.local/api/fonts
```

Response:

```json
{
  "maxFamilies": 128,
  "families": [
    {
      "name": "Literata",
      "sizes": [12, 14, 16, 18],
      "files": [
        {"name": "Literata_12.cpfont", "size": 123456}
      ]
    }
  ]
}
```

### `POST /api/fonts/upload`

Uploads one `.cpfont` file into a family folder.

```bash
curl -X POST \
  -F "family=Literata" \
  -F "file=@Literata_12.cpfont" \
  http://crosspoint.local/api/fonts/upload
```

The handler validates the family name, `.cpfont` filename, and `CPFONT` magic
bytes before accepting the file.

Successful response:

```json
{"ok":true}
```

### `POST /api/fonts/delete`

Deletes an installed font family.

```bash
curl -X POST \
  -H "Content-Type: application/json" \
  -d '{"family":"Literata"}' \
  http://crosspoint.local/api/fonts/delete
```

Successful response:

```json
{"ok":true}
```

## BookOrbit Home API

The pages of the BookOrbit theme's Home screen and the layouts drawn on the device,
as `/.crosspoint/bookorbit_home_pages.bin` holds them (see
[file formats](./file-formats.md)). Every name comes from the firmware, in the
reader's language.

### `GET /api/home-pages`

The pages, each as Home shows it now: its template (0 Home, 1 Library,
2 Statistics, 3 empty), whether it is customised, its own name (empty for the
template's), its layout (0 to 10 built in, 128 to 132 custom) and the widget of
each of the layout's slots, with its source for a shelf. Then each template's
screen (`defaults`), the built-in layouts' names and tiles, the five custom layouts'
own names (empty for "Custom" and its number) and tiles (none when free), the widgets, the kinds of shelves, the collections and
SmartScopes the last refresh of the lists saved, and the limits.

```json
{
  "theme": true,
  "preview": true,
  "refresh": true,
  "limits": {"pages": 5, "slots": 16, "name": 23},
  "shelfWidget": 14,
  "pages": [
    {"template": 0, "custom": false, "name": "", "layout": 0,
     "slots": [{"w": 1}, {"w": 3}, {"w": 4}, {"w": 5}, {"w": 19}, {"w": 2}]},
    {"template": 3, "custom": true, "name": "Weekend", "layout": 128,
     "slots": [{"w": 3}, {"w": 14, "s": {"k": 3, "i": "12", "n": "Holidays"}}]}
  ],
  "defaults": [{"layout": 0, "slots": []}],
  "builtIn": [{"name": "Home", "tiles": [[0, 0, 4, 2], [0, 2, 2, 1]]}],
  "layouts": [{"name": "Two bands", "tiles": [[0, 0, 4, 2], [0, 2, 4, 2]]},
              {"name": "", "tiles": []}],
  "widgets": [{"id": 0, "name": "Empty"}, {"id": 1, "name": "Current book"}],
  "shelfKinds": ["Discover", "Recently added", "Want to Read", "Collection", "SmartScope"],
  "options": [{"k": 3, "i": "12", "n": "Holidays"}],
  "templates": ["Home", "Library", "Statistics", "Empty page"],
  "pageFormat": "Page %d",
  "customFormat": "Custom %d"
}
```

A tile is `[column, row, columns, rows]` on the 4 × 6 grid. `preview` is false where
the server cannot draw one (Calibre Wireless). `refresh` is false without a BookOrbit
account, or when the reader is its own hotspot.

### `POST /api/home-pages`

Saves the pages and custom layouts whole, in the shape above: each page with
`template`, `custom`, `name`, and for a customised page `layout` and `slots`; then
`layouts`, each with its `name` and `tiles`, in their order: the pages are saved in
the order given. The reader checks them by its own rules first and answers `400`
with the rule broken: one to five pages with Home first, tiles of the five sizes
inside the grid without overlap, 16 tiles at most, known layouts and widgets,
six different shelves at most, and names apart. No two pages may show the same
name, and no custom layout the name of a built-in one or of another custom one,
"Custom" and the number of a free one included; names match whatever the case of
their ASCII letters. A layout without tiles is free and loses its name. Shelves new
to the Home are fetched the next time Home opens.

```bash
curl -X POST -H "Content-Type: application/json" \
  -d '{"pages":[{"template":0,"custom":false,"name":""}],"layouts":[]}' \
  http://crosspoint.local/api/home-pages
```

### `POST /api/home-pages/preview?page=N`

Draws page `N` of the pages in the body, which takes the same shape and is not
saved, names apart or not, with the reader's own code and data, and answers it as a 1-bit BMP of the
panel. The screen keeps showing the transfer screen. `503` when the reader lacks
the memory for it, `423` during a WebSocket upload.

### `POST /api/home-pages/refresh-lists`

Fetches the collections and SmartScopes from the BookOrbit server again and saves
them, as **Refresh lists** does on the reader, then answers them as `options` above:
`{"options": [{"k": 3, "i": "12", "n": "Holidays"}]}`. The reader pauses its
WebSocket upload server and discovery during the request. `409` without a BookOrbit
account, `502` when the server does not answer, `503` when the reader is its own
hotspot or lacks the memory for a TLS session beside the web server (refresh the
lists on the reader then), `423` during a WebSocket upload.

## OPDS Server API

This fork's Xteink X3/X4 firmware has no OPDS browser, so these endpoints answer 404 there and the web settings page leaves its OPDS section out.

### `GET /api/opds`

Lists saved OPDS servers. Passwords are never returned.

```bash
curl http://crosspoint.local/api/opds
```

Response:

```json
[
  {
    "index": 0,
    "name": "My Catalog",
    "url": "http://calibre.local:8080/opds",
    "username": "reader",
    "filenameFormat": "author_title",
    "hasPassword": true
  }
]
```

### `POST /api/opds`

Adds or updates an OPDS server. Include `index` to update an existing entry.
If `password` or `filenameFormat` is omitted during an update, the existing value
is preserved. `filenameFormat` is either `author_title` (the default) or
`title_author`.

```bash
curl -X POST \
  -H "Content-Type: application/json" \
  -d '{"name":"My Catalog","url":"http://calibre.local:8080/opds","username":"reader","password":"secret"}' \
  http://crosspoint.local/api/opds
```

The `downloadFolder` field is returned by `GET /api/opds` and accepted by `POST /api/opds`:

- Missing on an update: preserve the saved override for compatibility with older clients.
- Empty string: use the shared `opdsDownloadFolder` setting.
- `/`: explicitly use SD root.
- Another path, such as `/Books/Calibre`: use that folder. Paths are normalized and limited to 63 UTF-8 bytes; invalid values or non-string fields return HTTP 400.

Updates that cannot be persisted return HTTP 500. The shared default is still available through `/api/settings` under the unchanged `opdsDownloadFolder` key; blank means SD root.

### `POST /api/opds/delete`

Deletes an OPDS server by index.

```bash
curl -X POST \
  -H "Content-Type: application/json" \
  -d '{"index":0}' \
  http://crosspoint.local/api/opds/delete
```

## Wi-Fi Credential API

### `GET /api/wifi`

Lists saved Wi-Fi networks. Passwords are never returned.

```bash
curl http://crosspoint.local/api/wifi
```

Response:

```json
[
  {
    "index": 0,
    "ssid": "HomeWiFi",
    "hasPassword": true,
    "isLastConnected": true
  }
]
```

### `POST /api/wifi`

Adds or updates a saved Wi-Fi network. Include `index` to update an existing
entry. If `password` is omitted during an update, the existing password is
preserved.

```bash
curl -X POST \
  -H "Content-Type: application/json" \
  -d '{"ssid":"HomeWiFi","password":"secret"}' \
  http://crosspoint.local/api/wifi
```

### `POST /api/wifi/delete`

Deletes a saved Wi-Fi network by index.

```bash
curl -X POST \
  -H "Content-Type: application/json" \
  -d '{"index":0}' \
  http://crosspoint.local/api/wifi/delete
```

## WebSocket Upload

### Port 81

The WebSocket path is used for fast binary uploads from the file manager and
Calibre plugin workflows.

Connection:

```text
ws://crosspoint.local:81/
```

Protocol:

1. Client sends text: `START:<filename>:<size>:<path>`
2. Server replies `READY`
3. Client sends binary chunks
4. Server sends `PROGRESS:<received>:<total>` every 64 KB or at completion
5. Server sends `DONE` when complete or `ERROR:<message>` on failure

Example session:

```text
Client -> START:mybook.epub:1234567:/Books
Server -> READY
Client -> [binary chunk]
Server -> PROGRESS:65536:1234567
...
Server -> DONE
```

Error messages include:

| Message | Cause |
|---------|-------|
| `ERROR:Upload already in progress` | A second upload was started before the first completed |
| `ERROR:Invalid START format` | Malformed START message or invalid size token |
| `ERROR:Failed to create file` | Destination file could not be opened |
| `ERROR:No upload in progress` | Binary data arrived without a matching START |
| `ERROR:Upload overflow` | Client sent more bytes than declared |
| `ERROR:Write failed - disk full?` | SD write failed |

Incomplete WebSocket uploads are deleted on disconnect or error.

## WebDAV

The same HTTP server registers a WebDAV-compatible handler for file manager clients.

Supported methods:

```text
OPTIONS, GET, HEAD, PUT, DELETE, PROPFIND, MKCOL, MOVE, COPY, LOCK, UNLOCK
```

Notes:

- `PUT` writes to a temporary `.davtmp` file first, then renames it into place.
- Protected paths are rejected.
- `LOCK` and `UNLOCK` are accepted for client compatibility only. The server
  does not implement full WebDAV Class 2 locking semantics such as persistent
  locks or lock discovery.

## UDP Discovery

The server listens on UDP port `8134`. When it receives the text payload
`hello`, it replies to the sender with:

```text
crosspoint (on <hostname>);81
```

The final field is the WebSocket upload port.

## Network Modes

### Station Mode (STA)

- Device joins an existing 2.4 GHz Wi-Fi network.
- `crosspoint.local` is advertised with mDNS when available.
- `/api/status` returns `"mode": "STA"` and RSSI in dBm.

### Access Point Mode (AP)

- Device creates an open hotspot named `CrossPoint-Reader`.
- The device shows a Wi-Fi QR code and URL QR code.
- The fallback IP is typically `192.168.4.1`.
- `/api/status` returns `"mode": "AP"` and `"rssi": 0`.

### Calibre Wireless

Calibre Wireless starts the same web server in STA mode and displays setup
instructions plus WebSocket upload progress on the device screen.

## Browser plugin downloads

### `POST /api/fetch`

Requires Plugins to be enabled. The JSON request accepts
`{plugin, url, dest, headers?, method?, body?, offset?, maxBytes?}`.
`method` defaults to `GET`; `POST`, `PUT`, `PATCH`, and `DELETE` are
also accepted. `body` is a string of at most 4 KiB. Only a bodyless `GET`
supports Range resumption and redirects. Other requests run once, without
following redirects or forwarding the request body to another origin.
For a non-2xx one-shot response, the JSON result may include a bounded
`body` excerpt from the upstream response.
`offset` is the number of bytes already staged (zero starts a new download).
`maxBytes`, when nonzero, limits a normal response segment to at most 4 MiB.
A resumed request sends HTTP Range. If the source replies with HTTP 200 instead
of honoring Range, the reader discards the staged prefix and streams that full
response from byte zero, bypassing the segment limit for this request. That
request can take longer than a normal segment.

The JSON result contains `{status, bytes, complete, total?}` on success. When
`complete` is false and there is no error, use `bytes` as the next `offset`.
Check the JSON body for errors even if the HTTP response is 200: long requests
may already have started a chunked response before a later failure. The existing
destination stays intact until the complete staged download is published.

## Plugin protected-book support

These endpoints require Plugins to be enabled.

- `GET /api/status?plugin=<name>` adds `deviceId`, a stable SHA-256 identifier
  derived from the device secret and lowercase plugin name (up to 64 bytes).
- `POST /api/crypto` accepts `{op, ...fields}` and returns base64 binary values.
  Supported operations are `random`, `sha1`, `sha256`, `aesenc`, `aesdec`,
  `rsadec`, `keygen`, `pubencrypt`, `sign`, and `pkcs12`, matching the upstream
  plugin contract. Request JSON is limited to 16 KiB.
- `POST /api/book-key` accepts `{path, key, expires}`. The key is base64 AES-128
  or AES-256 content-key bytes, the path is an allowed EPUB destination, and
  expiry is a nonnegative UTC epoch timestamp (zero for no expiry). Returns
  `{ok:true}` after device-bound wrapped-key publication.

See [Plugin Development Guide](development/plugin-development.md#protected-books) for clock, enrollment, and cache
limitations. These APIs do not transfer the internal device secret.
