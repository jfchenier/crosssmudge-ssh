add_executable(SerialKeyDecoderTest
  SerialKeyDecoderTest.cpp
  ${REPO_ROOT}/lib/KeyInput/SerialKeyDecoder.cpp
  ${REPO_ROOT}/lib/KeyInput/KeyInput.cpp
)

target_include_directories(SerialKeyDecoderTest PRIVATE
  ${REPO_ROOT}/lib/KeyInput
)

target_link_libraries(SerialKeyDecoderTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(SerialKeyDecoderTest)
