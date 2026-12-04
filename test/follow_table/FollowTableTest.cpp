// InkFollowPoint: the two places where the firmware reads bytes it did not make itself. The time table comes from
// a file on the SD card, the 16-byte state from whatever device answers on Bluetooth. Both are fed valid input
// and then damaged input; the build runs with the address and undefined-behaviour sanitizers, so a read outside
// the buffer fails the test even where the result happens to look right.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "FollowState.h"
#include "FollowTimeTable.h"

namespace {

using follow::MarkStyle;
using follow::PlayState;
using follow::TimeTable;

constexpr size_t HEADER = 48;
constexpr size_t TRACK = 20;
constexpr size_t CHAPTER = 8;
constexpr size_t SENTENCE = 24;

constexpr uint32_t BOOK_ID = 0x5209C9F3;
constexpr uint16_t TRACK_A = 0x29B1;
constexpr uint16_t TRACK_B = 0x0042;

void put16(std::vector<uint8_t>& bytes, const size_t at, const uint16_t value) {
  bytes[at] = static_cast<uint8_t>(value);
  bytes[at + 1] = static_cast<uint8_t>(value >> 8);
}

void put32(std::vector<uint8_t>& bytes, const size_t at, const uint32_t value) {
  for (int i = 0; i < 4; ++i) bytes[at + i] = static_cast<uint8_t>(value >> (8 * i));
}

struct SentenceSpec {
  uint32_t startMs, endMs, textStart, textEnd;
  uint16_t track, chapter;
  const char* id;
};

// Track A: three sentences in chapter 0, with a pause between the second and the third.
// Track B: two sentences in chapter 1, the first starting at 500 ms.
const SentenceSpec SENTENCES[] = {
    {0, 1000, 0, 20, 0, 0, "s1"},      {1000, 2500, 21, 60, 0, 0, "s2"}, {4000, 6000, 61, 90, 0, 0, "s3"},
    {500, 1500, 0, 15, 1, 1, "s4"},    {1500, 9000, 16, 70, 1, 1, "s5"},
};
constexpr uint32_t SENTENCE_COUNT = 5;

struct Layout {
  size_t tracks = HEADER;
  size_t chapters = tracks + 2 * TRACK;
  size_t sentences = chapters + 2 * CHAPTER;
  size_t strings = sentences + SENTENCE_COUNT * SENTENCE;
};

// A complete, valid table, laid out as the converter writes it: header, tracks, chapters, sentences, strings.
std::vector<uint8_t> validTable() {
  std::string strings;
  const auto text = [&strings](const char* s) {
    const auto at = static_cast<uint32_t>(strings.size());
    strings += s;
    strings.push_back('\0');
    return at;
  };
  const uint32_t title = text("Test Book");
  const uint32_t trackNames[2] = {text("audio/one.mp3"), text("audio/two.mp3")};
  const uint32_t hrefs[2] = {text("text/ch1.xhtml"), text("text/ch2.xhtml")};
  uint32_t ids[SENTENCE_COUNT];
  for (uint32_t s = 0; s < SENTENCE_COUNT; ++s) ids[s] = text(SENTENCES[s].id);

  const Layout at{};
  std::vector<uint8_t> bytes(at.strings + strings.size(), 0);
  memcpy(bytes.data(), "IFP1", 4);
  put16(bytes, 4, 2);
  put16(bytes, 6, HEADER);
  put32(bytes, 8, BOOK_ID);
  put16(bytes, 12, 2);
  put16(bytes, 14, 2);
  put32(bytes, 16, SENTENCE_COUNT);
  put32(bytes, 20, static_cast<uint32_t>(at.tracks));
  put32(bytes, 24, static_cast<uint32_t>(at.chapters));
  put32(bytes, 28, static_cast<uint32_t>(at.sentences));
  put32(bytes, 32, static_cast<uint32_t>(at.strings));
  put32(bytes, 36, static_cast<uint32_t>(strings.size()));
  put32(bytes, 40, title);

  const uint16_t keys[2] = {TRACK_A, TRACK_B};
  const uint32_t firsts[2] = {0, 3};
  const uint32_t counts[2] = {3, 2};
  for (int t = 0; t < 2; ++t) {
    const size_t track = at.tracks + t * TRACK;
    put16(bytes, track, keys[t]);
    put32(bytes, track + 4, trackNames[t]);
    put32(bytes, track + 12, firsts[t]);
    put32(bytes, track + 16, counts[t]);
  }
  for (int c = 0; c < 2; ++c) put32(bytes, at.chapters + c * CHAPTER + 4, hrefs[c]);
  for (uint32_t s = 0; s < SENTENCE_COUNT; ++s) {
    const size_t sentence = at.sentences + s * SENTENCE;
    put32(bytes, sentence, SENTENCES[s].startMs);
    put32(bytes, sentence + 4, SENTENCES[s].endMs);
    put32(bytes, sentence + 8, SENTENCES[s].textStart);
    put32(bytes, sentence + 12, SENTENCES[s].textEnd);
    put16(bytes, sentence + 16, SENTENCES[s].track);
    put16(bytes, sentence + 18, SENTENCES[s].chapter);
    put32(bytes, sentence + 20, ids[s]);
  }
  memcpy(bytes.data() + at.strings, strings.data(), strings.size());
  return bytes;
}

// A table as large as a long audiobook's, laid out like validTable(): many audio files, each with its own run of
// sentences eight seconds apart, every sentence with an id of its own.
std::vector<uint8_t> longTable(const uint16_t trackCount, const uint32_t perTrack) {
  constexpr uint16_t CHAPTERS = 10;
  std::string strings;
  const auto text = [&strings](const std::string& s) {
    const auto at = static_cast<uint32_t>(strings.size());
    strings += s;
    strings.push_back('\0');
    return at;
  };
  const uint32_t title = text("Long Book");
  std::vector<uint32_t> names(trackCount);
  for (uint16_t t = 0; t < trackCount; ++t) names[t] = text("audio/" + std::to_string(t) + ".mp3");
  uint32_t hrefs[CHAPTERS];
  for (uint16_t c = 0; c < CHAPTERS; ++c) hrefs[c] = text("text/ch" + std::to_string(c) + ".xhtml");
  const uint32_t total = static_cast<uint32_t>(trackCount) * perTrack;
  std::vector<uint32_t> ids(total);
  for (uint32_t s = 0; s < total; ++s) {
    ids[s] = text("item" + std::to_string(s / perTrack) + "-s" + std::to_string(s % perTrack));
  }

  const size_t tracksAt = HEADER;
  const size_t chaptersAt = tracksAt + static_cast<size_t>(trackCount) * TRACK;
  const size_t sentencesAt = chaptersAt + CHAPTERS * CHAPTER;
  const size_t stringsAt = sentencesAt + static_cast<size_t>(total) * SENTENCE;
  std::vector<uint8_t> bytes(stringsAt + strings.size(), 0);
  memcpy(bytes.data(), "IFP1", 4);
  put16(bytes, 4, 2);
  put16(bytes, 6, HEADER);
  put32(bytes, 8, BOOK_ID);
  put16(bytes, 12, trackCount);
  put16(bytes, 14, CHAPTERS);
  put32(bytes, 16, total);
  put32(bytes, 20, static_cast<uint32_t>(tracksAt));
  put32(bytes, 24, static_cast<uint32_t>(chaptersAt));
  put32(bytes, 28, static_cast<uint32_t>(sentencesAt));
  put32(bytes, 32, static_cast<uint32_t>(stringsAt));
  put32(bytes, 36, static_cast<uint32_t>(strings.size()));
  put32(bytes, 40, title);
  for (uint16_t t = 0; t < trackCount; ++t) {
    const size_t track = tracksAt + static_cast<size_t>(t) * TRACK;
    put16(bytes, track, static_cast<uint16_t>(t + 1));  // the key: 1, 2, 3, ...
    put32(bytes, track + 4, names[t]);
    put32(bytes, track + 12, static_cast<uint32_t>(t) * perTrack);
    put32(bytes, track + 16, perTrack);
  }
  for (uint16_t c = 0; c < CHAPTERS; ++c) put32(bytes, chaptersAt + c * CHAPTER + 4, hrefs[c]);
  for (uint32_t s = 0; s < total; ++s) {
    const size_t sentence = sentencesAt + static_cast<size_t>(s) * SENTENCE;
    const uint32_t inTrack = s % perTrack;
    const uint32_t track = s / perTrack;
    put32(bytes, sentence, inTrack * 8000);
    put32(bytes, sentence + 4, inTrack * 8000 + 7000);
    put32(bytes, sentence + 8, inTrack * 100);
    put32(bytes, sentence + 12, inTrack * 100 + 90);
    put16(bytes, sentence + 16, static_cast<uint16_t>(track));
    put16(bytes, sentence + 18, static_cast<uint16_t>(track % CHAPTERS));
    put32(bytes, sentence + 20, ids[s]);
  }
  memcpy(bytes.data() + stringsAt, strings.data(), strings.size());
  return bytes;
}

// The table takes over a malloc'd buffer. It is allocated at the exact size, so the sanitizer sees every read
// past the end.
bool parse(TimeTable& table, const std::vector<uint8_t>& bytes) {
  auto* copy = static_cast<uint8_t*>(malloc(bytes.empty() ? 1 : bytes.size()));
  if (!bytes.empty()) memcpy(copy, bytes.data(), bytes.size());
  return table.parse(copy, bytes.size());
}

bool accepts(const std::vector<uint8_t>& bytes) {
  TimeTable table;
  return parse(table, bytes);
}

// Everything the firmware does with an accepted table. The sum only keeps the reads from being optimised away.
size_t readEverything(const TimeTable& table, const uint16_t trackKey, const uint32_t positionMs) {
  size_t sum = strlen(table.title()) + table.bookId();
  for (uint32_t c = 0; c <= table.chapterCount(); ++c) sum += strlen(table.chapterHref(static_cast<uint16_t>(c)));
  for (uint32_t s = 0; s < table.sentences(); ++s) {
    const auto sentence = table.sentence(static_cast<int>(s));
    sum += sentence.startMs + sentence.endMs + sentence.textStart + sentence.textEnd + strlen(sentence.id);
    sum += strlen(table.chapterHref(sentence.chapter));
  }
  const uint16_t keys[] = {trackKey, TRACK_A, TRACK_B, 0, 0xFFFF};
  const uint32_t positions[] = {positionMs, 0, 1, 999, 1000, 5000, 0x7FFFFFFF, 0xFFFFFFFF};
  for (const uint16_t key : keys) {
    for (const uint32_t position : positions) {
      const int found = table.find(key, position);
      EXPECT_GE(found, -1);
      EXPECT_LT(found, static_cast<int>(table.sentences()));
      if (found >= 0) sum += strlen(table.sentence(found).id);
    }
  }
  return sum;
}

TEST(FollowTimeTable, ReadsAValidTable) {
  TimeTable table;
  const auto bytes = validTable();
  ASSERT_TRUE(parse(table, bytes));
  EXPECT_TRUE(table.loaded());
  EXPECT_EQ(table.bookId(), BOOK_ID);
  EXPECT_STREQ(table.title(), "Test Book");
  EXPECT_EQ(table.chapterCount(), 2);
  EXPECT_EQ(table.sentences(), SENTENCE_COUNT);
  EXPECT_EQ(table.bytes(), bytes.size());
  EXPECT_STREQ(table.chapterHref(0), "text/ch1.xhtml");
  EXPECT_STREQ(table.chapterHref(1), "text/ch2.xhtml");
  EXPECT_STREQ(table.chapterHref(2), "");

  const auto third = table.sentence(2);
  EXPECT_EQ(third.startMs, 4000u);
  EXPECT_EQ(third.endMs, 6000u);
  EXPECT_EQ(third.textStart, 61u);
  EXPECT_EQ(third.textEnd, 90u);
  EXPECT_EQ(third.track, 0);
  EXPECT_EQ(third.chapter, 0);
  EXPECT_STREQ(third.id, "s3");
}

TEST(FollowTimeTable, FindsTheSentenceBeingSpoken) {
  TimeTable table;
  ASSERT_TRUE(parse(table, validTable()));
  EXPECT_EQ(table.find(TRACK_A, 0), 0);
  EXPECT_EQ(table.find(TRACK_A, 999), 0);
  EXPECT_EQ(table.find(TRACK_A, 1000), 1);
  EXPECT_EQ(table.find(TRACK_A, 3000), 1) << "a pause keeps the sentence before it";
  EXPECT_EQ(table.find(TRACK_A, 4000), 2);
  EXPECT_EQ(table.find(TRACK_A, 0xFFFFFFFF), 2) << "past the end stays on the track's last sentence";
  EXPECT_EQ(table.find(TRACK_B, 499), -1) << "nothing is spoken before a track's first sentence";
  EXPECT_EQ(table.find(TRACK_B, 500), 3);
  EXPECT_EQ(table.find(TRACK_B, 1500), 4);
  EXPECT_EQ(table.find(0x1234, 1000), -1) << "an audio file the table does not know";
}

TEST(FollowTimeTable, UnloadedTableAnswersNothing) {
  TimeTable table;
  EXPECT_FALSE(table.loaded());
  EXPECT_EQ(table.find(TRACK_A, 0), -1);
  EXPECT_STREQ(table.chapterHref(0), "");
  ASSERT_TRUE(parse(table, validTable()));
  table.clear();
  EXPECT_FALSE(table.loaded());
  EXPECT_EQ(table.find(TRACK_A, 0), -1);
}

// A book of 200 hours has some 88,000 sentences in some 700 audio files; its table is a little over 3 MB and stays
// under the 4 MB the firmware reads. Nothing in the format or the lookup may give way at that size.
TEST(FollowTimeTable, ReadsATableAsLargeAsTwoHundredHours) {
  constexpr uint16_t TRACKS = 700;
  constexpr uint32_t PER_TRACK = 126;
  const std::vector<uint8_t> bytes = longTable(TRACKS, PER_TRACK);
  EXPECT_GT(bytes.size(), 3000000u);
  EXPECT_LT(bytes.size(), follow::MAX_TABLE_BYTES);

  TimeTable table;
  ASSERT_TRUE(parse(table, bytes));
  EXPECT_EQ(table.bytes(), bytes.size());
  EXPECT_EQ(table.sentences(), static_cast<uint32_t>(TRACKS) * PER_TRACK);
  for (uint16_t t = 0; t < TRACKS; ++t) {
    const auto key = static_cast<uint16_t>(t + 1);
    const int first = static_cast<int>(static_cast<uint32_t>(t) * PER_TRACK);
    ASSERT_EQ(table.find(key, 0), first);
    ASSERT_EQ(table.find(key, 50 * 8000 + 7500), first + 50);  // in the pause after the 51st sentence
    ASSERT_EQ(table.find(key, UINT32_MAX), first + static_cast<int>(PER_TRACK) - 1);
    const TimeTable::Sentence s = table.sentence(first + 50);
    ASSERT_EQ(s.startMs, 50u * 8000);
    ASSERT_EQ(s.textStart, 5000u);
    ASSERT_EQ(s.track, t);
    ASSERT_EQ(s.chapter, t % 10);
    ASSERT_EQ(std::string(s.id), "item" + std::to_string(t) + "-s50");
  }
  EXPECT_EQ(table.find(0, 0), -1);  // no audio file has this key
  EXPECT_EQ(table.find(static_cast<uint16_t>(TRACKS + 1), 0), -1);
}

TEST(FollowTimeTable, AcceptsATableWithoutSentences) {
  std::vector<uint8_t> bytes(HEADER + 2, 0);
  memcpy(bytes.data(), "IFP1", 4);
  put16(bytes, 4, 2);
  put16(bytes, 6, HEADER);
  put32(bytes, 20, HEADER);
  put32(bytes, 24, HEADER);
  put32(bytes, 28, HEADER);
  put32(bytes, 32, HEADER);
  put32(bytes, 36, 2);
  bytes[HEADER] = 'x';
  TimeTable table;
  ASSERT_TRUE(parse(table, bytes));
  EXPECT_STREQ(table.title(), "x");
  EXPECT_EQ(table.find(TRACK_A, 0), -1);
  EXPECT_STREQ(table.chapterHref(0), "");
}

TEST(FollowTimeTable, RejectsNothingAtAll) {
  TimeTable table;
  EXPECT_FALSE(table.parse(nullptr, 0));
  EXPECT_FALSE(table.parse(nullptr, 100));
  EXPECT_FALSE(table.loaded());
}

TEST(FollowTimeTable, RejectsEveryTruncation) {
  const auto bytes = validTable();
  for (size_t length = 0; length < bytes.size(); ++length) {
    const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
    TimeTable table;
    EXPECT_FALSE(parse(table, cut)) << "accepted a table cut to " << length << " bytes";
    EXPECT_FALSE(table.loaded());
  }
}

TEST(FollowTimeTable, RejectsAnotherFormat) {
  auto bytes = validTable();
  bytes[3] = '2';
  EXPECT_FALSE(accepts(bytes)) << "magic";
  bytes = validTable();
  put16(bytes, 4, 1);
  EXPECT_FALSE(accepts(bytes)) << "older version";
  put16(bytes, 4, 3);
  EXPECT_FALSE(accepts(bytes)) << "newer version";
  bytes = validTable();
  put16(bytes, 6, HEADER + 4);
  EXPECT_FALSE(accepts(bytes)) << "header size";
}

TEST(FollowTimeTable, RejectsSectionsOutsideTheFile) {
  const auto good = validTable();
  const auto size = static_cast<uint32_t>(good.size());
  const size_t offsets[] = {20, 24, 28, 32};
  const uint32_t outside[] = {size + 1, size - 1, 0x7FFFFFFF, 0xFFFFFFF0, 0xFFFFFFFF};
  for (const size_t field : offsets) {
    for (const uint32_t value : outside) {
      auto bytes = good;
      put32(bytes, field, value);
      EXPECT_FALSE(accepts(bytes)) << "offset field " << field << " = " << value;
    }
  }
  auto bytes = good;
  put16(bytes, 12, 0xFFFF);
  EXPECT_FALSE(accepts(bytes)) << "track count";
  bytes = good;
  put16(bytes, 14, 0xFFFF);
  EXPECT_FALSE(accepts(bytes)) << "chapter count";
  for (const uint32_t count : {SENTENCE_COUNT + 100, 0x0AAAAAABu, 0x7FFFFFFFu, 0xFFFFFFFFu}) {
    bytes = good;
    put32(bytes, 16, count);
    EXPECT_FALSE(accepts(bytes)) << "sentence count " << count;
  }
  for (const uint32_t length : {0u, size, 0x7FFFFFFFu, 0xFFFFFFFFu}) {
    bytes = good;
    put32(bytes, 36, length);
    EXPECT_FALSE(accepts(bytes)) << "strings size " << length;
  }
}

TEST(FollowTimeTable, RejectsTextWithoutAnEnd) {
  const Layout at{};
  const auto good = validTable();
  const auto stringsSize = static_cast<uint32_t>(good.size() - at.strings);

  // The last string is the last sentence's id: without its terminator it would run past the buffer.
  auto bytes = good;
  bytes.back() = 'x';
  EXPECT_FALSE(accepts(bytes));

  const size_t stringFields[] = {40, at.tracks + 4, at.tracks + TRACK + 4, at.chapters + 4,
                                 at.chapters + CHAPTER + 4, at.sentences + 20,
                                 at.sentences + (SENTENCE_COUNT - 1) * SENTENCE + 20};
  for (const size_t field : stringFields) {
    for (const uint32_t offset : {stringsSize, stringsSize + 1, 0x7FFFFFFFu, 0xFFFFFFFFu}) {
      bytes = good;
      put32(bytes, field, offset);
      EXPECT_FALSE(accepts(bytes)) << "string field " << field << " = " << offset;
    }
  }
}

TEST(FollowTimeTable, RejectsTracksPointingOutsideTheSentences) {
  const Layout at{};
  const auto good = validTable();
  struct Case {
    uint32_t first, count;
  };
  const Case cases[] = {{SENTENCE_COUNT + 1, 0}, {0, SENTENCE_COUNT + 1}, {3, 3}, {1, 0xFFFFFFFF},
                        {0xFFFFFFFF, 1},         {0xFFFFFFFF, 0xFFFFFFFF}, {0x80000000, 0x80000000}};
  for (const auto& c : cases) {
    auto bytes = good;
    put32(bytes, at.tracks + 12, c.first);
    put32(bytes, at.tracks + 16, c.count);
    EXPECT_FALSE(accepts(bytes)) << "first " << c.first << ", count " << c.count;
  }
  // A track may be empty and may sit at the very end.
  auto bytes = good;
  put32(bytes, at.tracks + 12, SENTENCE_COUNT);
  put32(bytes, at.tracks + 16, 0);
  TimeTable table;
  ASSERT_TRUE(parse(table, bytes));
  EXPECT_EQ(table.find(TRACK_A, 1000), -1);
}

TEST(FollowTimeTable, RejectsSentencesThatPointNowhere) {
  const Layout at{};
  const auto good = validTable();
  const size_t second = at.sentences + SENTENCE;

  auto bytes = good;
  put16(bytes, second + 16, 2);
  EXPECT_FALSE(accepts(bytes)) << "track that does not exist";
  put16(bytes, second + 16, 0xFFFF);
  EXPECT_FALSE(accepts(bytes));

  bytes = good;
  put16(bytes, second + 18, 2);
  EXPECT_FALSE(accepts(bytes)) << "chapter that does not exist";
  put16(bytes, second + 18, 0xFFFF);
  EXPECT_FALSE(accepts(bytes));

  bytes = good;
  put32(bytes, second + 8, 61);
  put32(bytes, second + 12, 60);
  EXPECT_FALSE(accepts(bytes)) << "text that ends before it starts";
}

TEST(FollowTimeTable, TimesInAnyOrderStayInsideTheTrack) {
  // The reader does not trust the times to be sorted: whatever they say, a lookup stays inside its track.
  const Layout at{};
  auto bytes = validTable();
  put32(bytes, at.sentences, 9000);
  put32(bytes, at.sentences + SENTENCE, 0xFFFFFFFF);
  put32(bytes, at.sentences + 2 * SENTENCE, 0);
  TimeTable table;
  ASSERT_TRUE(parse(table, bytes));
  for (const uint32_t position : {0u, 1u, 8999u, 9000u, 0x80000000u, 0xFFFFFFFFu}) {
    const int found = table.find(TRACK_A, position);
    EXPECT_GE(found, -1);
    EXPECT_LE(found, 2);
  }
}

TEST(FollowTimeTable, SurvivesRandomDamage) {
  const auto good = validTable();
  const auto size = static_cast<uint32_t>(good.size());
  const uint32_t interesting[] = {0,    1,    2,          SENTENCE_COUNT, SENTENCE_COUNT + 1, 0x7F,       0x80,
                                  0xFF, size, size - 1,   size + 1,       0xFFFF,             0x7FFFFFFF, 0x80000000,
                                  0xFFFFFFFE, 0xFFFFFFFF};
  std::mt19937 random(20261203);
  int accepted = 0;
  size_t sum = 0;
  for (int round = 0; round < 20000; ++round) {
    auto bytes = good;
    const int changes = 1 + static_cast<int>(random() % 4);
    for (int change = 0; change < changes; ++change) {
      switch (random() % 4) {
        case 0:  // one byte
          bytes[random() % bytes.size()] = static_cast<uint8_t>(random());
          break;
        case 1:  // a 32-bit field gets a value that likes to break bounds checks
          put32(bytes, (random() % (bytes.size() / 4 - 1)) * 4, interesting[random() % std::size(interesting)]);
          break;
        case 2:  // a 32-bit field gets anything
          put32(bytes, (random() % (bytes.size() / 4 - 1)) * 4, static_cast<uint32_t>(random()));
          break;
        default:  // the end is missing
          bytes.resize(random() % (bytes.size() + 1));
          break;
      }
      if (bytes.size() < 8) break;
    }
    TimeTable table;
    if (!parse(table, bytes)) {
      EXPECT_FALSE(table.loaded());
      continue;
    }
    ++accepted;
    sum += readEverything(table, static_cast<uint16_t>(random()), static_cast<uint32_t>(random()));
  }
  // Damage to times, text positions or names leaves a table that is valid but says something else.
  EXPECT_GT(accepted, 100) << "the damage is too coarse to test lookups; sum " << sum;
}

// ---- The 16 bytes from the phone ----

// Allocated at the exact length, so a read past the message is seen.
bool decode(const std::vector<uint8_t>& message, PlayState& out) {
  auto* copy = static_cast<uint8_t*>(malloc(message.empty() ? 1 : message.size()));
  if (!message.empty()) memcpy(copy, message.data(), message.size());
  const bool ok = follow::decodeState(copy, message.size(), out);
  free(copy);
  return ok;
}

// The example from docs/protocol.md: playing, book 0x5209C9F3, track 0x29B1, 123.456 s, speed 1.25, message 7.
std::vector<uint8_t> documentedMessage() {
  return {0x01, 0x01, 0xf3, 0xc9, 0x09, 0x52, 0xb1, 0x29, 0x40, 0xe2, 0x01, 0x00, 0xe2, 0x04, 0x07, 0x00};
}

TEST(FollowState, DecodesTheDocumentedMessage) {
  PlayState state;
  ASSERT_TRUE(decode(documentedMessage(), state));
  EXPECT_TRUE(state.playing);
  EXPECT_FALSE(state.seeked);
  EXPECT_EQ(state.markStyle, MarkStyle::Underline);
  EXPECT_FALSE(state.shortMark);
  EXPECT_EQ(state.bookId, 0x5209C9F3u);
  EXPECT_EQ(state.trackKey, 0x29B1);
  EXPECT_EQ(state.positionMs, 123456u);
  EXPECT_EQ(state.speedPermille, 1250);
  EXPECT_EQ(state.seq, 7);
}

TEST(FollowState, ReadsTheFlags) {
  auto message = documentedMessage();
  PlayState state;
  message[1] = 0x02;
  ASSERT_TRUE(decode(message, state));
  EXPECT_FALSE(state.playing);
  EXPECT_TRUE(state.seeked);

  message[1] = 0x20;
  ASSERT_TRUE(decode(message, state));
  EXPECT_TRUE(state.shortMark);
  EXPECT_FALSE(state.seeked);

  const MarkStyle styles[] = {MarkStyle::Underline, MarkStyle::MarginBar, MarkStyle::Frame, MarkStyle::Gray,
                              MarkStyle::Off};
  for (uint8_t style = 0; style < 8; ++style) {
    message[1] = static_cast<uint8_t>(style << 2);
    ASSERT_TRUE(decode(message, state));
    // A style this firmware does not know is drawn as the underline, not passed on as a number out of range.
    EXPECT_EQ(state.markStyle, style <= 4 ? styles[style] : MarkStyle::Underline) << "style " << int(style);
  }

  // Bits nobody has given a meaning yet change nothing.
  message[1] = 0xC1;
  ASSERT_TRUE(decode(message, state));
  EXPECT_TRUE(state.playing);
  EXPECT_FALSE(state.seeked);
  EXPECT_FALSE(state.shortMark);
  EXPECT_EQ(state.markStyle, MarkStyle::Underline);
}

TEST(FollowState, RejectsShortMessagesAndLeavesTheStateAlone) {
  const auto message = documentedMessage();
  for (size_t length = 0; length < message.size(); ++length) {
    PlayState state;
    state.bookId = 77;
    state.positionMs = 88;
    const std::vector<uint8_t> cut(message.begin(), message.begin() + static_cast<std::ptrdiff_t>(length));
    EXPECT_FALSE(decode(cut, state)) << length << " bytes";
    EXPECT_EQ(state.bookId, 77u);
    EXPECT_EQ(state.positionMs, 88u);
  }
  PlayState state;
  EXPECT_FALSE(follow::decodeState(nullptr, 16, state));
  EXPECT_FALSE(follow::decodeState(nullptr, 0, state));
}

TEST(FollowState, RejectsOtherVersions) {
  auto message = documentedMessage();
  PlayState state;
  for (const uint8_t version : {0, 2, 3, 0x7F, 0x80, 0xFF}) {
    message[0] = version;
    EXPECT_FALSE(decode(message, state)) << "version " << int(version);
  }
}

TEST(FollowState, ReadsOnlyTheFirstSixteenBytes) {
  auto message = documentedMessage();
  message.insert(message.end(), {0xDE, 0xAD, 0xBE, 0xEF});
  PlayState state;
  ASSERT_TRUE(decode(message, state));
  EXPECT_EQ(state.positionMs, 123456u);
  EXPECT_EQ(state.seq, 7);
}

TEST(FollowState, SpeedZeroCountsAsNormalSpeed) {
  auto message = documentedMessage();
  message[12] = 0;
  message[13] = 0;
  PlayState state;
  ASSERT_TRUE(decode(message, state));
  EXPECT_EQ(state.speedPermille, 1000);
}

TEST(FollowState, PositionMovesOnWhilePlaying) {
  PlayState state;
  state.positionMs = 10000;
  state.receivedAtMs = 5000;
  state.speedPermille = 1250;
  state.playing = false;
  EXPECT_EQ(state.positionAt(7000), 10000u) << "paused: the position stands still";
  state.playing = true;
  EXPECT_EQ(state.positionAt(5000), 10000u);
  EXPECT_EQ(state.positionAt(7000), 12500u) << "2 s at speed 1.25";

  // millis() wraps after 49 days; the difference still comes out right.
  state.receivedAtMs = 0xFFFFFF00;
  state.speedPermille = 1000;
  EXPECT_EQ(state.positionAt(0x00000100), 10000u + 0x200);

  // The largest values a message can carry: no overflow trap, just a number.
  state.positionMs = 0xFFFFFFFF;
  state.speedPermille = 0xFFFF;
  state.receivedAtMs = 0;
  (void)state.positionAt(0xFFFFFFFF);
}

TEST(FollowState, SurvivesRandomMessages) {
  std::mt19937 random(16);
  int accepted = 0;
  for (int round = 0; round < 200000; ++round) {
    std::vector<uint8_t> message(random() % 24);
    for (auto& byte : message) byte = static_cast<uint8_t>(random());
    if (!message.empty() && random() % 2 == 0) message[0] = 1;  // half of them get past the version check
    PlayState state;
    if (!decode(message, state)) {
      EXPECT_TRUE(message.size() < 16 || message[0] != 1);
      continue;
    }
    ++accepted;
    EXPECT_GE(message.size(), 16u);
    EXPECT_LE(static_cast<uint8_t>(state.markStyle), static_cast<uint8_t>(MarkStyle::Off));
    EXPECT_NE(state.speedPermille, 0);
    (void)state.positionAt(static_cast<uint32_t>(random()));
  }
  EXPECT_GT(accepted, 1000);
}

}  // namespace
