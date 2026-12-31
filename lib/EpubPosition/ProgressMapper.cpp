#include "ProgressMapper.h"

#include <Logging.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

#include "ChapterXPathResolver.h"
#include "Epub/Section.h"
#include "Epub/htmlEntities.h"
#include "KOReaderXPath.h"
#include "Utf8.h"
#include "XPathBuildCommon.h"

namespace {
int parseIndex(const std::string& xpath, const char* prefix, bool last = false) {
  const size_t prefixLen = strlen(prefix);
  const size_t pos = last ? xpath.rfind(prefix) : xpath.find(prefix);
  if (pos == std::string::npos) return -1;
  const size_t numStart = pos + prefixLen;
  const size_t numEnd = xpath.find(']', numStart);
  if (numEnd == std::string::npos || numEnd == numStart) return -1;
  int val = 0;
  for (size_t i = numStart; i < numEnd; i++) {
    if (xpath[i] < '0' || xpath[i] > '9') return -1;
    val = val * 10 + (xpath[i] - '0');
  }
  return val;
}

int parseCharOffset(const std::string& xpath) {
  const size_t textPos = xpath.rfind("text()");
  const size_t dotPos = (textPos != std::string::npos) ? xpath.find('.', textPos) : xpath.rfind('.');
  if (dotPos == std::string::npos || dotPos + 1 >= xpath.size()) return 0;
  int val = 0;
  for (size_t i = dotPos + 1; i < xpath.size(); i++) {
    if (xpath[i] < '0' || xpath[i] > '9') return 0;
    val = val * 10 + (xpath[i] - '0');
  }
  return val;
}

// Whether the XPath names a text node, rather than ending at an element.
bool hasTextStep(const std::string& xpath) { return xpath.find("/text()") != std::string::npos; }

// Parse the N from text()[N] in the XPath (1-based; defaults to 1 if absent or 1).
int parseTextNodeIndex(const std::string& xpath) {
  const size_t textPos = xpath.rfind("text()[");
  if (textPos == std::string::npos) return 1;
  const size_t numStart = textPos + 7;  // strlen("text()[")
  const size_t numEnd = xpath.find(']', numStart);
  if (numEnd == std::string::npos || numEnd == numStart) return 1;
  int val = 0;
  for (size_t i = numStart; i < numEnd; i++) {
    if (xpath[i] < '0' || xpath[i] > '9') return 1;
    val = val * 10 + (xpath[i] - '0');
  }
  return val > 0 ? val : 1;
}

bool isChapterStartXPath(const std::string& xpath) {
  if (xpath.find("/p[") != std::string::npos || xpath.find("/li[") != std::string::npos) {
    return false;
  }

  static constexpr char kDocFragment[] = "/body/DocFragment[";
  const size_t docFragPos = xpath.find(kDocFragment);
  if (docFragPos == std::string::npos) {
    return false;
  }
  const size_t docFragEnd = xpath.find(']', docFragPos + strlen(kDocFragment));
  if (docFragEnd == std::string::npos) {
    return false;
  }
  if (docFragEnd + 1 == xpath.size()) {
    return true;
  }
  if (xpath[docFragEnd + 1] == '.') {
    if (docFragEnd + 2 >= xpath.size()) {
      return false;
    }
    for (size_t i = docFragEnd + 2; i < xpath.size(); i++) {
      if (xpath[i] != '0') return false;
    }
    return true;
  }

  static constexpr char kDocBody[] = "]/body";
  const size_t docBodyPos = xpath.find(kDocBody);
  if (docBodyPos == std::string::npos) {
    return false;
  }
  size_t bodyContentStart = docBodyPos + strlen(kDocBody);
  if (bodyContentStart == xpath.size() || xpath.compare(bodyContentStart, std::string::npos, ".0") == 0) {
    return true;
  }
  if (xpath[bodyContentStart] != '/') {
    return false;
  }
  bodyContentStart++;
  if (bodyContentStart == xpath.size()) {
    return true;
  }

  const size_t dotPos = xpath.rfind('.');
  if (dotPos == std::string::npos || dotPos <= bodyContentStart || dotPos + 1 >= xpath.size()) {
    return false;
  }
  size_t terminalEnd = dotPos;
  static constexpr char kTextNode[] = "/text()";
  const size_t textNodePos = xpath.rfind(kTextNode, dotPos);
  if (textNodePos != std::string::npos && textNodePos >= bodyContentStart) {
    terminalEnd = textNodePos;
  }
  if (xpath.find('/', bodyContentStart) < terminalEnd) {
    return false;
  }

  for (size_t i = dotPos + 1; i < xpath.size(); i++) {
    if (xpath[i] != '0') return false;
  }
  return true;
}

// Parsed representation of one step in the XPath ancestry.
struct XPathStep {
  char tag[12];      // element name, null-terminated
  int siblingIndex;  // 1-based sibling index, or 0 if unspecified (treat as 1)
};

static constexpr int MAX_XPATH_DEPTH = 16;

// Parse the XPath segment between /body/DocFragment[N]/body/ and the terminal position
// into an ordered sequence of steps. Returns step count, 0 on failure.
// Example input: "/body/DocFragment[1]/body/div[1]/ul/li[4]/text()[1].51"
// Fills steps with: {div,1}, {ul,1}, {li,4}
int parseXPathSteps(const std::string& xpath, XPathStep steps[MAX_XPATH_DEPTH]) {
  static const char kBodyFrag[] = "/body/DocFragment[";
  const size_t fragPos = xpath.find(kBodyFrag);
  if (fragPos == std::string::npos) return 0;
  const size_t afterBracket = xpath.find(']', fragPos + strlen(kBodyFrag));
  if (afterBracket == std::string::npos) return 0;
  static const char kBody[] = "/body/";
  if (xpath.compare(afterBracket + 1, strlen(kBody), kBody) != 0) return 0;
  size_t pos = afterBracket + 1 + strlen(kBody);

  size_t stepsEnd = xpath.rfind("/text()");
  if (stepsEnd == std::string::npos) {
    const size_t dot = xpath.rfind('.');
    if (dot != std::string::npos && dot > pos) {
      if (dot + 1 >= xpath.size()) return 0;
      for (size_t i = dot + 1; i < xpath.size(); i++) {
        if (xpath[i] < '0' || xpath[i] > '9') return 0;
      }
      stepsEnd = dot;
    } else {
      // KOReader also accepts a structural XPath ending at the element itself.
      // ChapterXPathResolver emits this form for a zero character offset.
      stepsEnd = xpath.size();
    }
  }
  if (stepsEnd <= pos) return 0;

  int count = 0;
  while (pos < stepsEnd && count < MAX_XPATH_DEPTH) {
    const size_t slash = xpath.find('/', pos);
    const size_t segEnd = (slash < stepsEnd) ? slash : stepsEnd;

    XPathStep& step = steps[count];
    const size_t bracket = xpath.find('[', pos);
    const size_t nameEnd = (bracket != std::string::npos && bracket < segEnd) ? bracket : segEnd;
    const size_t nameLen = nameEnd - pos;
    if (nameLen == 0 || nameLen >= sizeof(step.tag)) return 0;
    memcpy(step.tag, xpath.c_str() + pos, nameLen);
    step.tag[nameLen] = '\0';

    if (bracket != std::string::npos && bracket < segEnd) {
      const size_t closeBracket = xpath.find(']', bracket + 1);
      if (closeBracket == std::string::npos || closeBracket > segEnd) return 0;
      int idx = 0;
      for (size_t i = bracket + 1; i < closeBracket; i++) {
        if (xpath[i] < '0' || xpath[i] > '9') return 0;
        idx = idx * 10 + (xpath[i] - '0');
      }
      step.siblingIndex = idx;
    } else {
      step.siblingIndex = 1;
    }

    count++;
    pos = (slash < stepsEnd) ? slash + 1 : stepsEnd;
  }
  return count;
}

bool rewriteDocFragment(std::string& xpath, const int spineIndex) {
  static constexpr char kPrefix[] = "/body/DocFragment[";
  const size_t start = xpath.find(kPrefix);
  if (start == std::string::npos) return false;
  const size_t numberStart = start + strlen(kPrefix);
  const size_t numberEnd = xpath.find(']', numberStart);
  if (numberEnd == std::string::npos || spineIndex < 0) return false;
  xpath.replace(numberStart, numberEnd - numberStart, std::to_string(spineIndex + 1));
  return true;
}

bool rewriteXPathStepIndex(std::string& xpath, const int ordinal, const int siblingIndex) {
  if (ordinal < 0 || siblingIndex <= 0) return false;
  static constexpr char kBody[] = "]/body/";
  const size_t body = xpath.find(kBody);
  if (body == std::string::npos) return false;
  size_t segmentStart = body + strlen(kBody);
  for (int current = 0; current <= ordinal; ++current) {
    size_t segmentEnd = xpath.find('/', segmentStart);
    if (segmentEnd == std::string::npos) segmentEnd = xpath.size();
    const size_t dot = xpath.find('.', segmentStart);
    if (dot != std::string::npos && dot < segmentEnd) segmentEnd = dot;
    if (segmentEnd <= segmentStart) return false;
    if (current == ordinal) {
      const size_t bracket = xpath.find('[', segmentStart);
      if (bracket != std::string::npos && bracket < segmentEnd) {
        const size_t close = xpath.find(']', bracket + 1);
        if (close == std::string::npos || close > segmentEnd) return false;
        xpath.replace(bracket + 1, close - bracket - 1, std::to_string(siblingIndex));
      } else {
        xpath.insert(segmentEnd, "[" + std::to_string(siblingIndex) + "]");
      }
      return true;
    }
    if (segmentEnd >= xpath.size() || xpath[segmentEnd] != '/') return false;
    segmentStart = segmentEnd + 1;
  }
  return false;
}

bool mapCurrentXPathToSource(const std::shared_ptr<Epub>& epub, const int currentSpineIndex, std::string& xpath) {
  if (!epub->hasSourceSpineMap()) return !epub->requiresSourceSpineMap();
  Epub::SourceSpineMapEntry entry;
  if (!epub->getSourceSpineMapEntry(currentSpineIndex, entry) || !rewriteDocFragment(xpath, entry.sourceSpineIndex)) {
    return false;
  }
  if (entry.rangeCount == 0) return true;

  XPathStep steps[MAX_XPATH_DEPTH];
  const int stepCount = parseXPathSteps(xpath, steps);
  if (entry.containerDepth >= stepCount) return false;
  XPathStep& child = steps[entry.containerDepth];
  for (size_t i = 0; i < entry.rangeCount; ++i) {
    const Epub::SourceChildRange* range = epub->getSourceChildRange(entry, i);
    if (!range || strcasecmp(range->name, child.tag) != 0 || child.siblingIndex <= 0 ||
        child.siblingIndex > range->count) {
      continue;
    }
    return rewriteXPathStepIndex(xpath, entry.containerDepth, child.siblingIndex + range->offset);
  }
  return false;
}

bool mapSourceXPathToCurrent(const std::shared_ptr<Epub>& epub, std::string& xpath, int& currentSpineIndex) {
  if (!epub->hasSourceSpineMap()) return !epub->requiresSourceSpineMap();
  const int sourceSpineIndex = parseIndex(xpath, "/body/DocFragment[") - 1;
  if (sourceSpineIndex < 0) return false;

  XPathStep steps[MAX_XPATH_DEPTH];
  const int stepCount = parseXPathSteps(xpath, steps);
  uint16_t currentSiblingIndex = 0;
  bool mapped = false;
  int matchedDepth = -1;
  for (int depth = 0; depth < stepCount && !mapped; ++depth) {
    mapped = epub->findCurrentSpineForSource(sourceSpineIndex, static_cast<uint8_t>(depth), steps[depth].tag,
                                             static_cast<uint16_t>(steps[depth].siblingIndex), currentSpineIndex,
                                             currentSiblingIndex);
    if (mapped) matchedDepth = depth;
  }
  if (!mapped && stepCount == 0) {
    mapped = epub->findCurrentSpineForSource(sourceSpineIndex, 0, nullptr, 0, currentSpineIndex, currentSiblingIndex);
  }
  if (!mapped || !rewriteDocFragment(xpath, currentSpineIndex)) return false;
  return matchedDepth < 0 || rewriteXPathStepIndex(xpath, matchedDepth, currentSiblingIndex);
}

class ParagraphStreamer final : public Print {
  size_t bytesWritten = 0;
  bool globalInTag = false;
  bool globalInEntity = false;
  static constexpr size_t MAX_ENTITY_SIZE = 16;
  char entityBuffer[MAX_ENTITY_SIZE] = {};
  size_t entityLen = 0;

