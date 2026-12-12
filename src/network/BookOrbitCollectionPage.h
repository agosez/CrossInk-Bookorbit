#pragma once

#include <algorithm>
#include <cstddef>

// The legacy catalog uses numbered pages. Only a complete, internally consistent
// sequence can describe an empty source or justify dropping a managed download.
class BookOrbitCollectionPage {
 public:
  bool accept(int page, int size, int total, size_t count) {
    if (page != next_ || size <= 0 || total < 0 || complete()) return false;
    if (page > 1 && (total != total_ || size != size_)) return false;
    if (count != static_cast<size_t>(std::min(size, total - seen_))) return false;
    size_ = size;
    total_ = total;
    seen_ += static_cast<int>(count);
    ++next_;
    return true;
  }
  bool complete() const { return seen_ == total_; }

 private:
  int next_ = 1;
  int size_ = 0;
  int seen_ = 0;
  int total_ = -1;
};
