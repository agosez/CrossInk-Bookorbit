add_executable(BookOrbitNewBooksTest
  BookOrbitNewBooksTest.cpp
)

target_include_directories(BookOrbitNewBooksTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/BookOrbitSync
)

target_link_libraries(BookOrbitNewBooksTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookOrbitNewBooksTest)
