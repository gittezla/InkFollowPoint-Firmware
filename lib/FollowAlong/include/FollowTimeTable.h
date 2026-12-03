#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>

namespace follow {

// Path of the time table inside a reader EPUB made by inkfollowpoint-convert.
inline constexpr const char* TIME_TABLE_PATH = "META-INF/inkfollowpoint.ifp";
// The table is held in memory as a whole (about 35 bytes per sentence: 0.9 MB for 50 hours of audio). Larger
// files are not read: 4 MB would be some 200 hours.
inline constexpr size_t MAX_TABLE_BYTES = 4u * 1024 * 1024;

// Read-only view of an InkFollowPoint time table, format version 2 (docs/timetable-format.md in the InkFollowPoint
// repository). Each sentence carries its visible text offset in the chapter, counted like the chapter parser's
// visibleTextOffset, so the reader finds its page without anchors.
// The table owns its bytes; every offset is checked once in parse(), so lookups need no further checks.
class TimeTable {
 public:
  struct Sentence {
    uint32_t startMs;
    uint32_t endMs;
    uint32_t textStart;  // visible text offset of the sentence's first character in its chapter
    uint32_t textEnd;    // and just after its last one
    uint16_t track;
    uint16_t chapter;
    const char* id;
  };

  // Takes ownership of a buffer allocated with malloc (Epub::readItemContentsToBytes).
  bool parse(uint8_t* data, size_t size);
  bool loaded() const { return data != nullptr; }
  void clear() { data.reset(); }

  uint32_t bookId() const { return bookIdValue; }
  const char* title() const { return string(titleOffset); }
  uint16_t chapterCount() const { return chapterCountValue; }
  uint32_t sentences() const { return sentenceCount; }
  size_t bytes() const { return size; }
  const char* chapterHref(uint16_t chapter) const;

  // Index of the sentence spoken at positionMs in the audio file with this key, or -1.
  // A pause between two sentences keeps the previous one; before a track's first sentence there is none.
  int find(uint16_t trackKey, uint32_t positionMs) const;
  Sentence sentence(int index) const;

 private:
  struct Freer {
    void operator()(uint8_t* p) const { free(p); }
  };
  std::unique_ptr<uint8_t, Freer> data;
  size_t size = 0;
  uint32_t bookIdValue = 0;
  uint16_t trackCount = 0;
  uint16_t chapterCountValue = 0;
  uint32_t sentenceCount = 0;
  uint32_t tracksOffset = 0;
  uint32_t chaptersOffset = 0;
  uint32_t sentencesOffset = 0;
  uint32_t stringsOffset = 0;
  uint32_t stringsSize = 0;
  uint32_t titleOffset = 0;

  uint16_t u16(size_t at) const;
  uint32_t u32(size_t at) const;
  bool validString(uint32_t offset) const;
  const char* string(uint32_t offset) const;
};

}  // namespace follow
