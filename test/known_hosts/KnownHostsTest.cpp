#include <gtest/gtest.h>

#include "KnownHosts.h"

using sshcore::HostKeyStatus;
using sshcore::KnownHosts;

TEST(KnownHosts, UnknownThenRememberedThenMatch) {
  KnownHosts kh;
  EXPECT_EQ(kh.check("server.lan", 22, "SHA256:abc"), HostKeyStatus::Unknown);
  kh.remember("server.lan", 22, "SHA256:abc");
  EXPECT_EQ(kh.check("server.lan", 22, "SHA256:abc"), HostKeyStatus::Match);
  EXPECT_EQ(kh.text(), "server.lan:22 SHA256:abc\n");
}

TEST(KnownHosts, ChangedKeyIsReported) {
  KnownHosts kh("server.lan:22 SHA256:abc\n");
  EXPECT_EQ(kh.check("server.lan", 22, "SHA256:evil"), HostKeyStatus::Changed);
}

TEST(KnownHosts, PortAndCaseMatter) {
  KnownHosts kh("Server.LAN:22 SHA256:abc\n");
  EXPECT_EQ(kh.check("server.lan", 22, "SHA256:abc"), HostKeyStatus::Match);
  EXPECT_EQ(kh.check("server.lan", 2222, "SHA256:abc"), HostKeyStatus::Unknown);
}

TEST(KnownHosts, CommentsCrLfAndReplace) {
  KnownHosts kh("# trusted hosts\r\na:22 SHA256:one\r\nb:22 SHA256:two\r\n");
  EXPECT_EQ(kh.check("b", 22, "SHA256:two"), HostKeyStatus::Match);
  kh.remember("a", 22, "SHA256:new");
  EXPECT_EQ(kh.check("a", 22, "SHA256:new"), HostKeyStatus::Match);
  EXPECT_EQ(kh.check("b", 22, "SHA256:two"), HostKeyStatus::Match);
  EXPECT_TRUE(kh.forget("b", 22));
  EXPECT_EQ(kh.check("b", 22, "SHA256:two"), HostKeyStatus::Unknown);
  EXPECT_FALSE(kh.forget("b", 22));
}
