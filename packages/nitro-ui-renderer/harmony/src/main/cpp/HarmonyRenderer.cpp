#include "HarmonyRendererClasses.hpp"

#include "HarmonyPlatform.hpp"

#include <arkui/native_interface.h>
#include <arkui/native_node.h>
#include <arkui/native_node_napi.h>
#include <arkui/native_render.h>
#include <arkui/native_type.h>
#include <hilog/log.h>

#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace margelo::nitro::renderer::harmony {

namespace {

ArkUI_NativeNodeAPI_1* api() {
  return ::margelo::nitro::harmony_runtime::nodeApi();
}

bool gNodeEventReceiverInstalled = false;

void dispatchNodeEventWrapper(ArkUI_NodeEvent* event) {
  dispatchNodeEvent(event);
}

} // namespace

void installRendererEventReceiver() {
  if (gNodeEventReceiverInstalled) return;
  auto* nodeApi = api();
  if (nodeApi == nullptr) return;
  nodeApi->registerNodeEventReceiver(&dispatchNodeEventWrapper);
  gNodeEventReceiverInstalled = true;
}

namespace detail {

uint32_t colorToArgb(double color) {
  if (!std::isfinite(color) || color < 0 || color > 4294967295.0 || std::floor(color) != color) {
    throw std::runtime_error("Expected a 0xRRGGBBAA color between 0 and 0xffffffff.");
  }
  uint64_t rgba = static_cast<uint64_t>(color);
  return static_cast<uint32_t>(((rgba >> 8) & 0xffffff) | ((rgba & 0xff) << 24));
}

double argbToColor(uint32_t argb) {
  uint64_t value = argb;
  return static_cast<double>(((value & 0xffffff) << 8) | ((value >> 24) & 0xff));
}

uint32_t rgba(double r, double g, double b, double a) {
  auto channel = [](double value) -> uint32_t {
    return static_cast<uint32_t>(std::clamp(std::lround(value), 0L, 255L));
  };
  return (channel(a) << 24) | (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

void setFloat(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, float value) {
  if (node == nullptr) return;
  ArkUI_NumberValue v{};
  v.f32 = value;
  ArkUI_AttributeItem item{};
  item.value = &v;
  item.size = 1;
  api()->setAttribute(node, attribute, &item);
}

void setInt(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, int32_t value) {
  if (node == nullptr) return;
  ArkUI_NumberValue v{};
  v.i32 = value;
  ArkUI_AttributeItem item{};
  item.value = &v;
  item.size = 1;
  api()->setAttribute(node, attribute, &item);
}

void setUint(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, uint32_t value) {
  if (node == nullptr) return;
  ArkUI_NumberValue v{};
  v.u32 = value;
  ArkUI_AttributeItem item{};
  item.value = &v;
  item.size = 1;
  api()->setAttribute(node, attribute, &item);
}

void setString(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, const std::string& value) {
  if (node == nullptr) return;
  ArkUI_AttributeItem item{};
  item.string = value.c_str();
  api()->setAttribute(node, attribute, &item);
}

void setFloats(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, const float* values, int32_t count) {
  if (node == nullptr) return;
  ArkUI_NumberValue data[4]{};
  for (int32_t i = 0; i < count && i < 4; ++i) data[i].f32 = values[i];
  ArkUI_AttributeItem item{};
  item.value = data;
  item.size = count;
  api()->setAttribute(node, attribute, &item);
}

void setUints(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, const uint32_t* values, int32_t count) {
  if (node == nullptr) return;
  ArkUI_NumberValue data[4]{};
  for (int32_t i = 0; i < count && i < 4; ++i) data[i].u32 = values[i];
  ArkUI_AttributeItem item{};
  item.value = data;
  item.size = count;
  api()->setAttribute(node, attribute, &item);
}

void reset(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute) {
  if (node == nullptr) return;
  api()->resetAttribute(node, attribute);
}

void setWidthHeight(ArkUI_NodeHandle node, double width, double height) {
  if (node == nullptr) return;
  setFloat(node, NODE_WIDTH, static_cast<float>(std::max(0.0, width)));
  setFloat(node, NODE_HEIGHT, static_cast<float>(std::max(0.0, height)));
}

void applyCustomShadow(ArkUI_NodeHandle node, float density, double blurRadius, double offsetX, double offsetY, double color,
                       bool fill) {
  if (node == nullptr) return;
  ArkUI_NumberValue values[7]{};
  values[0].f32 = static_cast<float>(std::max(0.0, blurRadius) * density);
  values[1].i32 = 0;
  values[2].f32 = static_cast<float>(offsetX * density);
  values[3].f32 = static_cast<float>(offsetY * density);
  values[4].i32 = ARKUI_SHADOW_TYPE_COLOR;
  values[5].u32 = colorToArgb(color);
  values[6].u32 = fill ? 1u : 0u;
  ArkUI_AttributeItem item{};
  item.value = values;
  item.size = 7;
  api()->setAttribute(node, NODE_CUSTOM_SHADOW, &item);
}

} // namespace detail

// ---------------------------------------------------------------------------
// ViewState
// ---------------------------------------------------------------------------

namespace {

void frameTrampoline(void* context, float x, float y, float width, float height) {
  auto* state = static_cast<ViewState*>(context);
  if (state != nullptr && state->owner != nullptr) {
    state->owner->setFrame(Frame{x, y, width, height});
  }
}

NLSize measureTrampoline(void* context, float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
  auto* state = static_cast<ViewState*>(context);
  if (state == nullptr || !state->measure) {
    return NLSize{widthMode == NLMeasureUndefined ? 0.0f : width, heightMode == NLMeasureUndefined ? 0.0f : height};
  }
  Size size = state->measure(width, widthMode, height, heightMode);
  return NLSize{static_cast<float>(size.width), static_cast<float>(size.height)};
}

} // namespace

ViewState::~ViewState() {
  destroy();
}

void ViewState::initialize(ArkUI_NodeType nodeType, HybridView* viewOwner) {
  auto* nodeApi = api();
  if (nodeApi == nullptr) {
    throw std::runtime_error("ArkUI node API is unavailable.");
  }
  owner = viewOwner;
  density = static_cast<float>(::margelo::nitro::harmony_runtime::displayScale());
  if (!(density > 0)) density = 1.0f;
  node = nodeApi->createNode(nodeType);
  if (node == nullptr) {
    throw std::runtime_error("Failed to create ArkUI node.");
  }
  nodeApi->setUserData(node, this);
  installEvents();
  if (nodeType == ARKUI_NODE_SCROLL) {
    nodeApi->registerNodeEvent(node, NODE_SCROLL_EVENT_ON_SCROLL, 0, this);
  }
  if (nodeType == ARKUI_NODE_STACK || nodeType == ARKUI_NODE_SCROLL) {
    // Stack centers children by default; Nitro positions every child explicitly.
    detail::setInt(node, NODE_ALIGNMENT, ARKUI_ALIGNMENT_TOP_START);
  }
  layoutNode = NLCreate(density);
  NLSetFrameCallback(layoutNode, this, frameTrampoline);
  detail::setFloat(node, NODE_OPACITY, 1.0f);
  // Set position explicitly (two values).
  {
    ArkUI_NumberValue values[2]{};
    values[0].f32 = 0.0f;
    values[1].f32 = 0.0f;
    ArkUI_AttributeItem item{};
    item.value = values;
    item.size = 2;
    nodeApi->setAttribute(node, NODE_POSITION, &item);
  }
}

void ViewState::installEvents() {
  installRendererEventReceiver();
}

void ViewState::destroy() {
  if (layoutNode != nullptr) {
    NLSetFrameCallback(layoutNode, nullptr, nullptr);
    NLSetMeasureCallback(layoutNode, nullptr, nullptr);
    NLDestroy(layoutNode);
    layoutNode = nullptr;
  }
  for (auto& [_, track] : tracks) {
    if (track.longPressTimer != 0) {
      ::margelo::nitro::harmony_runtime::cancelTimer(track.longPressTimer);
      track.longPressTimer = 0;
    }
  }
  tracks.clear();
  if (node != nullptr) {
    auto* nodeApi = api();
    if (attachedToContent) {
      if (auto* content = ::margelo::nitro::harmony_runtime::rootContent()) {
        OH_ArkUI_NodeContent_RemoveNode(content, node);
      }
      attachedToContent = false;
    }
    if (nodeApi != nullptr) {
      if (auto parent = nodeApi->getParent(node)) {
        nodeApi->removeChild(parent, node);
      }
      nodeApi->setUserData(node, nullptr);
      nodeApi->disposeNode(node);
    }
    node = nullptr;
  }
  owner = nullptr;
}

void ViewState::applyFrame(const Frame& frame) {
  layoutFrame = frame;
  hasFrame = true;
  if (node == nullptr) return;
  detail::setWidthHeight(node, frame.width, frame.height);
  if (frame.x == 0.0 && frame.y == 0.0) {
    // Leave zeroed views at the default position. Pinning a Scroll child with an
    // explicit position stops the Scroll from moving its content.
    api()->resetAttribute(node, NODE_POSITION);
    return;
  }
  ArkUI_NumberValue values[2]{};
  values[0].f32 = static_cast<float>(frame.x);
  values[1].f32 = static_cast<float>(frame.y);
  ArkUI_AttributeItem item{};
  item.value = values;
  item.size = 2;
  api()->setAttribute(node, NODE_POSITION, &item);
}

void ViewState::applyStyle() {
  if (node == nullptr) return;
  if (backgroundColor.has_value()) {
    detail::setUint(node, NODE_BACKGROUND_COLOR, detail::colorToArgb(*backgroundColor));
  } else {
    detail::reset(node, NODE_BACKGROUND_COLOR);
  }
  detail::setFloat(node, NODE_OPACITY, static_cast<float>(opacity));
  float border = static_cast<float>(borderWidth.value_or(0.0));
  if (border > 0) {
    detail::setFloat(node, NODE_BORDER_WIDTH, border);
    uint32_t color = detail::colorToArgb(borderColor.value_or(0.0));
    detail::setUint(node, NODE_BORDER_COLOR, color);
  } else {
    detail::reset(node, NODE_BORDER_WIDTH);
    detail::reset(node, NODE_BORDER_COLOR);
  }
  float radii[4] = {0, 0, 0, 0};
  float radius = static_cast<float>(std::max(0.0, cornerRadius));
  auto has = [this](Corner corner) {
    return std::find(maskedCorners.begin(), maskedCorners.end(), corner) != maskedCorners.end();
  };
  radii[0] = has(Corner::TOPLEFT) ? radius : 0;
  radii[1] = has(Corner::TOPRIGHT) ? radius : 0;
  radii[2] = has(Corner::BOTTOMLEFT) ? radius : 0;
  radii[3] = has(Corner::BOTTOMRIGHT) ? radius : 0;
  detail::setFloats(node, NODE_BORDER_RADIUS, radii, 4);
  detail::setInt(node, NODE_CLIP, clipsToBounds ? 1 : 0);
  detail::setInt(node, NODE_VISIBILITY, hidden ? ARKUI_VISIBILITY_NONE : ARKUI_VISIBILITY_VISIBLE);
  detail::setInt(node, NODE_ENABLED, userInteractionEnabled ? 1 : 0);
  applyTransform();
}

void ViewState::applyTransform() {
  if (node == nullptr) return;
  {
    ArkUI_NumberValue values[3]{};
    values[0].f32 = static_cast<float>(translation.x);
    values[1].f32 = static_cast<float>(translation.y);
    values[2].f32 = static_cast<float>(translation.z);
    ArkUI_AttributeItem item{};
    item.value = values;
    item.size = 3;
    api()->setAttribute(node, NODE_TRANSLATE, &item);
  }
  {
    ArkUI_NumberValue values[2]{};
    values[0].f32 = static_cast<float>(scale.x);
    values[1].f32 = static_cast<float>(scale.y);
    ArkUI_AttributeItem item{};
    item.value = values;
    item.size = 2;
    api()->setAttribute(node, NODE_SCALE, &item);
  }
  {
    ArkUI_NumberValue values[5]{};
    values[0].f32 = 0.0f;
    values[1].f32 = 0.0f;
    values[2].f32 = 1.0f;
    values[3].f32 = static_cast<float>(rotation);
    values[4].f32 = 0.0f;
    ArkUI_AttributeItem item{};
    item.value = values;
    item.size = 5;
    api()->setAttribute(node, NODE_ROTATE, &item);
  }
}

void ViewState::applyClipping() {
  detail::setInt(node, NODE_CLIP, clipsToBounds ? 1 : 0);
}

void ViewState::setMeasure(std::function<Size(float, NLConstraintMode, float, NLConstraintMode)> fn) {
  measure = std::move(fn);
  if (layoutNode != nullptr) {
    NLSetMeasureCallback(layoutNode, this, measure ? measureTrampoline : nullptr);
  }
}

std::optional<Size> ViewState::measureIntrinsic(float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
  if (node == nullptr) return std::nullopt;
  auto* nodeApi = api();
  if (nodeApi == nullptr) return std::nullopt;
  ArkUI_LayoutConstraint* constraint = OH_ArkUI_LayoutConstraint_Create();
  if (constraint == nullptr) return std::nullopt;
  const float scale = density > 0 ? density : 1.0f;
  const int32_t large = 100000;
  int32_t maxW = widthMode == NLMeasureUndefined ? large : static_cast<int32_t>(std::ceil(std::max(0.0f, width) * scale));
  int32_t minW = widthMode == NLMeasureExactly ? maxW : 0;
  int32_t maxH = heightMode == NLMeasureUndefined ? large : static_cast<int32_t>(std::ceil(std::max(0.0f, height) * scale));
  int32_t minH = heightMode == NLMeasureExactly ? maxH : 0;
  OH_ArkUI_LayoutConstraint_SetMinWidth(constraint, minW);
  OH_ArkUI_LayoutConstraint_SetMaxWidth(constraint, maxW);
  OH_ArkUI_LayoutConstraint_SetMinHeight(constraint, minH);
  OH_ArkUI_LayoutConstraint_SetMaxHeight(constraint, maxH);
  OH_ArkUI_LayoutConstraint_SetPercentReferenceWidth(constraint, maxW);
  OH_ArkUI_LayoutConstraint_SetPercentReferenceHeight(constraint, maxH);
  // applyFrame sets NODE_WIDTH/NODE_HEIGHT to the last frame, and ArkUI resolves
  // those explicit dimensions over the content size when measureNode runs. Clear
  // them for the intrinsic measurement and restore the applied frame until the
  // next layout applies its own frame; otherwise a re-measured label keeps its
  // previous height and Yoga adds padding again on every update (HMR drift).
  detail::reset(node, NODE_WIDTH);
  detail::reset(node, NODE_HEIGHT);
  int32_t result = nodeApi->measureNode(node, constraint);
  OH_ArkUI_LayoutConstraint_Dispose(constraint);
  if (hasFrame) {
    detail::setWidthHeight(node, layoutFrame.width, layoutFrame.height);
  }
  if (result != 0) return std::nullopt;
  ArkUI_IntSize size = nodeApi->getMeasuredSize(node);
  double w = static_cast<double>(size.width) / scale;
  double h = static_cast<double>(size.height) / scale;
  if (widthMode == NLMeasureExactly) w = width;
  if (heightMode == NLMeasureExactly) h = height;
  return Size{w, h};
}

double ViewState::measureNow(float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
  if (!measure) return 0;
  Size size = measure(width, widthMode, height, heightMode);
  return size.height;
}

void ViewState::ensureTouchEvents() {
  if (node == nullptr) return;
  if (gestures.empty()) return;
  installRendererEventReceiver();
  api()->registerNodeEvent(node, NODE_TOUCH_EVENT, 0, this);
}

// ---------------------------------------------------------------------------
// Event dispatch
// ---------------------------------------------------------------------------

void dispatchNodeEvent(ArkUI_NodeEvent* event) {
  if (event == nullptr) return;
  auto* nodeApi = api();
  if (nodeApi == nullptr) return;
  ArkUI_NodeHandle node = OH_ArkUI_NodeEvent_GetNodeHandle(event);
  if (node == nullptr) return;
  auto* state = static_cast<ViewState*>(nodeApi->getUserData(node));
  if (state == nullptr) return;
  auto type = OH_ArkUI_NodeEvent_GetEventType(event);
  switch (type) {
    case NODE_TOUCH_EVENT: {
      auto* input = OH_ArkUI_NodeEvent_GetInputEvent(event);
      if (input != nullptr && state->owner != nullptr) {
        state->owner->handleTouch(input);
      }
      break;
    }
    case NODE_TEXT_INPUT_ON_CHANGE:
    case NODE_TEXT_AREA_ON_CHANGE: {
      std::string value;
      if (auto* async = OH_ArkUI_NodeEvent_GetStringAsyncEvent(event)) {
        if (async->pStr != nullptr) value = async->pStr;
      }
      if (auto* input = dynamic_cast<HybridTextInput*>(state->owner)) {
        input->handleTextChange(value);
      }
      break;
    }
    case NODE_ON_FOCUS:
    case NODE_ON_BLUR: {
      if (auto* input = dynamic_cast<HybridTextInput*>(state->owner)) {
        input->handleFocus(type == NODE_ON_FOCUS);
      }
      break;
    }
    case NODE_TEXT_INPUT_ON_TEXT_SELECTION_CHANGE:
    case NODE_TEXT_AREA_ON_TEXT_SELECTION_CHANGE: {
      if (auto* component = OH_ArkUI_NodeEvent_GetNodeComponentEvent(event)) {
        if (auto* input = dynamic_cast<HybridTextInput*>(state->owner)) {
          input->handleSelectionChange(component->data[0].i32, component->data[1].i32);
        }
      }
      break;
    }
    case NODE_REFRESH_ON_REFRESH: {
      if (auto* list = dynamic_cast<HybridListView*>(state->owner)) {
        list->triggerRefresh();
      }
      break;
    }
    case NODE_SCROLL_EVENT_ON_SCROLL: {
      if (auto* component = OH_ArkUI_NodeEvent_GetNodeComponentEvent(event)) {
        if (state->owner != nullptr) {
          state->owner->handleScroll(component->data[0].f32, component->data[1].f32);
        }
      }
      break;
    }
    case NODE_ON_CLICK: {
      if (state->onClick) {
        auto callback = state->onClick;
        callback();
      }
      break;
    }
    default:
      break;
  }
}

// ---------------------------------------------------------------------------
// HybridView
// ---------------------------------------------------------------------------

HybridView::HybridView(ArkUI_NodeType nodeType) {
  _state = std::make_shared<ViewState>();
  _state->initialize(nodeType, this);
}

HybridView::HybridView(std::shared_ptr<ViewState> state) : _state(std::move(state)) {
  if (_state) _state->owner = this;
}

HybridView::~HybridView() {
  if (_state && _state->owner == this) {
    _state->destroy();
  }
}

std::shared_ptr<HybridViewSpec> HybridView::sharedSpec() {
  auto strong = shared();
  return std::dynamic_pointer_cast<HybridViewSpec>(strong);
}

std::optional<std::shared_ptr<HybridViewSpec>> HybridView::getParent() {
  if (!_state) return std::nullopt;
  if (auto parent = _state->parent.lock()) {
    return std::static_pointer_cast<HybridViewSpec>(parent);
  }
  return std::nullopt;
}

EdgeInsets HybridView::getSafeAreaInsets() {
  EdgeInsets result{0, 0, 0, 0};
  if (!_state) return result;
  if (_state->parent.lock() != nullptr) {
    // Only the root view has window safe area insets; nested views can still be
    // clipped by the window edges.
    double top = ::margelo::nitro::harmony_runtime::safeAreaTop();
    double right = ::margelo::nitro::harmony_runtime::safeAreaRight();
    double bottom = ::margelo::nitro::harmony_runtime::safeAreaBottom();
    double left = ::margelo::nitro::harmony_runtime::safeAreaLeft();
    double windowX = _state->layoutFrame.x;
    double windowY = _state->layoutFrame.y;
    auto current = _state;
    while (auto parent = current->parent.lock()) {
      windowX += parent->viewState()->layoutFrame.x;
      windowY += parent->viewState()->layoutFrame.y;
      current = parent->viewState();
    }
    auto viewport = ::margelo::nitro::harmony_runtime::viewportSize();
    result.top = std::max(0.0, top - windowY);
    result.left = std::max(0.0, left - windowX);
    result.right = std::max(0.0, right - (viewport.width - windowX - _state->layoutFrame.width));
    result.bottom = std::max(0.0, bottom - (viewport.height - windowY - _state->layoutFrame.height));
    auto selfSpec = std::dynamic_pointer_cast<HybridViewSpec>(shared());
    if (auto p = _state->parent.lock(); p && selfSpec) {
      EdgeInsets extra = p->additionalSafeAreaInsets(selfSpec);
      result.top += extra.top;
      result.right += extra.right;
      result.bottom += extra.bottom;
      result.left += extra.left;
    }
    return result;
  }
  result.top = ::margelo::nitro::harmony_runtime::safeAreaTop();
  result.right = ::margelo::nitro::harmony_runtime::safeAreaRight();
  result.bottom = ::margelo::nitro::harmony_runtime::safeAreaBottom();
  result.left = ::margelo::nitro::harmony_runtime::safeAreaLeft();
  return result;
}

double HybridView::getLayoutNodePtr() {
  uintptr_t bits = reinterpret_cast<uintptr_t>(_state ? _state->layoutNode : nullptr);
  return std::bit_cast<double>(bits);
}

bool HybridView::getClipsToBounds() {
  return _state->clipsToBounds;
}

void HybridView::setClipsToBounds(bool clipsToBounds) {
  _state->clipsToBounds = clipsToBounds;
  _state->applyClipping();
}

std::optional<double> HybridView::getBackgroundColor() {
  return _state->backgroundColor;
}

double HybridView::getOpacity() {
  return _state->opacity;
}

void HybridView::setOpacity(double opacity) {
  animateViewRecord(*_state);
  _state->opacity = opacity;
  detail::setFloat(_state->node, NODE_OPACITY, static_cast<float>(opacity));
}

std::optional<double> HybridView::getBorderWidth() {
  return _state->borderWidth;
}

void HybridView::setBorderWidth(const std::optional<double>& borderWidth) {
  animateViewRecord(*_state);
  _state->borderWidth = borderWidth;
  _state->applyStyle();
}

std::optional<double> HybridView::getBorderColor() {
  return _state->borderColor;
}

double HybridView::getCornerRadius() {
  return _state->cornerRadius;
}

void HybridView::setCornerRadius(double cornerRadius) {
  animateViewRecord(*_state);
  _state->cornerRadius = cornerRadius;
  _state->applyStyle();
}

std::vector<Corner> HybridView::getMaskedCorners() {
  return _state->maskedCorners;
}

void HybridView::setMaskedCorners(const std::vector<Corner>& maskedCorners) {
  _state->maskedCorners = maskedCorners;
  _state->applyStyle();
}

CornerCurve HybridView::getCornerCurve() {
  return _state->cornerCurve;
}

void HybridView::setCornerCurve(CornerCurve cornerCurve) {
  _state->cornerCurve = cornerCurve;
}

Point3D HybridView::getTranslation() {
  return _state->translation;
}

Point3D HybridView::getScale() {
  return _state->scale;
}

double HybridView::getRotation() {
  return _state->rotation;
}

bool HybridView::getIsUserInteractionEnabled() {
  return _state->userInteractionEnabled;
}

void HybridView::setIsUserInteractionEnabled(bool isUserInteractionEnabled) {
  _state->userInteractionEnabled = isUserInteractionEnabled;
  detail::setInt(_state->node, NODE_ENABLED, isUserInteractionEnabled ? 1 : 0);
}

void HybridView::setBackgroundColor(const std::optional<double>& color) {
  animateViewRecord(*_state);
  _state->backgroundColor = color;
  _state->applyStyle();
}

void HybridView::setHidden(bool hidden) {
  if (_state->hidden == hidden) return;
  _state->hidden = hidden;
  detail::setInt(_state->node, NODE_VISIBILITY, hidden ? ARKUI_VISIBILITY_NONE : ARKUI_VISIBILITY_VISIBLE);
}

void HybridView::setBorderColor(const std::optional<double>& color) {
  animateViewRecord(*_state);
  if (color.has_value()) {
    (void)detail::colorToArgb(*color);
  }
  _state->borderColor = color;
  _state->applyStyle();
}

void HybridView::setTranslation(double x, double y, double z) {
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
    throw std::runtime_error("Translation must contain finite numbers.");
  }
  animateViewRecord(*_state);
  _state->translation = Point3D{x, y, z};
  _state->applyTransform();
}

void HybridView::setScale(double x, double y, double z) {
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
    throw std::runtime_error("Scale must contain finite numbers.");
  }
  animateViewRecord(*_state);
  _state->scale = Point3D{x, y, z};
  _state->applyTransform();
}

