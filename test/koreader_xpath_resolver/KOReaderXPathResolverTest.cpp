#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ChapterXPathResolver.h"
#include "KOReaderXPath.h"
#include "ProgressMapper.h"
#include "XmlParserUtils.h"

namespace {
std::shared_ptr<Epub> epubWith(std::string xhtml) {
  std::vector<std::string> spine;
  spine.push_back(std::move(xhtml));
  return std::make_shared<Epub>(std::move(spine));
}

constexpr char kNestedFixture[] = R"(<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body><div><section><p>Alpha bravo</p><p>Second <em>nested</em> tail</p></section></div></body></html>)";
constexpr char kNonVisibleInlineFixture[] =
    R"(<html><body><p><RP><span>hidden</span></RP>Visible text</p></body></html>)";
constexpr char kCommentBoundaryFixture[] = R"(<html><body><p>before<!--comment-->after</p></body></html>)";
constexpr char kProcessingInstructionBoundaryFixture[] = R"(<html><body><p>before<?marker?>after</p></body></html>)";
constexpr char kCdataBoundaryFixture[] = R"(<html><body><p>before<![CDATA[middle]]>after</p></body></html>)";
constexpr char kHiddenCdataFixture[] = R"(<html><body><p>before<rp><![CDATA[hidden]]></rp>after</p></body></html>)";
}  // namespace

namespace {
class KOReaderLongChapter : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_EQ(XmlTestHeap::live, 0u);
    XmlTestHeap::peak = 0;
    XmlTestHeap::limit = SIZE_MAX;
    std::string xhtml = "<?xml version='1.0'?><!DOCTYPE html><html><body><section>";
    for (int paragraph = 1; paragraph <= 480; ++paragraph) {
      xhtml += "<p><b>[P &#183; " + std::to_string(paragraph) + "]</b> " + std::string(450, 'a') + "</p>\n";
      if (paragraph < 472) lateOffset += 450 + 1 + 1 + 6 + std::to_string(paragraph).size();
    }
    xhtml += "</section></body></html>";
    epub = epubWith(std::move(xhtml));
  }
  void TearDown() override {
    EXPECT_EQ(XmlTestHeap::live, 0u);
    XmlTestHeap::limit = SIZE_MAX;
  }
  std::shared_ptr<Epub> epub;
  uint32_t lateOffset = 0;
};
}  // namespace

TEST_F(KOReaderLongChapter, PreservesLateWrapperAndInlineAnchorWithLimitedParserHeap) {
  XmlTestHeap::limit = 16 * 1024;
  CrossPointPosition position{0, 471, 480};
  position.hasVisibleTextOffset = true;
  position.visibleTextOffset = lateOffset + 3;
  const auto mapped = ProgressMapper::toKOReader(epub, position);
  EXPECT_TRUE(mapped.valid);
  EXPECT_EQ(mapped.xpath, "/body/DocFragment[1]/body/section[1]/p[472]/b[1]/text()[1].3");
}

TEST_F(KOReaderLongChapter, ReleasesCountingParserBeforeProgressResolution) {
  XmlTestHeap::limit = 16 * 1024;
  const auto xpath = ChapterXPathResolver::findXPathForProgress(epub, 0, 0.98f);
  EXPECT_FALSE(xpath.empty()) << "Expat peak: " << XmlTestHeap::peak;
  EXPECT_NE(xpath.find("/section[1]/p["), std::string::npos);
}

TEST_F(KOReaderLongChapter, RejectsPositionWhenParserRunsOutOfMemory) {
  XmlTestHeap::limit = 0;
  CrossPointPosition position{0, 471, 480};
  position.hasVisibleTextOffset = true;
  position.visibleTextOffset = lateOffset;
  position.hasParagraphIndex = true;
  position.paragraphIndex = 472;
  const auto mapped = ProgressMapper::toKOReader(epub, position);
  EXPECT_FALSE(mapped.valid);
  EXPECT_TRUE(mapped.xpath.empty());
  EXPECT_FALSE(mapped.needsReoptimization);
}

