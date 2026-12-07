#pragma once

#include <memory>

#include "BookOrbitDeviceScan.h"
#include "BookOrbitFinishedSync.h"
#include "BookOrbitHomeStore.h"

class GfxRenderer;

/**
 * The BookOrbit Home's share of a sync, on the connection the book's sync leaves up: the
 * sleep sync (BookOrbitSleepSyncActivity) and the manual one (BookOrbitHomeRefreshActivity)
 * both end with it. With Wi-Fi up, refreshAndScan() replaces the Home snapshot and fetches
 * its covers, runs the card scan's online half (BookOrbitDeviceScan::run()), then asks which
 * Recent Books were read to the end elsewhere (BookOrbitFinishedSync). Once the caller has
 * taken Wi-Fi down, markFinishedBooks() finishes those, and decodeCovers() turns the fetched
 * covers into the BMPs Home draws.
 *
 * A refresh that fails leaves the scan, the finished books and the covers to the next sync:
 * the server or the connection is likely gone, and Home decodes the covers still waiting on
 * its own.
 */
class BookOrbitHomeSync {
 public:
  // cancelled, when set, is polled between the steps and inside them: true leaves the rest
  // to the next sync (the sleep sync's wake press).
  BookOrbitHomeSync(GfxRenderer& renderer, BookOrbitHomeStore::StopCheck cancelled);

  // Needs Wi-Fi up. scanProgress, when set, follows the scan for a screen. False when the
  // snapshot was not refreshed, which skips the scan.
  bool refreshAndScan(const BookOrbitDeviceScan::Progress* scanProgress = nullptr);
  // What the scan did: nothing when it did not run.
  const BookOrbitDeviceScan::Summary& scanSummary() const { return scan; }

  // With Wi-Fi down: marking a book finished may open its EPUB and move it to /Read, which
  // the loop task's stack cannot afford beside the TLS session.
  void markFinishedBooks();

  // With Wi-Fi down, which the JPEG decoder needs the heap of. Whether the refresh fetched
  // covers to decode, for a screen to announce the step.
  bool hasPendingCovers() const;
  void decodeCovers();

 private:
  bool stopped() const { return cancelled != nullptr && cancelled(); }

  GfxRenderer& renderer;
  BookOrbitHomeStore::StopCheck cancelled;
  // On the heap: the loop task's stack holds the TLS session.
  std::unique_ptr<BookOrbitHomeStore::CoverPlan> plan;
  bool refreshed = false;
  BookOrbitDeviceScan::Summary scan;
  BookOrbitFinishedSync finished;
};