void HybridView::setRotation(double degrees) {
  if (!std::isfinite(degrees)) {
    throw std::runtime_error("Rotation must be a finite number.");
  }
  animateViewRecord(*_state);
  _state->rotation = degrees;
  _state->applyTransform();
}

Frame HybridView::getFrame() {
  return _state->layoutFrame;
}

Frame HybridView::getFrameInWindow() {
  Frame result = _state->layoutFrame;
  auto current = _state;
  while (auto parent = current->parent.lock()) {
    const Frame& parentFrame = parent->viewState()->layoutFrame;
    result.x += parentFrame.x;
    result.y += parentFrame.y;
    current = parent->viewState();
  }
  return result;
}

void HybridView::setFrame(const Frame& frame) {
  if (!_state) return;
  animateViewRecord(*_state);
  _state->applyFrame(frame);
}

void HybridView::onAppended(const std::shared_ptr<HybridViewSpec>& child) {
  auto childView = std::dynamic_pointer_cast<HybridView>(child);
  if (!childView || !childView->_state) {
    throw std::runtime_error("Cannot append a view without a Harmony native node.");
  }
  auto self = std::dynamic_pointer_cast<HybridView>(shared());
  childView->_state->parent = self;
  if (auto oldParent = api()->getParent(childView->_state->node)) {
    api()->removeChild(oldParent, childView->_state->node);
  }
  api()->addChild(_state->node, childView->_state->node);
}

