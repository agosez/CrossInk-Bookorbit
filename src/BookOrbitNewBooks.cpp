#include "BookOrbitNewBooks.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cstring>

namespace BookOrbitNewBooks {
namespace {
constexpr char PATH[] = "/.crosspoint/bookorbit_new_books.bin";
// BON2 adds each book's date added; a BON1 list (no dates) still loads, its books dated 0,
// so the next download that has a date goes above them.
constexpr char MAGIC[4] = {'B', 'O', 'N', '2'};
constexpr char MAGIC_V1[4] = {'B', 'O', 'N', '1'};
// On the card each entry is its id, (BON2) its date added, then its title: 54 bytes, where
// Entry itself may be padded.
constexpr size_t TITLE_BYTES = sizeof(Entry::title);

bool readEntry(FsFile& file, Entry& entry, const bool hasDate) {
  entry.addedAt = 0;
  return file.read(&entry.id, sizeof(entry.id)) == static_cast<int>(sizeof(entry.id)) &&
         (!hasDate || file.read(&entry.addedAt, sizeof(entry.addedAt)) == static_cast<int>(sizeof(entry.addedAt))) &&
         file.read(entry.title, TITLE_BYTES) == static_cast<int>(TITLE_BYTES);
}

bool writeEntry(FsFile& file, const Entry& entry) {
  return file.write(&entry.id, sizeof(entry.id)) == sizeof(entry.id) &&
         file.write(&entry.addedAt, sizeof(entry.addedAt)) == sizeof(entry.addedAt) &&
         file.write(entry.title, TITLE_BYTES) == TITLE_BYTES;
}
}  // namespace

int load(Entry (&out)[MAX_BOOKS]) {
  if (!Storage.exists(PATH)) return 0;
  FsFile file;
  if (!Storage.openFileForRead("BONB", PATH, file)) return 0;
  char magic[sizeof(MAGIC)] = {};
  uint8_t count = 0;
  const bool magicRead = file.read(magic, sizeof(magic)) == static_cast<int>(sizeof(magic));
  const bool current = magicRead && memcmp(magic, MAGIC, sizeof(MAGIC)) == 0;
  const bool header =
      (current || (magicRead && memcmp(magic, MAGIC_V1, sizeof(MAGIC_V1)) == 0)) && file.read(&count, 1) == 1;
  int loaded = 0;
  while (header && loaded < count && loaded < MAX_BOOKS) {
    Entry& entry = out[loaded];
    if (!readEntry(file, entry, current)) break;
    entry.title[sizeof(entry.title) - 1] = '\0';
    if (entry.id > 0) loaded++;
  }
  file.close();
  return loaded;
}

void add(const int32_t bookId, const char* title, const uint32_t addedAt) {
  if (bookId <= 0) return;
  Entry entries[MAX_BOOKS];
  const int count = load(entries);
  Entry entry;
  entry.id = bookId;
  entry.addedAt = addedAt;
  strncpy(entry.title, title != nullptr ? title : "", sizeof(entry.title) - 1);
  const int kept = place(entries, count, entry);
  FsFile file;
  if (!Storage.openFileForWrite("BONB", PATH, file)) {
    LOG_ERR("BONB", "Could not write %s", PATH);
    return;
  }
  const uint8_t stored = static_cast<uint8_t>(kept);
  bool ok = file.write(MAGIC, sizeof(MAGIC)) == sizeof(MAGIC) && file.write(&stored, 1) == 1;
  for (int i = 0; ok && i < kept; i++) ok = writeEntry(file, entries[i]);
  file.close();
  if (!ok) {
    LOG_ERR("BONB", "Short write on %s", PATH);
    Storage.remove(PATH);
  }
}

}  // namespace BookOrbitNewBooks
