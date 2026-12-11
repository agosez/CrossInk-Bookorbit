#include <gtest/gtest.h>

#include "network/BookOrbitCollectionPage.h"

TEST(BookOrbitCollectionPage, CompleteEnumerationIncludesPartialLastPageAndGenuineEmptySource) {
  BookOrbitCollectionPage sequence;
  EXPECT_TRUE(sequence.accept(1, 2, 3, 2));
  EXPECT_FALSE(sequence.complete());
  EXPECT_TRUE(sequence.accept(2, 2, 3, 1));
  EXPECT_TRUE(sequence.complete());
  BookOrbitCollectionPage empty;
  EXPECT_TRUE(empty.accept(1, 2, 0, 0));
  EXPECT_TRUE(empty.complete());
}

TEST(BookOrbitCollectionPage, InconsistentAndTruncatedListingsCannotAuthorizeRemoval) {
  BookOrbitCollectionPage sequence;
  ASSERT_TRUE(sequence.accept(1, 2, 4, 2));
  EXPECT_FALSE(sequence.accept(1, 2, 4, 2));
  EXPECT_FALSE(sequence.accept(2, 2, 2, 0));
  EXPECT_FALSE(sequence.accept(2, 2, 4, 1));
  EXPECT_FALSE(sequence.complete());
}
