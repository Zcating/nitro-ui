#include "HarmonyDevSupport.hpp"

#include "HarmonyPlatform.hpp"
#include "HarmonyRendererClasses.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace margelo::nitro::dev::harmony {
namespace {

namespace renderer = ::margelo::nitro::renderer::harmony;
namespace runtime = ::margelo::nitro::harmony_runtime;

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
constexpr double kToastBackground = 0xff2d55f2;
constexpr double kWhite = 0xffffffff;

std::string toLowerAscii(std::string value) {
  for (char& character : value) {
    if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
  }
  return value;
}

std::string trimWhitespace(const std::string& value) {
  size_t start = 0;
  size_t end = value.size();
  while (start < end && (value[start] == ' ' || value[start] == '\t' || value[start] == '\r' || value[start] == '\n')) ++start;
  while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r' || value[end - 1] == '\n')) --end;
  return value.substr(start, end - start);
}

// Accepts only absolute http(s) URLs with a non-empty host, matching the Android/iOS
// DevErrors.configure validation.
bool isValidHttpURL(const std::string& raw) {
  const std::string value = trimWhitespace(raw);
  if (value.empty()) return false;
  for (char character : value) {
    if (character == '\r' || character == '\n' || character == ' ' || character == '\t') return false;
  }
  const size_t schemeEnd = value.find("://");
  if (schemeEnd == std::string::npos || schemeEnd == 0) return false;
  const std::string scheme = toLowerAscii(value.substr(0, schemeEnd));
  if (scheme != "http" && scheme != "https") return false;
  const size_t hostStart = schemeEnd + 3;
  const size_t hostEnd = value.find_first_of("/?#", hostStart);
  std::string authority = value.substr(hostStart, hostEnd == std::string::npos ? std::string::npos : hostEnd - hostStart);
  if (authority.empty()) return false;
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  if (authority.empty()) return false;
  if (authority.front() == '[') {
    const size_t close = authority.find(']');
    return close != std::string::npos && close > 1;
  }
  const size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    const std::string port = authority.substr(colon + 1);
    if (port.empty()) return false;
    for (char character : port) {
      if (character < '0' || character > '9') return false;
    }
    authority = authority.substr(0, colon);
  }
  return !authority.empty();
}

struct Report {
  std::string title;
  std::string message;
  int count = 1;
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
  bool loadingVisible = false;
  bool loadingRefresh = false;
  bool toastVisible = false;
  std::string toastMessage;
  std::string toastSymbol;
  bool menuVisible = false;
  bool connected = false;

  bool errorVisible = false;
  bool buildErrorActive = false;
  Report buildError;
  std::vector<Report> reports;
  int selectedReport = -1;
  std::optional<std::string> configuredServerURL;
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
  value = trimWhitespace(value);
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
  if (!s.serverURL.has_value()) {
    s.serverURL = *persisted;
    s.savedBundle = false;
    s.appLoaded = true;
  }
}

struct DevUi {
  bool created = false;
  std::shared_ptr<renderer::HybridView> root;

  std::shared_ptr<renderer::HybridView> launcher;
  std::shared_ptr<renderer::HybridLabel> launcherTitle;
  std::shared_ptr<renderer::HybridLabel> launcherUsb;
  std::shared_ptr<renderer::HybridLabel> launcherLast;
  std::shared_ptr<renderer::HybridLabel> launcherClose;
  std::shared_ptr<renderer::HybridLabel> launcherHint;

  std::shared_ptr<renderer::HybridView> loadingCover;
  std::shared_ptr<renderer::HybridLabel> loadingCard;

  std::shared_ptr<renderer::HybridLabel> toast;

  std::shared_ptr<renderer::HybridView> menuBackdrop;
  std::shared_ptr<renderer::HybridView> menuSheet;
  std::shared_ptr<renderer::HybridLabel> menuTitle;
  std::shared_ptr<renderer::HybridLabel> menuServer;
  std::shared_ptr<renderer::HybridLabel> menuConnection;
  std::shared_ptr<renderer::HybridLabel> menuReload;
  std::shared_ptr<renderer::HybridLabel> menuHome;

  std::shared_ptr<renderer::HybridView> errorBackdrop;
  std::shared_ptr<renderer::HybridView> errorSheet;
  std::shared_ptr<renderer::HybridLabel> errorTitle;
  std::shared_ptr<renderer::HybridLabel> errorBadge;
  std::shared_ptr<renderer::HybridLabel> errorMessage;
  std::shared_ptr<renderer::HybridLabel> errorReload;
  std::shared_ptr<renderer::HybridLabel> errorHide;

