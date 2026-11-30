#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "network/UpdateNotice.h"

namespace {

using UpdateNotice::afterCheck;
using UpdateNotice::Notice;

constexpr char RUNNING[] = "2.0.0-bookorbit.1.build.5-x4-classic";

Notice parsed(const char* text) {
  Notice notice;
  EXPECT_TRUE(UpdateNotice::parse(text, strlen(text), notice)) << text;
  return notice;
}

TEST(UpdateNoticeTest, ReadsAndWritesTheTwoLineFile) {
  const Notice notice = parsed("v2.0.0+bookorbit.1.build.7\n1\n");
  EXPECT_EQ(notice.tag, "v2.0.0+bookorbit.1.build.7");
  EXPECT_TRUE(notice.dismissed);
  EXPECT_EQ(UpdateNotice::serialize(notice), "v2.0.0+bookorbit.1.build.7\n1\n");
  const Notice crlf = parsed("v2.0.0+bookorbit.1.build.7\r\n0\r\n");
  EXPECT_EQ(crlf.tag, "v2.0.0+bookorbit.1.build.7");
  EXPECT_FALSE(crlf.dismissed);
}

TEST(UpdateNoticeTest, RejectsMalformedFiles) {
  Notice notice;
  for (const char* text : {"", "\n0\n", "tag", "tag\n", "tag\n2\n", "tag\n01\n"}) {
    EXPECT_FALSE(UpdateNotice::parse(text, strlen(text), notice)) << text;
  }
  const std::string tooLong(UpdateNotice::MAX_TAG_LENGTH + 1, 'v');
  const std::string text = tooLong + "\n0\n";
  EXPECT_FALSE(UpdateNotice::parse(text.c_str(), text.size(), notice));
  EXPECT_TRUE(UpdateNotice::serialize(Notice{tooLong, false}).empty());
}

TEST(UpdateNoticeTest, ANewerReleaseIsNoted) {
  Notice next;
  ASSERT_TRUE(afterCheck(nullptr, "v2.0.0+bookorbit.1.build.7", RUNNING, next));
  EXPECT_EQ(next.tag, "v2.0.0+bookorbit.1.build.7");
  EXPECT_FALSE(next.dismissed);
  EXPECT_TRUE(UpdateNotice::shouldShow(next, RUNNING));
  EXPECT_EQ(UpdateNotice::buildLabel(next), "7");
}

TEST(UpdateNoticeTest, NoNewerReleaseMeansNoNotice) {
  Notice next;
  EXPECT_FALSE(afterCheck(nullptr, "v2.0.0+bookorbit.1.build.5", RUNNING, next));
  EXPECT_FALSE(afterCheck(nullptr, "v2.0.0+bookorbit.1.build.4", RUNNING, next));
  EXPECT_FALSE(afterCheck(nullptr, nullptr, RUNNING, next));
  EXPECT_FALSE(afterCheck(nullptr, "rc-main-abc123", RUNNING, next));
}

TEST(UpdateNoticeTest, LaterHoldsUntilAnEvenNewerBuild) {
  const Notice shown{"v2.0.0+bookorbit.1.build.7", true};
  Notice next;
  ASSERT_TRUE(afterCheck(&shown, "v2.0.0+bookorbit.1.build.7", RUNNING, next));
  EXPECT_TRUE(next.dismissed);
  EXPECT_FALSE(UpdateNotice::shouldShow(next, RUNNING));
  // A pulled release falls back to an older one that was never offered on its own.
  ASSERT_TRUE(afterCheck(&shown, "v2.0.0+bookorbit.1.build.6", RUNNING, next));
  EXPECT_TRUE(next.dismissed);
  ASSERT_TRUE(afterCheck(&shown, "v2.0.0+bookorbit.1.build.8", RUNNING, next));
  EXPECT_FALSE(next.dismissed);
  EXPECT_TRUE(UpdateNotice::shouldShow(next, RUNNING));
}

TEST(UpdateNoticeTest, AnInstalledBuildMakesTheNoticeStale) {
  const Notice pending{"v2.0.0+bookorbit.1.build.7", false};
  EXPECT_FALSE(UpdateNotice::shouldShow(pending, "2.0.0-bookorbit.1.build.7-x4-classic"));
  EXPECT_FALSE(UpdateNotice::shouldShow(pending, "2.0.0-bookorbit.1.build.9-x4-classic"));
}

TEST(UpdateNoticeTest, AReleaseWithoutABuildNumberIsNamedByItsTag) {
  EXPECT_EQ(UpdateNotice::buildLabel(Notice{"v2.1.0", false}), "v2.1.0");
}

}  // namespace
