#pragma once

#include <arkui/native_interface.h>
#include <arkui/native_node.h>
#include <arkui/native_type.h>
#include <arkui/ui_input_event.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

// The Nitrogen HarmonyOS headers put their shared types (`Callback`, `Promise`,
// `ArrayBuffer`, ...) in `margelo::nitro::harmony` and import them into each
// package namespace. Parse them before Nitro core's same-named JSI types in
// `margelo::nitro` enter scope; the aliases below then keep that lookup
// unambiguous for the concrete HarmonyOS classes.
#include "NitroUIRendererTypes.hpp"
#include "NitroHarmonyTypes.hpp"
#include "HybridAnimatorSpec.hpp"
#include "HybridAppearanceSpec.hpp"
#include "HybridApplicationSpec.hpp"
#include "HybridContainerViewSpec.hpp"
#include "HybridFontsSpec.hpp"
#include "HybridGestureRecognizerSpec.hpp"
#include "HybridImageFactorySpec.hpp"
#include "HybridImageLoaderSpec.hpp"
#include "HybridImageSpec.hpp"
#include "HybridImageViewSpec.hpp"
#include "HybridKeyboardSpec.hpp"
#include "HybridLabelSpec.hpp"
#include "HybridListViewSpec.hpp"
#include "HybridLongPressGestureRecognizerSpec.hpp"
#include "HybridMaskedViewSpec.hpp"
#include "HybridPanGestureRecognizerSpec.hpp"
#include "HybridScreenSpec.hpp"
#include "HybridScrollViewContentSpec.hpp"
#include "HybridScrollViewSpec.hpp"
#include "HybridTapGestureRecognizerSpec.hpp"
#include "HybridTextInputSpec.hpp"
#include "HybridViewControllerSpec.hpp"
#include "HybridViewSpec.hpp"
#include "HybridWindowSceneSpec.hpp"
#include "HybridWindowSpec.hpp"

#include <NitroLayout/Layout.h>
#include <NitroModules/HybridObject.hpp>

#include "NitroHarmonyJsiBridge.hpp"
#include "NitroUIRendererJsiConverters.generated.hpp"

namespace margelo::nitro::renderer::harmony {

using namespace ::margelo::nitro::harmony;
using ::margelo::nitro::harmony::Callback;
using ::margelo::nitro::harmony::Promise;
using ::margelo::nitro::harmony::ArrayBuffer;
using ::margelo::nitro::harmony::AnyJSON;
using ::margelo::nitro::harmony::NullType;

class HybridView;
class HybridWindow;
class HybridViewController;
class HybridScreen;

namespace detail {

uint32_t colorToArgb(double color);
double argbToColor(uint32_t argb);
uint32_t rgba(double r, double g, double b, double a);

void setFloat(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, float value);
void setInt(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, int32_t value);
void setUint(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, uint32_t value);
void setString(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, const std::string& value);
void setFloats(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, const float* values, int32_t count);
void setUints(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute, const uint32_t* values, int32_t count);
void reset(ArkUI_NodeHandle node, ArkUI_NodeAttributeType attribute);
void setWidthHeight(ArkUI_NodeHandle node, double width, double height);

// Image sources are native files; convert an image instance to a path ArkUI can load.
std::string imageSourcePath(const std::shared_ptr<HybridImageSpec>& image);

} // namespace detail

struct ViewState {
  ArkUI_NodeHandle node = nullptr;
  NLNodeRef layoutNode = nullptr;
  HybridView* owner = nullptr;
  std::weak_ptr<HybridView> parent;
  float density = 1.0f;
  Frame layoutFrame{0, 0, 0, 0};
  std::optional<double> backgroundColor;
  double opacity = 1.0;
  std::optional<double> borderWidth;
  std::optional<double> borderColor;
  double cornerRadius = 0.0;
  std::vector<Corner> maskedCorners{Corner::TOPLEFT, Corner::TOPRIGHT, Corner::BOTTOMLEFT, Corner::BOTTOMRIGHT};
  CornerCurve cornerCurve = CornerCurve::CIRCULAR;
  Point3D translation{0, 0, 0};
  Point3D scale{1, 1, 1};
  double rotation = 0.0;
  bool clipsToBounds = false;
  bool userInteractionEnabled = true;
  bool hidden = false;
  bool attachedToContent = false;
  std::vector<std::shared_ptr<HybridGestureRecognizerSpec>> gestures;
  std::function<Size(float, NLConstraintMode, float, NLConstraintMode)> measure;
  std::function<void()> onClick;
  bool clickRegistered = false;
  bool eventReceiverInstalled = false;

  // gesture tracking state
  struct GestureTrack {
    double startX = 0;
    double startY = 0;
    double lastX = 0;
    double lastY = 0;
    double downTime = 0;
    uint64_t longPressTimer = 0;
    bool active = false;
    bool moved = false;
    double velocityX = 0;
    double velocityY = 0;
  };
  std::unordered_map<HybridGestureRecognizerSpec*, GestureTrack> tracks;

  ViewState() = default;
  ~ViewState();
  ViewState(const ViewState&) = delete;
  ViewState& operator=(const ViewState&) = delete;