  // Reverse mode shared state
  int revChar;
  bool revPFound = false;
  bool revDone = false;
  int revVisChars = 0;
  size_t totalVisChars = 0;
  size_t targetVisChars = 0;

  // --- Legacy reverse mode (paragraph index only, no ancestry) ---
  int revParagraph = 0;
  int pCount = 0;
  int paragraphAtMatch = 0;
  int liCount = 0;
  int liCountAtMatch = 0;
  int targetTextNode = 1;  // 0: the target is the element itself

  // Text nodes directly inside the target element, numbered as ChapterXPathResolver numbers
  // them: empty ones do not exist, and one that is all whitespace and leads a block element
  // takes no number (isCrengineBlockTag).
  int currentTextNode = 0;
  bool textNodeEnded = true;        // the next direct text starts a new node
  bool textNodeNumbered = false;    // false while the open node is leading whitespace so far
  bool awaitingFirstChild = false;  // the target is a block with no child yet
  bool targetInPre = false;         // whitespace runs are kept there, and count as one character elsewhere
  bool lastTextWasSpace = false;
  int paragraphHtmlDepth = -1;

  // --- Ancestry-aware reverse mode ---
  const XPathStep* steps = nullptr;
  int stepCount = 0;
  int siblingCounters[MAX_XPATH_DEPTH] = {};
  bool insideStep[MAX_XPATH_DEPTH] = {};
  int htmlDepth = 0;
  int bodyHtmlDepth = -1;
  bool firstStepAnyDepth = false;  // see the constructor
  int stepEnteredAtDepth[MAX_XPATH_DEPTH] = {};

