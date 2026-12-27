add_executable(InkTextLayoutTest
  InkTextLayoutTest.cpp
  ${REPO_ROOT}/src/activities/apps/lua/InkTextLayout.cpp
  ${REPO_ROOT}/lib/Utf8/Utf8.cpp
)

target_include_directories(InkTextLayoutTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/lib/Utf8
)

target_link_libraries(InkTextLayoutTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(InkTextLayoutTest)
