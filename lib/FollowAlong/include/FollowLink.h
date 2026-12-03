#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "FollowState.h"

class NimBLEClient;

namespace follow {

// Bluetooth LE contract with the InkFollowPoint companion app (docs/protocol.md in the InkFollowPoint repository).
inline constexpr const char* SERVICE_UUID = "6e770001-b24d-478c-b179-a619d9e01d94";
inline constexpr const char* STATE_UUID = "6e770002-b24d-478c-b179-a619d9e01d94";

// True from Link::start() until its worker has released the NimBLE stack completely. The Bluetooth page turner
// must not start the stack meanwhile (main.cpp asks this through yieldForRadio and fileTransferActive), sleep and
// Wi-Fi wait for it, and the CPU stays at full speed.
bool radioBusy();

// Figures for sizing, kept by the worker for follow mode's session report. Zero while not known.
struct LinkFigures {
  uint32_t heapBefore = 0;      // internal RAM free before the Bluetooth stack came up
  uint32_t heapUp = 0;          // the same with the stack up
  uint32_t largestBlockUp = 0;  // largest free block with the stack up
  uint32_t stackUnused = 0;     // bytes of the worker's stack never used, at its last look
  uint32_t stackSize = 0;
  bool stackFinal = false;      // the worker has ended: stackUnused covers the whole session
};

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
  // The connected phone plays another book: drop it and look for another phone, passing this one over for a few
  // seconds. With no other phone around the same one is taken again. Only acts while Connected.
  void tryAnother() { hopRequested = true; }
  // Of the session started last. The stack figure is final once stop() has returned true.
  LinkFigures figures() const;

  void onMessage(const uint8_t* data, size_t length);  // called from the NimBLE host task
  void onPeerGone() { peerGone = true; }               // called from the NimBLE host task

 private:
  static void taskMain(void* arg);
  void run();
  bool session(NimBLEClient* client);  // scan, connect, follow, reconnect; false when a link would not close
  void noteStack();                    // on the worker: how much of its stack was never used so far

  TaskHandle_t task = nullptr;
  SemaphoreHandle_t finished = nullptr;
  std::atomic<bool> stopRequested{false};
  std::atomic<bool> running{false};
  std::atomic<bool> gaveUp{false};
  std::atomic<bool> peerGone{false};
  std::atomic<bool> hopRequested{false};
  std::atomic<uint32_t> heapBefore{0};
  std::atomic<uint32_t> heapUp{0};
  std::atomic<uint32_t> largestBlockUp{0};
  std::atomic<uint32_t> stackUnused{0};
  std::atomic<bool> stackFinal{false};
  std::atomic<uint8_t> linkState{static_cast<uint8_t>(State::Off)};
  portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;
  PlayState latest{};
  bool fresh = false;
};

}  // namespace follow