void HybridView::onRemoved(const std::shared_ptr<HybridViewSpec>& child) {
  auto childView = std::dynamic_pointer_cast<HybridView>(child);
  if (!childView || !childView->_state) return;
  if (api()->getParent(childView->_state->node) == _state->node) {
    api()->removeChild(_state->node, childView->_state->node);
  }
  childView->_state->parent.reset();
}

void HybridView::appendChild(const std::shared_ptr<HybridViewSpec>& child) {
  onAppended(child);
}

void HybridView::insertBefore(const std::shared_ptr<HybridViewSpec>& child, const std::shared_ptr<HybridViewSpec>& beforeChild) {
  if (child == beforeChild) return;
  auto childView = std::dynamic_pointer_cast<HybridView>(child);
  auto beforeView = std::dynamic_pointer_cast<HybridView>(beforeChild);
  if (!childView || !beforeView) throw std::runtime_error("Cannot insert an unknown view.");
  auto self = std::dynamic_pointer_cast<HybridView>(shared());
  childView->_state->parent = self;
  if (auto oldParent = api()->getParent(childView->_state->node)) {
    api()->removeChild(oldParent, childView->_state->node);
  }
  api()->insertChildBefore(_state->node, childView->_state->node, beforeView->_state->node);
}

void HybridView::removeChild(const std::shared_ptr<HybridViewSpec>& child) {
  onRemoved(child);
}

