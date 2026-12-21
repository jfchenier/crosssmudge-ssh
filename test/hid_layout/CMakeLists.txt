add_executable(HidLayoutTest
  HidLayoutTest.cpp
  ${REPO_ROOT}/lib/KeyInput/HidLayout.cpp
  ${REPO_ROOT}/lib/KeyInput/HidLayoutData.cpp
)

target_include_directories(HidLayoutTest PRIVATE
  ${REPO_ROOT}/lib/KeyInput
)

target_link_libraries(HidLayoutTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(HidLayoutTest)

target_compile_definitions(HidLayoutTest PRIVATE LAYOUT_DIR="${REPO_ROOT}/docs/keyboard-layouts")
