#include "FollowMode.h"

#if INKFOLLOWPOINT

#include <Arduino.h>
#include <BlePageTurner.h>
#include <Epub.h>
#include <FollowLink.h>
#include <Logging.h>
#include <Txt.h>

#include "CrossPointSettings.h"

namespace {
// The link outlives any reader screen: its worker task may still be closing after the book is left.
follow::Link& link() {
  static follow::Link instance;
  return instance;
}

// Without any message for this long the phone has gone; follow mode turns itself off to spare the battery.
constexpr uint32_t SILENCE_STOP_MS = 10UL * 60 * 1000;
// After the last message while paused, the reader may sleep again on its usual timeout.
constexpr uint32_t PAUSED_AWAKE_MS = 2UL * 60 * 1000;

bool pageTurnerWantsRadio() {
  const bleturner::Status st = bleturner::status();
  return SETTINGS.ble.enabled || st.running || st.starting || st.stopping;
}
}  // namespace

bool FollowMode::bookHasTable(const Epub& epub) {
  if (Txt::isTxtOrMd(epub.getPath())) return false;  // getItemSize() answers with the file size for these
  size_t size = 0;
  return epub.getItemSize(follow::TIME_TABLE_PATH, &size) && size > 0;
}

bool FollowMode::start(const Epub& epub) {
  if (isActive) return true;
  if (pageTurnerWantsRadio()) {
    pendingNote = Note::PageTurnerOn;
    return false;
  }
  if (follow::radioBusy()) {  // the last session is still releasing the stack
    pendingNote = Note::Failed;
    return false;
  }
  size_t size = 0;
  uint8_t* bytes = epub.readItemContentsToBytes(follow::TIME_TABLE_PATH, &size);
  if (!bytes || !table.parse(bytes, size)) {  // parse() owns bytes from here, also on failure
    LOG_ERR("FLW", "No usable time table in %s", epub.getPath().c_str());
    pendingNote = Note::Failed;
    return false;
  }
  spineOfChapter.assign(table.chapterCount(), -1);
  for (uint16_t c = 0; c < table.chapterCount(); ++c) {
    spineOfChapter[c] = static_cast<int16_t>(epub.resolveHrefToSpineIndex(table.chapterHref(c)));
  }
  if (!link().start()) {
    table.clear();
    pendingNote = Note::Failed;
    return false;
  }
  isActive = true;
  wasConnected = false;
  otherBookNoted = false;
  lastSentence = -1;
  playing = false;
  haveState = false;
  state = follow::PlayState{};
  lastMessageMs = millis();
  pendingNote = Note::Waiting;
  LOG_INF("FLW", "Follow mode on");
  return true;
}

void FollowMode::end(const Note note) {
  isActive = false;
  playing = false;
  haveState = false;
  table.clear();
  spineOfChapter.clear();
  spineOfChapter.shrink_to_fit();
  pendingNote = note;
}

bool FollowMode::stop(const uint32_t waitMs) {
  if (isActive) {
    end(Note::Stopped);
    LOG_INF("FLW", "Follow mode off");
  }
  return link().stop(waitMs);
}

bool FollowMode::keepAwake() const { return isActive && (playing || millis() - lastMessageMs < PAUSED_AWAKE_MS); }

FollowMode::Note FollowMode::takeNote() {
  const Note note = pendingNote;
  pendingNote = Note::None;
  return note;
}

bool FollowMode::poll(Target& out) {
  if (!isActive) return false;
  const uint32_t now = millis();
  if (SETTINGS.ble.enabled) {  // the page turner was switched on: it waits until the stack is released
    link().stop(0);
    end(Note::PageTurnerOn);
    return false;
  }
  if (link().failed() || link().state() == follow::Link::State::Off) {
    link().stop(0);
    end(Note::Failed);
    return false;
  }
  const bool connected = link().state() == follow::Link::State::Connected;
  if (connected && !wasConnected) pendingNote = Note::Connected;
  wasConnected = connected;

  const bool fresh = link().takeNew(state);
  if (fresh) haveState = true;
  const bool sameBook = haveState && state.bookId == table.bookId();
  if (fresh && sameBook) lastMessageMs = now;
  // Silence, or only another book playing, for this long: the listener is not needed.
  if (now - lastMessageMs > SILENCE_STOP_MS) {
    stop(0);
    return false;
  }
  // A dropped link counts as paused: no page turns from the reader's own clock, and the reader may sleep again.
  playing = connected && sameBook && state.playing;
  if (!haveState) return false;
  if (!sameBook) {
    if (!otherBookNoted) pendingNote = Note::OtherBook;
    otherBookNoted = true;
    return false;
  }
  otherBookNoted = false;
  if (!connected && state.playing) return false;

  const int index = table.find(state.trackKey, state.positionAt(now));
  if (index < 0 || index == lastSentence) return false;
  lastSentence = index;
  const follow::TimeTable::Sentence s = table.sentence(index);
  out.spineIndex = s.chapter < spineOfChapter.size() ? spineOfChapter[s.chapter] : -1;
  out.textOffset = s.textStart;
  return out.spineIndex >= 0;
}

#endif
