#if INKFOLLOWPOINT

#include "FollowState.h"

namespace follow {

namespace {
constexpr uint8_t PROTOCOL_VERSION = 1;
constexpr size_t STATE_SIZE = 16;

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}
}  // namespace

uint32_t PlayState::positionAt(const uint32_t nowMs) const {
  if (!playing) return positionMs;
  const uint64_t elapsed = static_cast<uint32_t>(nowMs - receivedAtMs);
  return positionMs + static_cast<uint32_t>(elapsed * speedPermille / 1000);
}

bool decodeState(const uint8_t* data, const size_t length, PlayState& out) {
  if (!data || length < STATE_SIZE || data[0] != PROTOCOL_VERSION) return false;
  out.playing = (data[1] & 0x01) != 0;
  out.seeked = (data[1] & 0x02) != 0;
  const uint8_t style = (data[1] >> 2) & 0x07;
  out.markStyle = style <= static_cast<uint8_t>(MarkStyle::Off) ? static_cast<MarkStyle>(style) : MarkStyle::Underline;
  out.shortMark = (data[1] & 0x20) != 0;
  out.bookId = le32(data + 2);
  out.trackKey = le16(data + 6);
  out.positionMs = le32(data + 8);
  out.speedPermille = le16(data + 12);
  out.seq = le16(data + 14);
  if (out.speedPermille == 0) out.speedPermille = 1000;
  return true;
}

}  // namespace follow

#endif