TEST_F(KOReaderLongChapter, RejectsUnreadableChapterInsteadOfGuessingParagraph) {
  epub->failRead = true;
  const auto mapped = ProgressMapper::toKOReader(epub, {0, 471, 480});
  EXPECT_FALSE(mapped.valid);
  EXPECT_TRUE(mapped.xpath.empty());
}

TEST_F(KOReaderLongChapter, RejectsUnreadableRemoteChapterInsteadOfGuessingPercentage) {
  epub->failRead = true;
  const auto mapped =
      ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/section[1]/p[472]/text()[1].1", 0.98f}, 0, 480);
  EXPECT_FALSE(mapped.valid);
}

TEST_F(KOReaderLongChapter, ResolvesBookmarkWithoutResidentPagination) {
  const KOReaderPosition remote{"/body/DocFragment[1]/body/section[1]/p[472]/text()[1].1", 0.4f};
  const auto mapped = ProgressMapper::toCrossPoint(epub, remote, -1, 0, PositionCoordinateSpace::CurrentDocument, 1000);
  EXPECT_TRUE(mapped.valid);
  EXPECT_EQ(mapped.spineIndex, 0);
  EXPECT_EQ(mapped.totalPages, 1000);
  EXPECT_GT(mapped.pageNumber, 950);
  EXPECT_TRUE(mapped.hasParagraphIndex);
  EXPECT_EQ(mapped.paragraphIndex, 472u);
}
TEST_F(KOReaderLongChapter, PreservesPercentageFallbackForMissingAnchorInReadableChapter) {
  const auto mapped =
      ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/section[1]/p[999]/text()[1].1", 0.5f}, 0, 480);
  EXPECT_TRUE(mapped.valid);
  const auto percentageOnly = ProgressMapper::toCrossPoint(epub, {"", 0.5f}, 0, 480);
  EXPECT_EQ(mapped.pageNumber, percentageOnly.pageNumber);
}

TEST_F(KOReaderLongChapter, PreservesReoptimizationReasonForMissingSourceMap) {
  epub->sourceMapRequired = true;
  const auto mapped = ProgressMapper::toKOReader(epub, {0, 471, 480}, PositionCoordinateSpace::SourceDocument);
  EXPECT_FALSE(mapped.valid);
  EXPECT_TRUE(mapped.xpath.empty());
  EXPECT_TRUE(mapped.needsReoptimization);
}

TEST(KOReaderXPathResolver, ResolvesExactOffsetWithFullAncestry) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kNestedFixture), 0, 6),
            "/body/DocFragment[1]/body/div[1]/section[1]/p[1]/text()[1].6");
}

TEST(KOReaderXPathResolver, PreservesNestedInlineTextNode) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kNestedFixture), 0, 26),
            "/body/DocFragment[1]/body/div[1]/section[1]/p[2]/text()[2].2");
}

TEST(KOReaderXPathResolver, EmitsDetailedAnchorForOffsetZero) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kNestedFixture), 0, 0),
            "/body/DocFragment[1]/body/div[1]/section[1]/p[1]/text()[1].0");
}

TEST(KOReaderXPathResolver, IgnoresNestedNonVisibleInlineText) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kNonVisibleInlineFixture), 0, 0),
            "/body/DocFragment[1]/body/p[1]/text()[1].0");
}

TEST(KOReaderXPathResolver, ResolvesProgressAfterNestedNonVisibleInlineText) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epubWith(kNonVisibleInlineFixture), 0, 1.0f),
            "/body/DocFragment[1]/body/p[1]/text()[1].12");
}

TEST(KOReaderXPathResolver, CountsUtf8CodepointsInsteadOfBytes) {
  const auto epub = epubWith(
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?><html><body><p>A\xC3\xA9\xE4\xB8\xAD"
      "B</p></body></html>");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 3),
            "/body/DocFragment[1]/body/p[1]/text()[1].3");
}

