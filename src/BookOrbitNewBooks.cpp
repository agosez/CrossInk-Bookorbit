#include "BookOrbitNewBooks.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cstring>

namespace BookOrbitNewBooks {
namespace {
constexpr char PATH[] = "/.crosspoint/bookorbit_new_books.bin";
constexpr char MAGIC[4] = {'B', 'O', 'N', '1'};
}  // namespace

int load(Entry (&out)[MAX_BOOKS]) {
  if (!Storage.exists(PATH)) return 0;
  FsFile file;
  if (!Storage.openFileForRead("BONB", PATH, file)) return 0;
  char magic[sizeof(MAGIC)] = {};
  uint8_t count = 0;
  const bool header = file.read(magic, sizeof(magic)) == static_cast<int>(sizeof(magic)) &&
                      memcmp(magic, MAGIC, sizeof(MAGIC)) == 0 && file.read(&count, 1) == 1;
  int loaded = 0;
  while (header && loaded < count && loaded < MAX_BOOKS) {
    Entry& entry = out[loaded];
    if (file.read(&entry, sizeof(entry)) != static_cast<int>(sizeof(entry))) break;
    entry.title[sizeof(entry.title) - 1] = '\0';
    if (entry.id > 0) loaded++;
  }
  file.close();
  return loaded;
}

void add(const int32_t bookId, const char* title) {
  if (bookId <= 0) return;
  Entry entries[MAX_BOOKS];
  const int count = load(entries);
  Entry next[MAX_BOOKS];
  next[0].id = bookId;
  strncpy(next[0].title, title != nullptr ? title : "", sizeof(next[0].title) - 1);
  int kept = 1;
  for (int i = 0; i < count && kept < MAX_BOOKS; i++) {
    if (entries[i].id != bookId) next[kept++] = entries[i];
  }
  FsFile file;
  if (!Storage.openFileForWrite("BONB", PATH, file)) {
    LOG_ERR("BONB", "Could not write %s", PATH);
    return;
  }
  const uint8_t stored = static_cast<uint8_t>(kept);
  const bool ok = file.write(MAGIC, sizeof(MAGIC)) == sizeof(MAGIC) && file.write(&stored, 1) == 1 &&
                  file.write(next, sizeof(Entry) * kept) == sizeof(Entry) * kept;
  file.close();
  if (!ok) {
    LOG_ERR("BONB", "Short write on %s", PATH);
    Storage.remove(PATH);
  }
}

}  // namespace BookOrbitNewBooks
