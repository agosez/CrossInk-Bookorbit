add_executable(UpdateNoticeTest
  UpdateNoticeTest.cpp
  ${REPO_ROOT}/src/network/FirmwareVersion.cpp
)

target_include_directories(UpdateNoticeTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/src/network
)

target_link_libraries(UpdateNoticeTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(UpdateNoticeTest)
