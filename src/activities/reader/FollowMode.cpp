#include "FollowMode.h"

#if INKFOLLOWPOINT

#include <Arduino.h>
#include <BlePageTurner.h>
#include <Epub.h>
#include <FollowLink.h>
#include <HalMemory.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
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
// The phone sends every 5 s while playing. Four missed messages: playback is no longer vouched for (a lost
// "paused" message, the player gone), so the reader stops advancing on its own clock.
constexpr uint32_t STALE_PLAYING_MS = 20UL * 1000;
// The page is asked for this much ahead of the voice: the message's way here and the e-ink refresh take time.
constexpr uint32_t TURN_LEAD_MS = 500;
// Length of the short mark in characters of text: about six English words with their spaces.
constexpr uint32_t SHORT_MARK_CHARS = 36;
// A connected phone that plays another book is dropped after this long, to look for another phone (two listeners
// in one room). Long enough for a phone that is only changing books.
constexpr uint32_t HOP_AFTER_MS = 3000;
// With one phone around, the reader comes back to it; it is not dropped again before this.
constexpr uint32_t HOP_AGAIN_MS = 60UL * 1000;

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
  report();  // of the session before, if it is still owed
  if (pageTurnerWantsRadio()) {
    pendingNote = Note::PageTurnerOn;
    return false;
  }
  if (follow::radioBusy()) {  // the last session is still releasing the stack
    pendingNote = Note::Failed;
    return false;
  }
  const uint32_t loadStartMs = millis();
  size_t size = 0;
  if (!epub.getItemSize(follow::TIME_TABLE_PATH, &size) || size > follow::MAX_TABLE_BYTES) {
    LOG_ERR("FLW", "Time table missing or too large (%u bytes)", static_cast<unsigned>(size));
    pendingNote = Note::Failed;
    return false;
  }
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
  tableReadyMs = millis() - loadStartMs;
  if (!link().start()) {
    table.clear();
    pendingNote = Note::Failed;
    return false;
  }
  isActive = true;
  wasConnected = false;
  otherBookNoted = false;
  heardFromPhone = false;
  hopped = false;
  lastHopMs = 0;
  haveState = false;
  nextKnownFor = UINT32_MAX;
  nextSpineIndex = -1;
  state = follow::PlayState{};
  lastMessageMs = millis();
  startedAtMs = lastMessageMs;
  batteryAtStart = powerManager.getBatteryPercentage();
  pendingNote = Note::Waiting;
  // Figures for sizing: in the log, and at the end of the session in REPORT_PATH if that file exists.
  tableBytes = static_cast<uint32_t>(table.bytes());
  tableSentences = table.sentences();
  internalFreeAtStart = static_cast<uint32_t>(HalMemory::getInternalHeap().freeBytes);
  psramFreeAtStart = static_cast<uint32_t>(HalMemory::getPsramHeap().freeBytes);
  prepareCount = 0;
  preparePages = 0;
  prepareLongestMs = 0;
  LOG_INF("FLW",
          "Follow mode on: table %u bytes, %u sentences, ready in %u ms; RAM free %u internal, %u PSRAM; battery %u%%",
          static_cast<unsigned>(tableBytes), static_cast<unsigned>(tableSentences), static_cast<unsigned>(tableReadyMs),
          static_cast<unsigned>(internalFreeAtStart), static_cast<unsigned>(psramFreeAtStart), batteryAtStart);
  return true;
}

void FollowMode::end(const Note note) {
  endedAtMs = millis();
  batteryAtEnd = powerManager.getBatteryPercentage();
  reportDue = true;
  LOG_INF("FLW", "Follow mode ran %u min; battery %u%% -> %u%%", static_cast<unsigned>((endedAtMs - startedAtMs) / 60000),
          batteryAtStart, batteryAtEnd);
  isActive = false;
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
  const bool released = link().stop(waitMs);
  // With the radio released the link task's figures are final. After the long wait nothing may follow (sleep):
  // write what is known. Otherwise poll(), the next start or the destructor writes the report.
  if (released || waitMs >= FULL_STOP_MS) report();
  return released;
}

void FollowMode::notePrepared(const uint16_t pages, const uint32_t tookMs) {
  ++prepareCount;
  preparePages += pages;
  if (tookMs > prepareLongestMs) prepareLongestMs = tookMs;
}

void FollowMode::report() {
  if (!reportDue) return;
  reportDue = false;
  if (!Storage.exists(REPORT_PATH)) return;  // the listener did not ask for figures
  HalFile file = Storage.open(REPORT_PATH, O_WRONLY | O_APPEND);
  if (!file) return;
  const follow::LinkFigures f = link().figures();
  file.printf("InkFollowPoint " CROSSPOINT_VERSION ": follow session of %u min\r\n",
              static_cast<unsigned>((endedAtMs - startedAtMs) / 60000));
  file.printf("  time table: %u bytes, %u sentences, ready in %u ms\r\n", static_cast<unsigned>(tableBytes),
              static_cast<unsigned>(tableSentences), static_cast<unsigned>(tableReadyMs));
  file.printf("  free memory at start: %u bytes internal, %u bytes PSRAM\r\n", static_cast<unsigned>(internalFreeAtStart),
              static_cast<unsigned>(psramFreeAtStart));
  if (f.heapBefore != 0) {
    file.printf("  Bluetooth: took %d bytes of internal memory, largest free block then %u bytes\r\n",
                static_cast<int>(f.heapBefore) - static_cast<int>(f.heapUp), static_cast<unsigned>(f.largestBlockUp));
  } else {
    file.printf("  Bluetooth: did not start\r\n");
  }
  file.printf("  link task stack: %u of %u bytes never used%s\r\n", static_cast<unsigned>(f.stackUnused),
              static_cast<unsigned>(f.stackSize), f.stackFinal ? "" : " (so far; the task was still closing)");
  file.printf("  next chapter laid out ahead: %u times, %u pages, longest %u ms\r\n", prepareCount, preparePages,
              static_cast<unsigned>(prepareLongestMs));
  file.printf("  battery: %u%% -> %u%%\r\n\r\n", batteryAtStart, batteryAtEnd);
  file.close();
}

