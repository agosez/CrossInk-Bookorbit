#include "BookOrbitBackgroundDownloads.h"

#if CROSSINK_APP_BACKGROUND_DOWNLOADS

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "BookOrbitCatalogDownload.h"
#include "BookOrbitDownloadIndex.h"
#include "MappedInputManager.h"
#include "activities/RenderLock.h"
#include "components/UITheme.h"
#include "network/BookOrbitCatalogClient.h"

namespace BookOrbitBackgroundDownloads {
namespace {
// The transfer's TLS handshake and the EPUB check after it run on this stack.
constexpr uint32_t STACK_BYTES = 16 * 1024;
// Under the main loop's: browsing stays responsive while a book downloads. A plain unsigned,
// as the simulator's FreeRTOS shim has no UBaseType_t.
constexpr unsigned TASK_PRIORITY = 1;
constexpr unsigned long IDLE_POLL_MS = 250;
// A row's percentage redraws in steps of this much, not on every chunk.
constexpr size_t REDRAW_STEP_PERCENT = 5;
constexpr size_t PATH_SIZE = 256;

struct Job {
  int64_t bookId = 0;
  State state = State::None;
  bool cardFull = false;
  size_t done = 0;
  size_t total = 0;
  char title[46] = {};
  char path[PATH_SIZE] = {};
};

// Static: eight books' slots, about 2.5 KB, held for the boot once a download was asked for.
Job jobs[MAX_QUEUED];
SemaphoreHandle_t mutex = nullptr;
TaskHandle_t task = nullptr;
std::atomic<uint32_t> changes{0};
std::atomic<bool> cancelFlag{false};

class Lock {
 public:
  Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mutex); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
};

bool ensureMutex() {
  if (mutex == nullptr) mutex = xSemaphoreCreateMutex();
  if (mutex == nullptr) LOG_ERR("BOBG", "Could not create the download queue's mutex");
  return mutex != nullptr;
}

class Reporter final : public BookOrbitCatalogDownload::Reporter {
 public:
  explicit Reporter(Job& job) : job(job) {}
  void releaseForTransfer() override {}
  void reportProgress(const size_t downloaded, const size_t total, bool) override {
    const size_t percent = total > 0 ? downloaded * 100 / total : 0;
    {
      Lock lock;
      job.done = downloaded;
      job.total = total;
    }
    if (percent >= lastPercent + REDRAW_STEP_PERCENT || (percent == 100 && lastPercent != 100)) {
      lastPercent = percent;
      changes++;
    }
  }
  bool cancelRequested() override { return cancelFlag.load(); }

 private:
  Job& job;
  size_t lastPercent = 0;
};

// The download screen's steps, without the screen: details, the EPUB file, its place.
// cardFull is set when the card had no room.
bool runJob(Job& job, std::string& outPath, bool& cardFull) {
  cardFull = false;
  if (WiFi.status() != WL_CONNECTED) {
    LOG_ERR("BOBG", "Book %lld: Wi-Fi is down", static_cast<long long>(job.bookId));
    return false;
  }
  BookOrbitBookDetail detail;
  if (!BookOrbitCatalogClient::fetchBookDetail(job.bookId, detail)) return false;
  BookOrbitCatalogFile file;
  if (!BookOrbitCatalogDownload::findEpubFile(detail, file)) {
    LOG_ERR("BOBG", "Book %lld has no EPUB", static_cast<long long>(job.bookId));
    return false;
  }
  const std::string path = BookOrbitCatalogDownload::destination(detail, file);
  if (BookOrbitCatalogDownload::isAlreadyAt(path, file)) {
    BookOrbitDownloadIndex::record(job.bookId, path);
    outPath = path;
    return true;
  }
  if (!BookOrbitCatalogDownload::makeFolders(path)) return false;
  Reporter reporter(job);
  const HttpDownloader::DownloadError result =
      BookOrbitCatalogDownload::transfer(job.bookId, file.id, file.downloadVariant, path, reporter);
  if (result == HttpDownloader::INSUFFICIENT_SPACE) cardFull = true;
  if (result != HttpDownloader::OK) {
    LOG_ERR("BOBG", "Book %lld not downloaded (err=%d)", static_cast<long long>(job.bookId), static_cast<int>(result));
    return false;
  }
  outPath = path;
  return true;
}

Job* nextQueued() {
  for (Job& job : jobs) {
    if (job.state == State::Queued) return &job;
  }
  return nullptr;
}

[[noreturn]] void taskEntry(void*) {
  for (;;) {
    Job* job = nullptr;
    {
      Lock lock;
      job = nextQueued();
      if (job != nullptr) {
        job->state = State::Active;
        job->done = 0;
        job->total = 0;
      }
    }
    if (job == nullptr) {
      delay(IDLE_POLL_MS);
      continue;
    }
    changes++;
    LOG_INF("BOBG", "Background download of book %lld (%s)", static_cast<long long>(job->bookId), job->title);
    std::string path;
    bool cardFull = false;
    const bool ok = !cancelFlag.load() && runJob(*job, path, cardFull);
    {
      Lock lock;
      job->state = ok ? State::Done : State::Failed;
      job->cardFull = cardFull;
      snprintf(job->path, sizeof(job->path), "%s", path.c_str());
    }
    changes++;
    LOG_INF("BOBG", "Background download of book %lld %s", static_cast<long long>(job->bookId), ok ? "done" : "failed");
  }
}

bool ensureTask() {
  if (task != nullptr) return true;
  // Heap stack, kept for the boot: the task waits between downloads rather than ending.
  if (xTaskCreate(&taskEntry, "BookOrbitDl", STACK_BYTES, nullptr, TASK_PRIORITY, &task) != pdPASS) {
    task = nullptr;
    LOG_ERR("BOBG", "Could not start the download task (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
            ESP.getMaxAllocHeap());
    return false;
  }
  return true;
}

int pendingLocked() {
  int count = 0;
  for (const Job& job : jobs) {
    if (job.state == State::Queued || job.state == State::Active) count++;
  }
  return count;
}
}  // namespace

