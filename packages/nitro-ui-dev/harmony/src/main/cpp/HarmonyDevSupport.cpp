#include "HarmonyDevSupport.hpp"

#include "HarmonyDevBundle.hpp"
#include "HarmonyDevServer.hpp"
#include "HarmonyHttp.hpp"
#include "HarmonyPlatform.hpp"
#include "HarmonyRendererClasses.hpp"

#include <hilog/log.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace margelo::nitro::dev::harmony {
namespace {

namespace renderer = ::margelo::nitro::renderer::harmony;
namespace runtime = ::margelo::nitro::harmony_runtime;
namespace http = ::margelo::nitro::networking::harmony::http;

constexpr const char* kUsbServerURL = "http://localhost:8081";
constexpr const char* kLastServerFileName = "nitro-ui-dev-last-server.txt";

constexpr double kDim = 0x00000080;
constexpr double kPanel = 0xf2f2f7ff;
constexpr double kCard = 0xffffffff;
constexpr double kText = 0x000000ff;
constexpr double kSecondary = 0x3c3c4399;
constexpr double kAccent = 0xff2d55ff;
constexpr double kButton = 0xe9e9eeff;
constexpr double kGreen = 0x34c759ff;
constexpr double kAmber = 0xffcc00ff;
constexpr double kToastBackground = 0xff2d55f2;
constexpr double kWhite = 0xffffffff;
constexpr double kField = 0xf2f2f7ff;
constexpr double kCodeBackground = 0xf6f6f9ff;
constexpr double kCodeSelected = 0xff2d5512;
constexpr double kErrorPillBackground = 0xf2f2f7ff;
constexpr double kErrorPillBorder = 0xd1d1d6ff;

// Height of the bottom tab bar drawn by nitro-ui-navigation (kTabBarHeight) and the
// gap between the floating pills and the bar.
constexpr double kNavigationTabBarHeight = 56.0;
constexpr double kErrorPillBottomMargin = 12.0;
// Fixed sheet footer: 44 point buttons with 20 points below them.
constexpr double kErrorSheetFooterHeight = 64.0;
constexpr double kErrorScrollFooterGap = 8.0;

constexpr int64_t kSymbolicateTimeoutMs = 5000;
constexpr double kBuildErrorRevealDelayMs = 300.0;
constexpr double kToastExitDurationMs = 250.0;
constexpr double kCopyFeedbackDurationMs = 1500.0;

void logInfo(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  runtime::logMessage(LOG_INFO, "NitroUI/Harmony", "%s", buffer);
}

void logError(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
  char buffer[2048];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  va_end(arguments);
  runtime::logMessage(LOG_ERROR, "NitroUI/Harmony", "%s", buffer);
}

// Accepts only absolute http(s) URLs with a non-empty host, matching the Android/iOS
// DevErrors.configure validation and Networking.fetch's URL parser.
bool isValidHttpURL(const std::string& raw) {
  const std::string value = http::trimWhitespace(raw);
  if (value.empty()) return false;
  for (char character : value) {
    if (character == '\r' || character == '\n' || character == ' ' || character == '\t') return false;
  }
  try {
    http::parseUrl(value);
    return true;
  } catch (...) {
    return false;
  }
}

std::string normalizeServerBase(std::string value) {
  value = http::trimWhitespace(std::move(value));
  while (!value.empty() && value.back() == '/') value.pop_back();
  return value;
}

std::string reportSummary(const std::string& message) {
  std::string result;
  size_t start = 0;
  bool first = true;
  while (start <= message.size()) {
    const size_t newline = message.find('\n', start);
    const size_t end = newline == std::string::npos ? message.size() : newline;
    const std::string line = message.substr(start, end - start);
    const size_t firstNonSpace = line.find_first_not_of(" \t\r");
    if (firstNonSpace != std::string::npos && line.compare(firstNonSpace, 3, "at ") == 0) break;
    if (!first) result.push_back('\n');
    result += line;
    first = false;
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  while (!result.empty() && (result.back() == '\n' || result.back() == '\r' || result.back() == ' ' ||
                             result.back() == '\t')) {
    result.pop_back();
  }
  return result.empty() ? message : result;
}

struct Report {
  uint64_t id = 0;
  std::string title;
  std::string message;
  int count = 1;
  std::optional<DevSymbolication> symbolication;
  bool symbolicateStarted = false;

  const std::string& displayMessage() const { return symbolication.has_value() ? symbolication->message : message; }

  bool isWarning() const {
    static constexpr const char* kSuffix = "Warning";
    return title.size() >= 7 && title.compare(title.size() - 7, 7, kSuffix) == 0;
  }
};

struct State {
  std::mutex mutex;
  bool loadedFromDisk = false;

  std::optional<std::string> serverURL;
  std::optional<std::string> lastServerURL;
  bool savedBundle = false;
  bool appLoaded = false;
  std::optional<std::pair<std::string, bool>> pendingServer;

  std::optional<Callback<void(const std::string&, bool)>> launcherOpen;
  std::optional<Callback<void()>> launcherClose;
  std::optional<Callback<void()>> onReload;
  std::optional<Callback<void()>> onSwitchServer;
  std::optional<Callback<void()>> toastPress;

  bool launcherVisible = false;
  std::vector<SavedBundleEntry> savedBundles;
  uint64_t launcherRevision = 1;

  bool loadingVisible = false;
  bool loadingRefresh = false;

  bool toastVisible = false;
  bool toastHiding = false;
  uint64_t toastGeneration = 0;
  std::string toastMessage;
  std::string toastSymbol;

  bool menuVisible = false;
  bool connected = false;

  bool errorVisible = false;
  bool sheetRequested = false;
  bool buildErrorActive = false;
  uint64_t nextReportId = 1;
  Report buildError;
  uint64_t buildErrorRevealGeneration = 0;
  std::vector<Report> reports;
  int selectedReport = -1;
  std::optional<std::string> configuredServerURL;
  bool frameworkExpanded = false;
  uint64_t expandedReportId = 0;
  uint64_t errorRevision = 1;

  std::string copyServerFeedback;
  uint64_t copyServerGeneration = 0;
  std::string copyErrorFeedback;
  uint64_t copyErrorGeneration = 0;
};

State& state() {
  static State instance;
  return instance;
}

std::string lastServerPath() {
  const std::string& directory = runtime::filesDirectory();
  if (directory.empty()) return {};
  return directory + "/" + kLastServerFileName;
}

void persistLastServer(const std::string& url) {
  const std::string path = lastServerPath();
  if (path.empty()) return;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (out) out.write(url.data(), static_cast<std::streamsize>(url.size()));
}

std::optional<std::string> readPersistedServer() {
  const std::string path = lastServerPath();
  if (path.empty()) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  std::string value((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  value = http::trimWhitespace(std::move(value));
  if (value.empty() || !isValidHttpURL(value)) return std::nullopt;
  return value;
}

// Caller must hold state().mutex.
void ensureLoadedLocked(State& s) {
  if (s.loadedFromDisk) return;
  s.loadedFromDisk = true;
  const std::optional<std::string> persisted = readPersistedServer();
  if (!persisted.has_value()) return;
  s.lastServerURL = persisted;
  ++s.launcherRevision;
  if (!s.serverURL.has_value()) {
    s.serverURL = *persisted;
    s.savedBundle = false;
  }
}

// Caller must hold state().mutex.
void dismissToastLocked(State& s) {
  s.toastVisible = false;
  s.toastHiding = false;
  s.toastMessage.clear();
  s.toastSymbol.clear();
  s.toastPress.reset();
  ++s.toastGeneration;
}

// Caller must hold state().mutex.
uint64_t accumulateReportLocked(State& s, const std::string& message, const std::string& title, bool& needsSymbolicate) {
  needsSymbolicate = false;
  for (size_t index = 0; index < s.reports.size(); ++index) {
    if (s.reports[index].message == message && s.reports[index].title == title) {
      s.reports[index].count += 1;
      s.selectedReport = static_cast<int>(index);
      if (!s.reports[index].symbolicateStarted) {
        s.reports[index].symbolicateStarted = true;
        needsSymbolicate = true;
      }
      ++s.errorRevision;
      return s.reports[index].id;
    }
  }
  Report report;
  report.id = s.nextReportId++;
  report.title = title;
  report.message = message;
  report.count = 1;
  report.symbolicateStarted = true;
  s.reports.push_back(std::move(report));
  s.selectedReport = static_cast<int>(s.reports.size() - 1);
  needsSymbolicate = true;
  ++s.errorRevision;
  return s.reports.back().id;
}

struct DevUi {
  bool created = false;
  std::shared_ptr<renderer::HybridView> root;

  std::shared_ptr<renderer::HybridView> launcher;
  std::shared_ptr<renderer::HybridLabel> launcherTitle;
  std::shared_ptr<renderer::HybridLabel> launcherClose;
  std::shared_ptr<renderer::HybridScrollView> launcherScroll;
  std::shared_ptr<renderer::HybridScrollViewContent> launcherContent;
  std::shared_ptr<renderer::HybridLabel> launcherHint;
  std::vector<std::shared_ptr<renderer::HybridView>> launcherNodes;
  std::optional<std::pair<uint64_t, double>> launcherBuildKey;
  double launcherContentHeight = 0;

  std::shared_ptr<renderer::HybridView> loadingCover;
  std::shared_ptr<renderer::HybridLabel> loadingCard;

  std::shared_ptr<renderer::HybridView> toast;
  std::shared_ptr<renderer::HybridLabel> toastIcon;
  std::shared_ptr<renderer::HybridLabel> toastText;
  uint64_t toastAnimatedGeneration = 0;
  std::shared_ptr<renderer::HybridAnimatorSpec> toastAnimator;

  std::shared_ptr<renderer::HybridView> menuBackdrop;
  std::shared_ptr<renderer::HybridView> menuSheet;
  std::shared_ptr<renderer::HybridLabel> menuTitle;
  std::shared_ptr<renderer::HybridLabel> menuServer;
  std::shared_ptr<renderer::HybridLabel> menuConnection;
  std::shared_ptr<renderer::HybridLabel> menuReload;
  std::shared_ptr<renderer::HybridLabel> menuHome;
  std::shared_ptr<renderer::HybridLabel> menuCopy;

  std::shared_ptr<renderer::HybridView> errorBackdrop;
  std::shared_ptr<renderer::HybridView> errorSheet;
  std::shared_ptr<renderer::HybridLabel> errorTitle;
  std::shared_ptr<renderer::HybridLabel> errorBadge;
  std::shared_ptr<renderer::HybridScrollView> errorScroll;
  std::shared_ptr<renderer::HybridScrollViewContent> errorContent;
  std::vector<std::shared_ptr<renderer::HybridView>> errorNodes;
  std::optional<std::pair<uint64_t, double>> errorBuildKey;
  double errorContentHeight = 0;
  std::shared_ptr<renderer::HybridLabel> errorReload;
  std::shared_ptr<renderer::HybridLabel> errorCopy;
  std::shared_ptr<renderer::HybridLabel> errorHide;

  std::shared_ptr<renderer::HybridView> errorPill;
  std::shared_ptr<renderer::HybridLabel> errorPillDot;
  std::shared_ptr<renderer::HybridLabel> errorPillErrors;
  std::shared_ptr<renderer::HybridLabel> warningPillDot;
  std::shared_ptr<renderer::HybridLabel> warningPillWarnings;

  void clearDynamic(std::vector<std::shared_ptr<renderer::HybridView>>& nodes) {
    // Children were created after their parents, so reverse creation order releases
    // them before the parent nodes they are attached to.
    for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) it->reset();
    nodes.clear();
  }
  void clearErrorNodes() { clearDynamic(errorNodes); }
  void clearLauncherNodes() { clearDynamic(launcherNodes); }

  // Children must be released before their parents so each node detaches from a live parent.
  void destroy() {
    clearErrorNodes();
    clearLauncherNodes();

    errorPillDot.reset();
    errorPillErrors.reset();
    warningPillDot.reset();
    warningPillWarnings.reset();
    errorPill.reset();

    errorReload.reset();
    errorCopy.reset();
    errorHide.reset();
    errorContent.reset();
    errorScroll.reset();
    errorBadge.reset();
    errorTitle.reset();
    errorSheet.reset();
    errorBackdrop.reset();

    menuCopy.reset();
    menuHome.reset();
    menuReload.reset();
    menuConnection.reset();
    menuServer.reset();
    menuTitle.reset();
    menuSheet.reset();
    menuBackdrop.reset();

    if (toastAnimator) {
      toastAnimator->stopAnimation(true);
      toastAnimator.reset();
    }
    toastIcon.reset();
    toastText.reset();
    toast.reset();

    loadingCard.reset();
    loadingCover.reset();

    launcherHint.reset();
    launcherContent.reset();
    launcherScroll.reset();
    launcherClose.reset();
    launcherTitle.reset();
    launcher.reset();

    root.reset();
    errorBuildKey.reset();
    launcherBuildKey.reset();
    errorContentHeight = 0;
    launcherContentHeight = 0;
    toastAnimatedGeneration = 0;
    created = false;
  }
};

DevUi& ui() {
  static DevUi instance;
  return instance;
}

void syncUi();
void selectServer(const std::string& url, bool saved);
void selectLastServer();
void closeLauncher();
void errorReloadAction();
void menuReloadAction();
void menuGoHomeAction();
void menuCopyAction();
void errorCopyAction();
void openErrorSheetAction();
void toggleFrameworkAction();
void toastPressAction();
void openInEditorAction(const std::string& location);
void startSymbolication(uint64_t reportId, const std::string& message);

template <typename CallbackType, typename... Args>
void invokeCallback(const CallbackType& callback, Args&&... args) {
  if (!callback.isValid()) return;
  try {
    callback.callAndForget(std::forward<Args>(args)...);
  } catch (...) {
  }
}

template <typename CallbackType, typename... Args>
void invokeOptionalCallback(const std::optional<CallbackType>& callback, Args&&... args) {
  if (!callback.has_value()) return;
  invokeCallback(*callback, std::forward<Args>(args)...);
}

void setVerticalCenter(const std::shared_ptr<renderer::HybridLabel>& label) {
  if (!label || !label->viewState() || label->viewState()->node == nullptr) return;
  renderer::detail::setInt(label->viewState()->node, NODE_TEXT_VERTICAL_ALIGN, ARKUI_TEXT_VERTICAL_ALIGNMENT_CENTER);
}

std::shared_ptr<renderer::HybridView> makeBox(double color, double radius = 0.0) {
  auto view = std::make_shared<renderer::HybridView>(ARKUI_NODE_STACK);
  view->setBackgroundColor(color);
  if (radius > 0) view->setCornerRadius(radius);
  return view;
}

std::shared_ptr<renderer::HybridLabel> makeLabel(const std::string& text, double fontSize, double color,
                                                 renderer::FontWeight weight = renderer::FontWeight::REGULAR,
                                                 renderer::TextAlignment align = renderer::TextAlignment::START) {
  auto label = std::make_shared<renderer::HybridLabel>();
  label->setText(text);
  label->setFontSize(fontSize);
  label->setColor(color);
  label->setFontWeight(weight);
  label->setTextAlign(align);
  return label;
}

std::shared_ptr<renderer::HybridLabel> makeButton(const std::string& text, double fontSize, double textColor,
                                                  double backgroundColor, double radius) {
  auto label = makeLabel(text, fontSize, textColor, renderer::FontWeight::MEDIUM, renderer::TextAlignment::CENTER);
  label->setBackgroundColor(backgroundColor);
  label->setCornerRadius(radius);
  label->setNumberOfLines(1);
  setVerticalCenter(label);
  return label;
}

void addNode(const std::shared_ptr<renderer::HybridView>& parent, const std::shared_ptr<renderer::HybridView>& child) {
  if (!parent || !child || !parent->viewState() || !child->viewState()) return;
  ArkUI_NodeHandle parentNode = parent->viewState()->node;
  ArkUI_NodeHandle childNode = child->viewState()->node;
  ArkUI_NativeNodeAPI_1* nodeApi = runtime::nodeApi();
  if (nodeApi == nullptr || parentNode == nullptr || childNode == nullptr) return;
  if (nodeApi->getParent(childNode) == parentNode) return;
  nodeApi->addChild(parentNode, childNode);
}

double measureLabelWidth(const std::shared_ptr<renderer::HybridLabel>& label) {
  if (!label) return 0;
  const auto size = label->measureLabel(0.0f, NLMeasureUndefined, 0.0f, NLMeasureUndefined);
  return std::max(0.0, size.width);
}

double measureLabelHeight(const std::shared_ptr<renderer::HybridLabel>& label, double width) {
  if (!label) return 0;
  const auto size = label->measureLabel(static_cast<float>(width), NLMeasureAtMost, 0.0f, NLMeasureUndefined);
  return std::max(0.0, size.height);
}

std::vector<size_t> utf8Starts(const std::string& text) {
  std::vector<size_t> starts;
  size_t index = 0;
  while (index < text.size()) {
    starts.push_back(index);
    ++index;
    while (index < text.size() && (static_cast<unsigned char>(text[index]) & 0xC0) == 0x80) ++index;
  }
  starts.push_back(text.size());
  return starts;
}

// Truncates a stack frame location in the middle while keeping its tail (file name
// and :line:column). ArkUI only exposes tail ellipsis, and the location suffix is the
// useful part of a frame row, so the text is fitted before it is set on the label.
std::string fitStackLocation(const std::shared_ptr<renderer::HybridLabel>& label, const std::string& text,
                             double maxWidth) {
  const std::string ellipsis = "\u2026";
  label->setText(text);
  if (measureLabelWidth(label) <= maxWidth) return text;
  const size_t slash = text.rfind('/');
  if (slash != std::string::npos && slash + 1 < text.size()) {
    const std::string candidate = ellipsis + text.substr(slash);
    label->setText(candidate);
    if (measureLabelWidth(label) <= maxWidth) return candidate;
  }
  const std::vector<size_t> starts = utf8Starts(text);
  size_t low = 0;
  size_t high = starts.size() - 1;
  while (low < high) {
    const size_t mid = low + (high - low) / 2;
    label->setText(ellipsis + text.substr(starts[mid]));
    if (measureLabelWidth(label) <= maxWidth) {
      high = mid;
    } else {
      low = mid + 1;
    }
  }
  const std::string candidate = ellipsis + text.substr(starts[low]);
  label->setText(candidate);
  return candidate;
}

// Truncates a frame name in the middle, keeping both the start and the end.
std::string fitStackName(const std::shared_ptr<renderer::HybridLabel>& label, const std::string& text,
                         double maxWidth) {
  const std::string ellipsis = "\u2026";
  label->setText(text);
  if (measureLabelWidth(label) <= maxWidth) return text;
  const std::vector<size_t> starts = utf8Starts(text);
  const size_t count = starts.size() - 1;
  size_t low = 0;
  size_t high = count;
  std::string best = ellipsis;
  while (low <= high) {
    const size_t kept = low + (high - low) / 2;
    const size_t headCount = kept / 2;
    const size_t tailCount = kept - headCount;
    const std::string candidate =
        text.substr(0, starts[headCount]) + ellipsis + text.substr(starts[count - tailCount]);
    label->setText(candidate);
    if (measureLabelWidth(label) <= maxWidth) {
      best = candidate;
      low = kept + 1;
    } else if (kept == 0) {
      break;
    } else {
      high = kept - 1;
    }
  }
  label->setText(best);
  return best;
}

// Maps the dev client's SF Symbol names to plain Unicode glyphs. HarmonyOS has no
// SF Symbol or Material icon renderer in this runtime, so the toast draws a text glyph.
std::string toastGlyphForSymbol(const std::string& symbol) {
  if (symbol == "wifi") return "\u25C9";       // filled circle
  if (symbol == "wifi.slash") return "\u2298"; // circle with slash
  return {};
}

std::string formatBundleSize(uint64_t bytes) {
  char buffer[32];
  if (bytes >= 1024ULL * 1024ULL) {
    std::snprintf(buffer, sizeof(buffer), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  } else if (bytes >= 1024ULL) {
    std::snprintf(buffer, sizeof(buffer), "%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%llu B", static_cast<unsigned long long>(bytes));
  }
  return buffer;
}

std::string formatBundleTime(int64_t savedAtMs) {
  const time_t seconds = static_cast<time_t>(savedAtMs / 1000);
  struct tm local {};
  if (localtime_r(&seconds, &local) == nullptr) return {};
  char buffer[32] = {};
  if (std::strftime(buffer, sizeof(buffer), "%m-%d %H:%M", &local) == 0) return {};
  return buffer;
}

std::string escapeJsonString(const std::string& value) {
  std::string escaped;
  escaped.reserve(value.size() + 8);
  for (const unsigned char character : value) {
    switch (character) {
      case '"': escaped += "\\\""; break;
      case '\\': escaped += "\\\\"; break;
      case '\b': escaped += "\\b"; break;
      case '\f': escaped += "\\f"; break;
      case '\n': escaped += "\\n"; break;
      case '\r': escaped += "\\r"; break;
      case '\t': escaped += "\\t"; break;
      default:
        if (character < 0x20) {
          char buffer[8];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", character);
          escaped += buffer;
        } else {
          escaped.push_back(static_cast<char>(character));
        }
        break;
    }
  }
  return escaped;
}

bool ensureUi() {
  DevUi& u = ui();
  if (u.created) return true;
  if (runtime::rootContent() == nullptr || runtime::nodeApi() == nullptr) return false;

  u.root = std::make_shared<renderer::HybridView>(ARKUI_NODE_STACK);
  ArkUI_NodeHandle rootNode = u.root->viewState() ? u.root->viewState()->node : nullptr;
  if (rootNode == nullptr) {
    u.root.reset();
    return false;
  }
  renderer::detail::setInt(rootNode, NODE_HIT_TEST_BEHAVIOR, ARKUI_HIT_TEST_MODE_TRANSPARENT);
  u.root->setHidden(true);
  if (OH_ArkUI_NodeContent_AddNode(runtime::rootContent(), rootNode) != 0) {
    u.root.reset();
    return false;
  }
  u.root->viewState()->attachedToContent = true;

  // Launcher
  u.launcher = makeBox(kPanel);
  u.launcher->setOnClick([] {});
  addNode(u.root, u.launcher);

  u.launcherTitle = makeLabel("Dev Servers", 17, kText, renderer::FontWeight::SEMIBOLD, renderer::TextAlignment::CENTER);
  u.launcherTitle->setNumberOfLines(1);
  addNode(u.launcher, u.launcherTitle);

  u.launcherScroll = std::make_shared<renderer::HybridScrollView>();
  u.launcherScroll->setShowsVerticalScrollIndicator(true);
  u.launcherScroll->setShowsHorizontalScrollIndicator(false);
  u.launcherScroll->setContentInsetAdjustmentBehavior(renderer::ContentInsetAdjustmentBehavior::NEVER);
  addNode(u.launcher, u.launcherScroll);

  u.launcherContent = std::make_shared<renderer::HybridScrollViewContent>();
  addNode(u.launcherScroll, u.launcherContent);

  u.launcherClose = makeButton("\u00D7", 22, kText, kButton, 22);
  u.launcherClose->setOnClick([] { closeLauncher(); });
  addNode(u.launcher, u.launcherClose);

  u.launcherHint =
      makeLabel("Use the USB server, a recent saved bundle, or the last server. Network discovery is unavailable on "
                "HarmonyOS.",
                12, kSecondary, renderer::FontWeight::REGULAR, renderer::TextAlignment::CENTER);
  u.launcherHint->setNumberOfLines(3);
  addNode(u.launcher, u.launcherHint);

  // Loading cover
  u.loadingCover = makeBox(kDim);
  u.loadingCover->setOnClick([] {});
  addNode(u.root, u.loadingCover);

  u.loadingCard = makeLabel("Reloading...", 15, kText, renderer::FontWeight::SEMIBOLD, renderer::TextAlignment::CENTER);
  u.loadingCard->setBackgroundColor(kCard);
  u.loadingCard->setCornerRadius(16);
  u.loadingCard->setNumberOfLines(1);
  setVerticalCenter(u.loadingCard);
  addNode(u.loadingCover, u.loadingCard);

  // Toast pill: icon glyph + message inside a pink rounded stack.
  u.toast = makeBox(kToastBackground, 18);
  u.toast->setOnClick([] { toastPressAction(); });
  renderer::detail::setInt(u.toast->viewState()->node, NODE_HIT_TEST_BEHAVIOR,
                           ARKUI_HIT_TEST_MODE_BLOCK_HIERARCHY);
  addNode(u.root, u.toast);

  u.toastIcon = makeLabel("", 15, kWhite, renderer::FontWeight::SEMIBOLD, renderer::TextAlignment::CENTER);
  u.toastIcon->setNumberOfLines(1);
  setVerticalCenter(u.toastIcon);
  u.toastIcon->setOnClick([] { toastPressAction(); });
  addNode(u.toast, u.toastIcon);

  u.toastText = makeLabel("", 14, kWhite, renderer::FontWeight::SEMIBOLD, renderer::TextAlignment::CENTER);
  u.toastText->setNumberOfLines(1);
  setVerticalCenter(u.toastText);
  u.toastText->setOnClick([] { toastPressAction(); });
  addNode(u.toast, u.toastText);

  // Dev menu
  u.menuBackdrop = makeBox(kDim);
  u.menuBackdrop->setOnClick([] { devHideMenu(); });
  addNode(u.root, u.menuBackdrop);

  u.menuSheet = makeBox(kCard, 20);
  u.menuSheet->setOnClick([] {});
  addNode(u.root, u.menuSheet);

  u.menuTitle = makeLabel("Development build", 17, kText, renderer::FontWeight::SEMIBOLD);
  u.menuTitle->setNumberOfLines(1);
  addNode(u.menuSheet, u.menuTitle);

  u.menuServer = makeLabel("", 13, kSecondary);
  u.menuServer->setNumberOfLines(1);
  addNode(u.menuSheet, u.menuServer);

  u.menuConnection = makeLabel("Bundler disconnected", 13, kSecondary);
  u.menuConnection->setNumberOfLines(1);
  addNode(u.menuSheet, u.menuConnection);

  u.menuReload = makeButton("Reload", 16, kText, kButton, 14);
  u.menuReload->setOnClick([] { menuReloadAction(); });
  addNode(u.menuSheet, u.menuReload);

  u.menuHome = makeButton("Go home", 16, kText, kButton, 14);
  u.menuHome->setOnClick([] { menuGoHomeAction(); });
  addNode(u.menuSheet, u.menuHome);

  u.menuCopy = makeButton("Copy server URL", 16, kText, kButton, 14);
  u.menuCopy->setOnClick([] { menuCopyAction(); });
  addNode(u.menuSheet, u.menuCopy);

  // Error sheet
  u.errorBackdrop = makeBox(kDim);
  u.errorBackdrop->setOnClick([] {});
  addNode(u.root, u.errorBackdrop);

  u.errorSheet = makeBox(kCard, 24);
  u.errorSheet->setOnClick([] {});
  addNode(u.root, u.errorSheet);

  u.errorTitle = makeLabel("", 17, kText, renderer::FontWeight::SEMIBOLD);
  u.errorTitle->setNumberOfLines(1);
  addNode(u.errorSheet, u.errorTitle);

  u.errorBadge = makeLabel("", 15, kSecondary, renderer::FontWeight::MEDIUM, renderer::TextAlignment::END);
  u.errorBadge->setNumberOfLines(1);
  setVerticalCenter(u.errorBadge);
  addNode(u.errorSheet, u.errorBadge);

  u.errorScroll = std::make_shared<renderer::HybridScrollView>();
  u.errorScroll->setShowsVerticalScrollIndicator(true);
  u.errorScroll->setShowsHorizontalScrollIndicator(false);
  u.errorScroll->setContentInsetAdjustmentBehavior(renderer::ContentInsetAdjustmentBehavior::NEVER);
  addNode(u.errorSheet, u.errorScroll);

  u.errorContent = std::make_shared<renderer::HybridScrollViewContent>();
  addNode(u.errorScroll, u.errorContent);

  u.errorReload = makeButton("Reload", 15, kWhite, kAccent, 12);
  u.errorReload->setOnClick([] { errorReloadAction(); });
  addNode(u.errorSheet, u.errorReload);

  u.errorCopy = makeButton("Copy error", 15, kText, kButton, 12);
  u.errorCopy->setOnClick([] { errorCopyAction(); });
  addNode(u.errorSheet, u.errorCopy);

  u.errorHide = makeButton("Hide", 15, kText, kButton, 12);
  u.errorHide->setOnClick([] { devHideErrors(); });
  addNode(u.errorSheet, u.errorHide);

  // Error notification pill (floating capsule above the bottom tab bar, non-modal).
  u.errorPill = makeBox(kErrorPillBackground, 18);
  u.errorPill->setBorderWidth(1.0);
  u.errorPill->setBorderColor(kErrorPillBorder);
  u.errorPill->setOnClick([] { openErrorSheetAction(); });
  // The overlay root is transparent so touches outside the floating capsules reach
  // the app; block lower layers only where the capsules themselves are hit.
  renderer::detail::setInt(u.errorPill->viewState()->node, NODE_HIT_TEST_BEHAVIOR,
                           ARKUI_HIT_TEST_MODE_BLOCK_HIERARCHY);
  addNode(u.root, u.errorPill);

  u.errorPillDot = makeLabel("\u25CF", 10, kAccent, renderer::FontWeight::REGULAR, renderer::TextAlignment::CENTER);
  u.errorPillDot->setNumberOfLines(1);
  setVerticalCenter(u.errorPillDot);
  u.errorPillDot->setOnClick([] { openErrorSheetAction(); });
  addNode(u.errorPill, u.errorPillDot);

  u.errorPillErrors = makeLabel("", 14, kText, renderer::FontWeight::MEDIUM);
  u.errorPillErrors->setNumberOfLines(1);
  setVerticalCenter(u.errorPillErrors);
  u.errorPillErrors->setOnClick([] { openErrorSheetAction(); });
  addNode(u.errorPill, u.errorPillErrors);

  u.warningPillDot = makeLabel("\u25CF", 10, kAmber, renderer::FontWeight::REGULAR, renderer::TextAlignment::CENTER);
  u.warningPillDot->setNumberOfLines(1);
  setVerticalCenter(u.warningPillDot);
  u.warningPillDot->setOnClick([] { openErrorSheetAction(); });
  addNode(u.errorPill, u.warningPillDot);

  u.warningPillWarnings = makeLabel("", 14, kText, renderer::FontWeight::MEDIUM);
  u.warningPillWarnings->setNumberOfLines(1);
  setVerticalCenter(u.warningPillWarnings);
  u.warningPillWarnings->setOnClick([] { openErrorSheetAction(); });
  addNode(u.errorPill, u.warningPillWarnings);

  u.created = true;
  return true;
}

struct Snapshot {
  bool launcherVisible = false;
  bool hasLauncherClose = false;
  std::optional<std::string> lastServerURL;
  std::vector<SavedBundleEntry> savedBundles;
  uint64_t launcherRevision = 0;

  bool loadingVisible = false;
  bool loadingRefresh = false;

  bool toastVisible = false;
  bool toastHiding = false;
  uint64_t toastGeneration = 0;
  std::string toastMessage;
  std::string toastSymbol;

  bool menuVisible = false;
  bool connected = false;
  std::string menuServer;
  std::string copyServerFeedback;

  bool errorVisible = false;
  bool buildError = false;
  bool errorSymbolicated = false;
  uint64_t errorId = 0;
  std::string errorTitle;
  std::string errorMessage;
  int errorCount = 1;
  std::vector<DevStackFrame> errorFrames;
  std::optional<DevSource> errorSource;
  bool frameworkExpanded = false;
  uint64_t errorRevision = 0;
  std::string copyErrorFeedback;

  bool pillVisible = false;
  int pillErrors = 0;
  int pillWarnings = 0;
};

void fillErrorSnapshot(Snapshot& snapshot, const Report& report, const State& s) {
  snapshot.errorId = report.id;
  snapshot.errorTitle = report.title;
  snapshot.errorCount = std::max(1, report.count);
  snapshot.errorSymbolicated = report.symbolication.has_value();
  if (report.symbolication.has_value()) {
    snapshot.errorMessage = reportSummary(report.symbolication->message);
    snapshot.errorFrames = report.symbolication->frames;
    snapshot.errorSource = report.symbolication->source;
  } else {
    snapshot.errorMessage = report.message;
    snapshot.errorFrames.clear();
    snapshot.errorSource.reset();
  }
  snapshot.frameworkExpanded = s.frameworkExpanded && s.expandedReportId == report.id;
}

Snapshot takeSnapshot() {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  Snapshot snapshot;
  snapshot.launcherVisible = s.launcherVisible;
  snapshot.hasLauncherClose = s.launcherClose.has_value() && s.launcherClose->isValid();
  if (s.lastServerURL.has_value() && *s.lastServerURL != kUsbServerURL) snapshot.lastServerURL = s.lastServerURL;
  if (s.launcherVisible) {
    snapshot.savedBundles = s.savedBundles;
    snapshot.launcherRevision = s.launcherRevision;
  }
  snapshot.loadingVisible = s.loadingVisible;
  snapshot.loadingRefresh = s.loadingRefresh;
  snapshot.toastVisible = s.toastVisible;
  snapshot.toastHiding = s.toastHiding;
  snapshot.toastGeneration = s.toastGeneration;
  snapshot.toastMessage = s.toastMessage;
  snapshot.toastSymbol = s.toastSymbol;
  snapshot.menuVisible = s.menuVisible;
  snapshot.connected = s.connected;
  snapshot.menuServer = s.serverURL.value_or("");
  snapshot.copyServerFeedback = s.copyServerFeedback;
  snapshot.errorVisible = s.errorVisible;
  snapshot.errorRevision = s.errorRevision;
  snapshot.copyErrorFeedback = s.copyErrorFeedback;
  if (s.buildErrorActive) {
    snapshot.buildError = true;
    fillErrorSnapshot(snapshot, s.buildError, s);
  } else if (s.selectedReport >= 0 && static_cast<size_t>(s.selectedReport) < s.reports.size()) {
    fillErrorSnapshot(snapshot, s.reports[static_cast<size_t>(s.selectedReport)], s);
  }
  int errors = 0;
  int warnings = 0;
  for (const Report& report : s.reports) {
    if (report.isWarning()) ++warnings;
    else ++errors;
  }
  snapshot.pillErrors = errors;
  snapshot.pillWarnings = warnings;
  snapshot.pillVisible = !s.launcherVisible && !s.menuVisible && !s.errorVisible && !s.buildErrorActive &&
                        errors + warnings > 0;
  return snapshot;
}

void buildLauncherContent(DevUi& u, const Snapshot& snapshot, double contentWidth) {
  u.clearLauncherNodes();
  if (!u.launcherContent) return;
  const double pad = 12.0;
  const double innerWidth = std::max(120.0, contentWidth - pad * 2.0);
  auto& nodes = u.launcherNodes;
  double y = 4.0;

  auto attach = [&](const std::shared_ptr<renderer::HybridView>& node) {
    addNode(u.launcherContent, node);
    nodes.push_back(node);
  };
  auto addRow = [&](const std::string& title, const std::string& subtitle, const std::function<void()>& onPress,
                    double height) {
    auto row = makeBox(kCard, 14);
    attach(row);
    row->setFrame(renderer::Frame{pad, y, innerWidth, height});
    auto titleLabel = makeLabel(title, 14, kText, renderer::FontWeight::MEDIUM);
    titleLabel->setNumberOfLines(1);
    attach(titleLabel);
    titleLabel->setFrame(renderer::Frame{pad + 14, y + (subtitle.empty() ? (height - 20.0) / 2.0 : 9.0),
                                         innerWidth - 28.0, 20.0});
    if (onPress) {
      row->setOnClick(onPress);
      titleLabel->setOnClick(onPress);
    }
    if (!subtitle.empty()) {
      auto subtitleLabel = makeLabel(subtitle, 11, kSecondary);
      subtitleLabel->setNumberOfLines(1);
      attach(subtitleLabel);
      subtitleLabel->setFrame(renderer::Frame{pad + 14, y + 31.0, innerWidth - 28.0, 16.0});
      if (onPress) subtitleLabel->setOnClick(onPress);
    }
    y += height + 10.0;
  };

  addRow("This computer", kUsbServerURL, [] { selectServer(std::string(kUsbServerURL), false); }, 60.0);
  if (snapshot.lastServerURL.has_value()) {
    addRow("Last server", *snapshot.lastServerURL, [] { selectLastServer(); }, 60.0);
  }
  if (!snapshot.savedBundles.empty()) {
    auto recentTitle = makeLabel("Recent", 13, kSecondary, renderer::FontWeight::SEMIBOLD);
    recentTitle->setNumberOfLines(1);
    attach(recentTitle);
    recentTitle->setFrame(renderer::Frame{pad + 4, y, innerWidth - 8, 20.0});
    y += 26.0;
    size_t shown = 0;
    for (const SavedBundleEntry& entry : snapshot.savedBundles) {
      if (shown >= 12) break;
      ++shown;
      const std::string url = entry.serverURL;
      const std::string meta = formatBundleSize(entry.size) + " \u00B7 " + formatBundleTime(entry.savedAt);
      addRow(url, meta, [url] { selectServer(url, true); }, 60.0);
    }
  }
  u.launcherContentHeight = y + 8.0;
}

void buildErrorContent(DevUi& u, const Snapshot& snapshot, double contentWidth) {
  u.clearErrorNodes();
  if (!u.errorContent) return;
  const double pad = 12.0;
  const double innerWidth = std::max(120.0, contentWidth - pad * 2.0);
  auto& nodes = u.errorNodes;
  double y = 4.0;

  auto attach = [&](const std::shared_ptr<renderer::HybridView>& node) {
    addNode(u.errorContent, node);
    nodes.push_back(node);
  };

  if (!snapshot.errorMessage.empty()) {
    auto message = makeLabel(snapshot.errorMessage, 14, kText);
    message->setNumberOfLines(0);
    message->setLineHeight(20);
    const double height = std::max(20.0, std::ceil(measureLabelHeight(message, innerWidth)));
    attach(message);
    message->setFrame(renderer::Frame{pad, y, innerWidth, height});
    y += height + 14.0;
  }

  if (snapshot.errorSource.has_value()) {
    const DevSource& source = *snapshot.errorSource;
    std::vector<std::string> lines;
    {
      const std::string& code = source.code;
      size_t start = 0;
      while (start <= code.size()) {
        const size_t newline = code.find('\n', start);
        const size_t end = newline == std::string::npos ? code.size() : newline;
        lines.push_back(code.substr(start, end - start));
        if (newline == std::string::npos) break;
        start = newline + 1;
      }
      while (lines.size() > 1 && lines.back().empty()) lines.pop_back();
    }
    const double minRowHeight = 24.0;
    const double headerHeight = 40.0;
    const auto slash = source.fileName.rfind('/');
    const std::string fileName = slash == std::string::npos ? source.fileName : source.fileName.substr(slash + 1);
    const std::string lineText =
        "Line " + std::to_string(source.line) + (source.editorLocation.has_value() ? "  \u2197" : "");

    const int lastNumber = source.firstLine + static_cast<int>(lines.size()) - 1;
    const int digits = static_cast<int>(std::to_string(std::max(1, lastNumber)).size());
    const double gutterWidth = std::max(26.0, 8.0 * static_cast<double>(digits) + 12.0);
    const double codeX = pad + 12.0 + gutterWidth + 8.0;
    const double codeWidth = std::max(40.0, innerWidth - 12.0 - gutterWidth - 8.0 - 10.0);

    auto card = makeBox(kCodeBackground, 12);
    attach(card);

    // Long source lines wrap to multiple lines instead of being clipped at the
    // right edge. Measure each wrapped line first so the card height, highlight
    // and gutter rows match the label heights.
    std::vector<double> lineHeights;
    lineHeights.reserve(lines.size());
    {
      auto probe = makeLabel("", 12.5, kText);
      probe->setNumberOfLines(0);
      probe->setLineHeight(17);
      if (probe->viewState() && probe->viewState()->node) {
        renderer::detail::setInt(probe->viewState()->node, NODE_TEXT_WORD_BREAK, ARKUI_WORD_BREAK_BREAK_ALL);
      }
      attach(probe);
      for (const std::string& line : lines) {
        probe->setText(line);
        lineHeights.push_back(std::max(minRowHeight, std::ceil(measureLabelHeight(probe, codeWidth))));
      }
      if (runtime::nodeApi() != nullptr && u.errorContent->viewState() && u.errorContent->viewState()->node &&
          probe->viewState() && probe->viewState()->node) {
        runtime::nodeApi()->removeChild(u.errorContent->viewState()->node, probe->viewState()->node);
      }
      nodes.pop_back();
      probe.reset();
    }
    double codeHeight = 8.0;
    for (double height : lineHeights) codeHeight += height;
    const double cardHeight = headerHeight + codeHeight;
    card->setFrame(renderer::Frame{pad, y, innerWidth, cardHeight});

    auto fileLabel = makeLabel(fileName, 13, source.editorLocation.has_value() ? kAccent : kText,
                               renderer::FontWeight::MEDIUM);
    fileLabel->setNumberOfLines(1);
    attach(fileLabel);
    fileLabel->setFrame(renderer::Frame{pad + 12, y + 10, innerWidth - 112, 20});

    auto lineLabel = makeLabel(lineText, 12, source.editorLocation.has_value() ? kAccent : kSecondary,
                               renderer::FontWeight::REGULAR, renderer::TextAlignment::END);
    lineLabel->setNumberOfLines(1);
    attach(lineLabel);
    lineLabel->setFrame(renderer::Frame{pad + innerWidth - 104, y + 10, 92, 20});
    if (source.editorLocation.has_value()) {
      const std::string location = *source.editorLocation;
      fileLabel->setOnClick([location] { openInEditorAction(location); });
      lineLabel->setOnClick([location] { openInEditorAction(location); });
    }

    double lineY = y + headerHeight;
    for (size_t index = 0; index < lines.size(); ++index) {
      const int number = source.firstLine + static_cast<int>(index);
      const bool selected = number == source.line;
      const double rowHeight = lineHeights[index];
      if (selected) {
        auto highlight = makeBox(kCodeSelected, 6);
        attach(highlight);
        highlight->setFrame(renderer::Frame{pad + 4, lineY, innerWidth - 8, rowHeight});
      }
      auto gutter = makeLabel(std::to_string(number), 12, kSecondary, renderer::FontWeight::REGULAR,
                              renderer::TextAlignment::END);
      gutter->setNumberOfLines(1);
      setVerticalCenter(gutter);
      attach(gutter);
      gutter->setFrame(renderer::Frame{pad + 8, lineY, gutterWidth, rowHeight});

      auto codeLabel = makeLabel(lines[index], 12.5, kText);
      codeLabel->setNumberOfLines(0);
      codeLabel->setLineHeight(17);
      if (codeLabel->viewState() && codeLabel->viewState()->node) {
        renderer::detail::setInt(codeLabel->viewState()->node, NODE_TEXT_WORD_BREAK, ARKUI_WORD_BREAK_BREAK_ALL);
      }
      attach(codeLabel);
      codeLabel->setFrame(renderer::Frame{codeX, lineY, codeWidth, rowHeight});
      lineY += rowHeight;
    }
    y += cardHeight + 16.0;
  }

  if (snapshot.errorSymbolicated || !snapshot.errorFrames.empty()) {
    auto stackTitle = makeLabel("Call Stack", 15, kText, renderer::FontWeight::SEMIBOLD);
    stackTitle->setNumberOfLines(1);
    attach(stackTitle);
    stackTitle->setFrame(renderer::Frame{pad, y, innerWidth, 22});
    y += 30.0;

    auto addFrameRow = [&](const DevStackFrame& frame, bool framework) {
      const double rowHeight = 48.0;
      const double textWidth = std::max(40.0, innerWidth - 24.0);
      const double fitWidth = std::max(20.0, textWidth - 2.0);
      auto row = makeBox(kField, 10);
      attach(row);
      row->setFrame(renderer::Frame{pad, y, innerWidth, rowHeight});
      const std::string rawName = frame.name.empty() ? std::string("(anonymous)") : frame.name;
      auto name = makeLabel(rawName, 13, framework ? kSecondary : kText, renderer::FontWeight::MEDIUM);
      name->setNumberOfLines(1);
      name->setEllipsizeMode(renderer::EllipsizeMode::CLIP);
      attach(name);
      fitStackName(name, rawName, fitWidth);
      name->setFrame(renderer::Frame{pad + 12, y + 6, textWidth, 18});
      const std::string rawLocation =
          frame.file + ":" + std::to_string(frame.line) + ":" + std::to_string(frame.column);
      auto location = makeLabel(rawLocation, 11, kSecondary);
      location->setNumberOfLines(1);
      location->setEllipsizeMode(renderer::EllipsizeMode::CLIP);
      attach(location);
      fitStackLocation(location, rawLocation, fitWidth);
      location->setFrame(renderer::Frame{pad + 12, y + 25, textWidth, 15});
      if (frame.editorLocation.has_value()) {
        const std::string editorLocation = *frame.editorLocation;
        const std::function<void()> open = [editorLocation] { openInEditorAction(editorLocation); };
        row->setOnClick(open);
        name->setOnClick(open);
        location->setOnClick(open);
      }
      y += rowHeight + 8.0;
    };

    if (snapshot.errorFrames.empty()) {
      auto empty = makeLabel("No call stack available.", 13, kSecondary);
      empty->setNumberOfLines(1);
      attach(empty);
      empty->setFrame(renderer::Frame{pad, y, innerWidth, 22});
      y += 30.0;
    } else {
      std::vector<const DevStackFrame*> userFrames;
      std::vector<const DevStackFrame*> frameworkFrames;
      for (const DevStackFrame& frame : snapshot.errorFrames) {
        if (frame.internal) frameworkFrames.push_back(&frame);
        else userFrames.push_back(&frame);
      }
      for (const DevStackFrame* frame : userFrames) addFrameRow(*frame, false);
      if (!frameworkFrames.empty()) {
        auto toggle = makeLabel(
            std::string(snapshot.frameworkExpanded ? "\u25BE  " : "\u25B8  ") + "Framework frames (" +
                std::to_string(frameworkFrames.size()) + ")",
            12, kSecondary, renderer::FontWeight::MEDIUM);
        toggle->setNumberOfLines(1);
        attach(toggle);
        toggle->setFrame(renderer::Frame{pad, y, innerWidth, 26});
        toggle->setOnClick([] { toggleFrameworkAction(); });
        y += 30.0;
        if (snapshot.frameworkExpanded) {
          for (const DevStackFrame* frame : frameworkFrames) addFrameRow(*frame, true);
        }
      }
    }
  }

  // Reserve the fixed footer's height at the end of the scroll content so the last
  // frame row can scroll clear above the Reload / Copy error / Hide buttons.
  u.errorContentHeight = y + kErrorSheetFooterHeight;
}

void syncUi() {
  if (!runtime::isMainThread()) {
    runtime::postToMainThread([] { syncUi(); });
    return;
  }
  const Snapshot snapshot = takeSnapshot();
  const bool anyVisible = snapshot.launcherVisible || snapshot.loadingVisible || snapshot.toastVisible ||
                          snapshot.menuVisible || snapshot.errorVisible || snapshot.pillVisible;
  DevUi& u = ui();
  if (!anyVisible) {
    if (u.created && u.root) u.root->setHidden(true);
    return;
  }
  if (!ensureUi()) return;

  const runtime::ViewportSize viewport = runtime::viewportSize();
  const double width = viewport.width > 0 ? viewport.width : 390.0;
  const double height = viewport.height > 0 ? viewport.height : 844.0;
  const double top = runtime::safeAreaTop();
  const double bottom = runtime::safeAreaBottom();

  u.root->setHidden(false);
  u.root->setFrame(renderer::Frame{0, 0, width, height});
  // Full-screen overlays must block touches from reaching the app window below; the
  // toast and the error pill alone are non-modal and let touches through outside them.
  const bool blockingOverlay = snapshot.launcherVisible || snapshot.loadingVisible || snapshot.menuVisible ||
                               snapshot.errorVisible;
  renderer::detail::setInt(u.root->viewState()->node, NODE_HIT_TEST_BEHAVIOR,
                           blockingOverlay ? ARKUI_HIT_TEST_MODE_DEFAULT : ARKUI_HIT_TEST_MODE_TRANSPARENT);

  // Loading
  u.loadingCover->setHidden(!snapshot.loadingVisible);
  if (snapshot.loadingVisible) {
    u.loadingCover->setFrame(renderer::Frame{0, 0, width, height});
    const double cardWidth = std::min(220.0, std::max(120.0, width - 80.0));
    const double cardHeight = 88.0;
    u.loadingCard->setText(std::string(snapshot.loadingRefresh ? "Updating..." : "Reloading..."));
    u.loadingCard->setFrame(renderer::Frame{(width - cardWidth) / 2.0, (height - cardHeight) / 2.0, cardWidth, cardHeight});
  }

  // Toast
  u.toast->setHidden(!snapshot.toastVisible);
  if (snapshot.toastVisible) {
    const std::string glyph = toastGlyphForSymbol(snapshot.toastSymbol);
    const bool hasIcon = !glyph.empty();
    const double pillHeight = 36.0;
    const double iconArea = hasIcon ? 16.0 + 6.0 : 0.0;
    const double leftPadding = hasIcon ? 14.0 : 16.0;
    const double rightPadding = 16.0;
    u.toastText->setText(snapshot.toastMessage);
    const double textWidth = measureLabelWidth(u.toastText);
    const double pillWidth =
        std::clamp(leftPadding + iconArea + textWidth + rightPadding, 96.0, std::max(96.0, width - 32.0));
    const double pillX = (width - pillWidth) / 2.0;
    const double pillY = top + 8.0;
    u.toast->setFrame(renderer::Frame{pillX, pillY, pillWidth, pillHeight});
    u.toastIcon->setHidden(!hasIcon);
    if (hasIcon) {
      u.toastIcon->setText(glyph);
      u.toastIcon->setFrame(renderer::Frame{leftPadding, 0.0, 16.0, pillHeight});
    }
    const double textX = leftPadding + iconArea;
    u.toastText->setFrame(renderer::Frame{textX, 0.0, std::max(20.0, pillWidth - textX - rightPadding), pillHeight});

    if (u.toastAnimatedGeneration != snapshot.toastGeneration) {
      u.toastAnimatedGeneration = snapshot.toastGeneration;
      const double offscreen = top + 8.0 + pillHeight;
      if (u.toastAnimator) {
        u.toastAnimator->stopAnimation(true);
        u.toastAnimator.reset();
      }
      if (snapshot.toastHiding) {
        u.toast->setTranslation(0, 0, 0);
        const std::weak_ptr<renderer::HybridView> weakToast = u.toast;
        auto animator = u.toast->animate(
            0.25, renderer::AnimationCurve::EASEIN,
            Callback<void()>::make(std::function<void()>([weakToast, offscreen]() {
              if (auto view = weakToast.lock()) view->setTranslation(0, -offscreen, 0);
            })));
        if (animator) {
          u.toastAnimator = animator;
          animator->startAnimation(std::nullopt);
        }
        const uint64_t generation = snapshot.toastGeneration;
        runtime::scheduleTimer(kToastExitDurationMs + 20.0, 0.0, [generation]() {
          State& s = state();
          {
            std::lock_guard<std::mutex> lock(s.mutex);
            if (s.toastGeneration != generation || !s.toastHiding) return;
            s.toastVisible = false;
            s.toastHiding = false;
            s.toastMessage.clear();
            s.toastSymbol.clear();
          }
          syncUi();
        });
      } else {
        u.toast->setTranslation(0, -offscreen, 0);
        const std::weak_ptr<renderer::HybridView> weakToast = u.toast;
        auto animator = u.toast->animateSpring(
            0.5, 0.75, Callback<void()>::make(std::function<void()>([weakToast]() {
              if (auto view = weakToast.lock()) view->setTranslation(0, 0, 0);
            })));
        if (animator) {
          u.toastAnimator = animator;
          animator->startAnimation(std::nullopt);
        }
      }
    }
  } else if (u.toastAnimatedGeneration != snapshot.toastGeneration) {
    u.toastAnimatedGeneration = snapshot.toastGeneration;
  }

  // Launcher
  u.launcher->setHidden(!snapshot.launcherVisible);
  if (snapshot.launcherVisible) {
    u.launcher->setFrame(renderer::Frame{0, 0, width, height});
    u.launcherTitle->setFrame(renderer::Frame{20.0, top + 12.0, width - 40.0, 28.0});
    const bool showClose = snapshot.hasLauncherClose;
    u.launcherClose->setHidden(!showClose);
    if (showClose) {
      u.launcherClose->setFrame(renderer::Frame{width - 54.0, top + 4.0, 44.0, 44.0});
    }
    const double scrollX = 12.0;
    const double scrollY = top + 52.0;
    const double scrollWidth = std::max(200.0, width - 24.0);
    const double hintHeight = 56.0;
    const double scrollHeight = std::max(80.0, height - bottom - 12.0 - hintHeight - scrollY);
    u.launcherScroll->setFrame(renderer::Frame{scrollX, scrollY, scrollWidth, scrollHeight});
    const std::pair<uint64_t, double> key{snapshot.launcherRevision, scrollWidth};
    if (!u.launcherBuildKey.has_value() || *u.launcherBuildKey != key) {
      buildLauncherContent(u, snapshot, scrollWidth);
      u.launcherBuildKey = key;
    }
    u.launcherContent->setFrame(
        renderer::Frame{0.0, 0.0, scrollWidth, std::max(u.launcherContentHeight, scrollHeight)});
    u.launcherHint->setFrame(renderer::Frame{24.0, height - bottom - 12.0 - hintHeight, std::max(120.0, width - 48.0),
                                             hintHeight});
  }

  // Menu
  u.menuBackdrop->setHidden(!snapshot.menuVisible);
  u.menuSheet->setHidden(!snapshot.menuVisible);
  if (snapshot.menuVisible) {
    u.menuBackdrop->setFrame(renderer::Frame{0, 0, width, height});
    const double sheetWidth = std::max(200.0, width - 24.0);
    const double sheetHeight = 324.0 + bottom;
    const double sheetTop = std::max(0.0, height - sheetHeight);
    u.menuSheet->setFrame(renderer::Frame{12.0, sheetTop, sheetWidth, sheetHeight});
    u.menuTitle->setFrame(renderer::Frame{20.0, 18.0, sheetWidth - 40.0, 24.0});
    u.menuServer->setText(snapshot.menuServer.empty() ? std::string("No server selected") : snapshot.menuServer);
    u.menuServer->setFrame(renderer::Frame{20.0, 46.0, sheetWidth - 40.0, 20.0});
    u.menuConnection->setText(std::string(snapshot.connected ? "Connected" : "Bundler disconnected"));
    u.menuConnection->setColor(snapshot.connected ? kGreen : kSecondary);
    u.menuConnection->setFrame(renderer::Frame{20.0, 70.0, sheetWidth - 40.0, 20.0});
    const double rowWidth = sheetWidth - 32.0;
    u.menuReload->setFrame(renderer::Frame{16.0, 106.0, rowWidth, 52.0});
    u.menuHome->setFrame(renderer::Frame{16.0, 170.0, rowWidth, 52.0});
    u.menuCopy->setText(snapshot.copyServerFeedback.empty() ? std::string("Copy server URL") : snapshot.copyServerFeedback);
    u.menuCopy->setFrame(renderer::Frame{16.0, 234.0, rowWidth, 52.0});
  }

  // Errors
  u.errorBackdrop->setHidden(!snapshot.errorVisible);
  u.errorSheet->setHidden(!snapshot.errorVisible);
  if (snapshot.errorVisible) {
    u.errorBackdrop->setFrame(renderer::Frame{0, 0, width, height});
    const double sheetWidth = std::max(220.0, width - 24.0);
    const double sheetTop = top + 44.0;
    const double sheetHeight = std::max(160.0, height - sheetTop - bottom - 16.0);
    u.errorSheet->setFrame(renderer::Frame{12.0, sheetTop, sheetWidth, sheetHeight});
    u.errorTitle->setText(snapshot.errorTitle);
    u.errorTitle->setFrame(renderer::Frame{20.0, 18.0, sheetWidth - 104.0, 26.0});
    u.errorBadge->setText(snapshot.errorCount > 1 ? std::string("\u00D7") + std::to_string(snapshot.errorCount) : std::string());
    u.errorBadge->setFrame(renderer::Frame{sheetWidth - 84.0, 18.0, 64.0, 26.0});

    const double footerTop = sheetHeight - kErrorSheetFooterHeight;
    const double scrollX = 6.0;
    const double scrollY = 54.0;
    const double scrollWidth = std::max(160.0, sheetWidth - 12.0);
    const double scrollHeight = std::max(40.0, footerTop - scrollY - kErrorScrollFooterGap);
    u.errorScroll->setFrame(renderer::Frame{scrollX, scrollY, scrollWidth, scrollHeight});
    const std::pair<uint64_t, double> key{snapshot.errorRevision, scrollWidth};
    if (!u.errorBuildKey.has_value() || *u.errorBuildKey != key) {
      buildErrorContent(u, snapshot, scrollWidth);
      u.errorBuildKey = key;
    }
    u.errorContent->setFrame(
        renderer::Frame{0.0, 0.0, scrollWidth, std::max(u.errorContentHeight, scrollHeight)});

    const double innerX = 16.0;
    const double innerWidth = sheetWidth - 32.0;
    const double gap = 8.0;
    const std::string copyLabel =
        snapshot.copyErrorFeedback.empty() ? std::string("Copy error") : snapshot.copyErrorFeedback;
    u.errorCopy->setText(copyLabel);
    if (snapshot.buildError) {
      const double buttonWidth = (innerWidth - gap) / 2.0;
      u.errorReload->setFrame(renderer::Frame{innerX, footerTop, buttonWidth, 44.0});
      u.errorCopy->setFrame(renderer::Frame{innerX + buttonWidth + gap, footerTop, buttonWidth, 44.0});
      u.errorHide->setHidden(true);
    } else {
      const double buttonWidth = (innerWidth - gap * 2.0) / 3.0;
      u.errorReload->setFrame(renderer::Frame{innerX, footerTop, buttonWidth, 44.0});
      u.errorCopy->setFrame(renderer::Frame{innerX + buttonWidth + gap, footerTop, buttonWidth, 44.0});
      u.errorHide->setFrame(renderer::Frame{innerX + (buttonWidth + gap) * 2.0, footerTop, buttonWidth, 44.0});
      u.errorHide->setHidden(false);
    }
  }

  // Error notification pill
  u.errorPill->setHidden(!snapshot.pillVisible);
  if (snapshot.pillVisible) {
    const double pillHeight = 36.0;
    const bool hasErrors = snapshot.pillErrors > 0;
    const bool hasWarnings = snapshot.pillWarnings > 0;
    const std::string errorsText =
        hasErrors ? std::to_string(snapshot.pillErrors) + (snapshot.pillErrors == 1 ? " error" : " errors") : "";
    const std::string warningsText =
        hasWarnings ? std::to_string(snapshot.pillWarnings) + (snapshot.pillWarnings == 1 ? " warning" : " warnings")
                    : "";
    u.errorPillDot->setHidden(!hasErrors);
    u.errorPillErrors->setHidden(!hasErrors);
    u.warningPillDot->setHidden(!hasWarnings);
    u.warningPillWarnings->setHidden(!hasWarnings);
    u.errorPillErrors->setText(errorsText);
    u.warningPillWarnings->setText(warningsText);
    double cursor = 14.0;
    if (hasErrors) {
      u.errorPillDot->setFrame(renderer::Frame{cursor, 0.0, 10.0, pillHeight});
      cursor += 10.0 + 5.0;
      const double labelWidth = std::max(18.0, measureLabelWidth(u.errorPillErrors));
      u.errorPillErrors->setFrame(renderer::Frame{cursor, 0.0, labelWidth, pillHeight});
      cursor += labelWidth;
    }
    if (hasWarnings) {
      if (hasErrors) cursor += 12.0;
      u.warningPillDot->setFrame(renderer::Frame{cursor, 0.0, 10.0, pillHeight});
      cursor += 10.0 + 5.0;
      const double labelWidth = std::max(18.0, measureLabelWidth(u.warningPillWarnings));
      u.warningPillWarnings->setFrame(renderer::Frame{cursor, 0.0, labelWidth, pillHeight});
      cursor += labelWidth;
    }
    const double pillWidth = std::clamp(cursor + 14.0, 72.0, std::max(72.0, width - 32.0));
    const double pillX = (width - pillWidth) / 2.0;
    // Float above the tab bar instead of covering its middle item, and clear the
    // bottom safe-area inset on devices that report one.
    const double pillY = height - bottom - kNavigationTabBarHeight - kErrorPillBottomMargin - pillHeight;
    u.errorPill->setFrame(renderer::Frame{pillX, pillY, pillWidth, pillHeight});
  }
}

void selectServer(const std::string& url, bool saved) {
  State& s = state();
  std::optional<Callback<void(const std::string&, bool)>> open;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.serverURL = url;
    s.lastServerURL = url;
    s.savedBundle = saved;
    s.pendingServer.reset();
    s.launcherVisible = false;
    ++s.launcherRevision;
    open = s.launcherOpen;
    s.launcherOpen.reset();
    s.launcherClose.reset();
  }
  persistLastServer(url);
  syncUi();
  invokeOptionalCallback(open, url, saved);
}

void selectLastServer() {
  std::optional<std::string> url;
  {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.lastServerURL.has_value() && *s.lastServerURL != kUsbServerURL) {
      url = s.lastServerURL;
    } else if (s.serverURL.has_value() && *s.serverURL != kUsbServerURL) {
      url = s.serverURL;
    }
  }
  if (url.has_value()) selectServer(*url, false);
}

void closeLauncher() {
  State& s = state();
  std::optional<Callback<void()>> close;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.launcherVisible = false;
    close = s.launcherClose;
    s.launcherOpen.reset();
    s.launcherClose.reset();
  }
  syncUi();
  invokeOptionalCallback(close);
}

void errorReloadAction() {
  std::optional<Callback<void()>> reload;
  {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    reload = s.onReload;
  }
  invokeOptionalCallback(reload);
}

void menuReloadAction() {
  State& s = state();
  std::optional<Callback<void()>> reload;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.menuVisible = false;
    reload = s.onReload;
  }
  syncUi();
  invokeOptionalCallback(reload);
}

