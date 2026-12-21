add_executable(KnownHostsTest
  KnownHostsTest.cpp
  ${REPO_ROOT}/lib/SshCore/KnownHosts.cpp
)

target_include_directories(KnownHostsTest PRIVATE
  ${REPO_ROOT}/lib/SshCore
)

target_link_libraries(KnownHostsTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(KnownHostsTest)