  // Children must be released before their parents so each node detaches from a live parent.
  void destroy() {
    launcherTitle.reset();
    launcherUsb.reset();
    launcherLast.reset();
    launcherClose.reset();
    launcherHint.reset();
    launcher.reset();

    loadingCard.reset();
    loadingCover.reset();

    toast.reset();

    menuTitle.reset();
    menuServer.reset();
    menuConnection.reset();
    menuReload.reset();
    menuHome.reset();
    menuSheet.reset();
    menuBackdrop.reset();

    errorTitle.reset();
    errorBadge.reset();
    errorMessage.reset();
    errorReload.reset();
    errorHide.reset();
    errorSheet.reset();
    errorBackdrop.reset();

    root.reset();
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
void toastPressAction();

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

  u.launcherUsb = makeLabel("This computer\nhttp://localhost:8081", 15, kText, renderer::FontWeight::MEDIUM,
                            renderer::TextAlignment::CENTER);
  u.launcherUsb->setBackgroundColor(kCard);
  u.launcherUsb->setCornerRadius(14);
  u.launcherUsb->setNumberOfLines(2);
  u.launcherUsb->setLineHeight(21);
  setVerticalCenter(u.launcherUsb);
  u.launcherUsb->setOnClick([] { selectServer(std::string(kUsbServerURL), false); });
  addNode(u.launcher, u.launcherUsb);

  u.launcherLast = makeLabel("", 15, kText, renderer::FontWeight::MEDIUM, renderer::TextAlignment::CENTER);
  u.launcherLast->setBackgroundColor(kCard);
  u.launcherLast->setCornerRadius(14);
  u.launcherLast->setNumberOfLines(2);
  u.launcherLast->setLineHeight(21);
  setVerticalCenter(u.launcherLast);
  u.launcherLast->setOnClick([] { selectLastServer(); });
  addNode(u.launcher, u.launcherLast);

  u.launcherClose = makeButton("\u00D7", 22, kText, kButton, 22);
  u.launcherClose->setOnClick([] { closeLauncher(); });
  addNode(u.launcher, u.launcherClose);

  u.launcherHint = makeLabel(
      "Server discovery is unavailable on HarmonyOS. Use the USB server or the last saved server.", 12, kSecondary,
      renderer::FontWeight::REGULAR, renderer::TextAlignment::CENTER);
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

  // Toast pill
  u.toast = makeLabel("", 14, kWhite, renderer::FontWeight::SEMIBOLD, renderer::TextAlignment::CENTER);
  u.toast->setBackgroundColor(kToastBackground);
  u.toast->setCornerRadius(18);
  u.toast->setNumberOfLines(1);
  setVerticalCenter(u.toast);
  u.toast->setOnClick([] { toastPressAction(); });
  addNode(u.root, u.toast);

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

  u.errorMessage = makeLabel("", 14, kText, renderer::FontWeight::REGULAR, renderer::TextAlignment::START);
  u.errorMessage->setLineHeight(20);
  u.errorMessage->setNumberOfLines(0);
  addNode(u.errorSheet, u.errorMessage);

  u.errorReload = makeButton("Reload", 16, kWhite, kAccent, 12);
  u.errorReload->setOnClick([] { errorReloadAction(); });
  addNode(u.errorSheet, u.errorReload);

  u.errorHide = makeButton("Hide", 16, kText, kButton, 12);
  u.errorHide->setOnClick([] { devHideErrors(); });
  addNode(u.errorSheet, u.errorHide);

  u.created = true;
  return true;
}

struct Snapshot {
  bool launcherVisible = false;
  bool hasLauncherClose = false;
  std::optional<std::string> lastServerURL;

  bool loadingVisible = false;
  bool loadingRefresh = false;

  bool toastVisible = false;
  std::string toastMessage;

  bool menuVisible = false;
  bool connected = false;
  std::string menuServer;