void menuGoHomeAction() {
  State& s = state();
  std::optional<Callback<void()>> callback;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.menuVisible = false;
    callback = s.onSwitchServer;
  }
  syncUi();
  invokeOptionalCallback(callback);
}

void scheduleCopyFeedbackClear(bool serverFeedback, uint64_t generation) {
  runtime::scheduleTimer(kCopyFeedbackDurationMs, 0.0, [serverFeedback, generation]() {
    State& s = state();
    {
      std::lock_guard<std::mutex> lock(s.mutex);
        if (serverFeedback) {
        if (s.copyServerGeneration != generation) return;
        s.copyServerFeedback.clear();
      } else {
        if (s.copyErrorGeneration != generation) return;
        s.copyErrorFeedback.clear();
      }
    }
    syncUi();
  });
}

void menuCopyAction() {
  State& s = state();
  std::string url;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.serverURL.has_value()) url = *s.serverURL;
    else if (s.lastServerURL.has_value()) url = *s.lastServerURL;
  }
  const bool copied = !url.empty() && runtime::setClipboardText(url);
  uint64_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    ++s.copyServerGeneration;
    generation = s.copyServerGeneration;
    s.copyServerFeedback = copied ? "Copied!" : "Copy failed";
  }
  logInfo("dev: copy server URL %s", copied ? "copied to clipboard" : "failed");
  syncUi();
  scheduleCopyFeedbackClear(true, generation);
}

