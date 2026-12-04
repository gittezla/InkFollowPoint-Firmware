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

  // Figures for sizing (memory, the link task's stack, battery) go to the log, which a reader with locked USB
  // cannot show. If the listener has put a file of this name on the card, every session appends its figures
  // to it; follow mode never creates the file.
  static constexpr const char* REPORT_PATH = "/inkfollowpoint-log.txt";

  FollowMode() = default;
  FollowMode(const FollowMode&) = delete;
  FollowMode& operator=(const FollowMode&) = delete;
  ~FollowMode() { report(); }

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
  // The spine item the narration reaches after the chapter it is in now, so the reader can lay it out ahead.
  // -1 while no place is known, and in the book's last chapter.
  int nextSpine() const { return isActive ? nextSpineIndex : -1; }
  // The reader laid out pages of the next chapter ahead; counted for the session report.
  void notePrepared(uint16_t pages, uint32_t tookMs);

 private:
  void end(Note note);
  void report();  // appends the ended session's figures to REPORT_PATH, once

  follow::TimeTable table;
  std::vector<int16_t> spineOfChapter;
  follow::PlayState state;
  bool isActive = false;
  bool haveState = false;
  bool wasConnected = false;
  bool otherBookNoted = false;
  bool heardFromPhone = false;    // a message from the phone connected now
  bool hopped = false;            // the last phone was dropped for playing another book
  uint32_t wrongBookSinceMs = 0;  // since when the connected phone is known to play another book
  uint32_t lastHopMs = 0;         // 0: not dropped a phone since this book was last heard
  uint32_t startedAtMs = 0;
  uint32_t endedAtMs = 0;
  uint16_t batteryAtStart = 0;
  uint16_t batteryAtEnd = 0;
  uint32_t tableBytes = 0;
  uint32_t tableReadyMs = 0;  // reading it from the book, checking it and finding its chapters
  uint32_t tableSentences = 0;
  uint32_t internalFreeAtStart = 0;
  uint32_t psramFreeAtStart = 0;
  uint32_t prepareLongestMs = 0;
  uint16_t prepareCount = 0;
  uint16_t preparePages = 0;
  bool reportDue = false;  // a session ended and its figures are not written yet
  uint32_t lastMessageMs = 0;  // last message about this book: another book playing keeps nothing awake
  uint32_t nextKnownFor = UINT32_MAX;  // the table chapter nextSpineIndex was looked up for
  int nextSpineIndex = -1;
  Note pendingNote = Note::None;
};

#endif
