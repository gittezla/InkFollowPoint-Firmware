#pragma once

#include <cstddef>
#include <cstdint>

namespace follow {

// How the listener wants the spoken text marked on the page; chosen in the companion app and sent with every
// message (flags bits 2-4). An app that does not know the choice sends 0, the underline.
enum class MarkStyle : uint8_t { Underline = 0, MarginBar = 1, Frame = 2, Gray = 3, Off = 4 };

// Latest playback state the phone reported.
struct PlayState {
  uint32_t bookId = 0;
  uint32_t positionMs = 0;    // inside the audio file identified by trackKey
  uint32_t receivedAtMs = 0;  // millis() when the message arrived
  uint16_t trackKey = 0;
  uint16_t speedPermille = 1000;
  uint16_t seq = 0;
  bool playing = false;
  bool seeked = false;
  MarkStyle markStyle = MarkStyle::Underline;
  bool shortMark = false;  // mark a few words around the voice, not the whole sentence (flags bit 5)

  // Where playback is now: the reported position advanced by the time since it arrived.
  uint32_t positionAt(uint32_t nowMs) const;
};

// Decodes one 16-byte state message; false for an unknown version or length. Reads nothing past length and
// leaves out untouched when it returns false. No radio code: the host tests run it on hostile input.
bool decodeState(const uint8_t* data, size_t length, PlayState& out);

}  // namespace follow