  bool errorVisible = false;
  bool buildError = false;
  std::string errorTitle;
  std::string errorMessage;
  int errorCount = 1;
};

Snapshot takeSnapshot() {
  State& s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  Snapshot snapshot;
  snapshot.launcherVisible = s.launcherVisible;
  snapshot.hasLauncherClose = s.launcherClose.has_value() && s.launcherClose->isValid();
  if (s.lastServerURL.has_value() && *s.lastServerURL != kUsbServerURL) snapshot.lastServerURL = s.lastServerURL;
  snapshot.loadingVisible = s.loadingVisible;
  snapshot.loadingRefresh = s.loadingRefresh;
  snapshot.toastVisible = s.toastVisible;
  snapshot.toastMessage = s.toastMessage;
  snapshot.menuVisible = s.menuVisible;
  snapshot.connected = s.connected;
  snapshot.menuServer = s.serverURL.value_or("");
  snapshot.errorVisible = s.errorVisible;
  if (s.buildErrorActive) {
    snapshot.buildError = true;
    snapshot.errorTitle = s.buildError.title;
    snapshot.errorMessage = s.buildError.message;
    snapshot.errorCount = std::max(1, s.buildError.count);
  } else if (s.selectedReport >= 0 && static_cast<size_t>(s.selectedReport) < s.reports.size()) {
    const Report& report = s.reports[static_cast<size_t>(s.selectedReport)];
    snapshot.errorTitle = report.title;
    snapshot.errorMessage = report.message;
    snapshot.errorCount = std::max(1, report.count);
  }
  return snapshot;
}

void syncUi() {
  if (!runtime::isMainThread()) {
    runtime::postToMainThread([] { syncUi(); });
    return;
  }
  const Snapshot snapshot = takeSnapshot();
  const bool anyVisible = snapshot.launcherVisible || snapshot.loadingVisible || snapshot.toastVisible ||
                          snapshot.menuVisible || snapshot.errorVisible;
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
    double estimated = 0;
    for (size_t index = 0; index < snapshot.toastMessage.size();) {
      const unsigned char byte = static_cast<unsigned char>(snapshot.toastMessage[index]);
      if ((byte & 0x80) == 0) {
        estimated += 8.0;
        index += 1;
      } else if ((byte & 0xE0) == 0xC0) {
        estimated += 14.0;
        index += 2;
      } else if ((byte & 0xF0) == 0xE0) {
        estimated += 14.0;
        index += 3;
      } else {
        estimated += 14.0;
        index += 4;
      }
      if (index > snapshot.toastMessage.size()) break;
    }
    const double pillWidth = std::clamp(estimated + 32.0, 96.0, std::max(96.0, width - 32.0));
    u.toast->setText(snapshot.toastMessage);
    u.toast->setFrame(renderer::Frame{(width - pillWidth) / 2.0, top + 8.0, pillWidth, 36.0});
  }

  // Launcher
  u.launcher->setHidden(!snapshot.launcherVisible);
  if (snapshot.launcherVisible) {
    u.launcher->setFrame(renderer::Frame{0, 0, width, height});
    u.launcherTitle->setFrame(renderer::Frame{20.0, top + 16.0, width - 40.0, 28.0});
    const bool showClose = snapshot.hasLauncherClose;
    u.launcherClose->setHidden(!showClose);
    if (showClose) {
      u.launcherClose->setFrame(renderer::Frame{width - 60.0, top + 10.0, 44.0, 44.0});
    }
    const double rowX = 20.0;
    const double rowWidth = std::max(120.0, width - 40.0);
    double y = top + 64.0;
    u.launcherUsb->setFrame(renderer::Frame{rowX, y, rowWidth, 66.0});
    y += 78.0;
    const bool showLast = snapshot.lastServerURL.has_value();
    u.launcherLast->setHidden(!showLast);
    if (showLast) {
      u.launcherLast->setText(std::string("Last server\n") + *snapshot.lastServerURL);
      u.launcherLast->setFrame(renderer::Frame{rowX, y, rowWidth, 66.0});
      y += 78.0;
    }
    u.launcherHint->setFrame(renderer::Frame{24.0, y + 8.0, std::max(120.0, width - 48.0), 56.0});
  }

  // Menu
  u.menuBackdrop->setHidden(!snapshot.menuVisible);
  u.menuSheet->setHidden(!snapshot.menuVisible);
  if (snapshot.menuVisible) {
    u.menuBackdrop->setFrame(renderer::Frame{0, 0, width, height});
    const double sheetWidth = std::max(200.0, width - 24.0);
    const double sheetHeight = 260.0 + bottom;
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
    u.errorTitle->setFrame(renderer::Frame{20.0, 20.0, sheetWidth - 104.0, 26.0});
    u.errorBadge->setText(snapshot.errorCount > 1 ? std::string("\u00D7") + std::to_string(snapshot.errorCount) : std::string());
    u.errorBadge->setFrame(renderer::Frame{sheetWidth - 84.0, 20.0, 64.0, 26.0});
    const double buttonY = sheetHeight - 62.0;
    u.errorMessage->setText(snapshot.errorMessage);
    u.errorMessage->setFrame(
        renderer::Frame{20.0, 58.0, sheetWidth - 40.0, std::max(24.0, buttonY - 58.0 - 12.0)});
    if (snapshot.buildError) {
      u.errorReload->setFrame(renderer::Frame{20.0, buttonY, sheetWidth - 40.0, 44.0});
      u.errorHide->setHidden(true);
    } else {
      const double buttonWidth = (sheetWidth - 52.0) / 2.0;
      u.errorReload->setFrame(renderer::Frame{20.0, buttonY, buttonWidth, 44.0});
      u.errorHide->setFrame(renderer::Frame{32.0 + buttonWidth, buttonY, buttonWidth, 44.0});
      u.errorHide->setHidden(false);
    }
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
    s.appLoaded = true;
    s.pendingServer.reset();
    s.launcherVisible = false;
    open = s.launcherOpen;
    s.launcherOpen.reset();
    s.launcherClose.reset();
  }
  persistLastServer(url);
  syncUi();
  if (open.has_value() && open->isValid()) {
    try {
      open->callAndForget(url, saved);
    } catch (...) {
    }
  }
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
  if (close.has_value() && close->isValid()) {
    try {
      close->callAndForget();
    } catch (...) {
    }
  }
}

