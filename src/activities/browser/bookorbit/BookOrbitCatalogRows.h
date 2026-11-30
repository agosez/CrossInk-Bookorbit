#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "network/BookOrbitCatalogClient.h"

/** One row of the BookOrbit catalog's listings. */
struct BookOrbitCatalogEntry {
  enum class Type { SECTION, FACET_SECTION, FACET, BOOK };

  Type type;
  std::string title;
  std::string subtitle;  // author, for BOOK entries
  // Section id (SECTION/FACET_SECTION), facet entry id (FACET), or for a
  // BOOK the list section its listing's sort files it under (its series, the day it was
  // added), empty when that sort has none.
  std::string sectionId;
  std::string seriesId;  // numeric series id, for FACET entries of the series facet
  std::string path;      // SD path of a BOOK entry already on the device
  int64_t bookId = 0;
  bool onDevice = false;  // BOOK entries: a matching file already exists on the device (at `path`)
  uint16_t page = 0;      // listing page the row came from; 0 for the root
  // Length of `title` before its " (count)" badge, 0 when it has none. A listing opened
  // from the row is titled without it: its header counts what the listing holds.
  uint16_t badgeAt = 0;
};

/**
 * What each catalog listing's rows hold, made from what the server returned: the root's
 * sections with their counts, a facet listing's entries, and a server book list's books
 * with their on-device mark. The browser decides where the rows go (see
 * BookOrbitCatalogWindow); these say what is in them.
 */
namespace BookOrbitCatalogRows {

// Root sections that list facets (authors, series...) rather than books.
bool isFacetSection(const std::string& sectionId);

// A row's title without the count badge the root and facet listings give it.
std::string titleWithoutBadge(const BookOrbitCatalogEntry& entry);

// The root's rows, in this order: Continue Reading, All Books, Series and Authors as the
// server lists them (BookOrbitCatalogClient::ROOT_SECTIONS), then Want to Read when the
// server has that shelf.
constexpr size_t ROOT_ROWS = 5;

// The root: the root sections the server offers, in ROOT_SECTIONS order and badged with the
// counts the server gave (an older server without the dashboard gives none), then the
// want-to-read shelf when the server has one.
void appendRoot(std::vector<BookOrbitCatalogEntry>& rows, const std::vector<BookOrbitCatalogSection>& sections,
                const BookOrbitCatalogCounts& counts);

// The rows of a facet page and a server book page, each filled in place (see
// BookOrbitCatalogWindow::placePage) and taking the strings it is given. A book row's
// devicePath is where the book is on the card, empty when it is not (see
// BookOrbitCatalogDownload::findOnDevice(), which answers for a whole page).
void setFacet(BookOrbitCatalogEntry& entry, BookOrbitFacetEntry&& facet);
void setBook(BookOrbitCatalogEntry& entry, BookOrbitCatalogBook&& book, std::string&& devicePath);

// The book listing a facet row opens; facetSectionId is the facet listing's own section.
BookOrbitBookQuery facetBookQuery(const std::string& facetSectionId, const BookOrbitCatalogEntry& facet);

}  // namespace BookOrbitCatalogRows
