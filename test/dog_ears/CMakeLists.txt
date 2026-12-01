add_executable(DogEarsTest
  DogEarsTest.cpp
)

target_include_directories(DogEarsTest PRIVATE
  ${REPO_ROOT}/src
)

target_link_libraries(DogEarsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(DogEarsTest)