  // Tag name accumulation
  enum TagParseState { TAG_IDLE, TAG_IN_NAME, TAG_ATTRS, TAG_DECL } tagState = TAG_IDLE;
  bool tagIsClose = false;
  char tagName[12] = {};
  int tagNameLen = 0;

  // <!...>, <?...?> and <!-- ... --> are not elements: Expat-based counters skip them
  // wholesale, so treating them as open tags here would desync htmlDepth (they never
  // close) and a '/' inside a comment would pop it. A comment only ends at '-->'.
  bool declIsComment = false;
  uint8_t declSeen = 0;     // declaration bytes seen so far (saturates at 2)
  uint8_t declDashRun = 0;  // consecutive '-' immediately before the current byte

  int matchedDepth = 0;

  // Second reading of the char offset, kept alongside the strict text()[N]+char one:
  // KOReader's crengine counts its offset across the target element's flattened text
  // (inline markup transparent), so when the strict reading runs out of text node N
  // before the element closes, this one still identifies the sender's position.
  size_t elementEntryVisChars = 0;  // totalVisChars when the target element was entered
  size_t flatVisChars = 0;          // visible chars seen inside it, across all text nodes
  size_t flatTargetVisChars = 0;    // totalVisChars where the flattened reading hit revChar

  // Anchor ID capture
  static constexpr int MAX_ANCHOR_ID = 64;
  char capturedAnchorId[MAX_ANCHOR_ID] = {};
  int capturedAnchorIdLen = 0;
  bool capturingAnchorTag = false;
  enum AnchorAttrState {
    ATTR_FIND_NAME,
    ATTR_READ_NAME,
    ATTR_AFTER_NAME,
    ATTR_BEFORE_VALUE,
    ATTR_CAPTURE_D,
    ATTR_CAPTURE_S
  } attrState = ATTR_FIND_NAME;
  uint8_t attrNameLen = 0;
  bool currentAttrIsId = false;
  bool inAttrQuote =
      false;  // true while inside a quoted attribute value (prevents '/' from being treated as self-close)
  char attrQuoteChar = 0;
  uint8_t nonVisibleDepth = 0;

  bool isNonVisibleTag() const {
    return strcasecmp(tagName, "head") == 0 || strcasecmp(tagName, "style") == 0 ||
           strcasecmp(tagName, "script") == 0 || strcasecmp(tagName, "title") == 0 || strcasecmp(tagName, "rp") == 0 ||
           strcasecmp(tagName, "rt") == 0;
  }

