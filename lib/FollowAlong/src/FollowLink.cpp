#if INKFOLLOWPOINT

#include "FollowLink.h"

#include <Arduino.h>
#include <HalMemory.h>
#include <Logging.h>
#include <NimBLEDevice.h>

namespace follow {

namespace {
constexpr uint32_t SCAN_SLICE_MS = 1000;  // short slices: stop() is noticed within about a second
constexpr uint32_t RETRY_PAUSE_MS = 2000;
constexpr uint32_t CONNECT_TIMEOUT_MS = 3000;
constexpr uint32_t RELEASE_WAIT_MS = 10000;  // a NimBLE disconnect takes up to the supervision timeout
constexpr uint32_t AVOID_MS = 8000;          // a phone with another book is passed over this long: a few scans
constexpr uint32_t POLL_MS = 100;
// Connect, service discovery and logging run on it. Not measured on hardware yet: the task notes how much of it
// was never used, for the log and for follow mode's session report.
constexpr uint32_t TASK_STACK = 8192;
// Heap the stack needs on the ESP32-S3, measured for the page turner (lib/BlePageTurner/src/RadioPolicy.h,
// kS3Profile): about 46.5 KB plus one allocator page, and a largest free block of 24 KB left before and after
// the start so page builds still get their buffers. Copied because RadioPolicy.h is private to that library.
constexpr size_t STACK_BYTES = 46508 + 4096;
constexpr size_t MIN_LARGEST_BLOCK = 6 * 4096;
constexpr size_t START_FREE_BYTES = STACK_BYTES + MIN_LARGEST_BLOCK;
// 1.25 ms units: 100-200 ms interval, skip up to 4 events, 6 s supervision. The phone sends a few messages per
// minute, so a slow link costs nothing visible and keeps the radio mostly idle.
constexpr uint16_t CONN_MIN_INTERVAL = 80;
constexpr uint16_t CONN_MAX_INTERVAL = 160;
constexpr uint16_t CONN_LATENCY = 4;
constexpr uint16_t CONN_TIMEOUT = 600;

std::atomic<bool> busy{false};

bool heapAllows(const size_t freeBytes, const char* when) {
  const auto heap = HalMemory::getInternalHeap();
  if (heap.freeBytes >= freeBytes && heap.largestBlockBytes >= MIN_LARGEST_BLOCK) return true;
  LOG_ERR("FLW", "Not enough heap %s: %u free, %u largest block", when, static_cast<unsigned>(heap.freeBytes),
          static_cast<unsigned>(heap.largestBlockBytes));
  return false;
}

// Remembers the first advertiser of the InkFollowPoint service; NimBLE keeps no scan results (setMaxResults(0)),
// so a crowded place costs no heap. One address can be passed over: the phone that plays another book.
class PhoneFinder : public NimBLEScanCallbacks {
 public:
  void reset() { found = false; }
  // Both only between scans: onResult() reads the address from the NimBLE host task.
  void avoid(const NimBLEAddress& phone) {
    avoided = phone;
    avoiding = true;
  }
  void avoidNone() { avoiding = false; }
  bool take(NimBLEAddress& out) {
    if (!found.load()) return false;
    out = address;
    return true;
  }
  void onResult(const NimBLEAdvertisedDevice* device) override {
    static const NimBLEUUID service(SERVICE_UUID);  // built once: this runs for every advertisement heard
    if (found.load() || !device || !device->isConnectable()) return;
    if (!device->isAdvertisingService(service)) return;
    if (avoiding && device->getAddress() == avoided) return;
    address = device->getAddress();
    found = true;
  }

 private:
  NimBLEAddress address;
  NimBLEAddress avoided;
  bool avoiding = false;
  std::atomic<bool> found{false};
};

class LinkEvents : public NimBLEClientCallbacks {
 public:
  explicit LinkEvents(Link& link) : link(link) {}
  void onDisconnect(NimBLEClient*, int) override { link.onPeerGone(); }