TEST(KOReaderXPathResolver, SplitsTextNodesAroundComments) {
  const auto epub = epubWith(kCommentBoundaryFixture);
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 6),
            "/body/DocFragment[1]/body/p[1]/text()[2].0");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 7),
            "/body/DocFragment[1]/body/p[1]/text()[2].1");
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 11).empty());
}

TEST(KOReaderXPathResolver, SplitsTextNodesAroundProcessingInstructions) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kProcessingInstructionBoundaryFixture), 0, 7),
            "/body/DocFragment[1]/body/p[1]/text()[2].1");
}

TEST(KOReaderXPathResolver, SplitsTextNodesAroundCdata) {
  const auto epub = epubWith(kCdataBoundaryFixture);
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 7),
            "/body/DocFragment[1]/body/p[1]/text()[2].1");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 13),
            "/body/DocFragment[1]/body/p[1]/text()[3].1");
}

TEST(KOReaderXPathResolver, CountsVisibleCdataAndIgnoresHiddenCdata) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kHiddenCdataFixture), 0, 7),
            "/body/DocFragment[1]/body/p[1]/text()[2].1");
}

TEST(KOReaderXPathResolver, ResolvesDirectBodyTextNode) {
  EXPECT_EQ(
      ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith("<html><body>Direct text</body></html>"), 0, 0),
      "/body/DocFragment[1]/body/text()[1].0");
}

TEST(KOReaderXPathResolver, ReturnsEmptyForUnusableContent) {
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(""), 0, 0).empty());
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith("<html><body><p>broken"), 0, 100).empty());
}

TEST(KOReaderXPathResolver, KeepsParagraphOnlyResolutionUnchanged) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForParagraph(epubWith(kNestedFixture), 0, 2),
            "/body/DocFragment[1]/body/div[1]/section[1]/p[2]");
}

namespace {
// Inky keeps formatting whitespace around a split chapter's mapped children.
constexpr char kSplitFixture[] =
    "<html><body>\n\n <section>\n\n <p>Alpha</p>\n\n <p>Bravo</p>\n\n </section>\n</body></html>";
}  // namespace

TEST(KOReaderXPathResolver, SplitStartSkipsBodyAndContainerWhitespace) {
  const auto epub = epubWith(kSplitFixture);
  for (uint32_t offset = 0; offset <= 6; ++offset) {
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, offset, 2),
              "/body/DocFragment[1]/body/section[1]/p[1]/text()[1].0")
        << offset;
  }
  EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 0.0f, 2),
            "/body/DocFragment[1]/body/section[1]/p[1]/text()[1].0");
}

TEST(KOReaderXPathResolver, SplitInteriorRetainsExactOffset) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epubWith(kSplitFixture), 0, 8, 2),
            "/body/DocFragment[1]/body/section[1]/p[1]/text()[1].2");
}

TEST(KOReaderXPathResolver, SplitGapAdvancesToNextChild) {
  const auto epub = epubWith(kSplitFixture);
  for (uint32_t offset = 11; offset <= 14; ++offset) {
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, offset, 2),
              "/body/DocFragment[1]/body/section[1]/p[2]/text()[1].0")
        << offset;
  }
}

TEST(KOReaderXPathResolver, SplitEndUsesLastContentCharacter) {
  const auto epub = epubWith(kSplitFixture);
  for (uint32_t offset = 19; offset <= 23; ++offset) {
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, offset, 2),
              "/body/DocFragment[1]/body/section[1]/p[2]/text()[1].4")
        << offset;
  }
  EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f, 2),
            "/body/DocFragment[1]/body/section[1]/p[2]/text()[1].5");
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 100, 2).empty());
}