  static bool isAttrWhitespace(uint8_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

  static bool isAttrNameChar(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
           c == ':' || c == '.';
  }

  void resetAnchorAttrScan() {
    attrState = ATTR_FIND_NAME;
    attrNameLen = 0;
    currentAttrIsId = false;
  }

  void finishCapturedAnchorId() {
    capturedAnchorId[capturedAnchorIdLen] = '\0';
    capturingAnchorTag = false;
    resetAnchorAttrScan();
  }

  void beginAnchorIdScan() {
    capturingAnchorTag = true;
    resetAnchorAttrScan();
  }

  void endAnchorIdScan() {
    if (capturingAnchorTag) {
      capturedAnchorIdLen = 0;
    }
    capturingAnchorTag = false;
    resetAnchorAttrScan();
  }

  void appendCapturedAnchorId(uint8_t c) {
    if (capturedAnchorIdLen + 1 < MAX_ANCHOR_ID) {
      capturedAnchorId[capturedAnchorIdLen++] = c;
    }
  }

  void scanAnchorAttribute(uint8_t c) {
    switch (attrState) {
      case ATTR_FIND_NAME:
        if (isAttrNameChar(c)) {
          attrState = ATTR_READ_NAME;
          attrNameLen = 1;
          currentAttrIsId = c == 'i';
        }
        break;
      case ATTR_READ_NAME:
        if (isAttrNameChar(c)) {
          if (attrNameLen == 1) {
            currentAttrIsId = currentAttrIsId && c == 'd';
          } else {
            currentAttrIsId = false;
          }
          attrNameLen++;
        } else {
          currentAttrIsId = currentAttrIsId && attrNameLen == 2;
          if (isAttrWhitespace(c)) {
            attrState = ATTR_AFTER_NAME;
          } else if (c == '=') {
            attrState = ATTR_BEFORE_VALUE;
          } else {
            resetAnchorAttrScan();
          }
        }
        break;
      case ATTR_AFTER_NAME:
        if (isAttrWhitespace(c)) {
          break;
        }
        if (c == '=') {
          attrState = ATTR_BEFORE_VALUE;
        } else if (isAttrNameChar(c)) {
          attrState = ATTR_READ_NAME;
          attrNameLen = 1;
          currentAttrIsId = c == 'i';
        } else {
          resetAnchorAttrScan();
        }
        break;
      case ATTR_BEFORE_VALUE:
        if (isAttrWhitespace(c)) {
          break;
        }
        if (currentAttrIsId && c == '"') {
          capturedAnchorIdLen = 0;
          attrState = ATTR_CAPTURE_D;
        } else if (currentAttrIsId && c == '\'') {
          capturedAnchorIdLen = 0;
          attrState = ATTR_CAPTURE_S;
        } else if (c == '"') {
          attrState = ATTR_CAPTURE_D;
        } else if (c == '\'') {
          attrState = ATTR_CAPTURE_S;
        } else {
          resetAnchorAttrScan();
        }
        break;
      case ATTR_CAPTURE_D:
        if (c == '"') {
          if (currentAttrIsId) {
            finishCapturedAnchorId();
          } else {
            resetAnchorAttrScan();
          }
        } else if (currentAttrIsId) {
          appendCapturedAnchorId(c);
        }
        break;
      case ATTR_CAPTURE_S:
        if (c == '\'') {
          if (currentAttrIsId) {
            finishCapturedAnchorId();
          } else {
            resetAnchorAttrScan();
          }
        } else if (currentAttrIsId) {
          appendCapturedAnchorId(c);
        }
        break;
    }
  }

  int targetHtmlDepth() const { return stepCount > 0 ? stepEnteredAtDepth[stepCount - 1] : paragraphHtmlDepth; }

  bool isTargetInPre() const {
    for (int i = 0; i < stepCount; i++) {
      if (isCrenginePreTag(steps[i].tag)) return true;
    }
    return false;
  }

  void onTargetEntered() {
    revPFound = true;
    revVisChars = 0;
    currentTextNode = 0;
    textNodeEnded = true;
    textNodeNumbered = false;
    targetInPre = isTargetInPre();
    // Legacy mode, without steps, targets a <p>.
    awaitingFirstChild = !targetInPre && (stepCount == 0 || isCrengineBlockTag(steps[stepCount - 1].tag));
    if (targetTextNode == 0 && revChar <= 0) {
      targetVisChars = totalVisChars;
      revDone = true;
    }
  }

  // One visible codepoint directly inside the target element.
  void onTargetText(const bool whitespace) {
    if (textNodeEnded) {
      textNodeEnded = false;
      textNodeNumbered = false;
      revVisChars = 0;
      lastTextWasSpace = false;
    }
    if (!textNodeNumbered && !(awaitingFirstChild && whitespace)) {
      textNodeNumbered = true;
      awaitingFirstChild = false;
      currentTextNode++;
    }
    if (whitespace && lastTextWasSpace && !targetInPre) return;
    lastTextWasSpace = whitespace;
    if (reachedTarget()) {
      targetVisChars = totalVisChars - 1;
      revDone = true;
      return;
    }
    revVisChars++;
  }

  bool reachedTarget() const {
    return textNodeNumbered && currentTextNode == std::max(targetTextNode, 1) && revVisChars >= revChar;
  }

  // Also resolves an offset that points just past the node's last codepoint.
  void onTargetTextEnd() {
    if (textNodeEnded) return;
    textNodeEnded = true;
    if (!reachedTarget()) return;
    targetVisChars = totalVisChars;
    revDone = true;
  }

  void onVisibleCodepoint(const bool whitespace = false) {
    totalVisChars++;
    if (revPFound && !revDone) {
      // Flattened reading: every visible char inside the matched element counts,
      // whichever text node it is in.
      if (stepCount > 0 && matchedDepth == stepCount) {
        flatVisChars++;
        if (flatTargetVisChars == 0 && revChar > 0 && flatVisChars >= static_cast<size_t>(revChar)) {
          flatTargetVisChars = totalVisChars;
        }
      }
      if (htmlDepth == targetHtmlDepth()) onTargetText(whitespace);
    }
  }

  void onVisibleText(const char* text) {
    if (!text) return;
    const unsigned char* ptr = reinterpret_cast<const unsigned char*>(text);
    while (*ptr != 0) {
      utf8NextCodepoint(&ptr);
      onVisibleCodepoint();
    }
  }

  void flushEntityAsLiteral() {
    for (size_t i = 0; i < entityLen; i++) onVisibleCodepoint();
  }

  void finishEntity() {
    entityBuffer[entityLen] = '\0';
    // A numeric character reference (&#8217; / &#xE9;) is one codepoint. The lookup table
    // only knows named entities, and counting the reference's raw characters instead would
    // inflate every offset this streamer reports relative to the Expat-based counters that
    // wrote the xpath being resolved — enough to land pages off on entity-heavy books.
    if (entityLen > 2 && entityBuffer[1] == '#') {
      onVisibleCodepoint();
    } else {
      const char* resolved = lookupHtmlEntity(entityBuffer, entityLen);
      if (resolved)
        onVisibleText(resolved);
      else
        flushEntityAsLiteral();
    }
    globalInEntity = false;
    entityLen = 0;
  }

  void onLegacyP() {
    pCount++;
    if (!revPFound && revParagraph > 0 && pCount >= revParagraph) {
      paragraphHtmlDepth = htmlDepth;
      onTargetEntered();
    }
  }

  void onOpenTag() {
    htmlDepth++;

    // A child element ends the text node before it, visible or not.
    if (revPFound && !revDone && htmlDepth == targetHtmlDepth() + 1) {
      onTargetTextEnd();
      awaitingFirstChild = false;
    }

    if (nonVisibleDepth > 0 || isNonVisibleTag()) {
      nonVisibleDepth++;
      return;
    }

    if (bodyHtmlDepth < 0 && strcasecmp(tagName, "body") == 0) bodyHtmlDepth = htmlDepth;

    if (stepCount == 0) {
      if (strcasecmp(tagName, "p") == 0) onLegacyP();
      return;
    }

    // Capture a child <a id> inside the fully-matched element even after target char is found.
    if (revPFound && matchedDepth == stepCount && capturedAnchorIdLen == 0 && strcasecmp(tagName, "a") == 0) {
      beginAnchorIdScan();
    }

    if (revDone) return;

    if (strcasecmp(tagName, "p") == 0) pCount++;
    if (strcasecmp(tagName, "li") == 0) liCount++;

    if (matchedDepth < stepCount) {
      const XPathStep& target = steps[matchedDepth];
      if (strcasecmp(tagName, target.tag) == 0) {
        // Count only direct children of the previously matched ancestor step, <body> for the first.
        const bool atCorrectDepth = matchedDepth > 0 ? htmlDepth == stepEnteredAtDepth[matchedDepth - 1] + 1
                                                     : firstStepAnyDepth || htmlDepth == bodyHtmlDepth + 1;
        if (!atCorrectDepth) return;
        siblingCounters[matchedDepth]++;
        if (siblingCounters[matchedDepth] == target.siblingIndex) {
          insideStep[matchedDepth] = true;
          stepEnteredAtDepth[matchedDepth] = htmlDepth;
          matchedDepth++;
          if (matchedDepth == stepCount) {
            beginAnchorIdScan();
            paragraphAtMatch = pCount;
            liCountAtMatch = liCount;
            capturedAnchorIdLen = 0;
            elementEntryVisChars = totalVisChars;
            flatVisChars = 0;
            flatTargetVisChars = 0;
            onTargetEntered();
          }
        }
      }
    }
  }

  // A comment or processing instruction splits the surrounding text into two DOM text
  // nodes (crengine keeps them apart, and ChapterXPathResolver counts them that way when
  // it writes text()[N]), so directly inside the target element it ends the text node
  // like a child element, without being a child itself.
  void onDeclarationEnd() {
    if (nonVisibleDepth > 0 || !revPFound || revDone) return;
    if (htmlDepth == targetHtmlDepth()) onTargetTextEnd();
  }

  void onCloseTag() {
    if (nonVisibleDepth > 0) {
      nonVisibleDepth--;
      if (htmlDepth > 0) htmlDepth--;
      return;
    }

    if (revPFound && !revDone && htmlDepth == targetHtmlDepth()) onTargetTextEnd();

    // Legacy mode: stop tracking when the matched paragraph itself closes.
    if (stepCount == 0 && revPFound && !revDone && paragraphHtmlDepth >= 0 && htmlDepth == paragraphHtmlDepth) {
      revPFound = false;
      paragraphHtmlDepth = -1;
    }

    if (stepCount > 0 && matchedDepth > 0) {
      const int step = matchedDepth - 1;
      if (insideStep[step] && htmlDepth == stepEnteredAtDepth[step]) {
        insideStep[step] = false;
        matchedDepth--;
        if (matchedDepth < stepCount && revPFound && !revDone) {
          // The element closed before text()[N]+char matched. A crengine sender (KOReader)
          // counts its char offset across the element's flattened text, so fall back to
          // that reading; failing that, the element's start still beats giving up, which
          // would silently degrade the whole position to the byte-estimate fallback.
          targetVisChars = flatTargetVisChars ? flatTargetVisChars : elementEntryVisChars + 1;
          revDone = true;
        }
        for (int i = matchedDepth + 1; i < stepCount; i++) {
          siblingCounters[i] = 0;
          insideStep[i] = false;
          stepEnteredAtDepth[i] = -1;
        }
      }
    }
    if (htmlDepth > 0) htmlDepth--;
  }

  void processByteInTag(uint8_t c) {
    switch (tagState) {
      case TAG_IDLE:
        if (c == '/') {
          tagIsClose = true;
          tagState = TAG_IN_NAME;
        } else if (c == '!' || c == '?') {
          tagState = TAG_DECL;
          declIsComment = false;
          declSeen = 0;
          declDashRun = 0;
        } else {
          tagIsClose = false;
          tagName[0] = static_cast<char>(c);
          tagNameLen = 1;
          tagState = TAG_IN_NAME;
        }
        break;
      case TAG_DECL:
        // Handled in write(); nothing to do here.
        break;
      case TAG_IN_NAME:
        if (c == '>' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/') {
          tagName[tagNameLen] = '\0';
          if (tagNameLen > 0) {
            if (tagIsClose)
              onCloseTag();
            else
              onOpenTag();
            // Self-closing open tag (<br/>). Don't double-fire for close tags (</br/>).
            if (c == '/' && !tagIsClose) onCloseTag();
          }
          tagNameLen = 0;
          tagState = (c == '>') ? TAG_IDLE : TAG_ATTRS;
        } else if (tagNameLen + 1 < static_cast<int>(sizeof(tagName))) {
          tagName[tagNameLen++] = static_cast<char>(c);
        }
        break;
      case TAG_ATTRS:
        // Track quoted attribute values so '/' inside them is not mistaken for self-closing.
        if (!inAttrQuote) {
          if (c == '"' || c == '\'') {
            inAttrQuote = true;
            attrQuoteChar = c;
          }
        } else if (c == attrQuoteChar) {
          inAttrQuote = false;
          attrQuoteChar = 0;
        }
        if (capturingAnchorTag) {
          scanAnchorAttribute(c);
        }
        // Only treat '/' as self-closing when outside a quoted attribute value.
        if (c == '/' && !inAttrQuote) {
          endAnchorIdScan();
          onCloseTag();
        }
        break;
    }
  }

 public:
  ParagraphStreamer(int paragraph, int charOff, int textNodeIdx = 1)
      : revChar(charOff), revParagraph(paragraph), targetTextNode(textNodeIdx) {
    memset(stepEnteredAtDepth, -1, sizeof(stepEnteredAtDepth));
  }

  // firstStepAnyDepth looks for the first step anywhere in the chapter instead of directly under
  // <body>: older versions sent a guessed /body/p[N], counting the paragraphs of every depth.
  ParagraphStreamer(const XPathStep* xpathSteps, int xpathStepCount, int charOff, int textNodeIdx,
                    bool firstStepAnyDepth)
      : revChar(charOff),
        targetTextNode(textNodeIdx),
        steps(xpathSteps),
        stepCount(xpathStepCount),
        firstStepAnyDepth(firstStepAnyDepth) {
    memset(stepEnteredAtDepth, -1, sizeof(stepEnteredAtDepth));
  }

  size_t write(uint8_t c) override {
    bytesWritten++;

    if (globalInEntity) {
      if (entityLen + 1 < MAX_ENTITY_SIZE) {
        entityBuffer[entityLen++] = static_cast<char>(c);
      } else {
        flushEntityAsLiteral();
        globalInEntity = false;
        entityLen = 0;
      }
      if (globalInEntity) {
        if (c == ';') {
          finishEntity();
        } else if (c == '<' || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
          flushEntityAsLiteral();
          globalInEntity = false;
          entityLen = 0;
        }
      }
      return 1;
    }

    if (globalInTag && tagState == TAG_DECL) {
      // Swallow the declaration/comment body: no element events, no visible text,
      // and '<' or '/' inside it must not restart or pop tag parsing.
      if (c == '>' && (!declIsComment || declDashRun >= 2)) {
        globalInTag = false;
        tagState = TAG_IDLE;
        onDeclarationEnd();
      } else {
        if (declSeen < 2) {
          declSeen++;
          if (c != '-') {
            declSeen = 2;  // first two bytes decide; anything else rules a comment out
          } else if (declSeen == 2) {
            declIsComment = true;
          }
        }
        declDashRun = (c == '-') ? static_cast<uint8_t>(declDashRun < 255 ? declDashRun + 1 : 255) : 0;
      }
      return 1;
    }

    if (c == '<') {
      globalInTag = true;
      tagState = TAG_IDLE;
      tagNameLen = 0;
      tagIsClose = false;
      capturingAnchorTag = false;
      resetAnchorAttrScan();
      inAttrQuote = false;
      attrQuoteChar = 0;
    } else if (c == '>') {
      if (tagState == TAG_ATTRS) {
        endAnchorIdScan();
      }
      globalInTag = false;
      inAttrQuote = false;
      if (tagState == TAG_IN_NAME && tagNameLen > 0) {
        tagName[tagNameLen] = '\0';
        if (tagIsClose)
          onCloseTag();
        else
          onOpenTag();
        tagNameLen = 0;
      }
      tagState = TAG_IDLE;
    } else if (globalInTag) {
      processByteInTag(c);
    } else if (nonVisibleDepth > 0) {
      // Ignore head/style/script/title text. KOReader XPaths are body-relative, and CSS text
      // should not contribute to intra-spine progress.
    } else {
      if (c == '&') {
        globalInEntity = true;
        entityBuffer[0] = '&';
        entityLen = 1;
      } else {
        const bool startsCodepoint = (c & 0xC0) != 0x80;
        if (startsCodepoint) onVisibleCodepoint(isAttrWhitespace(c));
      }
    }
    return 1;
  }

  size_t write(const uint8_t* buffer, size_t size) override {
    for (size_t i = 0; i < size; i++) write(buffer[i]);
    return size;
  }

  int getParagraphAtMatch() const { return paragraphAtMatch; }
  int getListItemAtMatch() const { return liCountAtMatch; }
  const char* getCapturedAnchorId() const { return capturedAnchorIdLen > 0 ? capturedAnchorId : nullptr; }
  size_t totalBytes() const { return bytesWritten; }
  bool found() const { return revDone || revPFound; }
  size_t getTotalVisChars() const { return totalVisChars; }
  size_t getTargetVisChars() const { return targetVisChars; }
  float progress() const {
    return totalVisChars > 0 ? static_cast<float>(targetVisChars) / static_cast<float>(totalVisChars) : 0.0f;
  }
};

bool streamSpine(const std::shared_ptr<Epub>& epub, int spineIndex, ParagraphStreamer& s) {
  const auto href = epub->getSpineItem(spineIndex).href;
  if (href.empty()) {
    LOG_DBG("PM", "streamSpine: no href for spine %d", spineIndex);
    return false;
  }
  const bool ok = epub->readItemContentsToStream(href, s, 1024);
  if (!ok) {
    LOG_DBG("PM", "streamSpine: read failed for %s", href.c_str());
  }
  return ok;
}
}  // namespace

KOReaderPosition ProgressMapper::toKOReader(const std::shared_ptr<Epub>& epub, const CrossPointPosition& pos,
                                            const PositionCoordinateSpace coordinateSpace) {
  KOReaderPosition result;
  float intra =
      (pos.totalPages > 1) ? static_cast<float>(pos.pageNumber) / static_cast<float>(pos.totalPages - 1) : 0.0f;
  result.percentage = epub->calculateProgress(pos.spineIndex, intra);
  uint8_t minimumPathDepth = 0;
  Epub::SourceSpineMapEntry sourceEntry;
  if (coordinateSpace == PositionCoordinateSpace::SourceDocument &&
      epub->getSourceSpineMapEntry(pos.spineIndex, sourceEntry) && sourceEntry.rangeCount > 0) {
    minimumPathDepth = sourceEntry.containerDepth + 1;
  }
  if (pos.hasVisibleTextOffset) {
    result.xpath = ChapterXPathResolver::findXPathForVisibleTextOffset(epub, pos.spineIndex, pos.visibleTextOffset,
                                                                       minimumPathDepth);
  }
  if (result.xpath.empty() && pos.hasLiIndex && pos.liIndex > 0) {
    result.xpath = ChapterXPathResolver::findXPathForListItem(epub, pos.spineIndex, pos.liIndex);
  }
  if (result.xpath.empty() && pos.hasParagraphIndex && pos.paragraphIndex > 0) {
    result.xpath = ChapterXPathResolver::findXPathForParagraph(epub, pos.spineIndex, pos.paragraphIndex);
  }
  // Fall back to a structural progress anchor. A guessed /body/p[N] loses
  // wrappers such as <section> and can send KOReader to the start of the book.
  if (result.xpath.empty()) {
    result.xpath = ChapterXPathResolver::findXPathForProgress(epub, pos.spineIndex, intra, minimumPathDepth);
  }
  if (result.xpath.empty()) {
    LOG_ERR("PM", "Cannot resolve a structural XPath for spine %d", pos.spineIndex);
    result.valid = false;
    return result;
  }
  if (coordinateSpace == PositionCoordinateSpace::SourceDocument &&
      !mapCurrentXPathToSource(epub, pos.spineIndex, result.xpath)) {
    LOG_ERR("PM", "Source position map unavailable for optimized spine %d; re-optimize the EPUB", pos.spineIndex);
    result.xpath.clear();
    result.valid = false;
    result.needsReoptimization = true;
    return result;
  }
  LOG_DBG("PM", "-> KO: spine=%d page=%d/%d %.2f%% %s", pos.spineIndex, pos.pageNumber, pos.totalPages,
          result.percentage * 100, result.xpath.c_str());
  return result;
}

std::optional<CrossPointPosition> ProgressMapper::fromRichPosition(const std::shared_ptr<Epub>& epub,
                                                                   const KOReaderRichPosition& rich,
                                                                   GfxRenderer& renderer,
                                                                   const char* sectionCacheSuffix) {
  const int spineCount = epub->getSpineItemsCount();
  if (static_cast<int>(rich.spineIndex) >= spineCount) {
    LOG_DBG("PM", "Rich position spine %u out of range (%d spine items)", rich.spineIndex, spineCount);
    return std::nullopt;
  }

  CrossPointPosition result{};
  result.spineIndex = rich.spineIndex;

  Section tempSection(epub, result.spineIndex, renderer, sectionCacheSuffix);
  const auto cachedCount = tempSection.getCachedPageCount();
  if (!cachedCount || *cachedCount <= 0) {
    // No local layout for the target spine yet; the percentage/xpath mapping
    // handles density estimation better than a blind copy of remote pages.
    LOG_DBG("PM", "Rich position spine %u has no cached page count", rich.spineIndex);
    return std::nullopt;
  }
  result.totalPages = *cachedCount;

  const int remotePages = rich.totalPages > 0 ? rich.totalPages : 1;
  if (result.totalPages == remotePages) {
    // Identical layout (same render settings) — the page transfers losslessly.
    result.pageNumber = std::min<int>(rich.pageNumber, result.totalPages - 1);
    LOG_DBG("PM", "Rich position exact: spine=%d page=%d/%d", result.spineIndex, result.pageNumber, result.totalPages);
    return result;
  }

  // Layout differs; the paragraph LUT is the most accurate anchor we have.
  if (rich.paragraphIndex.has_value()) {
    const auto lutPage = tempSection.getPageForParagraphIndex(*rich.paragraphIndex);
    if (lutPage.has_value()) {
      result.paragraphIndex = *rich.paragraphIndex;
      result.hasParagraphIndex = true;
      result.pageNumber = std::min<int>(*lutPage, result.totalPages - 1);
      LOG_DBG("PM", "Rich position para %u -> spine=%d page=%d/%d", *rich.paragraphIndex, result.spineIndex,
              result.pageNumber, result.totalPages);
      return result;
    }
  }

  // Fall back to the intra-spine page fraction.
  const float intra =
      (remotePages > 1) ? static_cast<float>(rich.pageNumber) / static_cast<float>(remotePages - 1) : 0.0f;
  result.pageNumber = std::max(
      0, std::min(static_cast<int>(intra * static_cast<float>(result.totalPages - 1) + 0.5f), result.totalPages - 1));
  LOG_DBG("PM", "Rich position scaled: spine=%d remote %u/%d -> page=%d/%d", result.spineIndex, rich.pageNumber,
          remotePages, result.pageNumber, result.totalPages);
  return result;
}

CrossPointPosition ProgressMapper::toCrossPoint(const std::shared_ptr<Epub>& epub, const KOReaderPosition& koPos,
                                                int currentSpineIndex, int totalPagesInCurrentSpine,
                                                const PositionCoordinateSpace coordinateSpace,
                                                const int fixedSpineResolution) {
  CrossPointPosition result{};
  KOReaderPosition mappedKoPos = koPos;
  normalizeEpubBodies(mappedKoPos.xpath);
  // Percentage-only records have no source locator to translate. They use the
  // approximate whole-book fallback below; real source XPaths still require a map.
  if (coordinateSpace == PositionCoordinateSpace::SourceDocument && !mappedKoPos.xpath.empty()) {
    int mappedSpineIndex = -1;
    if (!mapSourceXPathToCurrent(epub, mappedKoPos.xpath, mappedSpineIndex)) {
      LOG_ERR("PM", "Cannot map source XPath into this optimized EPUB; re-optimize the EPUB");
      result.valid = false;
      return result;
    }
  }
  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) return result;

