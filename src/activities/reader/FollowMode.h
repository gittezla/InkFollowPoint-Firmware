#pragma once

#if INKFOLLOWPOINT

#include <FollowLink.h>
#include <FollowTimeTable.h>

#include <cstdint>
#include <vector>

class Epub;

// InkFollowPoint follow mode for one open book: loads the book's sentence time table, listens to the phone that
// plays the audiobook and reports where in the text the narration is. Never active after a restart.
class FollowMode {
 public:
  enum class Note : uint8_t { None, Waiting, Connected, OtherBook, PageTurnerOn, Stopped, Failed };

  struct Target {
    int spineIndex = -1;
    // Visible text offset in that spine item where the narration is now: inside the spoken sentence, estimated
    // from the time into it, so a sentence that runs over a page break turns the page when the voice gets there.
    uint32_t textOffset = 0;
    // What the reader marks on the page, as a visible text range in that spine item: the spoken sentence, or with
    // the short mark the stretch of it the voice is in. Empty when the listener switched marking off.
    uint32_t markStart = 0;
    uint32_t markEnd = 0;
    follow::MarkStyle markStyle = follow::MarkStyle::Underline;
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

  // Call from the reader loop. True while the place of the narration is known; out names it. False while there is
  // nothing to show: no message yet, another book, before a track's first sentence, or playback the reader can no
  // longer vouch for (link down, or no message for several heartbeats).
  bool poll(Target& out);
  // Heard about this book from the phone in the last two minutes (while it plays, every 5 s): the reader must
  // not fall asleep under the listener.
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
  uint32_t lastMessageMs = 0;  // last message about this book: another book playing keeps nothing awake
  Note pendingNote = Note::None;
};

#endif