void HybridView::afterUpdate() {
  _state->applyStyle();
}

void HybridView::setGestureRecognizers(const std::optional<std::vector<std::shared_ptr<HybridGestureRecognizerSpec>>>& gestureRecognizers) {
  // Cancel old recognizers.
  for (auto& old : _state->gestures) {
    if (auto gesture = std::dynamic_pointer_cast<HybridGestureRecognizer>(old)) {
      gesture->reset();
    }
  }
  _state->gestures.clear();
  if (gestureRecognizers.has_value()) {
    _state->gestures = *gestureRecognizers;
  }
  for (auto& entry : _state->gestures) {
    if (auto gesture = std::dynamic_pointer_cast<HybridGestureRecognizer>(entry)) {
      gesture->reset();
    }
  }
  if (!_state->gestures.empty()) {
    _state->ensureTouchEvents();
  } else if (_state->node != nullptr) {
    api()->unregisterNodeEvent(_state->node, NODE_TOUCH_EVENT);
  }
}

std::shared_ptr<HybridAnimatorSpec> HybridView::animate(double duration, AnimationCurve curve, const Callback<void()>& animations) {
  return HybridAnimator::capture(duration, curve, std::nullopt, animations);
}

std::shared_ptr<HybridAnimatorSpec> HybridView::animateSpring(double duration, double dampingRatio, const Callback<void()>& animations) {
  return HybridAnimator::capture(duration, AnimationCurve::LINEAR, dampingRatio, animations);
}

