add_executable(TerminalTest
  TermScreenTest.cpp
  KeyEncoderTest.cpp
  ${REPO_ROOT}/lib/Terminal/TermScreen.cpp
  ${REPO_ROOT}/lib/Terminal/KeyEncoder.cpp
  ${REPO_ROOT}/lib/KeyInput/SerialKeyDecoder.cpp
)

target_include_directories(TerminalTest PRIVATE
  ${REPO_ROOT}/lib/Terminal
  ${REPO_ROOT}/lib/KeyInput
)

target_link_libraries(TerminalTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(TerminalTest)