TEST(KOReaderXPathResolver, SplitWithoutMappedContentDoesNotInventAnchor) {
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(
                  epubWith("<html><body>\n<section>\n</section></body></html>"), 0, 0, 2)
                  .empty());
}

TEST(KOReaderXPathResolver, SplitDirectChildrenAndNestedInlineText) {
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(
                epubWith("<html><body>\n<p><em>Hello</em></p></body></html>"), 0, 0, 1),
            "/body/DocFragment[1]/body/p[1]/em[1]/text()[1].0");
}

TEST(KOReaderXPathResolver, ResolvesDivSpanTextAfterEmptyParagraph) {
  const auto epub = epubWith("<html><body><p id='anchor'/><div><span>Alpha</span> tail</div>End</body></html>");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 2),
            "/body/DocFragment[1]/body/div[1]/span[1]/text()[1].2");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 6),
            "/body/DocFragment[1]/body/div[1]/text()[1].1");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 11), "/body/DocFragment[1]/body/text()[1].1");
}

TEST(KOReaderXPathResolver, ResumesParentTextAfterNestedElements) {
  const auto epub = epubWith("<html><body>One<div>Two<span>Three</span>Four</div>Five</body></html>");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 12),
            "/body/DocFragment[1]/body/div[1]/text()[2].1");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 16), "/body/DocFragment[1]/body/text()[2].1");
}

TEST(KOReaderXPathResolver, SkipsWhitespaceAnchorsWithoutRenumberingNodes) {
  const auto epub = epubWith("<html><body> \n<div> \t<span>Alpha</span> \n<em/>Bravo</div> \n</body></html>");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 0),
            "/body/DocFragment[1]/body/div[1]/span[1]/text()[1].0");
  // The div's leading " \t" takes no number (crengine drops it), " \n" is text()[1].
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 9),
            "/body/DocFragment[1]/body/div[1]/text()[2].0");
  EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f), "/body/DocFragment[1]/body/div[1]/text()[2].5");
}

// crengine drops a whitespace-only text node that opens a block element, so it takes no
// text()[N] number in KOReader. The heading markup of the EPUB in which a CrossInk position
// sent KOReader nowhere: KOReader numbers the "3" text()[2], not text()[3].
TEST(KOReaderXPathResolver, LeadingBlockWhitespaceTakesNoTextNodeNumber) {
  const auto epub = epubWith(
      "<html><body>\n  <h2 class=\"chapter\">\n    <img class=\"mb1\" src=\"x.jpeg\"/>\n    <br/>3\n  </h2>\n"
      "  <p class=\"mt2\">Rysn</p>\n</body></html>");
  for (const size_t chunk : {1, 2, 7, 1024}) {
    SCOPED_TRACE(chunk);
    epub->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 0),
              "/body/DocFragment[1]/body/h2[1]/text()[2].0");
  }
}

// Only blocks drop it, and only before their first child: inline elements and <pre> keep it,
// and so does whitespace between two children.
TEST(KOReaderXPathResolver, KeepsWhitespaceNodesOutsideBlockStarts) {
  for (const size_t chunk : {1, 7, 1024}) {
    SCOPED_TRACE(chunk);
    const auto inlineParent = epubWith("<html><body><p><span>\n<b>x</b>tail</span></p></body></html>");
    inlineParent->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(inlineParent, 0, 2),
              "/body/DocFragment[1]/body/p[1]/span[1]/text()[2].0");
    const auto pre = epubWith("<html><body><pre>\n<b>x</b>tail</pre></body></html>");
    pre->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(pre, 0, 2),
              "/body/DocFragment[1]/body/pre[1]/text()[2].0");
    const auto leadingText = epubWith("<html><body><p>\n lead<b>x</b>tail</p></body></html>");
    leadingText->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(leadingText, 0, 7),
              "/body/DocFragment[1]/body/p[1]/text()[2].0");
  }
}