void HybridView::handleTouch(const ArkUI_UIInputEvent* event) {
  if (!_state || _state->gestures.empty() || !_state->userInteractionEnabled) return;
  int32_t action = OH_ArkUI_UIInputEvent_GetAction(event);
  double density = _state->density > 0 ? _state->density : 1.0;
  double x = static_cast<double>(OH_ArkUI_PointerEvent_GetX(event)) / density;
  double y = static_cast<double>(OH_ArkUI_PointerEvent_GetY(event)) / density;
  double time = ::margelo::nitro::harmony_runtime::monotonicTimeMilliseconds();
  auto gestures = _state->gestures;
  for (auto& entry : gestures) {
    auto gesture = std::dynamic_pointer_cast<HybridGestureRecognizer>(entry);
    if (!gesture) continue;
    switch (action) {
      case UI_TOUCH_EVENT_ACTION_DOWN:
        gesture->onTouchDown(*_state, x, y, time);
        break;
      case UI_TOUCH_EVENT_ACTION_MOVE:
        gesture->onTouchMove(*_state, x, y, time);
        break;
      case UI_TOUCH_EVENT_ACTION_UP:
        gesture->onTouchUp(*_state, x, y, time);
        break;
      case UI_TOUCH_EVENT_ACTION_CANCEL:
      default:
        gesture->onTouchCancel(*_state, x, y, time);
        break;
    }
  }
}

void HybridView::emitSafeAreaIfNeeded() {}

void HybridView::setOnClick(std::function<void()> callback) {
  if (!_state || _state->node == nullptr) return;
  _state->onClick = std::move(callback);
  if (_state->onClick && !_state->clickRegistered) {
    api()->registerNodeEvent(_state->node, NODE_ON_CLICK, 0, _state.get());
    _state->clickRegistered = true;
  }
}

// ---------------------------------------------------------------------------
// HybridContainerView
// ---------------------------------------------------------------------------

HybridContainerView::HybridContainerView() : HybridView(ARKUI_NODE_STACK) {}

void HybridContainerView::setBackgroundGradient(const LinearGradientOptions& gradient) {
  _gradient = gradient;
  if (gradient.colors.empty()) return;
  std::vector<uint32_t> colors;
  colors.reserve(gradient.colors.size());
  for (double color : gradient.colors) colors.push_back(detail::colorToArgb(color));
  std::vector<float> stops;
  if (gradient.locations.has_value() && gradient.locations->size() == gradient.colors.size()) {
    stops.reserve(gradient.locations->size());
    for (double loc : *gradient.locations) {
      double clamped = std::isfinite(loc) ? std::clamp(loc, 0.0, 1.0) : 0.0;
      stops.push_back(static_cast<float>(clamped));
    }
  } else {
    stops.resize(colors.size());
    for (size_t i = 0; i < colors.size(); ++i) {
      stops[i] = colors.size() == 1 ? 0.0f : static_cast<float>(i) / static_cast<float>(colors.size() - 1);
    }
  }
  ArkUI_ColorStop colorStop{};
  colorStop.colors = colors.data();
  colorStop.stops = stops.data();
  colorStop.size = static_cast<int>(colors.size());
  ArkUI_NumberValue values[3]{};
  double angle = 180.0;
  if (gradient.start.has_value() && gradient.end.has_value()) {
    double dx = gradient.end->x - gradient.start->x;
    double dy = gradient.end->y - gradient.start->y;
    angle = std::atan2(dx, -dy) * 180.0 / 3.14159265358979323846;
    if (angle < 0) angle += 360.0;
  }
  values[0].f32 = static_cast<float>(angle);
  values[1].i32 = ARKUI_LINEAR_GRADIENT_DIRECTION_CUSTOM;
  values[2].i32 = 0;
  ArkUI_AttributeItem item{};
  item.value = values;
  item.size = 3;
  item.object = &colorStop;
  api()->setAttribute(_state->node, NODE_LINEAR_GRADIENT, &item);
  // A gradient replaces the solid fill.
  _state->backgroundColor.reset();
  detail::reset(_state->node, NODE_BACKGROUND_COLOR);
}

void HybridContainerView::setBoxShadows(const std::vector<BoxShadowOptions>& shadows) {
  _shadows = shadows;
  detail::reset(_state->node, NODE_SHADOW);
  detail::reset(_state->node, NODE_CUSTOM_SHADOW);
  if (shadows.empty()) return;
  // ArkUI custom shadows render a single outer shadow. Use the first outer
  // shadow (the first entry is frontmost); inset and additional shadows are
  // not representable and stay documented as a platform limitation.
  const BoxShadowOptions* outer = nullptr;
  for (const auto& shadow : shadows) {
    if (!shadow.inset) {
      outer = &shadow;
      break;
    }
  }
  if (outer == nullptr) return;
  double density = _state->density > 0 ? _state->density : 1.0;
  detail::applyCustomShadow(_state->node, static_cast<float>(density), outer->blurRadius, outer->offsetX, outer->offsetY,
                             outer->color, true);
}