void errorCopyAction() {
  State& s = state();
  std::string message;
  bool hasReport = false;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.buildErrorActive) {
      message = s.buildError.displayMessage();
      hasReport = true;
    } else if (s.selectedReport >= 0 && static_cast<size_t>(s.selectedReport) < s.reports.size()) {
      message = s.reports[static_cast<size_t>(s.selectedReport)].displayMessage();
      hasReport = true;
    }
  }
  const bool copied = hasReport && runtime::setClipboardText(message);
  uint64_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    ++s.copyErrorGeneration;
    generation = s.copyErrorGeneration;
    s.copyErrorFeedback = copied ? "Copied!" : "Copy failed";
  }
  logInfo("dev: copy error %s (%zu bytes)", copied ? "copied to clipboard" : "failed", message.size());
  syncUi();
  scheduleCopyFeedbackClear(false, generation);
}

void openErrorSheetAction() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.reports.empty() || s.selectedReport < 0) return;
    s.sheetRequested = true;
    s.errorVisible = true;
    s.copyErrorFeedback.clear();
    ++s.copyErrorGeneration;
  }
  syncUi();
}

void toggleFrameworkAction() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    uint64_t reportId = 0;
    if (s.buildErrorActive) {
      reportId = s.buildError.id;
    } else if (s.selectedReport >= 0 && static_cast<size_t>(s.selectedReport) < s.reports.size()) {
      reportId = s.reports[static_cast<size_t>(s.selectedReport)].id;
    }
    if (reportId == 0) return;
    if (s.expandedReportId == reportId) {
      s.frameworkExpanded = !s.frameworkExpanded;
    } else {
      s.expandedReportId = reportId;
      s.frameworkExpanded = true;
    }
    ++s.errorRevision;
  }
  syncUi();
}

