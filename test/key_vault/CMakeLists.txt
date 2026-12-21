find_package(OpenSSL REQUIRED)

add_executable(KeyVaultTest
  KeyVaultTest.cpp
  ${REPO_ROOT}/lib/SshCore/KeyVault.cpp
)

target_include_directories(KeyVaultTest PRIVATE
  ${REPO_ROOT}/lib/SshCore
)

target_link_libraries(KeyVaultTest PRIVATE
  crosspoint_test_common
  OpenSSL::Crypto
  GTest::gtest_main
)

gtest_discover_tests(KeyVaultTest)