 private:
  Link& link;
};

// The client may be deleted only when NimBLE reports it DISCONNECTED: deleteClient() on a CONNECTED or
// DISCONNECTING client only defers the delete, and a deinit after that leaks the client slot for good.
bool waitReleased(NimBLEClient* client) {
  const uint32_t start = millis();
  while (NimBLEDevice::getDisconnectedClient() != client) {
    if (client->isConnected()) client->disconnect();
    if (millis() - start >= RELEASE_WAIT_MS) return false;
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
  }
  return true;
}
}  // namespace

bool radioBusy() { return busy.load(); }

Link::~Link() { stop(0); }

void Link::onMessage(const uint8_t* data, const size_t length) {
  PlayState decoded;
  if (!decodeState(data, length, decoded)) return;
  decoded.receivedAtMs = millis();
  portENTER_CRITICAL(&stateLock);
  latest = decoded;
  fresh = true;
  portEXIT_CRITICAL(&stateLock);
}

bool Link::takeNew(PlayState& out) {
  portENTER_CRITICAL(&stateLock);
  const bool wasFresh = fresh;
  out = latest;
  fresh = false;
  portEXIT_CRITICAL(&stateLock);
  return wasFresh;
}

void Link::noteStack() { stackUnused = static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)); }

LinkFigures Link::figures() const {
  LinkFigures f;
  f.heapBefore = heapBefore.load();
  f.heapUp = heapUp.load();
  f.largestBlockUp = largestBlockUp.load();
  f.stackUnused = stackUnused.load();
  f.stackSize = TASK_STACK;
  f.stackFinal = stackFinal.load();
  return f;
}

bool Link::start() {
  if (running.load()) {
    LOG_ERR("FLW", "Link still shutting down");
    return false;
  }
  if (!finished) finished = xSemaphoreCreateBinary();
  if (!finished) {
    LOG_ERR("FLW", "No semaphore for the link task");
    return false;
  }
  xSemaphoreTake(finished, 0);  // drop a signal a finished worker left behind
  stopRequested = false;
  gaveUp = false;
  heapBefore = 0;
  heapUp = 0;
  largestBlockUp = 0;
  stackUnused = 0;
  stackFinal = false;
  portENTER_CRITICAL(&stateLock);
  fresh = false;
  portEXIT_CRITICAL(&stateLock);
  busy = true;
  running = true;
  linkState = static_cast<uint8_t>(State::Searching);
  if (xTaskCreate(taskMain, "follow", TASK_STACK, this, 1, &task) != pdPASS) {
    LOG_ERR("FLW", "Failed to create link task (%u bytes stack)", static_cast<unsigned>(TASK_STACK));
    linkState = static_cast<uint8_t>(State::Off);
    running = false;
    busy = false;
    return false;
  }
  return true;
}

bool Link::stop(const uint32_t waitMs) {
  if (!running.load()) return true;
  stopRequested = true;
  if (waitMs == 0 || !finished) return false;
  if (xSemaphoreTake(finished, pdMS_TO_TICKS(waitMs)) == pdTRUE) {
    xSemaphoreGive(finished);  // keep it signalled for later stop() calls
    return true;
  }
  LOG_INF("FLW", "Link task still closing in the background");
  return false;
}

void Link::taskMain(void* arg) {
  static_cast<Link*>(arg)->run();
  vTaskDelete(nullptr);
}

bool Link::session(NimBLEClient* client) {
  NimBLEScan* scan = NimBLEDevice::getScan();
  static PhoneFinder finder;
  scan->setScanCallbacks(&finder, false);
  finder.avoidNone();
  bool avoiding = false;
  uint32_t avoidSinceMs = 0;

  while (!stopRequested.load()) {
    linkState = static_cast<uint8_t>(State::Searching);
    if (avoiding && millis() - avoidSinceMs >= AVOID_MS) {
      finder.avoidNone();
      avoiding = false;
    }
    finder.reset();
    scan->getResults(SCAN_SLICE_MS, false);
    NimBLEAddress phone;
    if (stopRequested.load()) break;
    if (!finder.take(phone)) {
      for (uint32_t waited = 0; waited < RETRY_PAUSE_MS && !stopRequested.load(); waited += POLL_MS) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
      }
      continue;
    }

    peerGone = false;
    if (!client->connect(phone, true)) continue;
    // stop() is checked between the GATT steps: each may wait for the phone, and sleep or Wi-Fi wait for the stop.
    NimBLERemoteService* service = stopRequested.load() ? nullptr : client->getService(NimBLEUUID(SERVICE_UUID));
    NimBLERemoteCharacteristic* characteristic =
        service && !stopRequested.load() ? service->getCharacteristic(NimBLEUUID(STATE_UUID)) : nullptr;
    const bool subscribed =
        characteristic && !stopRequested.load() && characteristic->canNotify() &&
        characteristic->subscribe(true, [this](NimBLERemoteCharacteristic*, uint8_t* data, const size_t length, bool) {
          onMessage(data, length);
        });
    if (subscribed) {
      if (characteristic->canRead() && !stopRequested.load()) {
        const NimBLEAttValue value = characteristic->readValue();
        onMessage(value.data(), value.size());
      }
      LOG_INF("FLW", "Connected to %s", phone.toString().c_str());
      noteStack();  // connect and service discovery are behind it
      hopRequested = false;  // a request left over from the last phone
      linkState = static_cast<uint8_t>(State::Connected);
      while (!stopRequested.load() && !peerGone.load() && client->isConnected() && !hopRequested.load()) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS * 2));
      }
      linkState = static_cast<uint8_t>(State::Searching);
      if (hopRequested.exchange(false) && !stopRequested.load()) {
        LOG_INF("FLW", "This phone plays another book: looking for another one");
        finder.avoid(phone);
        avoiding = true;
        avoidSinceMs = millis();
      }
    } else if (!stopRequested.load()) {
      LOG_ERR("FLW", "Phone found but its state characteristic is unusable");
    }
    if (!waitReleased(client)) {
      LOG_ERR("FLW", "Phone link did not close");
      return false;
    }
    LOG_INF("FLW", "Link closed");
  }
  return true;
}