void openInEditorAction(const std::string& location) {
  State& s = state();
  std::string base;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.configuredServerURL.has_value()) base = normalizeServerBase(*s.configuredServerURL);
  }
  if (base.empty()) {
    logError("dev: open-in-editor requested without a configured server URL");
    return;
  }
  const std::string url = base + "/open-in-editor";
  const std::string body = "{\"location\":\"" + escapeJsonString(location) + "\"}";
  try {
    std::thread([url, body]() {
      try {
        http::HttpResponse response =
            http::post(url, "application/json", body, nullptr, std::chrono::milliseconds(kSymbolicateTimeoutMs));
        if (response.status != 204) {
          logError("dev: open-in-editor returned HTTP %d", response.status);
        }
      } catch (const std::exception& error) {
        logError("dev: open-in-editor failed: %s", error.what());
        runtime::postToMainThread([message = std::string("Could not open the editor: ") + error.what()]() {
          devShowError(message, "Error");
        });
      }
    }).detach();
  } catch (const std::exception& error) {
    logError("dev: could not start open-in-editor request: %s", error.what());
  }
}

void toastPressAction() {
  std::optional<Callback<void()>> press;
  {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    press = s.toastPress;
  }
  invokeOptionalCallback(press);
}

void startSymbolication(uint64_t reportId, const std::string& message) {
  State& s = state();
  std::string base;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.configuredServerURL.has_value()) return;
    base = normalizeServerBase(*s.configuredServerURL);
  }
  if (base.empty()) return;
  const std::string url = base + "/symbolicate";
  try {
    std::thread([reportId, url, message]() {
      std::optional<DevSymbolication> result;
      try {
        http::HttpResponse response =
            http::post(url, "text/plain; charset=utf-8", message, nullptr, std::chrono::milliseconds(kSymbolicateTimeoutMs));
        if (response.status == 200) {
          result = parseSymbolication(response.body);
          if (!result.has_value()) logError("dev: could not parse the /symbolicate response");
        } else {
          logError("dev: /symbolicate returned HTTP %d", response.status);
        }
      } catch (const std::exception& error) {
        logError("dev: /symbolicate failed: %s", error.what());
      }
      if (!result.has_value()) return;
      runtime::postToMainThread([reportId, result = std::move(result)]() mutable {
        State& st = state();
        bool applied = false;
        bool revealBuildError = false;
        {
          std::lock_guard<std::mutex> lock(st.mutex);
          if (st.buildErrorActive && st.buildError.id == reportId) {
            st.buildError.symbolication = std::move(result);
            applied = true;
            if (!st.errorVisible) {
              st.errorVisible = true;
              revealBuildError = true;
            }
          } else {
            for (Report& report : st.reports) {
              if (report.id == reportId) {
                report.symbolication = std::move(result);
                applied = true;
                break;
              }
            }
          }
          if (applied) ++st.errorRevision;
        }
        if (!applied) return;
        logInfo("dev: symbolicated error report %llu%s", static_cast<unsigned long long>(reportId),
                revealBuildError ? " (build error)" : "");
        syncUi();
      });
    }).detach();
  } catch (const std::exception& error) {
    logError("dev: could not start the /symbolicate request: %s", error.what());
  }
}

} // namespace