  void initialize(ArkUI_NodeType nodeType, HybridView* viewOwner);
  void destroy();
  void applyFrame(const Frame& frame);
  void applyStyle();
  void applyTransform();
  void applyClipping();
  void setMeasure(std::function<Size(float, NLConstraintMode, float, NLConstraintMode)> fn);
  double measureNow(float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode);
  void ensureTouchEvents();
  void installEvents();
};

// Shared base concrete view implementation.
class HybridView : public virtual HybridViewSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridView, "renderer.View", void)

  explicit HybridView(ArkUI_NodeType nodeType = ARKUI_NODE_STACK);
  explicit HybridView(std::shared_ptr<ViewState> state);
  ~HybridView() override;

  std::shared_ptr<ViewState> viewState() const { return _state; }
  std::shared_ptr<HybridViewSpec> sharedSpec();

  std::optional<std::shared_ptr<HybridViewSpec>> getParent() override;
  EdgeInsets getSafeAreaInsets() override;
  double getLayoutNodePtr() override;
  bool getClipsToBounds() override;
  void setClipsToBounds(bool clipsToBounds) override;
  std::optional<double> getBackgroundColor() override;
  double getOpacity() override;
  void setOpacity(double opacity) override;
  std::optional<double> getBorderWidth() override;
  void setBorderWidth(const std::optional<double>& borderWidth) override;
  std::optional<double> getBorderColor() override;
  double getCornerRadius() override;
  void setCornerRadius(double cornerRadius) override;
  std::vector<Corner> getMaskedCorners() override;
  void setMaskedCorners(const std::vector<Corner>& maskedCorners) override;
  CornerCurve getCornerCurve() override;
  void setCornerCurve(CornerCurve cornerCurve) override;
  Point3D getTranslation() override;
  Point3D getScale() override;
  double getRotation() override;
  bool getIsUserInteractionEnabled() override;
  void setIsUserInteractionEnabled(bool isUserInteractionEnabled) override;
  void setBackgroundColor(const std::optional<double>& color) override;
  void setHidden(bool hidden) override;
  void setBorderColor(const std::optional<double>& color) override;
  void setTranslation(double x, double y, double z) override;
  void setScale(double x, double y, double z) override;
  void setRotation(double degrees) override;
  Frame getFrame() override;
  Frame getFrameInWindow() override;
  void setFrame(const Frame& frame) override;
  void appendChild(const std::shared_ptr<HybridViewSpec>& child) override;
  void insertBefore(const std::shared_ptr<HybridViewSpec>& child, const std::shared_ptr<HybridViewSpec>& beforeChild) override;
  void removeChild(const std::shared_ptr<HybridViewSpec>& child) override;
  void afterUpdate() override;
  void setGestureRecognizers(const std::optional<std::vector<std::shared_ptr<HybridGestureRecognizerSpec>>>& gestureRecognizers) override;
  std::shared_ptr<HybridAnimatorSpec> animate(double duration, AnimationCurve curve, const Callback<void()>& animations) override;
  std::shared_ptr<HybridAnimatorSpec> animateSpring(double duration, double dampingRatio, const Callback<void()>& animations) override;

  // Internal hooks used by sibling packages.
  virtual void handleTouch(const ArkUI_UIInputEvent* event);
  virtual void handleScroll(double offsetX, double offsetY) {}
  virtual bool acceptsChild(const std::shared_ptr<HybridViewSpec>&) { return true; }
  virtual EdgeInsets additionalSafeAreaInsets(const std::shared_ptr<HybridViewSpec>& child) { return EdgeInsets{0, 0, 0, 0}; }
  void setOnClick(std::function<void()> callback);

  static double frameCallbackX;
  static double frameCallbackY;
  static double frameCallbackW;
  static double frameCallbackH;

protected:
  std::shared_ptr<ViewState> _state;

  void onAppended(const std::shared_ptr<HybridViewSpec>& child);
  void onRemoved(const std::shared_ptr<HybridViewSpec>& child);
  void emitSafeAreaIfNeeded();
};

class HybridContainerView final : public virtual HybridContainerViewSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridContainerView, "renderer.ContainerView", HybridView::Class)
  HybridContainerView();
  void setBackgroundGradient(const LinearGradientOptions& gradient) override;
  void setBoxShadows(const std::vector<BoxShadowOptions>& shadows) override;

private:
  std::optional<LinearGradientOptions> _gradient;
  std::vector<BoxShadowOptions> _shadows;
};