// ---------------------------------------------------------------------------
// HybridLabel
// ---------------------------------------------------------------------------

HybridLabel::HybridLabel() : HybridView(ARKUI_NODE_TEXT) {
  detail::setString(_state->node, NODE_TEXT_CONTENT, "");
  detail::setUint(_state->node, NODE_FONT_COLOR, detail::colorToArgb(_color));
  detail::setFloat(_state->node, NODE_FONT_SIZE, static_cast<float>(_fontSize));
  detail::setInt(_state->node, NODE_FONT_WEIGHT, ARKUI_FONT_WEIGHT_W400);
  detail::setInt(_state->node, NODE_TEXT_ALIGN, ARKUI_TEXT_ALIGNMENT_START);
  detail::setInt(_state->node, NODE_TEXT_OVERFLOW, ARKUI_TEXT_OVERFLOW_ELLIPSIS);
  _state->setMeasure([this](float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
    return measureLabel(width, widthMode, height, heightMode);
  });
}

std::shared_ptr<HybridLabel> HybridLabel::constructor() {
  return std::make_shared<HybridLabel>();
}

std::optional<std::string> HybridLabel::getText() { return _text; }

void HybridLabel::setText(const std::optional<std::string>& text) {
  _text = text;
  _dirtyAttributes = true;
  if (text.has_value()) {
    detail::setString(_state->node, NODE_TEXT_CONTENT, *text);
  } else {
    detail::setString(_state->node, NODE_TEXT_CONTENT, "");
  }
  NLMarkDirty(_state->layoutNode);
}

double HybridLabel::getColor() { return _color; }

void HybridLabel::setColor(double color) {
  (void)detail::colorToArgb(color);
  _color = color;
  detail::setUint(_state->node, NODE_FONT_COLOR, detail::colorToArgb(color));
}

double HybridLabel::getFontSize() { return _fontSize; }

void HybridLabel::setFontSize(double fontSize) {
  if (!std::isfinite(fontSize) || fontSize <= 0) {
    throw std::runtime_error("fontSize must be positive and finite.");
  }
  _fontSize = fontSize;
  detail::setFloat(_state->node, NODE_FONT_SIZE, static_cast<float>(fontSize));
  NLMarkDirty(_state->layoutNode);
}

FontWeight HybridLabel::getFontWeight() { return _fontWeight; }

void HybridLabel::setFontWeight(FontWeight fontWeight) {
  _fontWeight = fontWeight;
  int32_t weight = ARKUI_FONT_WEIGHT_W400;
  switch (fontWeight) {
    case FontWeight::MEDIUM: weight = ARKUI_FONT_WEIGHT_W500; break;
    case FontWeight::SEMIBOLD: weight = ARKUI_FONT_WEIGHT_W600; break;
    case FontWeight::BOLD: weight = ARKUI_FONT_WEIGHT_W700; break;
    default: weight = ARKUI_FONT_WEIGHT_W400; break;
  }
  detail::setInt(_state->node, NODE_FONT_WEIGHT, weight);
  NLMarkDirty(_state->layoutNode);
}

std::optional<std::string> HybridLabel::getFont() { return _font; }

void HybridLabel::setFont(const std::optional<std::string>& font) {
  _font = font;
  if (font.has_value()) {
    // Make sure the bundled font file is registered with ArkUI before the text
    // node asks for that family; otherwise ArkUI falls back to the system font.
    ensureFontFamily(*font);
    detail::setString(_state->node, NODE_FONT_FAMILY, *font);
  } else {
    detail::reset(_state->node, NODE_FONT_FAMILY);
  }
  NLMarkDirty(_state->layoutNode);
}

std::optional<double> HybridLabel::getLineHeight() { return _lineHeight; }

void HybridLabel::setLineHeight(const std::optional<double>& lineHeight) {
  if (lineHeight.has_value() && (!std::isfinite(*lineHeight) || *lineHeight <= 0)) {
    throw std::runtime_error("lineHeight must be positive and finite.");
  }
  _lineHeight = lineHeight;
  if (lineHeight.has_value()) {
    detail::setFloat(_state->node, NODE_TEXT_LINE_HEIGHT, static_cast<float>(*lineHeight));
  } else {
    detail::reset(_state->node, NODE_TEXT_LINE_HEIGHT);
  }
  NLMarkDirty(_state->layoutNode);
}

std::optional<TextAlignment> HybridLabel::getTextAlign() { return _textAlign; }

void HybridLabel::setTextAlign(const std::optional<TextAlignment>& textAlign) {
  _textAlign = textAlign;
  int32_t align = ARKUI_TEXT_ALIGNMENT_START;
  if (textAlign.has_value()) {
    switch (*textAlign) {
      case TextAlignment::CENTER: align = ARKUI_TEXT_ALIGNMENT_CENTER; break;
      case TextAlignment::END: align = ARKUI_TEXT_ALIGNMENT_END; break;
      case TextAlignment::JUSTIFY: align = ARKUI_TEXT_ALIGNMENT_JUSTIFY; break;
      default: align = ARKUI_TEXT_ALIGNMENT_START; break;
    }
  }
  detail::setInt(_state->node, NODE_TEXT_ALIGN, align);
}

double HybridLabel::getNumberOfLines() { return _numberOfLines; }

void HybridLabel::setNumberOfLines(double numberOfLines) {
  if (!std::isfinite(numberOfLines) || numberOfLines < 0 || std::floor(numberOfLines) != numberOfLines) {
    throw std::runtime_error("numberOfLines must be a nonnegative integer.");
  }
  _numberOfLines = numberOfLines;
  if (numberOfLines > 0) {
    detail::setInt(_state->node, NODE_TEXT_MAX_LINES, static_cast<int32_t>(numberOfLines));
  } else {
    detail::reset(_state->node, NODE_TEXT_MAX_LINES);
  }
  NLMarkDirty(_state->layoutNode);
}

EllipsizeMode HybridLabel::getEllipsizeMode() { return _ellipsizeMode; }

void HybridLabel::setEllipsizeMode(EllipsizeMode ellipsizeMode) {
  _ellipsizeMode = ellipsizeMode;
  detail::setInt(_state->node, NODE_TEXT_OVERFLOW,
                 ellipsizeMode == EllipsizeMode::TAIL ? ARKUI_TEXT_OVERFLOW_ELLIPSIS : ARKUI_TEXT_OVERFLOW_CLIP);
}

void HybridLabel::afterUpdate() {
  HybridView::afterUpdate();
  if (_dirtyAttributes) {
    applyLabelAttributes();
    _dirtyAttributes = false;
  }
}

void HybridLabel::applyLabelAttributes() {
  detail::setString(_state->node, NODE_TEXT_CONTENT, _text.value_or(""));
}

