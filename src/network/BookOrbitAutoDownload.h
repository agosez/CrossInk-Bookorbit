#pragma once

#include <cstddef>

/**
 * Download Missing Books (Settings > BookOrbit Sync): during each sleep sync, the whole
 * BookOrbit library, newest first, and every EPUB of it not on the card, downloaded where a
 * catalog download would put it. No count per sleep: it stops when the card would drop below
 * 512 MB free, the battery is under 15% with no charger, the heap runs low, or a wake press.
 *
 * Books deleted from the card stay deleted: every book seen on the card is remembered in
 * /.crosspoint/bookorbit_auto_download.bin and never downloaded again by this. The catalog
 * still downloads one on request. Turning the setting off and on forgets the list.
 */
namespace BookOrbitAutoDownload {

struct Summary {
  size_t listed = 0;      // EPUBs in the library
  size_t downloaded = 0;  // new on the card
  bool complete = false;  // nothing missing is left for a later sleep
};

// With Wi-Fi up and the device scan done. stop() is polled between books and during each.
Summary run(bool (*stop)());

// The setting changed: books seen so far count as never seen.
void forget();

}  // namespace BookOrbitAutoDownload