class HybridLabel final : public virtual HybridLabelSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridLabel, "renderer.Label", HybridView::Class)
  HybridLabel();
  static std::shared_ptr<HybridLabel> constructor();

  std::optional<std::string> getText() override;
  void setText(const std::optional<std::string>& text) override;
  double getColor() override;
  void setColor(double color) override;
  double getFontSize() override;
  void setFontSize(double fontSize) override;
  FontWeight getFontWeight() override;
  void setFontWeight(FontWeight fontWeight) override;
  std::optional<std::string> getFont() override;
  void setFont(const std::optional<std::string>& font) override;
  std::optional<double> getLineHeight() override;
  void setLineHeight(const std::optional<double>& lineHeight) override;
  std::optional<TextAlignment> getTextAlign() override;
  void setTextAlign(const std::optional<TextAlignment>& textAlign) override;
  double getNumberOfLines() override;
  void setNumberOfLines(double numberOfLines) override;
  EllipsizeMode getEllipsizeMode() override;
  void setEllipsizeMode(EllipsizeMode ellipsizeMode) override;

  void afterUpdate() override;
  void applyLabelAttributes();
  Size measureLabel(float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode);

private:
  std::optional<std::string> _text;
  double _color = 0x000000ff;
  double _fontSize = 17.0;
  FontWeight _fontWeight = FontWeight::REGULAR;
  std::optional<std::string> _font;
  std::optional<double> _lineHeight;
  std::optional<TextAlignment> _textAlign;
  double _numberOfLines = 0.0;
  EllipsizeMode _ellipsizeMode = EllipsizeMode::TAIL;
  bool _dirtyAttributes = true;
};

class HybridImageView final : public virtual HybridImageViewSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridImageView, "renderer.ImageView", HybridView::Class)
  HybridImageView();
  static std::shared_ptr<HybridImageView> constructor();

  std::optional<std::variant<std::shared_ptr<HybridImageSpec>, std::shared_ptr<HybridImageLoaderSpec>>> getImage() override;
  void setImage(const std::optional<std::variant<std::shared_ptr<HybridImageSpec>, std::shared_ptr<HybridImageLoaderSpec>>>& image) override;
  std::optional<ResizeMode> getResizeMode() override;
  void setResizeMode(const std::optional<ResizeMode>& resizeMode) override;
  std::optional<ImageDecodeSize> getDecodeSize() override;
  void setDecodeSize(const std::optional<ImageDecodeSize>& decodeSize) override;
  std::optional<std::string> getRecyclingKey() override;
  void setRecyclingKey(const std::optional<std::string>& recyclingKey) override;
  void setDropShadows(const std::vector<DropShadowOptions>& shadows) override;
  void setTintColor(const std::optional<double>& color) override;
  void afterUpdate() override;

  void showImage(const std::shared_ptr<HybridImageSpec>& image);
  void requestLoaderImage();

private:
  std::optional<std::variant<std::shared_ptr<HybridImageSpec>, std::shared_ptr<HybridImageLoaderSpec>>> _image;
  std::optional<ResizeMode> _resizeMode;
  std::optional<ImageDecodeSize> _decodeSize;
  std::optional<std::string> _recyclingKey;
  std::vector<DropShadowOptions> _dropShadows;
  std::optional<double> _tintColor;
  std::shared_ptr<HybridImageLoaderSpec> _activeLoader;
  bool _needsImageUpdate = false;
  void applyResizeMode();
};

class HybridImage final : public virtual HybridImageSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridImage, "renderer.Image", void)
  explicit HybridImage(std::vector<uint8_t> encoded = {}, double width = 0, double height = 0, std::string filePath = {});
  explicit HybridImage(std::string resourceName);

  double getWidth() override;
  double getHeight() override;
  RawPixelData toRawPixelData(const std::optional<bool>& allowGpu) override;
  Promise<RawPixelData> toRawPixelDataAsync(const std::optional<bool>& allowGpu) override;
  EncodedImageData toEncodedImageData(ImageFormat format, const std::optional<double>& quality) override;
  Promise<EncodedImageData> toEncodedImageDataAsync(ImageFormat format, const std::optional<double>& quality) override;
  Promise<std::string> toBase64Async(ImageFormat format, const std::optional<double>& quality) override;
  std::shared_ptr<HybridImageSpec> resize(double width, double height) override;
  Promise<std::shared_ptr<HybridImageSpec>> resizeAsync(double width, double height) override;
  std::shared_ptr<HybridImageSpec> rotate(double degrees, const std::optional<bool>& allowFastFlagRotation) override;
  Promise<std::shared_ptr<HybridImageSpec>> rotateAsync(double degrees, const std::optional<bool>& allowFastFlagRotation) override;
  std::shared_ptr<HybridImageSpec> crop(double startX, double startY, double endX, double endY) override;
  Promise<std::shared_ptr<HybridImageSpec>> cropAsync(double startX, double startY, double endX, double endY) override;
  std::shared_ptr<HybridImageSpec> mirrorHorizontally() override;
  Promise<std::shared_ptr<HybridImageSpec>> mirrorHorizontallyAsync() override;
  Promise<void> saveToFileAsync(const std::string& path, ImageFormat format, const std::optional<double>& quality) override;
  Promise<std::string> saveToTemporaryFileAsync(ImageFormat format, const std::optional<double>& quality) override;
  std::shared_ptr<HybridImageSpec> renderInto(const std::shared_ptr<HybridImageSpec>& image, double x, double y, double width, double height) override;
  Promise<std::shared_ptr<HybridImageSpec>> renderIntoAsync(const std::shared_ptr<HybridImageSpec>& image, double x, double y, double width, double height) override;

  std::vector<uint8_t>& bytes() { return _bytes; }
  const std::string& path() const { return _path; }
  const std::string& resourceName() const { return _resourceName; }
  bool hasPath() const { return !_path.empty(); }

