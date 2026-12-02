#pragma once

#if INKFOLLOWPOINT

#include <FollowLink.h>
#include <FollowTimeTable.h>

#include <cstdint>
#include <vector>

class Epub;

// InkFollowPoint follow mode for one open book: loads the book's sentence time table, listens to the phone that
// plays the audiobook and reports where the spoken sentence is. Never active after a restart.
class FollowMode {
 public:
  enum class Note : uint8_t { None, Waiting, Connected, OtherBook, PageTurnerOn, Stopped, Failed };

  struct Target {
    int spineIndex = -1;
    uint32_t textOffset = 0;  // visible text offset of the sentence in that spine item
  };

  // How long stop() waits for the radio to be released: briefly when the reader goes on, longer before sleep or
  // Wi-Fi, which must not start beside the Bluetooth stack.
  static constexpr uint32_t QUICK_STOP_MS = 300;
  // Worst case: a connect in flight (3 s plus setup) and then the full release wait of 10 s.
  static constexpr uint32_t FULL_STOP_MS = 15000;

  static bool bookHasTable(const Epub& epub);

  bool start(const Epub& epub);
  // True when the radio is released within waitMs; it is released in the background otherwise.
  bool stop(uint32_t waitMs);
  bool active() const { return isActive; }

  // Call from the reader loop. True when the spoken sentence changed; out names where it is.
  bool poll(Target& out);
  // Playing, or heard from the phone recently: the reader must not fall asleep under the listener.
  bool keepAwake() const;
  // One-shot status for a short popup; Note::None when nothing new happened.
  Note takeNote();

 private:
  void end(Note note);

  follow::TimeTable table;
  std::vector<int16_t> spineOfChapter;
  follow::PlayState state;
  bool isActive = false;
  bool haveState = false;
  bool wasConnected = false;
  bool otherBookNoted = false;
  bool playing = false;  // the phone plays this book and the link is up
  int lastSentence = -1;
  uint32_t lastMessageMs = 0;  // last message about this book: another book playing keeps nothing awake
  Note pendingNote = Note::None;
};

#endif
