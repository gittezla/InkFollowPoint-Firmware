#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

class NimBLEClient;

namespace follow {

// Bluetooth LE contract with the InkFollowPoint companion app (docs/protocol.md in the InkFollowPoint repository).
inline constexpr const char* SERVICE_UUID = "6e770001-b24d-478c-b179-a619d9e01d94";
inline constexpr const char* STATE_UUID = "6e770002-b24d-478c-b179-a619d9e01d94";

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

// Decodes one 16-byte state message; false for an unknown version or length.
bool decodeState(const uint8_t* data, size_t length, PlayState& out);

// True from Link::start() until its worker has released the NimBLE stack completely. The Bluetooth page turner
// must not start the stack meanwhile (main.cpp asks this through yieldForRadio and fileTransferActive), sleep and
// Wi-Fi wait for it, and the CPU stays at full speed.
bool radioBusy();

// Owns the NimBLE stack while follow mode is on: scans for the phone's service, connects, subscribes to the
// state characteristic and reconnects after a drop. A worker task does all radio work; start() and stop() only
// signal it. The worker refuses to bring the stack up on a heap that cannot hold it (same limits as the page
// turner on the ESP32-S3) and deletes the NimBLE client before deinit once NimBLE reports it disconnected (up to
// 10 s), so the client slot is not leaked in normal operation.
class Link {
 public:
  enum class State : uint8_t { Off, Searching, Connected };

  Link() = default;
  Link(const Link&) = delete;
  Link& operator=(const Link&) = delete;
  ~Link();

  // False while a previous worker is still closing, or when the task cannot be created.
  bool start();
  // Asks the worker to close and waits up to waitMs for the stack to be released. True when it is.
  bool stop(uint32_t waitMs);
  State state() const { return static_cast<State>(linkState.load()); }
  // True once the worker has given up for good (no heap for the stack, init failed) while not asked to stop.
  bool failed() const { return gaveUp.load(); }
  // Copies the newest message; returns true once per message.
  bool takeNew(PlayState& out);

  void onMessage(const uint8_t* data, size_t length);  // called from the NimBLE host task
  void onPeerGone() { peerGone = true; }               // called from the NimBLE host task

 private:
  static void taskMain(void* arg);
  void run();
  bool session(NimBLEClient* client);  // scan, connect, follow, reconnect; false when a link would not close

  TaskHandle_t task = nullptr;
  SemaphoreHandle_t finished = nullptr;
  std::atomic<bool> stopRequested{false};
  std::atomic<bool> running{false};
  std::atomic<bool> gaveUp{false};
  std::atomic<bool> peerGone{false};
  std::atomic<uint8_t> linkState{static_cast<uint8_t>(State::Off)};
  portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;
  PlayState latest{};
  bool fresh = false;
};

}  // namespace follow