private:
  std::vector<uint8_t> _bytes;
  double _width = 431;
  double _height = 295;
  std::string _path;
  std::string _resourceName;
  mutable std::string _temporaryPath;
  const std::string& resolvePath() const;
  void detectSize();
};

class HybridImageLoader final : public virtual HybridImageLoaderSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridImageLoader, "renderer.ImageLoader", void)
  HybridImageLoader(
      Callback<Promise<std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>>()> load,
      const std::optional<ImageLoaderOptions>& options);
  static std::shared_ptr<HybridImageLoader> constructor(
      const Callback<Promise<std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>>()>& load,
      const std::optional<ImageLoaderOptions>& options);

  Promise<std::shared_ptr<HybridImageSpec>> loadImage() override;
  void requestImage(const std::shared_ptr<HybridImageViewSpec>& forView) override;
  void dropImage(const std::shared_ptr<HybridImageViewSpec>& forView) override;

  std::shared_ptr<HybridImageSpec> decodeSource(
      const std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>& source);

private:
  Callback<Promise<std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>>()> _load;
  std::optional<ImageLoaderOptions> _options;
  std::map<HybridImageViewSpec*, uint64_t> _requests;
  uint64_t _generation = 0;
};

class HybridImageFactory final : public virtual HybridImageFactorySpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("renderer.ImageFactory")
  static std::shared_ptr<HybridImageSpec> createBlankImage(double width, double height, bool enableAlpha, const std::optional<Color>& fill);
  static Promise<std::shared_ptr<HybridImageSpec>> createBlankImageAsync(double width, double height, bool enableAlpha, const std::optional<Color>& fill);
  static std::shared_ptr<HybridImageSpec> loadFromFile(const std::string& filePath);
  static Promise<std::shared_ptr<HybridImageSpec>> loadFromFileAsync(const std::string& filePath);
  static std::shared_ptr<HybridImageSpec> loadFromResources(const std::string& name);
  static Promise<std::shared_ptr<HybridImageSpec>> loadFromResourcesAsync(const std::string& name);
  static bool hasResource(const std::string& name);
  static std::shared_ptr<HybridImageSpec> loadFromSymbol(const std::string& symbolName);
  static std::shared_ptr<HybridImageSpec> loadFromRawPixelData(const RawPixelData& data, const std::optional<bool>& allowGpu);
  static Promise<std::shared_ptr<HybridImageSpec>> loadFromRawPixelDataAsync(const RawPixelData& data, const std::optional<bool>& allowGpu);
  static std::shared_ptr<HybridImageSpec> loadFromEncodedImageData(const ArrayBuffer& data);
  static Promise<std::shared_ptr<HybridImageSpec>> loadFromEncodedImageDataAsync(const ArrayBuffer& data);
};

class HybridScrollView final : public virtual HybridScrollViewSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridScrollView, "renderer.ScrollView", HybridView::Class)
  HybridScrollView();
  static std::shared_ptr<HybridScrollView> constructor();

  bool getShowsVerticalScrollIndicator() override;
  void setShowsVerticalScrollIndicator(bool showsVerticalScrollIndicator) override;
  bool getShowsHorizontalScrollIndicator() override;
  void setShowsHorizontalScrollIndicator(bool showsHorizontalScrollIndicator) override;
  ContentInsetAdjustmentBehavior getContentInsetAdjustmentBehavior() override;
  void setContentInsetAdjustmentBehavior(ContentInsetAdjustmentBehavior contentInsetAdjustmentBehavior) override;
  std::optional<bool> getIsNestedScrollingEnabled() override;
  void setIsNestedScrollingEnabled(const std::optional<bool>& isNestedScrollingEnabled) override;
  bool acceptsChild(const std::shared_ptr<HybridViewSpec>& child) override;
  void setFrame(const Frame& frame) override;
  void applyScrollAttributes();

private:
  bool _showsVertical = true;
  bool _showsHorizontal = true;
  ContentInsetAdjustmentBehavior _behavior = ContentInsetAdjustmentBehavior::AUTOMATIC;
  std::optional<bool> _nested;
};

class HybridScrollViewContent final : public virtual HybridScrollViewContentSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridScrollViewContent, "renderer.ScrollViewContent", HybridView::Class)
  HybridScrollViewContent();
  static std::shared_ptr<HybridScrollViewContent> constructor();
};

