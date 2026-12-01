#include <gtest/gtest.h>

#include "activities/reader/DogEars.h"

namespace {

using DogEars::Place;

// A chapter of ten pages: half a page is 0.05 of its progress.
constexpr float HALF_PAGE = 0.05f;

TEST(DogEarsTest, FindsTheNearestBookmarkEachWay) {
  // In the order they were made, not the book's.
  const Place places[] = {{4, 0.2f}, {1, 0.5f}, {2, 0.9f}, {2, 0.1f}, {7, 0.0f}};
  const Place current{2, 0.5f};
  EXPECT_EQ(DogEars::adjacent(places, 5, current, HALF_PAGE, true), 2);   // later in this chapter
  EXPECT_EQ(DogEars::adjacent(places, 5, current, HALF_PAGE, false), 3);  // earlier in this chapter
  const Place lastInChapter{2, 0.9f};
  EXPECT_EQ(DogEars::adjacent(places, 5, lastInChapter, HALF_PAGE, true), 0);  // the next chapter's
  const Place first{2, 0.1f};
  EXPECT_EQ(DogEars::adjacent(places, 5, first, HALF_PAGE, false), 1);  // the chapter before
}

TEST(DogEarsTest, SkipsTheCurrentPageAndStopsAtTheEnds) {
  const Place places[] = {{3, 0.3f}, {5, 0.6f}};
  // The current page is bookmarked (progress a hair off from rounding): it is not "next".
  EXPECT_EQ(DogEars::adjacent(places, 2, Place{3, 0.3001f}, HALF_PAGE, true), 1);
  EXPECT_EQ(DogEars::adjacent(places, 2, Place{3, 0.2999f}, HALF_PAGE, false), -1);
  EXPECT_EQ(DogEars::adjacent(places, 2, Place{5, 0.6f}, HALF_PAGE, true), -1);
  EXPECT_EQ(DogEars::adjacent(places, 0, Place{0, 0.0f}, HALF_PAGE, true), -1);
}

}  // namespace