std::string devGetServerURL() {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ensureLoadedLocked(s);
  if (!s.serverURL.has_value()) {
    throw std::runtime_error("No Debug server is selected.");
  }
  return *s.serverURL;
}

bool devIsSavedBundle() {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ensureLoadedLocked(s);
  return s.savedBundle;
}

bool devHasAppBundle() {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ensureLoadedLocked(s);
  return s.appLoaded;
}

void devShowLauncher(const Callback<void(const std::string&, bool)>& onOpen,
                     const std::optional<Callback<void()>>& onClose) {
  State& s = state();
  std::optional<std::pair<std::string, bool>> pending;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    ensureLoadedLocked(s);
    if (s.pendingServer.has_value()) {
      pending = s.pendingServer;
      s.pendingServer.reset();
      s.serverURL = pending->first;
      s.lastServerURL = pending->first;
      s.savedBundle = pending->second;
      s.launcherVisible = false;
      ++s.launcherRevision;
      s.launcherOpen.reset();
      s.launcherClose.reset();
    } else {
      s.launcherOpen = onOpen;
      s.launcherClose = onClose;
      s.launcherVisible = true;
      dismissToastLocked(s);
      s.menuVisible = false;
      s.savedBundles = listSavedBundles(runtime::filesDirectory());
      ++s.launcherRevision;
    }
  }
  if (pending.has_value()) {
    persistLastServer(pending->first);
    syncUi();
    invokeCallback(onOpen, pending->first, pending->second);
    return;
  }
  syncUi();
}