class HybridListView final : public virtual HybridListViewSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridListView, "renderer.ListView", HybridView::Class)
  explicit HybridListView(Callback<void(const Callback<void()>&)> queueMicrotask);
  static std::shared_ptr<HybridListView> constructor(const Callback<void(const Callback<void()>&)>& queueMicrotask);

  bool getShowsVerticalScrollIndicator() override;
  void setShowsVerticalScrollIndicator(bool showsVerticalScrollIndicator) override;
  bool getShowsHorizontalScrollIndicator() override;
  void setShowsHorizontalScrollIndicator(bool showsHorizontalScrollIndicator) override;
  void setHorizontal(bool horizontal) override;
  void setRefreshControl(const Callback<void()>& onRefresh, bool refreshing, double offset, const std::optional<double>& tint) override;
  void clearRefreshControl() override;
  void setEstimatedItemSize(const std::optional<double>& size) override;
  void setAnchorItemId(const std::optional<std::string>& id, const std::optional<double>& alignment) override;
  void setContentPadding(const EdgeInsets& padding) override;
  void applySnapshot(const std::vector<ListItemDescriptor>& items, bool animated,
                     const Callback<void(double cellId, const std::shared_ptr<HybridViewSpec>& container, const std::string& itemId, double index)>& renderer,
                     const Callback<void()>& onApplied) override;
  void clearDataSource() override;

  void setFrame(const Frame& frame) override;
  void handleScroll(double offsetX, double offsetY) override;
  void scheduleApply();
  void applyPending();
  void applyListAttributes();
  void updateLayoutMetrics();

  struct CellEntry {
    ListItemDescriptor descriptor;
    size_t index = 0;
    double cellId = 0;
    std::shared_ptr<HybridViewSpec> container;
    std::shared_ptr<HybridView> containerView;
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
    double measuredWidth = 0;
    double measuredHeight = 0;
  };

private:
  Callback<void(const Callback<void()>&)> _queueMicrotask;
  bool _horizontal = false;
  bool _showsVertical = true;
  bool _showsHorizontal = true;
  std::optional<EdgeInsets> _contentPadding;
  std::optional<double> _estimatedItemSize;
  std::optional<std::string> _anchorId;
  double _anchorAlignment = 0;
  std::vector<CellEntry> _cells;
  uint64_t _nextCellId = 1;
  uint64_t _snapshotGeneration = 0;
  bool _applyScheduled = false;
  bool _isApplying = false;
  std::optional<std::vector<ListItemDescriptor>> _pendingItems;
  Callback<void(double, const std::shared_ptr<HybridViewSpec>&, const std::string&, double)> _renderer;
  Callback<void()> _onApplied;
  bool _hasPendingSnapshot = false;
  // Refresh control
  bool _hasRefresh = false;
  bool _refreshing = false;
  Callback<void()> _onRefresh;
  // Native scroll content and virtualization state.
  ArkUI_NodeHandle _contentNode = nullptr;
  std::vector<ListItemDescriptor> _items;
  std::vector<double> _itemOffsets;
  std::vector<double> _itemHeights;
  std::vector<bool> _itemBound;
  double _scrollX = 0;
  double _scrollY = 0;
  double _lastListWidth = 0;
  double _lastListHeight = 0;
  bool _needsClear = false;
  bool _scrollDirty = false;
  void bindVisibleCells();
  void layoutBoundCells();
  void updateContentSize();
};

class HybridMaskedView final : public virtual HybridMaskedViewSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridMaskedView, "renderer.MaskedView", HybridView::Class)
  HybridMaskedView();
  static std::shared_ptr<HybridMaskedView> constructor();
};

class HybridGestureRecognizer : public virtual HybridGestureRecognizerSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridGestureRecognizer, "renderer.GestureRecognizer", void)
  HybridGestureRecognizer() = default;
  ~HybridGestureRecognizer() override = default;

  double getNumberOfTouches() override { return _numberOfTouches; }
  bool getIsEnabled() override { return _isEnabled; }
  void setIsEnabled(bool isEnabled) override { _isEnabled = isEnabled; }
  GestureRecognizerState getState() override { return _state; }

  std::shared_ptr<HybridGestureRecognizerSpec> sharedSpec();

  virtual void onTouchDown(ViewState& state, double x, double y, double time);
  virtual void onTouchMove(ViewState& state, double x, double y, double time);
  virtual void onTouchUp(ViewState& state, double x, double y, double time);
  virtual void onTouchCancel(ViewState& state, double x, double y, double time);
  virtual void reset();

protected:
  double _numberOfTouches = 0;
  bool _isEnabled = true;
  GestureRecognizerState _state = GestureRecognizerState::POSSIBLE;
  double _startX = 0;
  double _startY = 0;
  double _lastX = 0;
  double _lastY = 0;
  double _downTime = 0;
  double _lastUpTime = -100000;
  int _taps = 0;
  uint64_t _timer = 0;
  template <typename Spec>
  bool _shouldBegin(const std::optional<Callback<bool(const std::shared_ptr<Spec>&, const std::shared_ptr<HybridViewSpec>&)>>& predicate,
                    const std::shared_ptr<HybridViewSpec>& view) {
    if (!view) return false;
    if (!predicate.has_value() || !predicate->isValid()) return true;
    try {
      auto spec = std::dynamic_pointer_cast<Spec>(shared());
      if (!spec) return false;
      return predicate->callSync(spec, view);
    } catch (...) {
      ::margelo::nitro::GlobalErrorHandler::reportError(::margelo::nitro::ErrorSource::UICallback, std::current_exception());
      return false;
    }
  }
  void cancelTimer();
};

