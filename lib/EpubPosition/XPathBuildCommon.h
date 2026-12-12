#pragma once
/**
 * Building blocks shared by the xpath resolvers in this library: element-path bookkeeping over
 * an expat parse, and the KOReader-compatible path builders. Internal to lib/EpubPosition.
 */
#include <expat.h>

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

inline std::string stripPrefix(const XML_Char* name) {
  if (!name) {
    return "";
  }

  const char* local = std::strrchr(name, ':');
  return local ? std::string(local + 1) : std::string(name);
}

struct NameCounter {
  std::string name;
  int count;
};

struct ParentState {
  std::vector<NameCounter> children;

  int nextIndex(const std::string& name) {
    for (auto& child : children) {
      if (child.name == name) {
        child.count++;
        return child.count;
      }
    }

    children.push_back({name, 1});
    return 1;
  }
};

struct PathSegment {
  std::string name;
  int index;
};

inline std::string buildParagraphXPath(const int spineIndex, const std::vector<PathSegment>& path,
                                       const int textNodeIndex, const size_t charOffset) {
  std::string xpath = "/body/DocFragment[" + std::to_string(spineIndex + 1) + "]/body";
  for (const auto& segment : path) {
    xpath += "/" + segment.name + "[" + std::to_string(segment.index) + "]";
  }
  if (textNodeIndex > 0) {
    xpath += "/text()[" + std::to_string(textNodeIndex) + "]." + std::to_string(charOffset);
  }
  return xpath;
}

// Like buildParagraphXPath, but always emits the text-node offset, including offset 0: a
// highlight starting on a paragraph's first character still needs a range the server can
// resolve, and the paragraph-level form it would otherwise degrade to spans nothing.
inline std::string buildTextXPointer(const int spineIndex, const std::vector<PathSegment>& path,
                                     const int textNodeIndex, const size_t charOffset) {
  std::string xpath = "/body/DocFragment[" + std::to_string(spineIndex + 1) + "]/body";
  for (const auto& segment : path) {
    xpath += "/" + segment.name + "[" + std::to_string(segment.index) + "]";
  }
  xpath += "/text()[" + std::to_string(textNodeIndex > 0 ? textNodeIndex : 1) + "]." + std::to_string(charOffset);
  return xpath;
}

inline bool equalsTag(const std::string_view name, const std::string_view tag) {
  if (name.size() != tag.size()) return false;
  for (size_t i = 0; i < name.size(); i++) {
    const char c = name[i] >= 'A' && name[i] <= 'Z' ? static_cast<char>(name[i] + ('a' - 'A')) : name[i];
    if (c != tag[i]) return false;
  }
  return true;
}

inline bool isNonVisibleTextTag(const std::string_view name) {
  return equalsTag(name, "head") || equalsTag(name, "style") || equalsTag(name, "script") || equalsTag(name, "title") ||
         equalsTag(name, "rp") || equalsTag(name, "rt");
}

// Elements whose text keeps its whitespace in crengine (white-space: pre in fb2def.h). Their
// descendants inherit it.
inline bool isCrenginePreTag(const std::string_view name) {
  return equalsTag(name, "pre") || equalsTag(name, "listing") || equalsTag(name, "textarea") ||
         equalsTag(name, "plaintext") || equalsTag(name, "xmp");
}

// crengine (KOReader) never stores a whitespace-only text node that comes before every other
// child of a block element: ldomElementWriter::onText returns early when the element is a block,
// has no child yet and the text is empty space (lvtinydom.cpp). Such a node therefore takes no
// text()[N] number, and counting it shifts every later text node of that element by one, which
// KOReader cannot resolve (e.g. <h2>\n  <img/>\n  <br/>3</h2>: the "3" is text()[2] there).
// These are the elements crengine displays as blocks by default (XS_TAG1T and the block
// XS_TAG1D entries of fb2def.h). A stylesheet that changes an element's display is not visible
// to these streaming resolvers, so such a book can still disagree.
inline bool isCrengineBlockTag(const std::string_view name) {
  static constexpr std::string_view BLOCK_TAGS[] = {
      "address",  "article",  "aside",      "blockquote", "body",     "button", "canvas",   "caption",  "center",
      "col",      "colgroup", "datalist",   "dd",         "details",  "dialog", "dir",      "div",      "dl",
      "dt",       "fieldset", "figcaption", "figure",     "footer",   "form",   "frame",    "frameset", "h1",
      "h2",       "h3",       "h4",         "h5",         "h6",       "header", "hgroup",   "hr",       "iframe",
      "legend",   "li",       "main",       "map",        "marquee",  "menu",   "multicol", "nav",      "noembed",
      "noframes", "noscript", "ol",         "optgroup",   "output",   "p",      "search",   "section",  "select",
      "summary",  "table",    "tbody",      "td",         "template", "tfoot",  "th",       "thead",    "tr",
      "ul",       "video"};
  for (const auto tag : BLOCK_TAGS) {
    if (equalsTag(name, tag)) return true;
  }
  return false;
}
