#if INKFOLLOWPOINT

#include "FollowTimeTable.h"

#include <Logging.h>

#include <cstring>

namespace follow {

namespace {
constexpr size_t HEADER_SIZE = 48;
constexpr size_t TRACK_SIZE = 20;
constexpr size_t CHAPTER_SIZE = 8;
constexpr size_t SENTENCE_SIZE = 24;
constexpr uint16_t FORMAT_VERSION = 2;

bool fits(size_t offset, size_t count, size_t itemSize, size_t total) {
  return offset <= total && count <= (total - offset) / itemSize;
}
}  // namespace

uint16_t TimeTable::u16(const size_t at) const {
  uint16_t v;
  memcpy(&v, data.get() + at, sizeof(v));  // little endian on ESP32; memcpy avoids unaligned loads
  return v;
}

uint32_t TimeTable::u32(const size_t at) const {
  uint32_t v;
  memcpy(&v, data.get() + at, sizeof(v));
  return v;
}

bool TimeTable::validString(const uint32_t offset) const {
  if (offset >= stringsSize) return false;
  const auto* start = data.get() + stringsOffset + offset;
  return memchr(start, '\0', stringsSize - offset) != nullptr;
}

const char* TimeTable::string(const uint32_t offset) const {
  return reinterpret_cast<const char*>(data.get() + stringsOffset + offset);
}

bool TimeTable::parse(uint8_t* bytes, const size_t length) {
  data.reset(bytes);
  size = length;
  const auto fail = [this](const char* why) {
    LOG_ERR("FLW", "Time table rejected: %s", why);
    data.reset();
    return false;
  };
  if (!bytes || size < HEADER_SIZE) return fail("too short");
  if (memcmp(bytes, "IFP1", 4) != 0) return fail("bad magic");
  if (u16(4) != FORMAT_VERSION || u16(6) != HEADER_SIZE) return fail("unsupported version");
  bookIdValue = u32(8);
  trackCount = u16(12);
  chapterCountValue = u16(14);
  sentenceCount = u32(16);
  tracksOffset = u32(20);
  chaptersOffset = u32(24);
  sentencesOffset = u32(28);
  stringsOffset = u32(32);
  stringsSize = u32(36);
  titleOffset = u32(40);
  if (!fits(tracksOffset, trackCount, TRACK_SIZE, size) ||
      !fits(chaptersOffset, chapterCountValue, CHAPTER_SIZE, size) ||
      !fits(sentencesOffset, sentenceCount, SENTENCE_SIZE, size) || !fits(stringsOffset, stringsSize, 1, size)) {
    return fail("section out of range");
  }
  if (stringsSize == 0 || !validString(titleOffset)) return fail("bad title");
  for (uint16_t t = 0; t < trackCount; ++t) {
    const size_t at = tracksOffset + t * TRACK_SIZE;
    const uint32_t first = u32(at + 12);
    const uint32_t count = u32(at + 16);
    if (first > sentenceCount || count > sentenceCount - first || !validString(u32(at + 4))) return fail("bad track");
  }
  for (uint16_t c = 0; c < chapterCountValue; ++c) {
    if (!validString(u32(chaptersOffset + c * CHAPTER_SIZE + 4))) return fail("bad chapter");
  }
  for (uint32_t s = 0; s < sentenceCount; ++s) {
    const size_t at = sentencesOffset + s * SENTENCE_SIZE;
    if (u32(at + 8) > u32(at + 12) || u16(at + 16) >= trackCount || u16(at + 18) >= chapterCountValue ||
        !validString(u32(at + 20))) {
      return fail("bad sentence");
    }
  }
  LOG_INF("FLW", "Time table: %u sentences, %u tracks, %u chapters, book %08x", static_cast<unsigned>(sentenceCount),
          trackCount, chapterCountValue, static_cast<unsigned>(bookIdValue));
  return true;
}

const char* TimeTable::chapterHref(const uint16_t chapter) const {
  if (!data || chapter >= chapterCountValue) return "";
  return string(u32(chaptersOffset + chapter * CHAPTER_SIZE + 4));
}

TimeTable::Sentence TimeTable::sentence(const int index) const {
  const size_t at = sentencesOffset + static_cast<size_t>(index) * SENTENCE_SIZE;
  return {u32(at), u32(at + 4), u32(at + 8), u32(at + 12), u16(at + 16), u16(at + 18), string(u32(at + 20))};
}

int TimeTable::find(const uint16_t trackKey, const uint32_t positionMs) const {
  if (!data) return -1;
  for (uint16_t t = 0; t < trackCount; ++t) {
    const size_t at = tracksOffset + t * TRACK_SIZE;
    if (u16(at) != trackKey) continue;
    const uint32_t first = u32(at + 12);
    const uint32_t count = u32(at + 16);
    if (count == 0 || positionMs < u32(sentencesOffset + first * SENTENCE_SIZE)) return -1;
    uint32_t lo = first;
    uint32_t hi = first + count - 1;
    while (lo < hi) {  // last sentence with startMs <= positionMs
      const uint32_t mid = lo + (hi - lo + 1) / 2;
      if (u32(sentencesOffset + mid * SENTENCE_SIZE) <= positionMs) {
        lo = mid;
      } else {
        hi = mid - 1;
      }
    }
    return static_cast<int>(lo);
  }
  return -1;
}

}  // namespace follow

#endif
