add_executable(BookRatingsTest
  BookRatingsTest.cpp
)

target_include_directories(BookRatingsTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/src/network
)

target_link_libraries(BookRatingsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookRatingsTest)