class HybridTapGestureRecognizer final : public virtual HybridTapGestureRecognizerSpec, public HybridGestureRecognizer {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridTapGestureRecognizer, "renderer.TapGestureRecognizer", HybridGestureRecognizer::Class)
  HybridTapGestureRecognizer() = default;
  static std::shared_ptr<HybridTapGestureRecognizer> constructor();

  double getNumberOfTapsRequired() override;
  void setNumberOfTapsRequired(double numberOfTapsRequired) override;
  double getNumberOfTouchesRequired() override;
  void setNumberOfTouchesRequired(double numberOfTouchesRequired) override;
  std::optional<Callback<bool(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> getGestureRecognizerShouldBegin() override;
  void setGestureRecognizerShouldBegin(const std::optional<Callback<bool(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& gestureRecognizerShouldBegin) override;
  std::optional<Callback<void(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> getOnTap() override;
  void setOnTap(const std::optional<Callback<void(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& onTap) override;

  void onTouchDown(ViewState& state, double x, double y, double time) override;
  void onTouchMove(ViewState& state, double x, double y, double time) override;
  void onTouchUp(ViewState& state, double x, double y, double time) override;
  void onTouchCancel(ViewState& state, double x, double y, double time) override;
  void reset() override;

private:
  double _tapsRequired = 1.0;
  double _touchesRequired = 1.0;
  std::optional<Callback<bool(const std::shared_ptr<HybridTapGestureRecognizerSpec>&, const std::shared_ptr<HybridViewSpec>&)>> _shouldBeginCb;
  std::optional<Callback<void(const std::shared_ptr<HybridTapGestureRecognizerSpec>&, const std::shared_ptr<HybridViewSpec>&)>> _onTap;
  void recognize(ViewState& state);
};

class HybridLongPressGestureRecognizer final : public virtual HybridLongPressGestureRecognizerSpec, public HybridGestureRecognizer {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridLongPressGestureRecognizer, "renderer.LongPressGestureRecognizer", HybridGestureRecognizer::Class)
  HybridLongPressGestureRecognizer() = default;
  ~HybridLongPressGestureRecognizer() override;
  static std::shared_ptr<HybridLongPressGestureRecognizer> constructor();

  double getMinimumPressDuration() override;
  void setMinimumPressDuration(double minimumPressDuration) override;
  double getAllowableMovement() override;
  void setAllowableMovement(double allowableMovement) override;
  double getNumberOfTapsRequired() override;
  void setNumberOfTapsRequired(double numberOfTapsRequired) override;
  double getNumberOfTouchesRequired() override;
  void setNumberOfTouchesRequired(double numberOfTouchesRequired) override;
  std::optional<Callback<bool(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> getGestureRecognizerShouldBegin() override;
  void setGestureRecognizerShouldBegin(const std::optional<Callback<bool(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& gestureRecognizerShouldBegin) override;
  std::optional<Callback<void(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> getOnLongPress() override;
  void setOnLongPress(const std::optional<Callback<void(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& onLongPress) override;

  void onTouchDown(ViewState& state, double x, double y, double time) override;
  void onTouchMove(ViewState& state, double x, double y, double time) override;
  void onTouchUp(ViewState& state, double x, double y, double time) override;
  void onTouchCancel(ViewState& state, double x, double y, double time) override;
  void reset() override;

private:
  double _minimumPressDuration = 0.5;
  double _allowableMovement = 10.0;
  double _tapsRequired = 0.0;
  double _touchesRequired = 1.0;
  std::optional<Callback<bool(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>&, const std::shared_ptr<HybridViewSpec>&)>> _shouldBeginCb;
  std::optional<Callback<void(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>&, const std::shared_ptr<HybridViewSpec>&)>> _onLongPress;
  void emit(ViewState& state, GestureRecognizerState next);
  void begin(ViewState& state);
};

class HybridPanGestureRecognizer final : public virtual HybridPanGestureRecognizerSpec, public HybridGestureRecognizer {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridPanGestureRecognizer, "renderer.PanGestureRecognizer", HybridGestureRecognizer::Class)
  HybridPanGestureRecognizer() = default;
  static std::shared_ptr<HybridPanGestureRecognizer> constructor();

  double getMaximumNumberOfTouches() override;
  void setMaximumNumberOfTouches(double maximumNumberOfTouches) override;
  double getMinimumNumberOfTouches() override;
  void setMinimumNumberOfTouches(double minimumNumberOfTouches) override;
  std::optional<Callback<bool(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> getGestureRecognizerShouldBegin() override;
  void setGestureRecognizerShouldBegin(const std::optional<Callback<bool(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& gestureRecognizerShouldBegin) override;
  std::optional<Callback<void(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> getOnPan() override;
  void setOnPan(const std::optional<Callback<void(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& onPan) override;
  Point translation(const std::shared_ptr<HybridViewSpec>& inParent) override;
  Point velocity(const std::shared_ptr<HybridViewSpec>& inParent) override;

  void onTouchDown(ViewState& state, double x, double y, double time) override;
  void onTouchMove(ViewState& state, double x, double y, double time) override;
  void onTouchUp(ViewState& state, double x, double y, double time) override;
  void onTouchCancel(ViewState& state, double x, double y, double time) override;
  void reset() override;

private:
  double _maximumNumberOfTouches = 1e18;
  double _minimumNumberOfTouches = 1.0;
  double _dx = 0;
  double _dy = 0;
  double _vx = 0;
  double _vy = 0;
  double _previousX = 0;
  double _previousY = 0;
  double _previousTime = 0;
  std::optional<Callback<bool(const std::shared_ptr<HybridPanGestureRecognizerSpec>&, const std::shared_ptr<HybridViewSpec>&)>> _shouldBeginCb;
  std::optional<Callback<void(const std::shared_ptr<HybridPanGestureRecognizerSpec>&, const std::shared_ptr<HybridViewSpec>&)>> _onPan;
  void emit(ViewState& state, GestureRecognizerState next);
  Point mapVector(const std::shared_ptr<HybridViewSpec>& parent, double x, double y);
};

class HybridTextInput final : public virtual HybridTextInputSpec, public HybridView {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridTextInput, "renderer.TextInput", HybridView::Class)
  explicit HybridTextInput(bool multiline);
  ~HybridTextInput() override;
  static std::shared_ptr<HybridTextInput> create(bool multiline);

  bool getMultiline() override;
  std::string getText() override;
  std::optional<TextRange> getSelectedTextRange() override;
  std::optional<TextRange> getMarkedTextRange() override;
  std::optional<std::string> getPlaceholder() override;
  void setPlaceholder(const std::optional<std::string>& placeholder) override;
  bool getIsFocused() override;
  void setText(const std::string& text) override;
  void setOnBeforeTextChange(const std::optional<Callback<std::string(const TextInputEdit& edit)>>& callback) override;
  bool focus() override;
  bool blur() override;
  ListenerSubscription addOnTextChangedListener(const Callback<void(const TextInputChange& change)>& listener) override;
  ListenerSubscription addOnSelectionChangedListener(const Callback<void(const TextInputChange& change)>& listener) override;
  ListenerSubscription addOnLayoutInvalidatedListener(const Callback<void()>& listener) override;

  void handleTextChange(const std::string& text);
  void handleFocus(bool focused);

private:
  bool _multiline = false;
  std::string _text;
  std::optional<std::string> _placeholder;
  bool _focused = false;
  std::optional<Callback<std::string(const TextInputEdit& edit)>> _beforeChange;
  std::vector<std::shared_ptr<Callback<void(const TextInputChange&)>>> _textListeners;
  std::vector<std::shared_ptr<Callback<void(const TextInputChange&)>>> _selectionListeners;
  std::vector<std::shared_ptr<Callback<void()>>> _layoutListeners;
  void notifyLayoutInvalidated();
};

class HybridAnimator final : public virtual HybridAnimatorSpec, public virtual ::margelo::nitro::HybridObject {
public:
  struct Run;
  NITRO_HARMONY_CLASS_MEMBERS(HybridAnimator, "renderer.Animator", void)
  HybridAnimator(double duration, AnimationCurve curve, std::optional<double> dampingRatio, const Callback<void()>& animations);
  ~HybridAnimator() override;

  void startAnimation(const std::optional<double>& afterDelay) override;
  void pauseAnimation() override;
  void stopAnimation(const std::optional<bool>& withoutFinishing) override;

  static std::shared_ptr<HybridAnimatorSpec> capture(double duration, AnimationCurve curve, std::optional<double> damping, const Callback<void()>& animations);

private:
  struct Snapshot {
    std::weak_ptr<ViewState> state;
    double opacity;
    double tx, ty, tz;
    double sx, sy, sz;
    double rotation;
    Frame frame;
    std::optional<double> backgroundColor;
    std::optional<double> borderColor;
    std::optional<double> borderWidth;
    double cornerRadius;
  };
  struct Pair {
    std::shared_ptr<ViewState> state;
    Snapshot start;
    Snapshot end;
  };
  double _duration;
  AnimationCurve _curve;
  std::optional<double> _damping;
  Callback<void()> _changes;
  bool _hasChanges = true;
  std::vector<Pair> _pairs;
  double _progress = 0;
  bool _scheduled = false;
  bool _stopped = false;
  bool _paused = false;
  uint64_t _frameId = 0;
  uint64_t _delayTimer = 0;
  double _startTime = 0;
  std::shared_ptr<Run> _run;
  void prepare();
  void apply(double fraction);
  void tick(double now);
};

class HybridAppearance final : public virtual HybridAppearanceSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridAppearance, "renderer.Appearance", void)
  HybridAppearance() = default;
  static std::shared_ptr<HybridAppearance> constructor();

  ColorSchemeName getColorScheme() override;
  ListenerSubscription addOnColorSchemeChangedListener(const Callback<void(ColorSchemeName colorScheme)>& listener) override;
  void setColorScheme(ColorSchemeOverride colorScheme) override;
  static std::shared_ptr<HybridAppearance> sharedInstance();

private:
  ColorSchemeName _scheme = ColorSchemeName::LIGHT;
  std::vector<std::shared_ptr<Callback<void(ColorSchemeName)>>> _listeners;
};

class HybridApplication final : public virtual HybridApplicationSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("renderer.Application")
  static bool getSupportsShadows();
  static std::shared_ptr<HybridContainerViewSpec> createView();
  static std::shared_ptr<HybridTextInputSpec> createTextInput(bool multiline);
  static void registerRoot(const Callback<std::shared_ptr<HybridWindowSpec>(const std::shared_ptr<HybridWindowSceneSpec>& scene)>& onSceneCreated);
  static void reloadRuntime();
  static std::shared_ptr<HybridWindow> createWindow();
  static void clearRoot();
};

class HybridFonts final : public virtual HybridFontsSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("renderer.Fonts")
  static void registerFont(const std::string& name, const ArrayBuffer& data);
};

class HybridKeyboard final : public virtual HybridKeyboardSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_STATIC_CLASS_MEMBERS("renderer.Keyboard")
  static Promise<void> dismiss(const std::optional<KeyboardDismissOptions>& options);
};

class HybridScreen final : public virtual HybridScreenSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridScreen, "renderer.Screen", void)
  HybridScreen() = default;
  Size getSize() override;
  double getDisplayScale() override;
  double getBrightness() override;
};

class HybridWindowScene final : public virtual HybridWindowSceneSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridWindowScene, "renderer.WindowScene", void)
  std::vector<std::shared_ptr<HybridWindowSpec>> getWindows() override;
  std::vector<std::shared_ptr<HybridWindow>> windows;
};