Size HybridLabel::measureLabel(float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
  if (auto measured = _state->measureIntrinsic(width, widthMode, height, heightMode)) {
    if (measured->width > 0 && measured->height > 0) return *measured;
  }
  // Fallback estimate using the current text.
  std::string text = _text.value_or("");
  double fontSize = _fontSize;
  double lineHeight = _lineHeight.value_or(fontSize * 1.32);
  double naturalWidth = 0;
  double lines = 1;
  size_t start = 0;
  while (start <= text.size()) {
    size_t newline = text.find('\n', start);
    size_t end = newline == std::string::npos ? text.size() : newline;
    double lineWidth = static_cast<double>(end - start) * fontSize * 0.58;
    naturalWidth = std::max(naturalWidth, lineWidth);
    if (widthMode != NLMeasureUndefined && width > 0) {
      lines += std::max(0.0, std::ceil(lineWidth / width) - 1);
    }
    if (newline == std::string::npos) break;
    start = newline + 1;
    lines += 1;
  }
  if (_numberOfLines > 0) lines = std::min(lines, _numberOfLines);
  double resultWidth = widthMode == NLMeasureExactly ? width : (widthMode == NLMeasureAtMost ? std::min(naturalWidth, static_cast<double>(width)) : naturalWidth);
  double resultHeight = heightMode == NLMeasureExactly ? height : lines * lineHeight;
  if (heightMode == NLMeasureAtMost) resultHeight = std::min(resultHeight, static_cast<double>(height));
  return Size{std::max(0.0, resultWidth), std::max(0.0, resultHeight)};
}

// ---------------------------------------------------------------------------
// ScrollView / ScrollViewContent / MaskedView
// ---------------------------------------------------------------------------

HybridScrollView::HybridScrollView() : HybridView(ARKUI_NODE_SCROLL) {
  applyScrollAttributes();
}

std::shared_ptr<HybridScrollView> HybridScrollView::constructor() {
  return std::make_shared<HybridScrollView>();
}

void HybridScrollView::applyScrollAttributes() {
  if (!_state || _state->node == nullptr) return;
  detail::setInt(_state->node, NODE_SCROLL_SCROLL_DIRECTION, ARKUI_SCROLL_DIRECTION_VERTICAL);
  detail::setInt(_state->node, NODE_SCROLL_ENABLE_SCROLL_INTERACTION, 1);
  const bool showsBars = _showsVertical || _showsHorizontal;
  detail::setInt(_state->node, NODE_SCROLL_BAR_DISPLAY_MODE,
                 showsBars ? ARKUI_SCROLL_BAR_DISPLAY_MODE_AUTO : ARKUI_SCROLL_BAR_DISPLAY_MODE_OFF);
  double top = 0.0;
  double bottom = 0.0;
  if (_behavior != ContentInsetAdjustmentBehavior::NEVER) {
    // Mirrors UIScrollView's contentInsetAdjustmentBehavior: automatic and
    // scrollableAxes inset the content from the window safe area when the scroll
    // view reaches into it; always does so regardless of position.
    const EdgeInsets insets = getSafeAreaInsets();
    top = std::max(0.0, insets.top);
    bottom = std::max(0.0, insets.bottom);
  }
  detail::setFloat(_state->node, NODE_SCROLL_CONTENT_START_OFFSET, static_cast<float>(top));
  detail::setFloat(_state->node, NODE_SCROLL_CONTENT_END_OFFSET, static_cast<float>(bottom));
}

void HybridScrollView::setFrame(const Frame& frame) {
  HybridView::setFrame(frame);
  applyScrollAttributes();
}

bool HybridScrollView::getShowsVerticalScrollIndicator() { return _showsVertical; }
void HybridScrollView::setShowsVerticalScrollIndicator(bool value) {
  _showsVertical = value;
  applyScrollAttributes();
}
bool HybridScrollView::getShowsHorizontalScrollIndicator() { return _showsHorizontal; }
void HybridScrollView::setShowsHorizontalScrollIndicator(bool value) {
  _showsHorizontal = value;
  applyScrollAttributes();
}
ContentInsetAdjustmentBehavior HybridScrollView::getContentInsetAdjustmentBehavior() { return _behavior; }
void HybridScrollView::setContentInsetAdjustmentBehavior(ContentInsetAdjustmentBehavior value) {
  _behavior = value;
  applyScrollAttributes();
}
std::optional<bool> HybridScrollView::getIsNestedScrollingEnabled() { return _nested; }
void HybridScrollView::setIsNestedScrollingEnabled(const std::optional<bool>& value) { _nested = value; }

bool HybridScrollView::acceptsChild(const std::shared_ptr<HybridViewSpec>& child) {
  return std::dynamic_pointer_cast<HybridScrollViewContent>(child) != nullptr;
}

HybridScrollViewContent::HybridScrollViewContent() : HybridView(ARKUI_NODE_STACK) {}
std::shared_ptr<HybridScrollViewContent> HybridScrollViewContent::constructor() {
  return std::make_shared<HybridScrollViewContent>();
}

HybridMaskedView::HybridMaskedView() : HybridView(ARKUI_NODE_STACK) {}

HybridMaskedView::~HybridMaskedView() { clearMaskClipOption(); }

void HybridMaskedView::clearMaskClipOption() {
  if (_maskClipOption != nullptr) {
    OH_ArkUI_RenderNodeUtils_DisposeRenderNodeClipOption(_maskClipOption);
    _maskClipOption = nullptr;
  }
  if (_maskShapeOption != nullptr) {
    OH_ArkUI_RenderNodeUtils_DisposeRoundRectShapeOption(_maskShapeOption);
    _maskShapeOption = nullptr;
  }
}

std::shared_ptr<HybridMaskedView> HybridMaskedView::constructor() {
  return std::make_shared<HybridMaskedView>();
}

void HybridMaskedView::appendChild(const std::shared_ptr<HybridViewSpec>& child) {
  HybridView::appendChild(child);
  scheduleMaskUpdate();
}

void HybridMaskedView::insertBefore(const std::shared_ptr<HybridViewSpec>& child, const std::shared_ptr<HybridViewSpec>& beforeChild) {
  HybridView::insertBefore(child, beforeChild);
  scheduleMaskUpdate();
}

void HybridMaskedView::removeChild(const std::shared_ptr<HybridViewSpec>& child) {
  HybridView::removeChild(child);
  auto childView = std::dynamic_pointer_cast<HybridView>(child);
  if (childView && childView->viewState() && childView->viewState()->node == _maskChildNode) {
    _maskChildNode = nullptr;
  }
  scheduleMaskUpdate();
}

void HybridMaskedView::afterUpdate() {
  HybridView::afterUpdate();
  scheduleMaskUpdate();
}

void HybridMaskedView::setFrame(const Frame& frame) {
  HybridView::setFrame(frame);
  scheduleMaskUpdate();
}

