add_executable(TocSectionJumpTest
  TocSectionJumpTest.cpp
)

target_include_directories(TocSectionJumpTest PRIVATE
  ${REPO_ROOT}/src/activities/reader
)

target_link_libraries(TocSectionJumpTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(TocSectionJumpTest)
