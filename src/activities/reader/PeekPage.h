#pragma once

#include <cstdint>
#include <string>

// Peek Page (this fork): one page per book, such as a map, a cast list or a glossary,
// pinned from the reader menu's Location tab and opened with one press of the Peek Page
// shortcut. The pin is stored like a bookmark (chapter, position inside the chapter and
// the paragraph anchor), so it survives a font or margin change. The way back is the
// footnote return stack (EpubLinkReturnState): a peek pushes the reading spot and Back,
// or the shortcut again, pops it. Only the pin is saved here, in the book's state dir
// (BookContentId::bookStateDir) as peek_page.bin, so clearing the book's cache keeps it.
namespace PeekPage {

struct Pin {
  bool valid = false;
  uint16_t spineIndex = 0;
  // Page / chapter page count when it was pinned, as Bookmark::progress.
  float progress = 0.0f;
  // 1-based paragraph anchor from the section cache; UINT16_MAX when unknown.
  uint16_t paragraphIndex = UINT16_MAX;
};

constexpr char FILE_NAME[] = "/peek_page.bin";

// Reads the book's pin. A missing or damaged file reads as no pin.
Pin load(const std::string& stateDir, int spineCount);
// Saves the pin, or removes the file for an invalid one. False when the card refused.
bool save(const std::string& stateDir, const Pin& pin);

}  // namespace PeekPage
