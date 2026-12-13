add_executable(BookOrbitChangeJournalTest
  BookOrbitChangeJournalTest.cpp
  ${REPO_ROOT}/src/BookOrbitChangeJournal.cpp
  ${REPO_ROOT}/src/sync/SyncFiles.cpp
  ${REPO_ROOT}/lib/uzlib/src/uzlib_checksums.c
)
target_include_directories(BookOrbitChangeJournalTest PRIVATE ${REPO_ROOT}/test/sync_pending/stubs ${REPO_ROOT}/src
                           ${REPO_ROOT}/lib/uzlib/src)
target_compile_definitions(BookOrbitChangeJournalTest PRIVATE SIMULATOR)
target_link_libraries(BookOrbitChangeJournalTest PRIVATE crosspoint_test_common GTest::gtest_main)
gtest_discover_tests(BookOrbitChangeJournalTest)