TEST(KOReaderXPathResolver, TrimsProgressEndpointAcrossStreamChunkSizes) {
  const auto epub = epubWith("<html><body><div>Alpha\xC3\xA9 \t\n</div> \n</body></html>");
  for (const size_t chunk : {1, 2, 7, 1024}) {
    SCOPED_TRACE(chunk);
    epub->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f),
              "/body/DocFragment[1]/body/div[1]/text()[1].6");
  }
}

TEST(KOReaderXPathResolver, PreservesLongTextNodeAcrossChunkAndUtf8Boundaries) {
  const auto epub =
      epubWith("<html><body><div>" + std::string(1007, 'a') + "\xC3\xA9<span>X</span>Tail</div></body></html>");
  for (const size_t chunk : {1, 7, 1024}) {
    SCOPED_TRACE(chunk);
    epub->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 1007),
              "/body/DocFragment[1]/body/div[1]/text()[1].1007");
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 1010),
              "/body/DocFragment[1]/body/div[1]/text()[2].1");
  }
}

TEST(KOReaderXPathResolver, WhitespaceOnlyChapterDoesNotInventAnchor) {
  const auto epub = epubWith("<html><body> \n<div> \t</div></body></html>");
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 0).empty());
  EXPECT_TRUE(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f).empty());
  EXPECT_TRUE(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 0, 1).empty());
}

TEST(KOReaderXPathResolver, PreservesNonAsciiSpacesAsContent) {
  const auto epub = epubWith("<html><body><div>\xC2\xA0</div></body></html>");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 0),
            "/body/DocFragment[1]/body/div[1]/text()[1].0");
  EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f), "/body/DocFragment[1]/body/div[1]/text()[1].1");
}

TEST(KOReaderXPathResolver, SplitFallbackSkipsWhitespaceOnlyMappedChildren) {
  const auto epub = epubWith("<html><body><section><div>Alpha \t</div><div> \n</div> </section></body></html>");
  for (const size_t chunk : {1, 7, 1024}) {
    SCOPED_TRACE(chunk);
    epub->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 9, 2),
              "/body/DocFragment[1]/body/section[1]/div[1]/text()[1].4");
    EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f, 2),
              "/body/DocFragment[1]/body/section[1]/div[1]/text()[1].5");
  }
}

TEST(KOReaderXPathResolver, IgnoresNonVisibleTagsOutsideParagraphs) {
  const auto epub = epubWith("<html><body><div>One<STYLE>hidden</STYLE><rt>hidden</rt>Two</div></body></html>");
  EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 4),
            "/body/DocFragment[1]/body/div[1]/text()[2].1");
  EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 1.0f), "/body/DocFragment[1]/body/div[1]/text()[2].3");
}

TEST(KOReaderXPathResolver, WhitespaceTargetsAreIndependentOfStreamChunkSize) {
  const auto epub = epubWith("<html><body><div>  Alpha   </div><p>Bravo</p></body></html>");
  const auto internal = epubWith("<html><body><div>Alpha   Bravo</div></body></html>");
  for (const size_t chunk : {1, 2, 7, 1024}) {
    SCOPED_TRACE(chunk);
    epub->streamChunkSize = chunk;
    internal->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 0),
              "/body/DocFragment[1]/body/div[1]/text()[1].1");
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(epub, 0, 8),
              "/body/DocFragment[1]/body/p[1]/text()[1].0");
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(internal, 0, 6),
              "/body/DocFragment[1]/body/div[1]/text()[1].6");
    EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(epub, 0, 0.5f), "/body/DocFragment[1]/body/p[1]/text()[1].0");
  }
}

