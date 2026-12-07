#pragma once

#include <string>

// What BookOrbitHomeModel.h asks of a recent book, without the store and its JSON.
struct RecentBook {
  std::string path;
  std::string title;
  std::string author;
  std::string coverBmpPath;
};