void errorReloadAction() {
  std::optional<Callback<void()>> reload;
  {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    reload = s.onReload;
  }
  if (reload.has_value() && reload->isValid()) {
    try {
      reload->callAndForget();
    } catch (...) {
    }
  }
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
  if (reload.has_value() && reload->isValid()) {
    try {
      reload->callAndForget();
    } catch (...) {
    }
  }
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
  if (callback.has_value() && callback->isValid()) {
    try {
      callback->callAndForget();
    } catch (...) {
    }
  }
}

void toastPressAction() {
  std::optional<Callback<void()>> press;
  {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    press = s.toastPress;
  }
  if (press.has_value() && press->isValid()) {
    try {
      press->callAndForget();
    } catch (...) {
    }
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
      s.appLoaded = true;
      s.launcherVisible = false;
      s.launcherOpen.reset();
      s.launcherClose.reset();
    } else {
      s.launcherOpen = onOpen;
      s.launcherClose = onClose;
      s.launcherVisible = true;
      s.toastVisible = false;
      s.toastPress.reset();
      s.menuVisible = false;
    }
  }
  if (pending.has_value()) {
    persistLastServer(pending->first);
    syncUi();
    if (onOpen.isValid()) {
      try {
        onOpen.callAndForget(pending->first, pending->second);
      } catch (...) {
      }
    }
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
  s.configuredServerURL = trimWhitespace(serverURL);
}

void devShowError(const std::string& message, const std::string& title) {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = false;
    s.loadingRefresh = false;
    bool matched = false;
    for (size_t index = 0; index < s.reports.size(); ++index) {
      if (s.reports[index].message == message && s.reports[index].title == title) {
        s.reports[index].count += 1;
        s.selectedReport = static_cast<int>(index);
        matched = true;
        break;
      }
    }
    if (!matched) {
      Report report;
      report.title = title;
      report.message = message;
      report.count = 1;
      s.reports.push_back(std::move(report));
      s.selectedReport = static_cast<int>(s.reports.size() - 1);
    }
    s.errorVisible = true;
  }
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
  }
  syncUi();
}

void devShowBuildError(const std::string& title, const std::string& message) {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.loadingVisible = false;
    s.loadingRefresh = false;
    if (s.buildErrorActive && s.buildError.title == title && s.buildError.message == message) {
      s.buildError.count += 1;
    } else {
      s.buildError = Report{title, message, 1};
      s.buildErrorActive = true;
    }
    s.errorVisible = true;
  }
  syncUi();
}

void devHideBuildError() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.buildErrorActive) return;
    s.buildErrorActive = false;
    s.buildError = Report{};
    if (s.reports.empty() || s.selectedReport < 0) {
      s.errorVisible = false;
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
      s.toastVisible = false;
      s.toastPress.reset();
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
    if (s.toastVisible && s.toastMessage == message && s.toastSymbol == symbol) {
      s.toastPress = onPress;
      return;
    }
    s.toastMessage = message;
    s.toastSymbol = symbol;
    s.toastPress = onPress;
    s.toastVisible = true;
  }
  syncUi();
}

void devHideToast() {
  State& s = state();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.toastVisible = false;
    s.toastMessage.clear();
    s.toastSymbol.clear();
    s.toastPress.reset();
  }
  syncUi();
}

void shutdownDev() {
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
    s.toastMessage.clear();
    s.toastSymbol.clear();
    s.menuVisible = false;
    s.errorVisible = false;
    s.buildErrorActive = false;
    s.buildError = Report{};
    s.reports.clear();
    s.selectedReport = -1;
    s.connected = false;
  }
  if (runtime::isMainThread()) {
    ui().destroy();
  }
}

} // namespace margelo::nitro::dev::harmony