TEST(KOReaderXPathResolver, PercentageOnlyPositionsDoNotRequireSourceLocators) {
  auto epub = epubWith(kNestedFixture);
  epub->sourceMapRequired = true;
  for (bool mapPresent : {false, true}) {
    epub->sourceMapPresent = mapPresent;
    const auto position =
        ProgressMapper::toCrossPoint(epub, {"", 0.5f}, 0, 10, PositionCoordinateSpace::SourceDocument);
    EXPECT_TRUE(position.valid);
    EXPECT_EQ(position.spineIndex, 0);
    EXPECT_GE(position.pageNumber, 4);
    EXPECT_LE(position.pageNumber, 5);
    // A real source locator still fails when its mapping is unavailable.
    const auto located = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/p[1]", 0.5f}, 0, 10,
                                                      PositionCoordinateSpace::SourceDocument);
    EXPECT_FALSE(located.valid);
  }
}

TEST(KOReaderXPathResolver, ResumesAllIndexedBodySpellingsAtExactTextOffset) {
  const auto epub = std::make_shared<Epub>(std::vector<std::string>{
      "<html><body><p>Wrong chapter</p></body></html>", "<html><body><p>First</p><p>Second marker</p></body></html>"});
  for (const std::string outer : {"body", "body[1]"}) {
    for (const std::string inner : {"body", "body[1]"}) {
      const auto xpath = "/" + outer + "/DocFragment[2]/" + inner + "/p[2]/text()[1].3";
      SCOPED_TRACE(xpath);
      const auto result = ProgressMapper::toCrossPoint(epub, {xpath, 0.0f}, 0, 10);
      ASSERT_TRUE(result.valid);
      EXPECT_EQ(result.spineIndex, 1);
      EXPECT_TRUE(result.hasVisibleTextOffset);
      EXPECT_EQ(result.visibleTextOffset, 7u);
      EXPECT_EQ(result.paragraphIndex, 2);
    }
  }
}

TEST(KOReaderXPathResolver, MapsIndexedBodyBeforeTranslatingSplitSourceChapter) {
  auto epub = std::make_shared<Epub>(std::vector<std::string>{"<html><body><p>Wrong chapter</p></body></html>",
                                                              "<html><body><p>First split</p></body></html>",
                                                              "<html><body><p>Second split marker</p></body></html>"});
  epub->sourceMapPresent = epub->sourceMapRequired = epub->splitSourceChapter = true;
  for (const std::string outer : {"body", "body[1]"}) {
    for (const std::string inner : {"body", "body[1]"}) {
      const auto xpath = "/" + outer + "/DocFragment[2]/" + inner + "/p[2]/text()[1].3";
      SCOPED_TRACE(xpath);
      const auto result =
          ProgressMapper::toCrossPoint(epub, {xpath, 0.0f}, 0, 10, PositionCoordinateSpace::SourceDocument);
      ASSERT_TRUE(result.valid);
      EXPECT_EQ(result.spineIndex, 2);
      EXPECT_TRUE(result.hasVisibleTextOffset);
      EXPECT_EQ(result.visibleTextOffset, 2u);
      EXPECT_EQ(result.paragraphIndex, 1);
    }
  }
}

TEST(KOReaderXPathResolver, IndexedChapterStartOverridesPercentage) {
  const auto epub = std::make_shared<Epub>(std::vector<std::string>{"<html><body><p>Wrong chapter</p></body></html>",
                                                                    "<html><body><p>Chapter start</p></body></html>"});
  for (const std::string xpath : {"/body/DocFragment[2]/body.0", "/body[1]/DocFragment[2]/body[1].0"}) {
    SCOPED_TRACE(xpath);
    const auto result = ProgressMapper::toCrossPoint(epub, {xpath, 1.0f}, 1, 10);
    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.spineIndex, 1);
    EXPECT_EQ(result.pageNumber, 0);
  }
}