class HybridWindow final : public virtual HybridWindowSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridWindow, "renderer.Window", void)
  HybridWindow(const std::shared_ptr<HybridWindowSceneSpec>& scene, const std::shared_ptr<HybridViewControllerSpec>& controller);
  static std::shared_ptr<HybridWindow> constructor(const std::shared_ptr<HybridWindowSceneSpec>& scene, const std::shared_ptr<HybridViewControllerSpec>& controller);
  std::shared_ptr<HybridScreenSpec> getScreen() override;
  void makeKeyAndVisible() override;
  void showSplashScreen(const std::string& resourceName) override;
  void hideSplashScreen() override;

private:
  std::shared_ptr<HybridScreen> _screen;
  std::shared_ptr<HybridViewController> _controller;
  std::shared_ptr<HybridWindowScene> _scene;
};

class HybridViewController final : public virtual HybridViewControllerSpec, public virtual ::margelo::nitro::HybridObject {
public:
  NITRO_HARMONY_CLASS_MEMBERS(HybridViewController, "renderer.ViewController", void)
  HybridViewController();
  ~HybridViewController() override;
  static std::shared_ptr<HybridViewController> constructor();

  std::shared_ptr<HybridViewSpec> getView() override;
  double getKeyboardInset() override;
  ListenerSubscription addOnKeyboardInsetChangedListener(const Callback<void(double inset)>& listener) override;
  ListenerSubscription addOnSafeAreaInsetsChangedListener(const Callback<void(const EdgeInsets& insets)>& listener) override;
  ListenerSubscription addOnSizeChangedListener(const Callback<void(const Size& size)>& listener) override;
  void present(const std::shared_ptr<HybridViewControllerSpec>& other, bool animated, const Callback<void()>& completion) override;
  void dismiss(bool animated, const Callback<void()>& completion) override;
  ListenerSubscription addOnKeyPressedListener(const std::string& key, const std::vector<ModifierKey>& modifiers, const Callback<void()>& onPress) override;

