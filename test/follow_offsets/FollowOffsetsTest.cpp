// InkFollowPoint: the companion converter stores every sentence's visible text offset, and follow mode turns to
// the page that holds it, so the converter must count exactly like this parser. The chapter and the numbers are
// the converter's own (InkFollowPoint repository, convert/tests/golden.py); its test checks the same values.
// A failure here after a rebase means the counting changed: the converter has to follow before books work again.
#include <Epub.h>
#include <Epub/Page.h>
#include <GfxRenderer.h>
#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "test/ScopedTempDir.h"

#define class struct
#define private public
#include "Epub/parsers/ChapterHtmlSlimParser.h"
#undef private
#undef class

namespace {

const char* const kChapter =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n"
    "<html xmlns=\"http://www.w3.org/1999/xhtml\">\n"
    "<head><title>Chapter title is not counted</title><style>p { margin: 0 }</style></head>\n"
    "<body>\n"
    "  <h2 id=\"h\"><span id=\"s0\">STORY OF THE DOOR</span></h2>\n"
    "  <p><span id=\"s1\">Mr. Utterson the lawyer was a man of a rugged countenance.</span> <span id=\"s2\">He was "
    "&ldquo;lean&rdquo;, long &amp; dusty&mdash;dreary and yet <em>somehow</em> lovable.</span>\n"
    "  <span id=\"s3\">Caf&#233;s and na&#239;ve re&#x301;sume&#x301;s cost 5&nbsp;&euro; there.</span></p>\n"
    "  <script>var notCounted = 1;</script>\n"
    "  <p><span id=\"s4\">A second paragraph with a <a href=\"#h\">link</a> in it.</span>\n"
    "  <span id=\"s5\">It ends &check; here.</span></p>\n"
    "  <div><img src=\"missing.png\" alt=\"\"/></div>\n"
    "  <p><span id=\"s6\">Last sentence, after the picture.</span></p>\n"
    "</body>\n"
    "</html>\n";

struct Expected {
  const char* id;
  uint32_t start;
  uint32_t end;
  const char* words;
};

const Expected kExpected[] = {
    {"s0", 3, 20, "STORY OF THE DOOR"},
    {"s1", 23, 81, "Mr. Utterson the lawyer was a man of a rugged countenance."},
    {"s2", 82, 141, "He was “lean”, long & dusty—dreary and yet somehow lovable."},
    {"s3", 144, 185, "Cafés and naïve résumés cost 5 € there."},
    {"s4", 191, 228, "A second paragraph with a link in it."},
    {"s5", 231, 252, "It ends &check; here."},
    {"s6", 258, 291, "Last sentence, after the picture."},
};

struct Word {
  std::string text;
  uint32_t start;
  uint32_t end;
};

class FollowOffsetsTest : public ::testing::Test {
 protected:
  std::string filepath = "unused.xhtml";
  GfxRenderer renderer;
  CssParser cssParser{"/tmp"};
  // Built like the chapter parser tests build theirs.
  ChapterHtmlSlimParser parser{nullptr,
                               filepath,
                               renderer,
                               0,
                               1.0f,
                               false,
                               0,
                               static_cast<uint16_t>(renderer.getScreenWidth()),
                               static_cast<uint16_t>(renderer.getScreenHeight()),
                               false,
                               false,
                               {},
                               true,
                               "",
                               "",
                               0,
                               {},
                               nullptr,
                               &cssParser};

  void SetUp() override { parser.currentTextBlock = std::make_unique<ParsedText>(); }
};

TEST_F(FollowOffsetsTest, FollowOffsetsMatchConverter) {
  const ScopedTempDir tempDir;
  filepath = (tempDir.path() / "follow.xhtml").string();
  {
    HalFile file;
    ASSERT_TRUE(file.open(filepath.c_str(), "wb"));
    ASSERT_EQ(file.write(kChapter, std::strlen(kChapter)), std::strlen(kChapter));
  }
  const auto cachePath = (tempDir.path() / "follow.bin").string();

  std::vector<Word> words;
  std::vector<uint32_t> pageStarts;
  // Through the cached-page path, as the reader shows pages.
  parser.completePageFn = [&](std::unique_ptr<Page> page, auto, auto, const uint32_t pageStart) {
    pageStarts.push_back(pageStart);
    {
      HalFile file;
      ASSERT_TRUE(file.open(cachePath.c_str(), "wb"));
      ASSERT_TRUE(page->serialize(file));
    }
    HalFile file;
    ASSERT_TRUE(file.open(cachePath.c_str(), "rb"));
    auto cached = Page::deserialize(file);
    ASSERT_NE(cached, nullptr);
    for (const auto& element : cached->elements) {
      if (element->getTag() != TAG_PageLine) continue;
      const auto& block = *static_cast<const PageLine&>(*element).getBlock();
      for (uint16_t i = 0; i < block.wordCount(); ++i) {
        const auto range = block.wordSourceRange(i);
        words.push_back({std::string(block.wordText(i)), range.start, range.end});
      }
    }
  };
  parser.paragraphIndentSpaces = 0;
  ASSERT_TRUE(parser.parseAndBuildPages());

  // Shown with every failure: what the parser laid out, word by word.
  std::string layout;
  for (const Word& word : words) {
    layout += std::to_string(word.start) + "-" + std::to_string(word.end) + ":" + word.text + " ";
  }
  SCOPED_TRACE(layout);

  ASSERT_FALSE(pageStarts.empty());
  EXPECT_LE(pageStarts.front(), kExpected[0].start);
  for (size_t i = 1; i < pageStarts.size(); ++i) EXPECT_GE(pageStarts[i], pageStarts[i - 1]);

  for (const Expected& expected : kExpected) {
    std::string joined;
    uint32_t firstStart = UINT32_MAX;
    uint32_t lastEnd = 0;
    uint32_t previousEnd = 0;
    for (const Word& word : words) {
      if (word.start < expected.start || word.start >= expected.end) continue;
      if (!joined.empty() && word.start > previousEnd) joined += ' ';
      joined += word.text;
      previousEnd = word.end;
      if (word.start < firstStart) firstStart = word.start;
      if (word.end > lastEnd) lastEnd = word.end;
    }
    // A no-break space joins two words on the page; the converter's list shows it as a space.
    for (size_t at = joined.find("\xC2\xA0"); at != std::string::npos; at = joined.find("\xC2\xA0", at)) {
      joined.replace(at, 2, " ");
    }
    EXPECT_EQ(firstStart, expected.start) << expected.id;
    EXPECT_EQ(lastEnd, expected.end) << expected.id;
    EXPECT_EQ(joined, expected.words) << expected.id;
  }
}

}  // namespace
