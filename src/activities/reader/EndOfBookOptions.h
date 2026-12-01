#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>

#include <array>
#include <atomic>
#include <string>
#include <vector>

class GfxRenderer;
class MappedInputManager;

// Shared End-of-Book next-book menu for the EPUB and XTC readers. Collects up to
// MAX_SUGGESTIONS sibling books once per reader session, handles the menu input, and
// draws the end screen. With no suggestions the end screen keeps its historical
// plain-title look and behavior.
//
// An EPUB with BookOrbit set up also gets this fork's "Rate this book" row (spec Phase O1)
// above the list: five stars, filled from the rating saved on the card, half a star at a
// time. The list's first row stays selected, so Confirm still opens it; the star row is the
// row before it (Up, or Left). There Left and Right take half a star away or add one (held,
// a whole star), a tap on a star's left half gives half that star, and Confirm saves the rating
// (BookRatings), which BookOrbit gets straight away on Wi-Fi or at the next sleep sync. A
// book already rated asks "You rated this book. Keep it?": Confirm on those stars keeps them.
class EndOfBookOptions {
 public:
  // GetNextInSeries: the next book of the series is not on the card; seriesName() and
  // seriesIndex() say which to fetch from BookOrbit.
  enum class Action { None, Redraw, OpenBook, GoHome, LastPage, GetNextInSeries };

  static constexpr size_t MAX_SUGGESTIONS = 3;

  explicit EndOfBookOptions(GfxRenderer& renderer);

  // Scans the book's folder for suggestions; no-op when already loaded. Call while
  // serialized by RenderLock. The loaded flag is the release/acquire publication point
  // that lets the other task read the finished list safely.
  void loadOnce(const std::string& currentBookPath);

  // True once the original folder scan has completed, including when it found no books.
  bool loaded() const;

  // True when the suggestion menu is showing and should own the reader's input.
  bool menuActive() const;

  // The finished book's series, for Action::GetNextInSeries.
  const std::string& seriesName() const { return series; }
  const std::string& seriesIndex() const { return seriesNumber; }

  // Menu input handling, following the standard list idiom: a tap on a row opens it
  // (or Home), side Up/Down and front Left/Right move the selection (wrapping),
  // Confirm opens the selection, and a short Back press returns to the last page of
  // the book. Fills openPath when the result is OpenBook. Returns Action::None when
  // nothing relevant was pressed; callers continue their normal input path (keeping
  // long-press Back to the file browser working).
  Action handleMenuInput(const MappedInputManager& input, std::string* openPath);

  // Draws the full end screen (plain title, or the suggestion menu) onto a cleared buffer.
  void render(GfxRenderer& renderer, const MappedInputManager& input);

 private:
  // FreeInkApp hosts the suggestion list (themed rows, touch routing); the title and
  // button hints stay on the legacy UITheme calls. 4 rows (3 suggestions + Home) is
  // the whole interaction surface; 2 handler slots give the row action headroom.
  using UiApp = freeink::ui::FreeInkApp<7, 2>;

  static void listScreen(UiApp::ScreenType& screen, void* user);
  static void onRowEvent(const freeink::ui::ActionEvent& event, void* user);
  void buildListScreen(UiApp::ScreenType& screen);

  GfxRenderer& renderer;
  std::string folder;
  // Written by the render task in loadOnce(), immutable afterwards; the main task only
  // reads it after isLoaded is observed true (acquire), so no further locking is needed.
  std::vector<std::string> names;
  // Built once with the suggestions so render() does not allocate on each e-ink refresh.
  std::vector<std::string> rowLabels;
  std::array<freeink::ui::ListItem, MAX_SUGGESTIONS + 2> rowItems{};
  uint16_t rowCount = 0;
  // Input updates may overlap a repaint on the render task.
  std::atomic<int> selector{0};
  std::atomic<bool> isLoaded{false};

  freeink::ui::GfxRendererTarget uiTarget;  // must precede `app`: the app holds a reference to it
  UiApp app;
  // render() rebuilds the app's interaction table; handleMenuInput() only routes touch
  // snapshots against it while this is true (the two run on different tasks).
  std::atomic<bool> uiReady{false};

  // The star row (Phase O1): shown, the stars picked, and whether they are the saved rating.
  // selector is -1 while the star row has the focus. The stars are drawn, not text: the UI
  // fonts carry no star glyph.
  bool ratingShown = false;
  std::atomic<uint8_t> quarters{0};  // the picked rating, in quarter stars
  std::atomic<bool> starsSaved{false};
  // A book already rated (here, in the Library, or in BookOrbit): the row asks whether to keep
  // that rating. Confirm on the unchanged stars keeps it; Left/Right change it, then Save.
  std::atomic<uint8_t> savedValue{0};  // in quarter stars
  std::atomic<bool> askKeep{false};
  std::atomic<bool> ratingKept{false};
  // Whole stars a held Left or Right has moved so far (main loop only).
  uint8_t holdSteps = 0;
  bool keepingRating() const;
  std::string bookPath;
  std::string bookHash;
  struct Layout {
    int titleY;
    int ratingLabelY;
    int starsY;
    int subtitleY;
    int listTop;
  };
  // The end screen's vertical layout, shared by render(), the list and the star row's touch.
  Layout layout() const;
  int starSize() const;
  int starsLeft() const;
  int nextSelection(int current, bool forward) const;
  void saveStars();
  void drawStarRow(GfxRenderer& renderer, const Layout& at) const;

  // The first row, before the folder's books, when the book is in a series: the next one
  // on the card, or the offer to get it from BookOrbit.
  enum class SeriesRow : uint8_t { None, OnCard, Download };
  SeriesRow seriesRow = SeriesRow::None;
  std::string series;
  std::string seriesNumber;
  std::string seriesNextPath;
  size_t seriesRows() const { return seriesRow == SeriesRow::None ? 0 : 1; }
  // What a row does: the series row, a folder book, or Home.
  Action rowAction(size_t row, std::string* openPath) const;

  std::string fullPath(size_t index) const;
  std::string fullPathOf(const std::string& name) const;
};