  void makeRootVisible();
  void emitSizeChanged(const Size& size);
  void emitSafeAreaInsets(const EdgeInsets& insets);
  void emitKeyboardInset(double inset);
  std::shared_ptr<HybridView> rootView() const { return _rootView; }
  std::shared_ptr<ViewState> rootState() const;
  void adoptRootView(const std::shared_ptr<HybridView>& view);
  EdgeInsets rootInsets() const;

  // presentation
  std::shared_ptr<HybridViewController> presentedController;
  std::weak_ptr<HybridViewController> presenterController;

private:
  std::shared_ptr<HybridView> _rootView;
  std::vector<std::shared_ptr<Callback<void(double)>>> _keyboardListeners;
  std::vector<std::shared_ptr<Callback<void(const EdgeInsets&)>>> _insetListeners;
  std::vector<std::shared_ptr<Callback<void(const Size&)>>> _sizeListeners;
  std::vector<std::shared_ptr<Callback<void()>>> _keyListeners;
  double _keyboardInset = 0;
  bool _visible = false;
  bool _didEmitInitialSize = false;
};

// Runtime helpers for the NAPI/Hermes host.
void installRendererEventReceiver();
void dispatchNodeEvent(ArkUI_NodeEvent* event);
void initializeRendererEventLoop();

void animateViewRecord(ViewState& state);
void finishAnimationCapture();

} // namespace margelo::nitro::renderer::harmony