void devHideLauncher() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.launcherVisible = false;
    s.launcherOpen.reset();
    s.launcherClose.reset();
  }
  syncUi();
}

void devOpenAfterRestart(const std::string& serverURL, bool useSavedBundle) {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.pendingServer = std::make_pair(serverURL, useSavedBundle);
}

void devSetOnReload(const std::optional<Callback<void()>>& onReload) {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.onReload = onReload;
}

void devConfigure(const std::string& serverURL) {
  if (!isValidHttpURL(serverURL)) {
    throw std::runtime_error("Expected an HTTP dev server URL.");
  }
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.configuredServerURL = http::trimWhitespace(serverURL);
}

void devShowError(const std::string& message, const std::string& title) {
  State& s = state();
  uint64_t reportId = 0;
  bool needsSymbolicate = false;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = false;
    s.loadingRefresh = false;
    reportId = accumulateReportLocked(s, message, title, needsSymbolicate);
  }
  if (needsSymbolicate) startSymbolication(reportId, message);
  syncUi();
}

void devShowLoadError(const std::string& message, const std::string& title) {
  State& s = state();
  uint64_t reportId = 0;
  bool needsSymbolicate = false;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = false;
    s.loadingRefresh = false;
    reportId = accumulateReportLocked(s, message, title, needsSymbolicate);
    s.sheetRequested = true;
    s.errorVisible = true;
  }
  if (needsSymbolicate) startSymbolication(reportId, message);
  syncUi();
}

