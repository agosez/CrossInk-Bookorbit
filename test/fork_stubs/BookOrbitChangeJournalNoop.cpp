// The stores and SyncPending note each change in BookOrbit's list of books to sync
// (src/BookOrbitChangeJournal.h). Their upstream tests check their own files, so the list is
// left out here; test/bookorbit_change_journal tests it.
#include "../../src/BookOrbitChangeJournal.h"

namespace BookOrbitChangeJournal {
void note(const std::string&) {}
void forget(const std::string&) {}
void renamePath(const std::string&, const std::string&) {}
void removePath(const std::string&) {}
std::vector<std::string> books() { return {}; }
}  // namespace BookOrbitChangeJournal
