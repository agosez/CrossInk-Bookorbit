add_executable(BookOrbitServerTest
  BookOrbitServerTest.cpp
  ${REPO_ROOT}/lib/BookOrbitSync/BookOrbitServer.cpp
)

target_include_directories(BookOrbitServerTest PRIVATE
  stubs
  ${REPO_ROOT}/lib/BookOrbitSync
)

# The host's sockets and resolver, as in the simulator.
target_compile_definitions(BookOrbitServerTest PRIVATE SIMULATOR)

target_link_libraries(BookOrbitServerTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookOrbitServerTest)