Enqueued enqueue(const int64_t bookId, const char* title) {
  if (!ensureMutex()) return Enqueued::NoTask;
  {
    Lock lock;
    Job* slot = nullptr;
    for (Job& job : jobs) {
      if (job.bookId == bookId && (job.state == State::Queued || job.state == State::Active)) {
        return Enqueued::AlreadyQueued;
      }
    }
    // A free slot, else the oldest finished one.
    for (Job& job : jobs) {
      if (job.state == State::None) {
        slot = &job;
        break;
      }
    }
    for (Job& job : jobs) {
      if (slot != nullptr) break;
      if (job.state == State::Done || job.state == State::Failed) slot = &job;
    }
    if (slot == nullptr) return Enqueued::QueueFull;
    if (pendingLocked() == 0) cancelFlag.store(false);
    *slot = Job{};
    slot->bookId = bookId;
    slot->state = State::Queued;
    snprintf(slot->title, sizeof(slot->title), "%s", title != nullptr ? title : "");
  }
  if (!ensureTask()) {
    Lock lock;
    for (Job& job : jobs) {
      if (job.bookId == bookId && job.state == State::Queued) job.state = State::None;
    }
    return Enqueued::NoTask;
  }
  changes++;
  LOG_INF("BOBG", "Queued book %lld for download", static_cast<long long>(bookId));
  return Enqueued::Added;
}

Status status(const int64_t bookId, char* outPath, const size_t outSize) {
  Status out;
  if (mutex == nullptr) return out;
  Lock lock;
  // A book queued again after a failure has two slots: the live one wins.
  const Job* found = nullptr;
  for (const Job& job : jobs) {
    if (job.bookId != bookId || job.state == State::None) continue;
    found = &job;
    if (job.state == State::Queued || job.state == State::Active) break;
  }
  if (found == nullptr) return out;
  out.state = found->state;
  out.done = found->done;
  out.total = found->total;
  out.cardFull = found->cardFull;
  if (outPath != nullptr && outSize > 0) snprintf(outPath, outSize, "%s", found->path);
  return out;
}

int pending() {
  if (mutex == nullptr) return 0;
  Lock lock;
  return pendingLocked();
}

uint32_t changeCount() { return changes.load(); }

void cancelAll() {
  if (mutex == nullptr) return;
  cancelFlag.store(true);
  {
    Lock lock;
    for (Job& job : jobs) {
      if (job.state == State::Queued) job.state = State::Failed;
    }
  }
  changes++;
  LOG_INF("BOBG", "Background downloads cancelled");
}

void finish(GfxRenderer& renderer, MappedInputManager& input) {
  if (pending() == 0) return;
  LOG_INF("BOBG", "Finishing %d downloads", pending());
  uint32_t drawn = changeCount() - 1;
  bool cancelled = false;
  // Only a press made on this screen cancels: the Back that left the catalog is often
  // still being released when it opens.
  bool backPressedHere = false;
  while (pending() > 0) {
    input.update();
    if (input.wasPressed(MappedInputManager::Button::Back)) backPressedHere = true;
    if (!cancelled && backPressedHere && input.wasReleased(MappedInputManager::Button::Back)) {
      cancelled = true;
      cancelAll();
    }
    const uint32_t now = changeCount();
    if (now != drawn) {
      drawn = now;
      // The queue's progress as a whole: each book counts the same.
      int books = 0;
      size_t percentSum = 0;
      {
        Lock lock;
        for (const Job& job : jobs) {
          if (job.state != State::Queued && job.state != State::Active) continue;
          books++;
          if (job.state == State::Active && job.total > 0) percentSum += job.done * 100 / job.total;
        }
      }
      char message[64];
      snprintf(message, sizeof(message), tr(STR_BOOKORBIT_FINISHING_DOWNLOADS_FORMAT), books);
      RenderLock lock;
      const Rect popup = GUI.drawPopup(renderer, message);
      GUI.fillPopupProgress(renderer, popup, books > 0 ? static_cast<int>(percentSum / books) : 100);
    }
    delay(50);
  }
  LOG_INF("BOBG", "Downloads finished%s", cancelled ? " (cancelled)" : "");
}

}  // namespace BookOrbitBackgroundDownloads

#endif
