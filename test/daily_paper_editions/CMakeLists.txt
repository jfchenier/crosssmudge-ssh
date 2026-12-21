add_executable(DailyPaperEditionsTest
  DailyPaperEditionsTest.cpp
)

target_include_directories(DailyPaperEditionsTest PRIVATE
  ${REPO_ROOT}/src/util
)

target_link_libraries(DailyPaperEditionsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(DailyPaperEditionsTest)