void HybridMaskedView::scheduleMaskUpdate() {
  if (_maskUpdateScheduled) return;
  _maskUpdateScheduled = true;
  auto weak = std::weak_ptr<HybridMaskedView>(std::dynamic_pointer_cast<HybridMaskedView>(shared()));
  ::margelo::nitro::harmony_runtime::postToMainThread([weak]() {
    if (auto self = weak.lock()) {
      self->_maskUpdateScheduled = false;
      self->updateMask();
    }
  });
}

namespace {

struct MaskShape {
  bool found = false;
  double x = 0;
  double y = 0;
  double width = 0;
  double height = 0;
  double cornerRadius = 0;
  std::vector<Corner> maskedCorners;
};

bool visitMaskShape(ArkUI_NodeHandle node, double baseX, double baseY, MaskShape& out) {
  auto* nodeApi = api();
  if (node == nullptr || nodeApi == nullptr) return false;
  auto* state = static_cast<ViewState*>(nodeApi->getUserData(node));
  double x = baseX;
  double y = baseY;
  double w = 0;
  double h = 0;
  if (state != nullptr) {
    x += state->layoutFrame.x;
    y += state->layoutFrame.y;
    w = state->layoutFrame.width;
    h = state->layoutFrame.height;
    if (state->backgroundColor.has_value() && w > 0 && h > 0) {
      uint32_t argb = detail::colorToArgb(*state->backgroundColor);
      if ((argb >> 24) != 0) {
        out.found = true;
        out.x = x;
        out.y = y;
        out.width = w;
        out.height = h;
        out.cornerRadius = state->cornerRadius;
        out.maskedCorners = state->maskedCorners;
        return true;
      }
    }
  }
  for (int32_t i = 0; i < 256; ++i) {
    ArkUI_NodeHandle child = nullptr;
    if (OH_ArkUI_NodeUtils_GetChildWithExpandMode(node, i, &child, 0) != 0 || child == nullptr) break;
    if (visitMaskShape(child, x, y, out)) return true;
  }
  return false;
}

} // namespace

void HybridMaskedView::updateMask() {
  auto* nodeApi = api();
  if (_state == nullptr || _state->node == nullptr || nodeApi == nullptr) return;
  ArkUI_NodeHandle maskNode = nullptr;
  if (OH_ArkUI_NodeUtils_GetChildWithExpandMode(_state->node, 0, &maskNode, 0) != 0) maskNode = nullptr;
  if (maskNode != _maskChildNode) {
    _maskChildNode = maskNode;
    _maskHiddenApplied = false;
  }
  if (maskNode == nullptr) {
    clearMaskClipOption();
    detail::reset(_state->node, NODE_CLIP_SHAPE);
    return;
  }
  auto* maskState = static_cast<ViewState*>(nodeApi->getUserData(maskNode));
  if (maskState != nullptr && !_maskHiddenApplied) {
    // The first child is the mask source. It only supplies alpha and must not
    // be drawn or receive touches.
    maskState->hidden = true;
    detail::setInt(maskNode, NODE_VISIBILITY, ARKUI_VISIBILITY_NONE);
    _maskHiddenApplied = true;
  }
  MaskShape shape;
  visitMaskShape(maskNode, 0, 0, shape);
  if (!shape.found) {
    // Arbitrary view/text alpha masks cannot be expressed by ArkUI shape masks.
    // Fall back to clipping the content at the view bounds.
    clearMaskClipOption();
    detail::reset(_state->node, NODE_CLIP_SHAPE);
    return;
  }
  double radius = std::max(0.0, shape.cornerRadius);
  double maxRadius = std::min(shape.width, shape.height) / 2.0;
  radius = std::min(radius, maxRadius);
  auto hasCorner = [&shape](Corner corner) {
    return std::find(shape.maskedCorners.begin(), shape.maskedCorners.end(), corner) != shape.maskedCorners.end();
  };
  // NODE_CLIP_SHAPE's value array has no settable position; pass a positioned
  // round rectangle as a render node clip option instead. The attribute setter
  // converts clip option coordinates using the node's length unit (vp).
  const float x = static_cast<float>(shape.x);
  const float y = static_cast<float>(shape.y);
  const float width = static_cast<float>(shape.width);
  const float height = static_cast<float>(shape.height);
  const float cornerX = static_cast<float>(radius);
  const float cornerY = cornerX;
  clearMaskClipOption();
  ArkUI_RoundRectShapeOption* shapeOption = OH_ArkUI_RenderNodeUtils_CreateRoundRectShapeOption();
  if (shapeOption == nullptr) return;
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionEdgeValue(shapeOption, x, ARKUI_EDGE_DIRECTION_LEFT);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionEdgeValue(shapeOption, x + width, ARKUI_EDGE_DIRECTION_RIGHT);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionEdgeValue(shapeOption, y, ARKUI_EDGE_DIRECTION_TOP);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionEdgeValue(shapeOption, y + height, ARKUI_EDGE_DIRECTION_BOTTOM);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionCornerXY(shapeOption, hasCorner(Corner::TOPLEFT) ? cornerX : 0.0f,
                                                           hasCorner(Corner::TOPLEFT) ? cornerY : 0.0f,
                                                           ARKUI_CORNER_DIRECTION_TOP_LEFT);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionCornerXY(shapeOption, hasCorner(Corner::TOPRIGHT) ? cornerX : 0.0f,
                                                           hasCorner(Corner::TOPRIGHT) ? cornerY : 0.0f,
                                                           ARKUI_CORNER_DIRECTION_TOP_RIGHT);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionCornerXY(shapeOption, hasCorner(Corner::BOTTOMLEFT) ? cornerX : 0.0f,
                                                           hasCorner(Corner::BOTTOMLEFT) ? cornerY : 0.0f,
                                                           ARKUI_CORNER_DIRECTION_BOTTOM_LEFT);
  OH_ArkUI_RenderNodeUtils_SetRoundRectShapeOptionCornerXY(shapeOption, hasCorner(Corner::BOTTOMRIGHT) ? cornerX : 0.0f,
                                                           hasCorner(Corner::BOTTOMRIGHT) ? cornerY : 0.0f,
                                                           ARKUI_CORNER_DIRECTION_BOTTOM_RIGHT);
  ArkUI_RenderNodeClipOption* clip = OH_ArkUI_RenderNodeUtils_CreateRenderNodeClipOptionFromRoundRectShape(shapeOption);
  if (clip == nullptr) {
    OH_ArkUI_RenderNodeUtils_DisposeRoundRectShapeOption(shapeOption);
    return;
  }
  _maskShapeOption = shapeOption;
  _maskClipOption = clip;
  ArkUI_NumberValue values[1]{};
  values[0].i32 = ARKUI_CLIP_TYPE_RECTANGLE;
  ArkUI_AttributeItem item{};
  item.value = values;
  item.size = 1;
  item.object = clip;
  nodeApi->setAttribute(_state->node, NODE_CLIP_SHAPE, &item);
}

} // namespace margelo::nitro::renderer::harmony