TEST(KOReaderXPathResolver, OnlyNormalizesTheTwoFirstSiblingBodySteps) {
  for (const std::string input :
       {"", "/body[1]/p[1]", "/body[2]/DocFragment[2]/body[1]/p[1]", "/body/DocFragment[2]/body[2]/p[1]",
        "/body/DocFragment[2]/body[1]invalid", "xp:pdf-page:1"}) {
    auto normalized = input;
    normalizeEpubBodies(normalized);
    EXPECT_EQ(normalized, input);
  }
  std::string xpath = "/body[1]/DocFragment[2]/body[1]/div[1]/p[1]/text()[1].4";
  normalizeEpubBodies(xpath);
  normalizeEpubBodies(xpath);
  EXPECT_EQ(xpath, "/body/DocFragment[2]/body/div[1]/p[1]/text()[1].4");
}

// Codepoints of text before `needle` in an entity-free body, as the layout counts them.
static uint32_t visibleOffsetOf(const std::string& body, const std::string& needle) {
  uint32_t offset = 0;
  bool inTag = false;
  const size_t end = body.find(needle);
  for (size_t i = 0; i < end; ++i) {
    if (body[i] == '<') inTag = true;
    if (!inTag) ++offset;
    if (body[i] == '>') inTag = false;
  }
  return offset;
}

// A position this reader sends must come back to the same text on another CrossInk device.
// The mapper answers one codepoint early, which stays within the page being read.
TEST(KOReaderXPathResolver, SentPositionsComeBackToTheSameText) {
  const std::string filler(600, 'a');
  const std::string bodies[] = {
      "\n<h2>\n  <img src='x'/>\n  <br/>TARGET\n</h2>",
      "<p>\n <img/>" + filler + "<br/>TARGET</p>",
      "<p>\n <img/>" + filler + "<br/>" + filler + " TARGET</p>",
      "<p>\n <b>" + filler + "</b>TARGET</p>",
      "<p>\n <b>" + filler + "</b>tail TARGET</p>",
      "<p><a id='x'/>lead TARGET</p>",
      "<p>" + filler + "<a id='x'></a><a id='y'></a>TARGET</p>",
      "<p>before<!--comment-->after TARGET</p>",
      "<p>\n<!--comment-->\n<b>x</b>TARGET</p>",
      "<p>before<rt>hidden</rt></p><p>a<b>b<i>c</i>d</b>e TARGET</p>",
      "<p><span>\n<b>" + filler + "</b>TARGET</span></p>",
      "<pre>\n<b>" + filler + "</b>TARGET</pre>",
      "<h2>\n        TARGET\n    </h2>",
      "<p>\n        lead\n        wrapped\n        TARGET</p>",
      "<p>\n    <b>x</b>\n        wrapped\n        TARGET</p>",
      "<pre>    lead\n        TARGET</pre>",
  };
  for (const auto& body : bodies) {
    SCOPED_TRACE(body);
    const auto epub = epubWith("<html><body>" + body + "</body></html>");
    CrossPointPosition sent{0, 0, 1000};
    sent.hasVisibleTextOffset = true;
    sent.visibleTextOffset = visibleOffsetOf(body, "TARGET");
    if (body.find("hidden") != std::string::npos) sent.visibleTextOffset -= 6;
    const auto remote = ProgressMapper::toKOReader(epub, sent);
    SCOPED_TRACE(remote.xpath);
    const auto received = ProgressMapper::toCrossPoint(epub, {remote.xpath, 0.0f}, 0, 1000);
    ASSERT_TRUE(received.hasVisibleTextOffset);
    EXPECT_EQ(received.visibleTextOffset, sent.visibleTextOffset - 1);
  }
}