void Link::run() {
  // The task stack is already taken, so the start limit is checked as the page turner checks it.
  const size_t freeBefore = HalMemory::getInternalHeap().freeBytes;
  if (!heapAllows(START_FREE_BYTES, "for Bluetooth")) {
    gaveUp = true;
  } else if (!NimBLEDevice::init("")) {
    LOG_ERR("FLW", "NimBLE init failed");
    gaveUp = true;
  } else {
    const auto heapNow = HalMemory::getInternalHeap();
    LOG_INF("FLW", "Bluetooth up: internal RAM %u -> %u free, largest block %u", static_cast<unsigned>(freeBefore),
            static_cast<unsigned>(heapNow.freeBytes), static_cast<unsigned>(heapNow.largestBlockBytes));
    heapBefore = static_cast<uint32_t>(freeBefore);
    heapUp = static_cast<uint32_t>(heapNow.freeBytes);
    largestBlockUp = static_cast<uint32_t>(heapNow.largestBlockBytes);
    noteStack();
    NimBLEClient* client = nullptr;
    if (!heapAllows(0, "after starting Bluetooth")) {
      gaveUp = true;
    } else if (!(client = NimBLEDevice::createClient())) {
      LOG_ERR("FLW", "No NimBLE client slot");
      gaveUp = true;
    } else {
      static LinkEvents events(*this);
      client->setClientCallbacks(&events, false);
      client->setConnectTimeout(CONNECT_TIMEOUT_MS);
      client->setConnectionParams(CONN_MIN_INTERVAL, CONN_MAX_INTERVAL, CONN_LATENCY, CONN_TIMEOUT);
      NimBLEScan* scan = NimBLEDevice::getScan();
      scan->setMaxResults(0);
      scan->setActiveScan(false);  // the service UUID is in the advertisement itself
      scan->setInterval(160);
      scan->setWindow(48);
      const bool closed = session(client);
      if (!closed) gaveUp = !stopRequested.load();
      if (scan->isScanning()) scan->stop();
      // session() already waited the full release time when it failed: do not wait a second time.
      if (!closed || !waitReleased(client)) LOG_ERR("FLW", "Phone link did not close; NimBLE may keep its client slot");
      NimBLEDevice::deleteClient(client);
    }
    // A deinit that did not complete leaves the stack up; the page turner's own start would then find and clear
    // it, but try here first.
    for (int attempt = 0; attempt < 3 && !NimBLEDevice::deinit(true); ++attempt) {
      LOG_ERR("FLW", "NimBLE deinit failed, trying again");
      vTaskDelay(pdMS_TO_TICKS(POLL_MS * 5));
    }
  }
  linkState = static_cast<uint8_t>(State::Off);
  noteStack();
  stackFinal = true;
  LOG_INF("FLW", "Bluetooth released; %u of %u bytes of the link task's stack were never used",
          static_cast<unsigned>(stackUnused.load()), static_cast<unsigned>(TASK_STACK));
  xSemaphoreGive(finished);
  running = false;
  busy = false;
}

}  // namespace follow

#endif
