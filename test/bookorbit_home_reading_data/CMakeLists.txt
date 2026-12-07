add_executable(BookOrbitHomeReadingDataTest
  BookOrbitHomeReadingDataTest.cpp
  ${REPO_ROOT}/src/components/themes/bookorbit/BookOrbitHomeReadingData.cpp
  ${REPO_ROOT}/src/activities/reader/ReadingDailyMinutes.cpp
  ${REPO_ROOT}/src/activities/reader/ReadingStatsUtils.cpp
)

target_include_directories(BookOrbitHomeReadingDataTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/test/reading_daily_minutes/stubs
  ${REPO_ROOT}/src
  ${REPO_ROOT}/src/activities/reader
  ${REPO_ROOT}/lib/BookOrbitSync
)

target_link_libraries(BookOrbitHomeReadingDataTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookOrbitHomeReadingDataTest)
