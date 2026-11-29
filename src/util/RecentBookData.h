#pragma once

#include <string>

#include "activities/reader/BookReadingStats.h"

struct RecentBook;

// What a recent book's cache says about the reading, as Home shows it: shared by Home and
// the portal's preview of the BookOrbit Home.
namespace RecentBookData {

// The book's cache directory; empty for a format without one.
std::string cachePath(const RecentBook& book);

// Stats left out of tracking keep only the pace, which the time left needs.
BookReadingStats visibleStats(const RecentBook& book, BookReadingStats stats);
BookReadingStats loadStats(const RecentBook& book);
float loadProgress(const RecentBook& book);

// The chapter the EPUB was left on, from its cache; empty when unknown. Never parses the
// book.
std::string loadEpubChapterTitle(const RecentBook& book);

}  // namespace RecentBookData
