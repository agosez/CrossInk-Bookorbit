#pragma once

// The app deliberately has a build-time touch capability, separate from a
// runtime probe. Button-only images must not retain the touch UI merely because
// the shared source tree also builds for Sticky.
#ifndef CROSSINK_APP_CAP_TOUCH
#error "Define CROSSINK_APP_CAP_TOUCH as 0 or 1 in the PlatformIO environment"
#endif

#if CROSSINK_APP_CAP_TOUCH != 0 && CROSSINK_APP_CAP_TOUCH != 1
#error "CROSSINK_APP_CAP_TOUCH must be 0 or 1"
#endif

#ifndef CROSSINK_APP_CAP_USB_DRIVE
#error "Define CROSSINK_APP_CAP_USB_DRIVE as 0 or 1 in the PlatformIO environment"
#endif

#if CROSSINK_APP_CAP_USB_DRIVE != 0 && CROSSINK_APP_CAP_USB_DRIVE != 1
#error "CROSSINK_APP_CAP_USB_DRIVE must be 0 or 1"
#endif

// The OPDS browser, its server settings and its /api/opds web endpoints. On by default;
// this fork's X3/X4 builds turn it off to fit the C3 app partition (platformio.ini).
// Only the entry points are guarded: with them gone, the linker drops the OPDS code,
// and saved servers stay on the card for a build that has OPDS again.
#ifndef CROSSINK_APP_CAP_OPDS
#define CROSSINK_APP_CAP_OPDS 1
#endif

#if CROSSINK_APP_CAP_OPDS != 0 && CROSSINK_APP_CAP_OPDS != 1
#error "CROSSINK_APP_CAP_OPDS must be 0 or 1"
#endif

// Native simulator BoardConfig intentionally exposes only simulated runtime
// profiles, so keep this firmware-image identity available at the app layer.
#if defined(FREEINK_DEVICE_X4CLASSIC) && FREEINK_DEVICE_X4CLASSIC
#define CROSSINK_APP_DEVICE_X4CLASSIC 1
#else
#define CROSSINK_APP_DEVICE_X4CLASSIC 0
#endif

// Native simulator BoardConfig deliberately has no FREEINK_CAP_TOUCH macro.
// Firmware builds must keep the app and SDK capability selections in lockstep.
#if !defined(SIMULATOR)
#include <BoardConfig.h>
#if CROSSINK_APP_CAP_TOUCH != FREEINK_CAP_TOUCH
#error "CROSSINK_APP_CAP_TOUCH must match FREEINK_CAP_TOUCH"
#endif
#if CROSSINK_APP_CAP_USB_DRIVE != FREEINK_CAP_USB_MSC
#error "CROSSINK_APP_CAP_USB_DRIVE must match FREEINK_CAP_USB_MSC"
#endif
#endif

// Every button-only reader uses the full-screen menu and its bounded sample preview.
#define CROSSINK_APP_READER_SAMPLE_PREVIEW (!CROSSINK_APP_CAP_TOUCH)

// Wi-Fi at Home: the radio joins a saved network in the background on Home and the other
// non-reading screens, and the web page answers there (src/network/HomeWifi.*). The PSRAM
// boards only: the C3 cannot hold the Wi-Fi driver and the web server beside the app.
#include <BoardConfig.h>
#define CROSSINK_APP_HOME_WIFI (!FREEINK_MCU_C3)

// The sleep sync also brings the recent books' positions up to date, newest save winning,
// and a book opened with Wi-Fi at Home up pulls its position first
// (BookOrbitRecentBooksSync). Each book loads its EPUB beside the TLS session: PSRAM boards.
#define CROSSINK_APP_SYNC_RECENT_BOOKS (!FREEINK_MCU_C3)

// The BookOrbit Home's "Just downloaded" shelf, the books Download Missing Books brought to
// the card, takes the place of "Recently added" (BookOrbitHomeShelfSource.h). PSRAM boards.
#define CROSSINK_APP_NEW_BOOKS_SHELF (!FREEINK_MCU_C3)

// Catalog downloads run in the background while the catalog stays usable, and a BookOrbit
// Home shelf's with Wi-Fi at Home up (BookOrbitBackgroundDownloads): a second TLS session
// beside the catalog's. PSRAM boards; the C3 restarts into a download boot instead.
#define CROSSINK_APP_BACKGROUND_DOWNLOADS (!FREEINK_MCU_C3)

// The sleep sync checks Joy's latest release quietly (UpdateNotice), and Home offers a newer
// build once in a small popup (UpdateNoticeActivity). A second TLS session in the sleep sync
// beside BookOrbit's work: PSRAM boards.
#define CROSSINK_APP_SLEEP_UPDATE_CHECK (!FREEINK_MCU_C3)

// Book ratings (spec Phase O1): the end-of-book screen's star row, sent to BookOrbit by the
// sleep sync (BookRatings). Network work beside BookOrbit's other sync steps: PSRAM boards.
#define CROSSINK_APP_BOOK_RATINGS (!FREEINK_MCU_C3)

// Instant Wake (Settings > System > Device > Instant Wake): a sleep ends in light sleep for
// the chosen minutes, so a Power press wakes the running device in place, and only then
// does it finish the sleep as usual (sleep sync, deep sleep). X4 Classic and its simulator.
#if CROSSINK_APP_DEVICE_X4CLASSIC || defined(SIMULATOR_DEVICE_X4_CLASSIC)
#define CROSSINK_APP_INSTANT_WAKE 1
#else
#define CROSSINK_APP_INSTANT_WAKE 0
#endif

// Sync While Asleep (Settings > BookOrbit Sync, BookOrbitSleepSyncRepeat.h): the deep sleep
// that ends a sleep sync wakes on a timer for the next one. Needs the battery latch held and
// the RTC timer running through deep sleep: X4 Classic. Its simulator shows the setting and
// logs the timer it would arm.
#if CROSSINK_APP_DEVICE_X4CLASSIC || defined(SIMULATOR_DEVICE_X4_CLASSIC)
#define CROSSINK_APP_SLEEP_SYNC_REPEAT 1
#else
#define CROSSINK_APP_SLEEP_SYNC_REPEAT 0
#endif