  const int spineCount = epub->getSpineItemsCount();
  const float clampedPercentage = std::max(0.0f, std::min(1.0f, koPos.percentage));
  const size_t targetBytes = static_cast<size_t>(static_cast<float>(bookSize) * clampedPercentage);

  const int docFrag = parseIndex(mappedKoPos.xpath, "/body/DocFragment[");
  const int xpathP = parseIndex(mappedKoPos.xpath, "/p[", true);
  const int xpathChar = parseCharOffset(mappedKoPos.xpath);
  const int xpathTextNode = hasTextStep(mappedKoPos.xpath) ? parseTextNodeIndex(mappedKoPos.xpath) : 0;
  const int xpathSpine = (docFrag >= 1) ? (docFrag - 1) : -1;

  XPathStep xpathSteps[MAX_XPATH_DEPTH];
  const int xpathStepCount = parseXPathSteps(mappedKoPos.xpath, xpathSteps);
  // Use ancestry mode whenever the XPath has a structured path (always more accurate than global counting).
  const bool useAncestry = xpathStepCount > 0;

  if (xpathSpine >= 0 && xpathSpine < spineCount) {
    result.spineIndex = xpathSpine;
  } else {
    for (int i = 0; i < spineCount; i++) {
      if (epub->getCumulativeSpineItemSize(i) >= targetBytes) {
        result.spineIndex = i;
        break;
      }
    }
  }
  if (result.spineIndex >= spineCount) return result;

