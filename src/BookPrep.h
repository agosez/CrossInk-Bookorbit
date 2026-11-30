#pragma once

class Epub;
class GfxRenderer;

// Getting books ready before they are opened or shown (this fork's speed work):
// the BookOrbit Home's cover thumbs, and for new downloads their book.bin and CSS,
// so neither the reader nor Home stops on a "Loading" popup for them.
namespace BookPrep {

// The two sizes the BookOrbit Home draws a book's cover at: the current book (hero) and
// a row of the other books. Home is always portrait, so they are worked out in portrait
// whatever the caller's orientation. Call with the render lock held (or before the render
// task runs): the orientation changes for the duration.
struct HomeCoverSizes {
  int heroWidth = 0;
  int heroHeight = 0;
  int rowWidth = 0;
  int rowHeight = 0;
};
HomeCoverSizes homeCoverSize(GfxRenderer& renderer);

// True when both of the book's Home thumbs are on the card.
bool hasHomeCovers(const Epub& epub, const HomeCoverSizes& sizes);
// Makes the Home thumbs the book lacks; the EPUB must be loaded. False when one could
// not be made.
bool makeHomeCovers(const Epub& epub, GfxRenderer& renderer, const HomeCoverSizes& sizes);

// The sleep sync, after Download Missing Books: the five newest downloads get their
// book.bin, CSS and Home thumbs. stop() is polled between books.
void prepareNewBooks(GfxRenderer& renderer, bool (*stop)());

}  // namespace BookPrep