void devHideErrors() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.reports.clear();
    s.selectedReport = -1;
    s.buildErrorActive = false;
    s.buildError = Report{};
    s.errorVisible = false;
    s.sheetRequested = false;
    s.copyErrorFeedback.clear();
    ++s.copyErrorGeneration;
    ++s.buildErrorRevealGeneration;
    s.frameworkExpanded = false;
    s.expandedReportId = 0;
    ++s.errorRevision;
  }
  syncUi();
}

void devShowBuildError(const std::string& title, const std::string& message) {
  State& s = state();
  uint64_t reportId = 0;
  bool needsSymbolicate = false;
  uint64_t revealGeneration = 0;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = false;
    s.loadingRefresh = false;
    if (s.buildErrorActive && s.buildError.title == title && s.buildError.message == message) {
      s.buildError.count += 1;
      reportId = s.buildError.id;
      if (!s.buildError.symbolicateStarted) {
        s.buildError.symbolicateStarted = true;
        needsSymbolicate = true;
      }
    } else {
      Report report;
      report.id = s.nextReportId++;
      report.title = title;
      report.message = message;
      report.count = 1;
      report.symbolicateStarted = true;
      s.buildError = std::move(report);
      s.buildErrorActive = true;
      reportId = s.buildError.id;
      needsSymbolicate = true;
    }
    ++s.buildErrorRevealGeneration;
    revealGeneration = s.buildErrorRevealGeneration;
    ++s.errorRevision;
  }
  runtime::scheduleTimer(kBuildErrorRevealDelayMs, 0.0, [revealGeneration, reportId]() {
    State& s = state();
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      if (s.buildErrorRevealGeneration != revealGeneration || !s.buildErrorActive || s.buildError.id != reportId) {
        return;
      }
      s.errorVisible = true;
    }
    syncUi();
  });
  if (needsSymbolicate) startSymbolication(reportId, message);
  syncUi();
}