  const size_t prevCum = (result.spineIndex > 0) ? epub->getCumulativeSpineItemSize(result.spineIndex - 1) : 0;
  const size_t spineSize = epub->getCumulativeSpineItemSize(result.spineIndex) - prevCum;

  if (fixedSpineResolution > 1) {
    result.totalPages = fixedSpineResolution;
  } else if (result.spineIndex == currentSpineIndex && totalPagesInCurrentSpine > 0) {
    result.totalPages = totalPagesInCurrentSpine;
  } else if (currentSpineIndex >= 0 && currentSpineIndex < spineCount && totalPagesInCurrentSpine > 0) {
    const size_t pc = (currentSpineIndex > 0) ? epub->getCumulativeSpineItemSize(currentSpineIndex - 1) : 0;
    const size_t cs = epub->getCumulativeSpineItemSize(currentSpineIndex) - pc;
    if (cs > 0)
      result.totalPages = std::max(
          1, static_cast<int>(totalPagesInCurrentSpine * static_cast<float>(spineSize) / static_cast<float>(cs)));
  }
  if (spineSize == 0 || result.totalPages == 0) return result;

  float intra = 0.0f;
  bool resolvedIntra = false;
  if (useAncestry) {
    // Rebuilt in place, to hold a single one on the stack.
    std::optional<ParagraphStreamer> streamer;
    for (const bool firstStepAnyDepth : {false, true}) {
      streamer.emplace(xpathSteps, xpathStepCount, xpathChar, xpathTextNode, firstStepAnyDepth);
      if (!streamSpine(epub, result.spineIndex, *streamer)) {
        LOG_ERR("PM", "Cannot read chapter for remote progress mapping");
        result.valid = false;
        return result;
      }
      if (streamer->found()) break;
    }
    const ParagraphStreamer& s = *streamer;
    if (s.found()) {
      intra = s.progress();
      resolvedIntra = true;
      if (s.getTargetVisChars() > 0 && s.getTargetVisChars() <= UINT32_MAX) {
        result.visibleTextOffset = static_cast<uint32_t>(s.getTargetVisChars() - 1);
        result.hasVisibleTextOffset = true;
      }
      const int pAtMatch = s.getParagraphAtMatch();
      if (pAtMatch > 0) {
        result.paragraphIndex = static_cast<uint16_t>(pAtMatch);
        result.hasParagraphIndex = true;
      }
      if (xpathStepCount > 0 && strcasecmp(xpathSteps[xpathStepCount - 1].tag, "li") == 0) {
        const int liAtMatch = s.getListItemAtMatch();
        if (liAtMatch > 0) {
          result.liIndex = static_cast<uint16_t>(liAtMatch);
          result.hasLiIndex = true;
        }
      }
      const char* anchorId = s.getCapturedAnchorId();
      if (anchorId) {
        strncpy(result.xpathAnchorId, anchorId, sizeof(result.xpathAnchorId) - 1);
      }
      LOG_DBG("PM", "XPath ancestry(%s[%d])/text()[%d]+%d -> %.1f%% (target=%zu total=%zu p~%d li~%d anchor=%s)",
              xpathSteps[xpathStepCount - 1].tag, xpathSteps[xpathStepCount - 1].siblingIndex, xpathTextNode, xpathChar,
              intra * 100, s.getTargetVisChars(), s.getTotalVisChars(), pAtMatch,
              result.hasLiIndex ? static_cast<int>(result.liIndex) : 0, anchorId ? anchorId : "none");
    }
  } else if (xpathP > 0) {
    ParagraphStreamer s(xpathP, xpathChar, xpathTextNode);
    if (!streamSpine(epub, result.spineIndex, s)) {
      LOG_ERR("PM", "Cannot read chapter for remote progress mapping");
      result.valid = false;
      return result;
    }
    if (s.found()) {
      intra = s.progress();
      resolvedIntra = true;
      if (s.getTargetVisChars() > 0 && s.getTargetVisChars() <= UINT32_MAX) {
        result.visibleTextOffset = static_cast<uint32_t>(s.getTargetVisChars() - 1);
        result.hasVisibleTextOffset = true;
      }
      LOG_DBG("PM", "XPath p[%d]/text()[%d]+%d -> %.1f%% (target=%zu total=%zu)", xpathP, xpathTextNode, xpathChar,
              intra * 100, s.getTargetVisChars(), s.getTotalVisChars());
    }
  }
  if (!resolvedIntra && xpathSpine >= 0 && xpathSpine < spineCount && isChapterStartXPath(mappedKoPos.xpath)) {
    intra = 0.0f;
    resolvedIntra = true;
    LOG_DBG("PM", "Chapter-start XPath %s -> spine=%d page start", mappedKoPos.xpath.c_str(), result.spineIndex);
  }
  if (!resolvedIntra) {
    const size_t bytesIn = (targetBytes > prevCum) ? (targetBytes - prevCum) : 0;
    intra = std::max(0.0f, std::min(1.0f, static_cast<float>(bytesIn) / static_cast<float>(spineSize)));
  }

  result.pageNumber = std::max(
      0, std::min(static_cast<int>(intra * static_cast<float>(result.totalPages - 1) + 0.5f), result.totalPages - 1));
  LOG_DBG("PM", "<- KO: %.2f%% %s -> spine=%d page=%d/%d", koPos.percentage * 100, mappedKoPos.xpath.c_str(),
          result.spineIndex, result.pageNumber, result.totalPages);
  return result;
}

bool ProgressMapper::parseXPointerLocation(const std::string& xpath, int& outSpineIndex, uint16_t& outParagraphIndex) {
  const int docFrag = parseIndex(xpath, "/body/DocFragment[");
  if (docFrag < 1) return false;

  outSpineIndex = docFrag - 1;
  // The last p[N] in the path, or li[N] for a list. Absent for a position that sits directly in
  // a chapter's body, which stays a valid location with no paragraph hint.
  const int paragraph = parseIndex(xpath, "/p[", true);
  const int listItem = (paragraph > 0) ? -1 : parseIndex(xpath, "/li[", true);
  const int hint = paragraph > 0 ? paragraph : listItem;
  outParagraphIndex = (hint > 0 && hint <= UINT16_MAX) ? static_cast<uint16_t>(hint) : UINT16_MAX;
  return true;
}