// While this book plays, a message comes every 5 s, so one test covers playing and the time after a pause. It
// needs no state that only poll() keeps fresh: poll() does not run under the reader's toolbar.
bool FollowMode::keepAwake() const { return isActive && millis() - lastMessageMs < PAUSED_AWAKE_MS; }

FollowMode::Note FollowMode::takeNote() {
  const Note note = pendingNote;
  pendingNote = Note::None;
  return note;
}

bool FollowMode::poll(Target& out) {
  if (!isActive) {
    if (reportDue && !follow::radioBusy()) report();  // the link task has ended: its figures are final
    return false;
  }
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
  // After a phone was dropped for another book, "connected" is only said once this book is heard.
  if (connected && !wasConnected && !hopped) pendingNote = Note::Connected;
  if (!connected && wasConnected) heardFromPhone = false;
  wasConnected = connected;

  const bool fresh = link().takeNew(state);
  if (fresh) {
    haveState = true;
    heardFromPhone = true;  // the first message of a connection arrives just before the link reports Connected
  }
  const bool sameBook = haveState && state.bookId == table.bookId();
  if (fresh && sameBook) {
    lastMessageMs = now;
    if (hopped) pendingNote = Note::Connected;
    hopped = false;
    lastHopMs = 0;
  }
  // The phone connected now plays another book: another phone nearby may play this one.
  if (sameBook || !heardFromPhone) wrongBookSinceMs = now;
  if (connected && now - wrongBookSinceMs >= HOP_AFTER_MS && (lastHopMs == 0 || now - lastHopMs >= HOP_AGAIN_MS)) {
    link().tryAnother();
    hopped = true;
    lastHopMs = now != 0 ? now : 1;
    heardFromPhone = false;
    wrongBookSinceMs = now;
  }
  // Silence, or only another book playing, for this long: the listener is not needed.
  if (now - lastMessageMs > SILENCE_STOP_MS) {
    stop(0);
    return false;
  }
  // A dropped link or missing heartbeats count as paused: no page turns from the reader's own clock.
  const bool vouched = connected && haveState && now - state.receivedAtMs < STALE_PLAYING_MS;
  if (!haveState) return false;
  if (!sameBook) {
    if (!otherBookNoted) pendingNote = Note::OtherBook;
    otherBookNoted = true;
    return false;
  }
  otherBookNoted = false;
  if (state.playing && !vouched) return false;

  // Paused: the reported position stands. Playing: advanced by the reader's clock, a little ahead of the voice.
  const uint32_t position = state.playing ? state.positionAt(now) + TURN_LEAD_MS : state.positionMs;
  const int index = table.find(state.trackKey, position);
  if (index < 0) return false;
  const follow::TimeTable::Sentence s = table.sentence(index);
  out.spineIndex = s.chapter < spineOfChapter.size() ? spineOfChapter[s.chapter] : -1;
  out.textOffset = s.textStart;
  if (s.chapter != nextKnownFor) {
    // Once per chapter: the first later sentence that lies in another chapter names what comes next.
    nextKnownFor = s.chapter;
    nextSpineIndex = -1;
    for (uint32_t i = static_cast<uint32_t>(index) + 1; i < table.sentences(); ++i) {
      const uint16_t chapter = table.sentence(static_cast<int>(i)).chapter;
      if (chapter == s.chapter) continue;
      const int spine = chapter < spineOfChapter.size() ? spineOfChapter[chapter] : -1;
      if (spine != out.spineIndex) nextSpineIndex = spine;
      break;
    }
  }
  // Inside the sentence the text is taken as spoken evenly; in a pause after it the place is the sentence's end.
  // The lookup above guarantees position >= s.startMs.
  const uint32_t textLength = s.textEnd > s.textStart ? s.textEnd - s.textStart : 0;
  if (s.endMs > s.startMs && textLength > 0) {
    const uint32_t length = s.endMs - s.startMs;
    const uint32_t into = position - s.startMs < length ? position - s.startMs : length;
    out.textOffset += static_cast<uint32_t>(static_cast<uint64_t>(into) * textLength / length);
  }

  out.markStyle = state.markStyle;
  out.markStart = s.textStart;
  out.markEnd = s.textEnd;
  if (state.markStyle == follow::MarkStyle::Off) {
    out.markStart = out.markEnd = 0;
  } else if (state.shortMark && textLength >= SHORT_MARK_CHARS * 3 / 2) {
    // The sentence in equal stretches of about SHORT_MARK_CHARS; the one the estimated place lies in is marked.
    // The time table has times for sentences only, so inside a long sentence the mark can be a few words off.
    const uint32_t stretches = (textLength + SHORT_MARK_CHARS / 2) / SHORT_MARK_CHARS;
    const uint32_t into = out.textOffset - s.textStart;
    const uint32_t stretch = into < textLength ? into * stretches / textLength : stretches - 1;
    out.markStart = s.textStart + static_cast<uint32_t>(static_cast<uint64_t>(textLength) * stretch / stretches);
    out.markEnd = s.textStart + static_cast<uint32_t>(static_cast<uint64_t>(textLength) * (stretch + 1) / stretches);
  }
  return out.spineIndex >= 0;
}

#endif