void devHideBuildError() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.buildErrorActive) return;
    s.buildErrorActive = false;
    s.buildError = Report{};
    ++s.buildErrorRevealGeneration;
    ++s.errorRevision;
    if (!s.sheetRequested || s.reports.empty() || s.selectedReport < 0) {
      if (s.reports.empty() || s.selectedReport < 0) s.sheetRequested = false;
      s.errorVisible = false;
    } else {
      if (s.selectedReport >= static_cast<int>(s.reports.size())) {
        s.selectedReport = static_cast<int>(s.reports.size()) - 1;
      }
    }
  }
  syncUi();
}

void devShowLoading(bool refresh) {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = true;
    s.loadingRefresh = refresh;
  }
  syncUi();
}

void devHideLoading() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = false;
    s.loadingRefresh = false;
  }
  syncUi();
}

void devSetOnSwitchServer(const std::optional<Callback<void()>>& onSwitchServer) {
  State& s = state();
  bool hideMenu = false;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.onSwitchServer = onSwitchServer;
    if (!onSwitchServer.has_value() || !onSwitchServer->isValid()) {
      hideMenu = s.menuVisible;
      s.menuVisible = false;
    }
  }
  if (hideMenu) syncUi();
}

void devSetConnected(bool connected) {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.connected = connected;
  }
  syncUi();
}

void devToggleMenu() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.menuVisible) {
      s.menuVisible = false;
    } else {
      const bool canShow = s.onSwitchServer.has_value() && s.onSwitchServer->isValid();
      if (!canShow) return;
      s.menuVisible = true;
      dismissToastLocked(s);
    }
  }
  syncUi();
}

void devHideMenu() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.menuVisible = false;
  }
  syncUi();
}

void devShowToast(const std::string& message, const std::string& symbol,
                  const std::optional<Callback<void()>>& onPress) {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.launcherVisible || s.menuVisible) return;
    if (s.toastVisible && !s.toastHiding && s.toastMessage == message && s.toastSymbol == symbol) {
      s.toastPress = onPress;
      return;
    }
    s.toastMessage = message;
    s.toastSymbol = symbol;
    s.toastPress = onPress;
    s.toastVisible = true;
    s.toastHiding = false;
    ++s.toastGeneration;
  }
  syncUi();
}

void devHideToast() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.toastVisible) {
      s.toastPress.reset();
      s.toastMessage.clear();
      s.toastSymbol.clear();
      return;
    }
    s.toastHiding = true;
    s.toastPress.reset();
    ++s.toastGeneration;
  }
  syncUi();
}

void markDevAppLoaded() {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.appLoaded = true;
}

void devPrepareSession(const std::string& serverURL, bool fromCache) {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    ensureLoadedLocked(s);
    s.serverURL = serverURL;
    s.lastServerURL = serverURL;
    s.savedBundle = fromCache;
    s.appLoaded = false;
    s.pendingServer.reset();
    ++s.launcherRevision;
  }
  persistLastServer(serverURL);
}

void devSeedServerURL(const std::string& serverURL) {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ensureLoadedLocked(s);
  s.lastServerURL = serverURL;
  ++s.launcherRevision;
}

void shutdownDev() {
  shutdownDevServer();
  {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.launcherOpen.reset();
    s.launcherClose.reset();
    s.onReload.reset();
    s.onSwitchServer.reset();
    s.toastPress.reset();
    s.launcherVisible = false;
    s.loadingVisible = false;
    s.loadingRefresh = false;
    s.toastVisible = false;
    s.toastHiding = false;
    s.toastMessage.clear();
    s.toastSymbol.clear();
    ++s.toastGeneration;
    s.menuVisible = false;
    s.errorVisible = false;
    s.sheetRequested = false;
    s.buildErrorActive = false;
    s.buildError = Report{};
    ++s.buildErrorRevealGeneration;
    s.reports.clear();
    s.selectedReport = -1;
    s.configuredServerURL.reset();
    s.frameworkExpanded = false;
    s.expandedReportId = 0;
    s.savedBundles.clear();
    s.copyServerFeedback.clear();
    s.copyErrorFeedback.clear();
    ++s.copyServerGeneration;
    ++s.copyErrorGeneration;
    ++s.errorRevision;
    ++s.launcherRevision;
    s.connected = false;
    s.appLoaded = false;
  }
  if (runtime::isMainThread()) {
    ui().destroy();
  }
}

} // namespace margelo::nitro::dev::harmony