// crengine stores a run of whitespace as one space, so "3" is at offset 1 of a 3-character node
// here. The offset in the file, 7, would be past its end and KOReader could not open it.
TEST(KOReaderXPathResolver, CountsAWhitespaceRunAsOneCharacter) {
  for (const size_t chunk : {1, 2, 7, 1024}) {
    SCOPED_TRACE(chunk);
    const auto heading = epubWith("<html><body><h2>\n      3\n  </h2></body></html>");
    heading->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(heading, 0, 0),
              "/body/DocFragment[1]/body/h2[1]/text()[1].1");
    EXPECT_EQ(ChapterXPathResolver::findXPathForProgress(heading, 0, 1.0f),
              "/body/DocFragment[1]/body/h2[1]/text()[1].2");
    const auto wrapped = epubWith("<html><body><p>\n   One\n   two <i>x</i>  \n three</p></body></html>");
    wrapped->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(wrapped, 0, 11),
              "/body/DocFragment[1]/body/p[1]/text()[1].5");
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(wrapped, 0, 16),
              "/body/DocFragment[1]/body/p[1]/text()[2].1");
    const auto pre = epubWith("<html><body><pre>a    b</pre></body></html>");
    pre->streamChunkSize = chunk;
    EXPECT_EQ(ChapterXPathResolver::findXPathForVisibleTextOffset(pre, 0, 5),
              "/body/DocFragment[1]/body/pre[1]/text()[1].5");
  }
}

TEST(KOReaderXPathResolver, OffsetPastTheLastCharacterResolvesToTheNodeEnd) {
  const auto epub = epubWith("<html><body><p>Alpha<b>x</b>tail</p><p>Next</p></body></html>");
  const auto inner = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/p[1]/text()[1].5", 0.0f}, 0, 10);
  EXPECT_EQ(inner.visibleTextOffset, 4u);
  const auto last = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/p[1]/text()[2].4", 0.0f}, 0, 10);
  EXPECT_EQ(last.visibleTextOffset, 9u);
}

// An XPath that ends at the element keeps meaning its start.
TEST(KOReaderXPathResolver, ElementXPathResolvesToTheElementStart) {
  const auto epub = epubWith("<html><body><p>First</p><p>\n <b>Second</b>tail</p></body></html>");
  const auto result = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/p[2]", 0.0f}, 0, 10);
  EXPECT_EQ(result.visibleTextOffset, 4u);
  EXPECT_EQ(result.paragraphIndex, 2);
}

// Positions stored by earlier versions count the leading whitespace: a number past the last text
// node still resolves inside its element.
TEST(KOReaderXPathResolver, TextNodeNumberPastTheLastStaysInItsElement) {
  const auto epub = epubWith("<html><body><p>First</p><h2>\n <img/>\n <br/>3</h2><p>Last paragraph</p></body></html>");
  const auto result = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/h2[1]/text()[3].0", 0.9f}, 0, 10);
  EXPECT_EQ(result.visibleTextOffset, 5u);
}

// The first step of a path is a child of <body>, whatever an earlier wrapper holds.
TEST(KOReaderXPathResolver, FirstStepMatchesDirectlyUnderBody) {
  const auto epub = epubWith(
      "<html><head><title>T</title></head><body><div><p>Nested one</p><p>Nested two</p></div><p>Alpha</p>"
      "<section><div><p>Deep</p></div></section><div><p>Bravo</p></div></body></html>");
  const auto direct = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/p[1]/text()[1].3", 0.0f}, 0, 10);
  EXPECT_EQ(direct.visibleTextOffset, 22u);
  EXPECT_EQ(direct.paragraphIndex, 3);
  const auto second =
      ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/div[2]/p[1]/text()[1].3", 0.0f}, 0, 10);
  EXPECT_EQ(second.visibleTextOffset, 31u);
  EXPECT_EQ(second.paragraphIndex, 5);
}

// Older versions sent /body/p[N] with N counting the paragraphs of every depth.
TEST(KOReaderXPathResolver, GuessedParagraphPathStillResolves) {
  const auto epub = epubWith("<html><body><section><p>First</p><p>Second</p><p>Third</p></section></body></html>");
  const auto result = ProgressMapper::toCrossPoint(epub, {"/body/DocFragment[1]/body/p[3]", 0.0f}, 0, 10);
  EXPECT_EQ(result.visibleTextOffset, 10u);
  EXPECT_EQ(result.paragraphIndex, 3);
}
