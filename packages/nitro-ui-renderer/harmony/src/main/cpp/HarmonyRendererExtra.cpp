#include "HarmonyRendererClasses.hpp"

#include "HarmonyPlatform.hpp"

#include <arkui/native_interface.h>
#include <arkui/native_interface_focus.h>
#include <arkui/native_node.h>
#include <arkui/native_type.h>
#include <multimedia/image_framework/image/image_packer_native.h>
#include <multimedia/image_framework/image/image_source_native.h>
#include <multimedia/image_framework/image/pixelmap_native.h>

#include <NitroModules/GlobalErrorHandler.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace margelo::nitro::renderer::harmony {

namespace {

ArkUI_NativeNodeAPI_1* nativeApi() {
  return ::margelo::nitro::harmony_runtime::nodeApi();
}

uint32_t readBE32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint16_t readBE16(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

bool parseSvgSize(const std::string& text, double& width, double& height) {
  auto parseAttribute = [&](const char* name) -> double {
    std::string needle = std::string(name) + "=";
    size_t pos = text.find(needle);
    if (pos == std::string::npos) return -1;
    pos += needle.size();
    while (pos < text.size() && (text[pos] == '"' || text[pos] == '\'' || text[pos] == ' ')) pos++;
    size_t end = pos;
    while (end < text.size() && (std::isdigit(static_cast<unsigned char>(text[end])) || text[end] == '.')) end++;
    if (end == pos) return -1;
    try {
      return std::stod(text.substr(pos, end - pos));
    } catch (...) {
      return -1;
    }
  };
  double w = parseAttribute("width");
  double h = parseAttribute("height");
  if (w > 0 && h > 0) {
    width = w;
    height = h;
    return true;
  }
  size_t viewBox = text.find("viewBox");
  if (viewBox != std::string::npos) {
    size_t quote = text.find_first_of("\"'", viewBox);
    if (quote != std::string::npos) {
      char q = text[quote];
      size_t end = text.find(q, quote + 1);
      if (end != std::string::npos) {
        std::string raw = text.substr(quote + 1, end - quote - 1);
        for (char& c : raw) {
          if (c == ',') c = ' ';
        }
        std::vector<double> values;
        const char* cursor = raw.c_str();
        char* next = nullptr;
        for (int i = 0; i < 4; ++i) {
          double value = std::strtod(cursor, &next);
          if (next == cursor) break;
          values.push_back(value);
          cursor = next;
        }
        if (values.size() >= 4 && values[2] > 0 && values[3] > 0) {
          width = values[2];
          height = values[3];
          return true;
        }
      }
    }
  }
  return false;
}

void detectImageDimensions(const std::vector<uint8_t>& bytes, double& width, double& height) {
  if (bytes.size() >= 24 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G') {
    width = static_cast<double>(readBE32(bytes.data() + 16));
    height = static_cast<double>(readBE32(bytes.data() + 20));
    return;
  }
  if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xD8) {
    size_t pos = 2;
    while (pos + 4 <= bytes.size()) {
      if (bytes[pos] != 0xFF) {
        pos++;
        continue;
      }
      uint8_t marker = bytes[pos + 1];
      pos += 2;
      if (marker == 0xD8 || marker == 0xD9) continue;
      if (pos + 2 > bytes.size()) break;
      uint16_t length = readBE16(bytes.data() + pos);
      if (length < 2 || pos + length > bytes.size()) break;
      if ((marker >= 0xC0 && marker <= 0xC3) || (marker >= 0xC5 && marker <= 0xC7) ||
          (marker >= 0xC9 && marker <= 0xCB) || (marker >= 0xCD && marker <= 0xCF)) {
        if (length >= 7) {
          height = static_cast<double>(readBE16(bytes.data() + pos + 3));
          width = static_cast<double>(readBE16(bytes.data() + pos + 5));
          return;
        }
      }
      pos += length;
    }
  }
  // SVG or unknown text.
  if (!bytes.empty()) {
    size_t prefixLength = std::min<size_t>(bytes.size(), 1024);
    std::string text(reinterpret_cast<const char*>(bytes.data()), prefixLength);
    if (text.find("<svg") != std::string::npos) {
      if (parseSvgSize(text, width, height)) return;
      width = 24;
      height = 24;
    }
  }
}

std::string extensionForBytes(const std::vector<uint8_t>& bytes) {
  if (bytes.size() >= 4 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G') return ".png";
  if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xD8) return ".jpg";
  if (bytes.size() >= 4 && bytes[0] == 0x47 && bytes[1] == 0x49 && bytes[2] == 0x46) return ".gif";
  if (bytes.size() >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F') return ".webp";
  if (!bytes.empty()) {
    size_t prefixLength = std::min<size_t>(bytes.size(), 256);
    std::string text(reinterpret_cast<const char*>(bytes.data()), prefixLength);
    if (text.find("<svg") != std::string::npos) return ".svg";
  }
  return ".png";
}

void writeBinaryFile(const std::string& path, const std::vector<uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    throw std::runtime_error("Unable to write image file: " + path);
  }
  if (!bytes.empty()) {
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
  if (!out) {
    throw std::runtime_error("Unable to write image file: " + path);
  }
}

bool loadResourceBytes(const std::string& name, std::vector<uint8_t>& out) {
  static const char* extensions[] = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".svg"};
  for (const char* ext : extensions) {
    std::string data;
    std::string path = "nitro-assets/" + name + ext;
    if (::margelo::nitro::harmony_runtime::readRawFile(path, data)) {
      out.assign(data.begin(), data.end());
      return true;
    }
  }
  return false;
}

std::string base64Encode(const std::vector<uint8_t>& bytes) {
  static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string result;
  result.reserve((bytes.size() + 2) / 3 * 4);
  size_t i = 0;
  while (i + 2 < bytes.size()) {
    uint32_t triple = (static_cast<uint32_t>(bytes[i]) << 16) |
                      (static_cast<uint32_t>(bytes[i + 1]) << 8) |
                      static_cast<uint32_t>(bytes[i + 2]);
    result.push_back(table[(triple >> 18) & 0x3F]);
    result.push_back(table[(triple >> 12) & 0x3F]);
    result.push_back(table[(triple >> 6) & 0x3F]);
    result.push_back(table[triple & 0x3F]);
    i += 3;
  }
  if (i < bytes.size()) {
    uint32_t triple = static_cast<uint32_t>(bytes[i]) << 16;
    if (i + 1 < bytes.size()) triple |= static_cast<uint32_t>(bytes[i + 1]) << 8;
    result.push_back(table[(triple >> 18) & 0x3F]);
    result.push_back(table[(triple >> 12) & 0x3F]);
    if (i + 1 < bytes.size()) result.push_back(table[(triple >> 6) & 0x3F]);
    else result.push_back('=');
    result.push_back('=');
  }
  return result;
}

} // namespace

namespace detail {

std::string imageSourcePath(const std::shared_ptr<HybridImageSpec>& image) {
  auto concrete = std::dynamic_pointer_cast<HybridImage>(image);
  if (!concrete) {
    throw std::runtime_error("Expected a HarmonyOS Image instance.");
  }
  if (!concrete->path().empty()) {
    return "file://" + concrete->path();
  }
  const std::string& resource = concrete->resourceName();
  if (!resource.empty()) {
    std::vector<uint8_t> bytes;
    if (!loadResourceBytes(resource, bytes)) {
      throw std::runtime_error("Image resource was not found: " + resource);
    }
    std::string directory = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (directory.empty()) directory = "/data/storage/el2/base/haps/entry/files";
    std::string path = directory + "/nitro_res_" + resource + extensionForBytes(bytes);
    writeBinaryFile(path, bytes);
    return "file://" + path;
  }
  if (!concrete->bytes().empty()) {
    std::string directory = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (directory.empty()) directory = "/data/storage/el2/base/haps/entry/files";
    std::string path = directory + "/nitro_encoded_" + std::to_string(std::hash<std::string>{}(
                                                                       std::string(reinterpret_cast<const char*>(concrete->bytes().data()), concrete->bytes().size()))) +
                        extensionForBytes(concrete->bytes());
    writeBinaryFile(path, concrete->bytes());
    return "file://" + path;
  }
  return {};
}

} // namespace detail

// ---------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------

namespace {

struct DecodedImage {
  std::vector<uint8_t> rgba;
  int width = 0;
  int height = 0;
};

template <typename T>
struct ImageHandleDeleter {
  Image_ErrorCode (*release)(T*) = nullptr;
  void operator()(T* handle) const {
    if (handle != nullptr && release != nullptr) (void)release(handle);
  }
};

void checkImageCode(Image_ErrorCode code, const char* operation) {
  if (code != IMAGE_SUCCESS) {
    throw std::runtime_error(std::string(operation) + " failed (error " + std::to_string(static_cast<int>(code)) + ")");
  }
}

std::unique_ptr<OH_ImageSourceNative, ImageHandleDeleter<OH_ImageSourceNative>> createImageSource(const std::vector<uint8_t>& bytes,
                                                                                                   std::vector<uint8_t>& mutableBytes) {
  mutableBytes = bytes;
  OH_ImageSourceNative* source = nullptr;
  Image_ErrorCode code = OH_ImageSourceNative_CreateFromData(mutableBytes.data(), mutableBytes.size(), &source);
  if (code != IMAGE_SUCCESS || source == nullptr) {
    checkImageCode(code == IMAGE_SUCCESS ? IMAGE_BAD_PARAMETER : code, "Image decoding source creation");
  }
  return std::unique_ptr<OH_ImageSourceNative, ImageHandleDeleter<OH_ImageSourceNative>>{source,
                                                                                        {&OH_ImageSourceNative_Release}};
}

DecodedImage decodeImageBytes(const std::vector<uint8_t>& bytes) {
  if (bytes.empty()) throw std::runtime_error("Image has no encoded bytes to decode.");
  std::vector<uint8_t> mutableBytes;
  auto source = createImageSource(bytes, mutableBytes);
  OH_DecodingOptions* rawOptions = nullptr;
  checkImageCode(OH_DecodingOptions_Create(&rawOptions), "OH_DecodingOptions_Create");
  std::unique_ptr<OH_DecodingOptions, ImageHandleDeleter<OH_DecodingOptions>> options{rawOptions, {&OH_DecodingOptions_Release}};
  OH_DecodingOptions_SetPixelFormat(options.get(), PIXEL_FORMAT_RGBA_8888);
  OH_DecodingOptions_SetDesiredDynamicRange(options.get(), IMAGE_DYNAMIC_RANGE_SDR);
  OH_PixelmapNative* pixelmap = nullptr;
  checkImageCode(OH_ImageSourceNative_CreatePixelmap(source.get(), options.get(), &pixelmap), "OH_ImageSourceNative_CreatePixelmap");
  std::unique_ptr<OH_PixelmapNative, ImageHandleDeleter<OH_PixelmapNative>> pixel{pixelmap, {&OH_PixelmapNative_Release}};
  OH_Pixelmap_ImageInfo* rawInfo = nullptr;
  checkImageCode(OH_PixelmapImageInfo_Create(&rawInfo), "OH_PixelmapImageInfo_Create");
  std::unique_ptr<OH_Pixelmap_ImageInfo, ImageHandleDeleter<OH_Pixelmap_ImageInfo>> info{rawInfo, {&OH_PixelmapImageInfo_Release}};
  checkImageCode(OH_PixelmapNative_GetImageInfo(pixel.get(), info.get()), "OH_PixelmapNative_GetImageInfo");
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t rowStride = 0;
  int32_t pixelFormat = 0;
  int32_t alphaType = 0;
  OH_PixelmapImageInfo_GetWidth(info.get(), &width);
  OH_PixelmapImageInfo_GetHeight(info.get(), &height);
  OH_PixelmapImageInfo_GetRowStride(info.get(), &rowStride);
  OH_PixelmapImageInfo_GetPixelFormat(info.get(), &pixelFormat);
  OH_PixelmapImageInfo_GetAlphaType(info.get(), &alphaType);
  if (width == 0 || height == 0) throw std::runtime_error("Decoded image has an empty size.");
  if (rowStride < width * 4) rowStride = width * 4;
  std::vector<uint8_t> raw(static_cast<size_t>(rowStride) * height);
  size_t bufferSize = raw.size();
  checkImageCode(OH_PixelmapNative_ReadPixels(pixel.get(), raw.data(), &bufferSize), "OH_PixelmapNative_ReadPixels");
  DecodedImage result;
  result.width = static_cast<int>(width);
  result.height = static_cast<int>(height);
  result.rgba.resize(static_cast<size_t>(width) * height * 4);
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* row = raw.data() + static_cast<size_t>(y) * rowStride;
    uint8_t* out = result.rgba.data() + static_cast<size_t>(y) * width * 4;
    if (pixelFormat == PIXEL_FORMAT_RGBA_8888) {
      std::memcpy(out, row, static_cast<size_t>(width) * 4);
    } else if (pixelFormat == PIXEL_FORMAT_BGRA_8888) {
      for (uint32_t x = 0; x < width; ++x) {
        out[x * 4 + 0] = row[x * 4 + 2];
        out[x * 4 + 1] = row[x * 4 + 1];
        out[x * 4 + 2] = row[x * 4 + 0];
        out[x * 4 + 3] = row[x * 4 + 3];
      }
    } else {
      throw std::runtime_error("Unsupported decoded pixel format: " + std::to_string(pixelFormat));
    }
  }
  if (alphaType == PIXELMAP_ALPHA_TYPE_UNPREMULTIPLIED) {
    for (size_t i = 0; i + 3 < result.rgba.size(); i += 4) {
      uint32_t alpha = result.rgba[i + 3];
      result.rgba[i + 0] = static_cast<uint8_t>((result.rgba[i + 0] * alpha + 127) / 255);
      result.rgba[i + 1] = static_cast<uint8_t>((result.rgba[i + 1] * alpha + 127) / 255);
      result.rgba[i + 2] = static_cast<uint8_t>((result.rgba[i + 2] * alpha + 127) / 255);
    }
  }
  return result;
}

std::vector<uint8_t> encodeRgbaToBytes(const std::vector<uint8_t>& rgba, int width, int height, ImageFormat format, int quality) {
  if (width <= 0 || height <= 0) throw std::runtime_error("Cannot encode an image with an empty size.");
  if (rgba.size() != static_cast<size_t>(width) * height * 4) throw std::runtime_error("Raw pixel buffer size does not match its dimensions.");
  std::vector<uint8_t> bgra(rgba.size());
  for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
    bgra[i + 0] = rgba[i + 2];
    bgra[i + 1] = rgba[i + 1];
    bgra[i + 2] = rgba[i + 0];
    bgra[i + 3] = rgba[i + 3];
  }
  OH_Pixelmap_InitializationOptions* rawOptions = nullptr;
  checkImageCode(OH_PixelmapInitializationOptions_Create(&rawOptions), "OH_PixelmapInitializationOptions_Create");
  std::unique_ptr<OH_Pixelmap_InitializationOptions, ImageHandleDeleter<OH_Pixelmap_InitializationOptions>> options{
      rawOptions, {&OH_PixelmapInitializationOptions_Release}};
  OH_PixelmapInitializationOptions_SetWidth(options.get(), static_cast<uint32_t>(width));
  OH_PixelmapInitializationOptions_SetHeight(options.get(), static_cast<uint32_t>(height));
  OH_PixelmapInitializationOptions_SetPixelFormat(options.get(), PIXEL_FORMAT_BGRA_8888);
  OH_PixelmapInitializationOptions_SetAlphaType(options.get(), PIXELMAP_ALPHA_TYPE_PREMULTIPLIED);
  OH_PixelmapInitializationOptions_SetEditable(options.get(), true);
  OH_PixelmapNative* pixelmap = nullptr;
  checkImageCode(OH_PixelmapNative_CreatePixelmap(bgra.data(), bgra.size(), options.get(), &pixelmap), "OH_PixelmapNative_CreatePixelmap");
  std::unique_ptr<OH_PixelmapNative, ImageHandleDeleter<OH_PixelmapNative>> pixel{pixelmap, {&OH_PixelmapNative_Release}};
  OH_PackingOptions* rawPacking = nullptr;
  checkImageCode(OH_PackingOptions_Create(&rawPacking), "OH_PackingOptions_Create");
  std::unique_ptr<OH_PackingOptions, ImageHandleDeleter<OH_PackingOptions>> packing{rawPacking, {&OH_PackingOptions_Release}};
  const char* mime = format == ImageFormat::JPG ? "image/jpeg" : format == ImageFormat::HEIC ? "image/heic" : "image/png";
  Image_MimeType mimeType{const_cast<char*>(mime), std::strlen(mime)};
  checkImageCode(OH_PackingOptions_SetMimeType(packing.get(), &mimeType), "OH_PackingOptions_SetMimeType");
  checkImageCode(OH_PackingOptions_SetQuality(packing.get(), static_cast<uint32_t>(std::clamp(quality, 0, 100))), "OH_PackingOptions_SetQuality");
  OH_ImagePackerNative* rawPacker = nullptr;
  checkImageCode(OH_ImagePackerNative_Create(&rawPacker), "OH_ImagePackerNative_Create");
  std::unique_ptr<OH_ImagePackerNative, ImageHandleDeleter<OH_ImagePackerNative>> packer{rawPacker, {&OH_ImagePackerNative_Release}};
  size_t capacity = rgba.size() + 1024 * 64;
  std::vector<uint8_t> output;
  Image_ErrorCode code = IMAGE_ENCODE_FAILED;
  for (int attempt = 0; attempt < 4; ++attempt) {
    output.resize(capacity);
    size_t size = capacity;
    code = OH_ImagePackerNative_PackToDataFromPixelmap(packer.get(), packing.get(), pixel.get(), output.data(), &size);
    if (code == IMAGE_SUCCESS) {
      output.resize(size);
      return output;
    }
    capacity *= 2;
  }
  checkImageCode(code, "OH_ImagePackerNative_PackToDataFromPixelmap");
  throw std::runtime_error("Image encoding failed.");
}

inline void sampleBilinear(const std::vector<uint8_t>& src, int sw, int sh, double fx, double fy, bool clampEdges, uint8_t* out) {
  if (!clampEdges && (fx < -0.5 || fy < -0.5 || fx > sw - 0.5 || fy > sh - 0.5)) {
    out[0] = out[1] = out[2] = out[3] = 0;
    return;
  }
  double cx = std::clamp(fx, 0.0, static_cast<double>(std::max(0, sw - 1)));
  double cy = std::clamp(fy, 0.0, static_cast<double>(std::max(0, sh - 1)));
  int x0 = static_cast<int>(std::floor(cx));
  int y0 = static_cast<int>(std::floor(cy));
  int x1 = std::min(sw - 1, x0 + 1);
  int y1 = std::min(sh - 1, y0 + 1);
  double tx = cx - x0;
  double ty = cy - y0;
  const uint8_t* p00 = src.data() + (static_cast<size_t>(y0) * sw + x0) * 4;
  const uint8_t* p10 = src.data() + (static_cast<size_t>(y0) * sw + x1) * 4;
  const uint8_t* p01 = src.data() + (static_cast<size_t>(y1) * sw + x0) * 4;
  const uint8_t* p11 = src.data() + (static_cast<size_t>(y1) * sw + x1) * 4;
  for (int c = 0; c < 4; ++c) {
    double top = p00[c] * (1.0 - tx) + p10[c] * tx;
    double bot = p01[c] * (1.0 - tx) + p11[c] * tx;
    out[c] = static_cast<uint8_t>(std::lround(std::clamp(top * (1.0 - ty) + bot * ty, 0.0, 255.0)));
  }
}

std::vector<uint8_t> resizeRgba(const std::vector<uint8_t>& src, int sw, int sh, int dw, int dh) {
  std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4);
  if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return dst;
  for (int y = 0; y < dh; ++y) {
    double fy = (static_cast<double>(y) + 0.5) * sh / dh - 0.5;
    for (int x = 0; x < dw; ++x) {
      double fx = (static_cast<double>(x) + 0.5) * sw / dw - 0.5;
      sampleBilinear(src, sw, sh, fx, fy, true, dst.data() + (static_cast<size_t>(y) * dw + x) * 4);
    }
  }
  return dst;
}

std::vector<uint8_t> rotateRgba(const std::vector<uint8_t>& src, int sw, int sh, double degrees, int& outW, int& outH) {
  double radians = degrees * 3.14159265358979323846 / 180.0;
  double c = std::cos(radians);
  double s = std::sin(radians);
  double boundsW = std::fabs(sw * c) + std::fabs(sh * s);
  double boundsH = std::fabs(sw * s) + std::fabs(sh * c);
  outW = std::max(1, static_cast<int>(std::ceil(boundsW - 1e-6)));
  outH = std::max(1, static_cast<int>(std::ceil(boundsH - 1e-6)));
  std::vector<uint8_t> dst(static_cast<size_t>(outW) * outH * 4);
  for (int y = 0; y < outH; ++y) {
    double dy = y + 0.5 - outH / 2.0;
    for (int x = 0; x < outW; ++x) {
      double dx = x + 0.5 - outW / 2.0;
      double sx = dx * c + dy * s + sw / 2.0;
      double sy = -dx * s + dy * c + sh / 2.0;
      sampleBilinear(src, sw, sh, sx - 0.5, sy - 0.5, false, dst.data() + (static_cast<size_t>(y) * outW + x) * 4);
    }
  }
  return dst;
}

std::vector<uint8_t> cropRgba(const std::vector<uint8_t>& src, int sw, int sh, int x0, int y0, int x1, int y1, int& outW, int& outH) {
  x0 = std::clamp(x0, 0, sw);
  x1 = std::clamp(x1, 0, sw);
  y0 = std::clamp(y0, 0, sh);
  y1 = std::clamp(y1, 0, sh);
  if (x1 <= x0 || y1 <= y0) throw std::runtime_error("Crop region is empty after clamping to the image bounds.");
  outW = x1 - x0;
  outH = y1 - y0;
  std::vector<uint8_t> dst(static_cast<size_t>(outW) * outH * 4);
  for (int y = 0; y < outH; ++y) {
    const uint8_t* row = src.data() + (static_cast<size_t>(y + y0) * sw + x0) * 4;
    std::memcpy(dst.data() + static_cast<size_t>(y) * outW * 4, row, static_cast<size_t>(outW) * 4);
  }
  return dst;
}

std::vector<uint8_t> mirrorRgba(const std::vector<uint8_t>& src, int sw, int sh) {
  std::vector<uint8_t> dst(src.size());
  for (int y = 0; y < sh; ++y) {
    const uint8_t* row = src.data() + static_cast<size_t>(y) * sw * 4;
    uint8_t* out = dst.data() + static_cast<size_t>(y) * sw * 4;
    for (int x = 0; x < sw; ++x) {
      std::memcpy(out + static_cast<size_t>(x) * 4, row + static_cast<size_t>(sw - 1 - x) * 4, 4);
    }
  }
  return dst;
}

std::vector<uint8_t> compositeScaled(const std::vector<uint8_t>& base, int bw, int bh, const std::vector<uint8_t>& overlay, int ow, int oh,
                                     double dstX, double dstY, double dstW, double dstH) {
  std::vector<uint8_t> out = base;
  if (dstW <= 0 || dstH <= 0 || ow <= 0 || oh <= 0) return out;
  int minX = std::max(0, static_cast<int>(std::floor(dstX)));
  int minY = std::max(0, static_cast<int>(std::floor(dstY)));
  int maxX = std::min(bw, static_cast<int>(std::ceil(dstX + dstW)));
  int maxY = std::min(bh, static_cast<int>(std::ceil(dstY + dstH)));
  for (int y = minY; y < maxY; ++y) {
    double sy = (y + 0.5 - dstY) * oh / dstH - 0.5;
    if (sy < -0.5 || sy > oh - 0.5) continue;
    for (int x = minX; x < maxX; ++x) {
      double sx = (x + 0.5 - dstX) * ow / dstW - 0.5;
      if (sx < -0.5 || sx > ow - 0.5) continue;
      uint8_t s[4];
      sampleBilinear(overlay, ow, oh, sx, sy, false, s);
      if (s[3] == 0) continue;
      uint8_t* d = out.data() + (static_cast<size_t>(y) * bw + x) * 4;
      double sa = s[3] / 255.0;
      double inv = 1.0 - sa;
      for (int c = 0; c < 4; ++c) {
        double value = s[c] + d[c] * inv;
        d[c] = static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 255.0)));
      }
    }
  }
  return out;
}

std::vector<uint8_t> convertRawToRgba(const uint8_t* source, size_t length, double widthValue, double heightValue, PixelFormat format) {
  if (!std::isfinite(widthValue) || !std::isfinite(heightValue) || widthValue <= 0 || heightValue <= 0 ||
      std::floor(widthValue) != widthValue || std::floor(heightValue) != heightValue) {
    throw std::runtime_error("Raw pixel dimensions must be positive integers.");
  }
  int width = static_cast<int>(widthValue);
  int height = static_cast<int>(heightValue);
  size_t pixels = static_cast<size_t>(width) * height;
  int channels = 4;
  switch (format) {
    case PixelFormat::RGB:
    case PixelFormat::BGR:
      channels = 3;
      break;
    case PixelFormat::ARGB:
    case PixelFormat::BGRA:
    case PixelFormat::ABGR:
    case PixelFormat::RGBA:
    case PixelFormat::XRGB:
    case PixelFormat::BGRX:
    case PixelFormat::XBGR:
    case PixelFormat::RGBX:
      channels = 4;
      break;
    default:
      throw std::runtime_error("Unsupported raw pixel format.");
  }
  if (length < pixels * static_cast<size_t>(channels)) {
    throw std::runtime_error("Raw pixel buffer is smaller than its dimensions require.");
  }
  std::vector<uint8_t> rgba(pixels * 4);
  for (size_t i = 0; i < pixels; ++i) {
    const uint8_t* p = source + i * channels;
    uint8_t* o = rgba.data() + i * 4;
    switch (format) {
      case PixelFormat::RGBA: o[0]=p[0]; o[1]=p[1]; o[2]=p[2]; o[3]=p[3]; break;
      case PixelFormat::BGRA: o[0]=p[2]; o[1]=p[1]; o[2]=p[0]; o[3]=p[3]; break;
      case PixelFormat::ARGB: o[0]=p[1]; o[1]=p[2]; o[2]=p[3]; o[3]=p[0]; break;
      case PixelFormat::ABGR: o[0]=p[3]; o[1]=p[2]; o[2]=p[1]; o[3]=p[0]; break;
      case PixelFormat::XRGB: o[0]=p[1]; o[1]=p[2]; o[2]=p[3]; o[3]=255; break;
      case PixelFormat::BGRX: o[0]=p[2]; o[1]=p[1]; o[2]=p[0]; o[3]=255; break;
      case PixelFormat::XBGR: o[0]=p[3]; o[1]=p[2]; o[2]=p[1]; o[3]=255; break;
      case PixelFormat::RGBX: o[0]=p[0]; o[1]=p[1]; o[2]=p[2]; o[3]=255; break;
      case PixelFormat::RGB: o[0]=p[0]; o[1]=p[1]; o[2]=p[2]; o[3]=255; break;
      case PixelFormat::BGR: o[0]=p[2]; o[1]=p[1]; o[2]=p[0]; o[3]=255; break;
      default: break;
    }
  }
  return rgba;
}

int resolveQuality(const std::optional<double>& quality) {
  if (!quality.has_value()) return 100;
  double value = *quality;
  if (!std::isfinite(value) || value < 0 || value > 100) {
    throw std::runtime_error("Image quality must be between 0 and 100.");
  }
  return static_cast<int>(std::lround(value));
}

} // namespace

HybridImage::HybridImage(std::vector<uint8_t> encoded, double width, double height, std::string filePath)
    : _bytes(std::move(encoded)), _width(width > 0 ? width : 1), _height(height > 0 ? height : 2), _path(std::move(filePath)) {
  if (_path.empty() && !_bytes.empty()) {
    double detectedW = 1;
    double detectedH = 2;
    detectImageDimensions(_bytes, detectedW, detectedH);
    if (detectedW > 0) _width = detectedW;
    if (detectedH > 0) _height = detectedH;
  } else if (!_path.empty() && _bytes.empty()) {
    std::ifstream input(_path, std::ios::binary);
    if (input) {
      input.seekg(0, std::ios::end);
      std::streamoff size = input.tellg();
      input.seekg(0, std::ios::beg);
      if (size > 0) {
        _bytes.resize(static_cast<size_t>(size));
        input.read(reinterpret_cast<char*>(_bytes.data()), size);
      }
    }
    if (!_bytes.empty()) detectSize();
  }
}

HybridImage::HybridImage(std::string resourceName) : _resourceName(std::move(resourceName)) {
  std::vector<uint8_t> loaded;
  if (!loadResourceBytes(_resourceName, loaded)) {
    throw std::runtime_error("Image resource was not found: " + _resourceName);
  }
  _bytes = std::move(loaded);
  detectSize();
}

std::shared_ptr<HybridImage> HybridImage::fromPixels(std::vector<uint8_t> rgba, int width, int height) {
  auto image = std::make_shared<HybridImage>(std::vector<uint8_t>{}, width, height);
  image->_width = width;
  image->_height = height;
  image->_pixels = std::move(rgba);
  image->_pixelWidth = width;
  image->_pixelHeight = height;
  image->_pixelsDecoded = true;
  image->_bytes = encodeRgbaToBytes(image->_pixels, width, height, ImageFormat::PNG, 100);
  return image;
}

void HybridImage::detectSize() {
  double detectedW = 1;
  double detectedH = 2;
  detectImageDimensions(_bytes, detectedW, detectedH);
  if (detectedW > 0) _width = detectedW;
  if (detectedH > 0) _height = detectedH;
}

void HybridImage::ensurePixels() {
  if (_pixelsDecoded) return;
  if (!_path.empty() && _bytes.empty()) {
    std::ifstream input(_path, std::ios::binary);
    if (input) {
      input.seekg(0, std::ios::end);
      std::streamoff size = input.tellg();
      input.seekg(0, std::ios::beg);
      if (size > 0) {
        _bytes.resize(static_cast<size_t>(size));
        input.read(reinterpret_cast<char*>(_bytes.data()), size);
      }
    }
  }
  DecodedImage decoded = decodeImageBytes(_bytes);
  _pixels = std::move(decoded.rgba);
  _pixelWidth = decoded.width;
  _pixelHeight = decoded.height;
  _pixelsDecoded = true;
  _width = decoded.width;
  _height = decoded.height;
}

const std::string& HybridImage::resolvePath() const {
  if (!_path.empty()) return _path;
  if (_temporaryPath.empty()) {
    std::string directory = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (directory.empty()) directory = "/data/storage/el2/base/haps/entry/files";
    std::string name = !_resourceName.empty() ? _resourceName : ("img_" + std::to_string(std::hash<std::string>{}(
        std::string(reinterpret_cast<const char*>(_bytes.data()), _bytes.size()))));
    _temporaryPath = directory + "/nitro_res_" + name + extensionForBytes(_bytes);
    writeBinaryFile(_temporaryPath, _bytes);
  }
  return _temporaryPath;
}

double HybridImage::getWidth() { return _width; }
double HybridImage::getHeight() { return _height; }

std::vector<uint8_t> HybridImage::rawPixels() {
  ensurePixels();
  return _pixels;
}

RawPixelData HybridImage::toRawPixelData(const std::optional<bool>&) {
  ensurePixels();
  auto buffer = ArrayBuffer::allocate(_pixels.size());
  if (!_pixels.empty()) std::memcpy(buffer.data(), _pixels.data(), _pixels.size());
  return RawPixelData{std::move(buffer), static_cast<double>(_pixelWidth), static_cast<double>(_pixelHeight), PixelFormat::RGBA};
}

Promise<RawPixelData> HybridImage::toRawPixelDataAsync(const std::optional<bool>& allowGpu) {
  try {
    return Promise<RawPixelData>::resolved(toRawPixelData(allowGpu));
  } catch (...) {
    return Promise<RawPixelData>::rejected(std::current_exception());
  }
}

EncodedImageData HybridImage::toEncodedImageData(ImageFormat format, const std::optional<double>& quality) {
  int resolvedQuality = resolveQuality(quality);
  ensurePixels();
  std::vector<uint8_t> encoded = encodeRgbaToBytes(_pixels, _pixelWidth, _pixelHeight, format, resolvedQuality);
  return EncodedImageData{ArrayBuffer::copy(encoded), static_cast<double>(_pixelWidth), static_cast<double>(_pixelHeight), format};
}

Promise<EncodedImageData> HybridImage::toEncodedImageDataAsync(ImageFormat format, const std::optional<double>& quality) {
  try {
    return Promise<EncodedImageData>::resolved(toEncodedImageData(format, quality));
  } catch (...) {
    return Promise<EncodedImageData>::rejected(std::current_exception());
  }
}

Promise<std::string> HybridImage::toBase64Async(ImageFormat format, const std::optional<double>& quality) {
  try {
    EncodedImageData encoded = toEncodedImageData(format, quality);
    std::vector<uint8_t> bytes(encoded.buffer.data(), encoded.buffer.data() + encoded.buffer.size());
    return Promise<std::string>::resolved(base64Encode(bytes));
  } catch (...) {
    return Promise<std::string>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImage::resize(double width, double height) {
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0) {
    throw std::runtime_error("resize dimensions must be positive and finite.");
  }
  ensurePixels();
  int targetWidth = std::max(1, static_cast<int>(std::lround(width)));
  int targetHeight = std::max(1, static_cast<int>(std::lround(height)));
  return fromPixels(resizeRgba(_pixels, _pixelWidth, _pixelHeight, targetWidth, targetHeight), targetWidth, targetHeight);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImage::resizeAsync(double width, double height) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(resize(width, height));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImage::rotate(double degrees, const std::optional<bool>&) {
  if (!std::isfinite(degrees)) throw std::runtime_error("Rotation degrees must be finite.");
  ensurePixels();
  int outW = 0;
  int outH = 0;
  std::vector<uint8_t> rotated = rotateRgba(_pixels, _pixelWidth, _pixelHeight, degrees, outW, outH);
  return fromPixels(std::move(rotated), outW, outH);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImage::rotateAsync(double degrees, const std::optional<bool>& allowFast) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(rotate(degrees, allowFast));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImage::crop(double startX, double startY, double endX, double endY) {
  if (!std::isfinite(startX) || !std::isfinite(startY) || !std::isfinite(endX) || !std::isfinite(endY)) {
    throw std::runtime_error("Crop coordinates must be finite.");
  }
  if (endX - startX <= 0) throw std::runtime_error("Crop width must be positive.");
  if (endY - startY <= 0) throw std::runtime_error("Crop height must be positive.");
  ensurePixels();
  int outW = 0;
  int outH = 0;
  std::vector<uint8_t> cropped = cropRgba(_pixels, _pixelWidth, _pixelHeight, static_cast<int>(std::lround(startX)),
                                          static_cast<int>(std::lround(startY)), static_cast<int>(std::lround(endX)),
                                          static_cast<int>(std::lround(endY)), outW, outH);
  return fromPixels(std::move(cropped), outW, outH);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImage::cropAsync(double startX, double startY, double endX, double endY) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(crop(startX, startY, endX, endY));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImage::mirrorHorizontally() {
  ensurePixels();
  return fromPixels(mirrorRgba(_pixels, _pixelWidth, _pixelHeight), _pixelWidth, _pixelHeight);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImage::mirrorHorizontallyAsync() {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(mirrorHorizontally());
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

Promise<void> HybridImage::saveToFileAsync(const std::string& path, ImageFormat format, const std::optional<double>& quality) {
  try {
    if (path.empty()) throw std::runtime_error("A destination path is required.");
    EncodedImageData encoded = toEncodedImageData(format, quality);
    std::vector<uint8_t> bytes(encoded.buffer.data(), encoded.buffer.data() + encoded.buffer.size());
    writeBinaryFile(path, bytes);
    return Promise<void>::resolved();
  } catch (...) {
    return Promise<void>::rejected(std::current_exception());
  }
}

Promise<std::string> HybridImage::saveToTemporaryFileAsync(ImageFormat format, const std::optional<double>& quality) {
  try {
    EncodedImageData encoded = toEncodedImageData(format, quality);
    std::vector<uint8_t> bytes(encoded.buffer.data(), encoded.buffer.data() + encoded.buffer.size());
    std::string directory = ::margelo::nitro::harmony_runtime::filesDirectory();
    if (directory.empty()) directory = "/data/storage/el2/base/haps/entry/files";
    static uint64_t counter = 0;
    std::string extension = format == ImageFormat::JPG ? ".jpg" : format == ImageFormat::HEIC ? ".heic" : ".png";
    std::string path = directory + "/nitro_tmp_" + std::to_string(++counter) + "_" +
                       std::to_string(std::hash<std::string>{}(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size())));
    path += extension;
    writeBinaryFile(path, bytes);
    return Promise<std::string>::resolved(path);
  } catch (...) {
    return Promise<std::string>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImage::renderInto(const std::shared_ptr<HybridImageSpec>& image, double x, double y, double width, double height) {
  auto overlay = std::dynamic_pointer_cast<HybridImage>(image);
  if (!overlay) throw std::runtime_error("Expected a HarmonyOS Image instance.");
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height)) {
    throw std::runtime_error("renderInto coordinates must be finite.");
  }
  ensurePixels();
  std::vector<uint8_t> overlayPixels = overlay->rawPixels();
  int ow = overlay->_pixelWidth;
  int oh = overlay->_pixelHeight;
  std::vector<uint8_t> composed = compositeScaled(_pixels, _pixelWidth, _pixelHeight, overlayPixels, ow, oh, x, y, width, height);
  return fromPixels(std::move(composed), _pixelWidth, _pixelHeight);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImage::renderIntoAsync(const std::shared_ptr<HybridImageSpec>& image, double x, double y, double width, double height) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(renderInto(image, x, y, width, height));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

HybridImageView::HybridImageView() : HybridView(ARKUI_NODE_IMAGE) {
  detail::setInt(_state->node, NODE_IMAGE_OBJECT_FIT, ARKUI_OBJECT_FIT_CONTAIN);
  _state->setMeasure([this](float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
    if (auto measured = _state->measureIntrinsic(width, widthMode, height, heightMode)) {
      if (measured->width > 0 || measured->height > 0) return *measured;
    }
    return Size{widthMode == NLMeasureExactly ? width : 24.0, heightMode == NLMeasureExactly ? height : 24.0};
  });
}

std::shared_ptr<HybridImageView> HybridImageView::constructor() {
  return std::make_shared<HybridImageView>();
}

std::optional<std::variant<std::shared_ptr<HybridImageSpec>, std::shared_ptr<HybridImageLoaderSpec>>> HybridImageView::getImage() {
  return _image;
}

void HybridImageView::setImage(const std::optional<std::variant<std::shared_ptr<HybridImageSpec>, std::shared_ptr<HybridImageLoaderSpec>>>& image) {
  _image = image;
  if (!_image.has_value()) {
    if (_activeLoader) {
      dynamic_pointer_cast<HybridImageLoader>(_activeLoader)->dropImage(std::dynamic_pointer_cast<HybridImageViewSpec>(shared()));
      _activeLoader.reset();
    }
    detail::reset(_state->node, NODE_IMAGE_SRC);
    return;
  }
  if (std::holds_alternative<std::shared_ptr<HybridImageSpec>>(*_image)) {
    _activeLoader.reset();
    showImage(std::get<std::shared_ptr<HybridImageSpec>>(*_image));
  } else {
    auto loader = std::get<std::shared_ptr<HybridImageLoaderSpec>>(*_image);
    if (_activeLoader != loader) {
      if (_activeLoader) dynamic_pointer_cast<HybridImageLoader>(_activeLoader)->dropImage(std::dynamic_pointer_cast<HybridImageViewSpec>(shared()));
      _activeLoader = loader;
    }
    requestLoaderImage();
  }
}

std::optional<ResizeMode> HybridImageView::getResizeMode() { return _resizeMode; }
void HybridImageView::setResizeMode(const std::optional<ResizeMode>& resizeMode) {
  _resizeMode = resizeMode;
  applyResizeMode();
}
std::optional<ImageDecodeSize> HybridImageView::getDecodeSize() { return _decodeSize; }
void HybridImageView::setDecodeSize(const std::optional<ImageDecodeSize>& decodeSize) { _decodeSize = decodeSize; }
std::optional<std::string> HybridImageView::getRecyclingKey() { return _recyclingKey; }
void HybridImageView::setRecyclingKey(const std::optional<std::string>& recyclingKey) { _recyclingKey = recyclingKey; }

void HybridImageView::setDropShadows(const std::vector<DropShadowOptions>& shadows) {
  _dropShadows = shadows;
  detail::reset(_state->node, NODE_SHADOW);
  detail::reset(_state->node, NODE_CUSTOM_SHADOW);
  if (shadows.empty()) return;
  const auto& shadow = shadows.front();
  double density = _state->density > 0 ? _state->density : 1.0;
  // standardDeviation is a Gaussian sigma; ArkUI's blur radius approximates 2 sigma.
  detail::applyCustomShadow(_state->node, static_cast<float>(density), shadow.standardDeviation * 2.0, shadow.offsetX,
                             shadow.offsetY, shadow.color, false);
}

void HybridImageView::setTintColor(const std::optional<double>& color) {
  _tintColor = color;
  if (color.has_value()) {
    detail::setUint(_state->node, NODE_IMAGE_FILL_COLOR, detail::colorToArgb(*color));
  } else {
    detail::reset(_state->node, NODE_IMAGE_FILL_COLOR);
  }
}

void HybridImageView::showImage(const std::shared_ptr<HybridImageSpec>& image) {
  if (!image) return;
  try {
    std::string source = detail::imageSourcePath(image);
    if (!source.empty()) {
      detail::setString(_state->node, NODE_IMAGE_SRC, source);
    }
  } catch (...) {
    GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
  }
}

void HybridImageView::requestLoaderImage() {
  if (!_activeLoader) return;
  auto loader = std::dynamic_pointer_cast<HybridImageLoader>(_activeLoader);
  if (!loader) return;
  auto self = std::dynamic_pointer_cast<HybridImageView>(shared());
  loader->requestImage(self);
}

void HybridImageView::applyResizeMode() {
  int32_t fit = ARKUI_OBJECT_FIT_CONTAIN;
  switch (_resizeMode.value_or(ResizeMode::CONTAIN)) {
    case ResizeMode::COVER: fit = ARKUI_OBJECT_FIT_COVER; break;
    case ResizeMode::CENTER: fit = ARKUI_OBJECT_FIT_NONE_AND_ALIGN_CENTER; break;
    case ResizeMode::STRETCH: fit = ARKUI_OBJECT_FIT_FILL; break;
    case ResizeMode::CONTAIN:
    default: fit = ARKUI_OBJECT_FIT_CONTAIN; break;
  }
  detail::setInt(_state->node, NODE_IMAGE_OBJECT_FIT, fit);
}

void HybridImageView::afterUpdate() {
  HybridView::afterUpdate();
  applyResizeMode();
  if (_image.has_value() && std::holds_alternative<std::shared_ptr<HybridImageSpec>>(*_image)) {
    showImage(std::get<std::shared_ptr<HybridImageSpec>>(*_image));
  }
}

namespace {

using ImageLoadSource = std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>;

std::shared_ptr<HybridImageSpec> decodeImageSourceValue(const ImageLoadSource& source) {
  if (std::holds_alternative<std::shared_ptr<HybridImageSpec>>(source)) {
    return std::get<std::shared_ptr<HybridImageSpec>>(source);
  }
  if (std::holds_alternative<ArrayBuffer>(source)) {
    const ArrayBuffer& buffer = std::get<ArrayBuffer>(source);
    std::vector<uint8_t> bytes(buffer.data(), buffer.data() + buffer.size());
    return std::make_shared<HybridImage>(std::move(bytes));
  }
  const ImageResource& resource = std::get<ImageResource>(source);
  return std::make_shared<HybridImage>(resource.resourceName);
}

} // namespace

HybridImageLoader::HybridImageLoader(
    Callback<Promise<std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>>()> load,
    const std::optional<ImageLoaderOptions>& options)
    : _load(std::move(load)), _options(options) {}

std::shared_ptr<HybridImageLoader> HybridImageLoader::constructor(
    const Callback<Promise<std::variant<std::shared_ptr<HybridImageSpec>, ArrayBuffer, ImageResource>>()>& load,
    const std::optional<ImageLoaderOptions>& options) {
  return std::make_shared<HybridImageLoader>(load, options);
}

std::shared_ptr<HybridImageSpec> HybridImageLoader::decodeSource(const ImageLoadSource& source) {
  return decodeImageSourceValue(source);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImageLoader::loadImage() {
  Promise<std::shared_ptr<HybridImageSpec>> result = Promise<std::shared_ptr<HybridImageSpec>>::pending();
  try {
    Promise<ImageLoadSource> sourcePromise = _load.callSync();
    auto resolveSource = [result](const ImageLoadSource& source) mutable {
      try {
        std::shared_ptr<HybridImageSpec> image = decodeImageSourceValue(source);
        result.resolve(image);
      } catch (...) {
        result.reject(std::current_exception());
      }
    };
    if (const auto* resolved = sourcePromise.getResultOrNull()) {
      resolveSource(*resolved);
    } else if (const auto* rejected = sourcePromise.getErrorOrNull()) {
      result.reject(*rejected);
    } else {
      sourcePromise.addOnResolvedListener([resolveSource](const ImageLoadSource& source) mutable {
        resolveSource(source);
      });
      sourcePromise.addOnRejectedListener([result](const std::exception_ptr& error) mutable {
        result.reject(error);
      });
    }
  } catch (...) {
    result.reject(std::current_exception());
  }
  return result;
}

void HybridImageLoader::requestImage(const std::shared_ptr<HybridImageViewSpec>& forView) {
  auto view = std::dynamic_pointer_cast<HybridImageView>(forView);
  if (!view) return;
  uint64_t generation = _generation;
  _requests[forView.get()] = generation;
  Promise<std::shared_ptr<HybridImageSpec>> promise = loadImage();
  std::weak_ptr<HybridImageView> weak = view;
  auto apply = [this, weak, generation, forView](const std::shared_ptr<HybridImageSpec>& image) mutable {
    auto strong = weak.lock();
    if (!strong) return;
    auto it = _requests.find(forView.get());
    if (it == _requests.end() || it->second != generation) return;
    strong->showImage(image);
  };
  if (const auto* resolved = promise.getResultOrNull()) {
    apply(*resolved);
  } else if (const auto* error = promise.getErrorOrNull()) {
    GlobalErrorHandler::reportError(ErrorSource::UICallback, *error);
  } else {
    promise.addOnResolvedListener([apply](const std::shared_ptr<HybridImageSpec>& image) mutable {
      try {
        apply(image);
      } catch (...) {
        GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
      }
    });
    promise.addOnRejectedListener([weak](const std::exception_ptr& error) {
      if (auto strong = weak.lock()) {
        GlobalErrorHandler::reportError(ErrorSource::UICallback, error);
      }
    });
  }
}

void HybridImageLoader::dropImage(const std::shared_ptr<HybridImageViewSpec>& forView) {
  if (!forView) return;
  _requests.erase(forView.get());
  _generation++;
}

std::shared_ptr<HybridImageSpec> HybridImageFactory::createBlankImage(double width, double height, bool enableAlpha, const std::optional<Color>& fill) {
  if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0) {
    throw std::runtime_error("Image dimensions must be positive and finite.");
  }
  int pixelWidth = std::max(1, static_cast<int>(std::lround(width)));
  int pixelHeight = std::max(1, static_cast<int>(std::lround(height)));
  std::vector<uint8_t> pixels(static_cast<size_t>(pixelWidth) * pixelHeight * 4);
  if (fill.has_value()) {
    auto component = [](double value) {
      if (!std::isfinite(value) || value < 0 || value > 1) {
        throw std::runtime_error("Image fill colors must be between 0 and 1.");
      }
      return static_cast<uint32_t>(std::lround(value * 255.0));
    };
    uint32_t red = component(fill->r);
    uint32_t green = component(fill->g);
    uint32_t blue = component(fill->b);
    uint32_t alpha = enableAlpha ? component(fill->a.value_or(1.0)) : 255;
    red = (red * alpha + 127) / 255;
    green = (green * alpha + 127) / 255;
    blue = (blue * alpha + 127) / 255;
    for (size_t i = 0; i < pixels.size(); i += 4) {
      pixels[i + 0] = static_cast<uint8_t>(red);
      pixels[i + 1] = static_cast<uint8_t>(green);
      pixels[i + 2] = static_cast<uint8_t>(blue);
      pixels[i + 3] = static_cast<uint8_t>(alpha);
    }
  } else if (!enableAlpha) {
    for (size_t i = 0; i < pixels.size(); i += 4) {
      pixels[i + 3] = 255;
    }
  }
  return HybridImage::fromPixels(std::move(pixels), pixelWidth, pixelHeight);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImageFactory::createBlankImageAsync(double width, double height, bool enableAlpha, const std::optional<Color>& fill) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(createBlankImage(width, height, enableAlpha, fill));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImageFactory::loadFromFile(const std::string& filePath) {
  std::ifstream probe(filePath, std::ios::binary);
  if (!probe) throw std::runtime_error("Unable to read image file: " + filePath);
  probe.close();
  return std::make_shared<HybridImage>(std::vector<uint8_t>{}, 0, 0, filePath);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImageFactory::loadFromFileAsync(const std::string& filePath) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(loadFromFile(filePath));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImageFactory::loadFromResources(const std::string& name) {
  return std::make_shared<HybridImage>(name);
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImageFactory::loadFromResourcesAsync(const std::string& name) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(loadFromResources(name));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

bool HybridImageFactory::hasResource(const std::string& name) {
  static const char* extensions[] = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".svg"};
  for (const char* ext : extensions) {
    if (::margelo::nitro::harmony_runtime::rawFileExists("nitro-assets/" + name + ext)) return true;
  }
  return false;
}

std::shared_ptr<HybridImageSpec> HybridImageFactory::loadFromSymbol(const std::string& symbolName) {
  throw std::runtime_error("SF Symbols are not available on HarmonyOS. Use an image resource instead: " + symbolName);
}

std::shared_ptr<HybridImageSpec> HybridImageFactory::loadFromRawPixelData(const RawPixelData& data, const std::optional<bool>&) {
  std::vector<uint8_t> rgba = convertRawToRgba(data.buffer.data(), data.buffer.size(), data.width, data.height, data.pixelFormat);
  return HybridImage::fromPixels(std::move(rgba), static_cast<int>(data.width), static_cast<int>(data.height));
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImageFactory::loadFromRawPixelDataAsync(const RawPixelData& data, const std::optional<bool>& allowGpu) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(loadFromRawPixelData(data, allowGpu));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

std::shared_ptr<HybridImageSpec> HybridImageFactory::loadFromEncodedImageData(const ArrayBuffer& data) {
  std::vector<uint8_t> bytes(data.data(), data.data() + data.size());
  return std::make_shared<HybridImage>(std::move(bytes));
}

Promise<std::shared_ptr<HybridImageSpec>> HybridImageFactory::loadFromEncodedImageDataAsync(const ArrayBuffer& data) {
  try {
    return Promise<std::shared_ptr<HybridImageSpec>>::resolved(loadFromEncodedImageData(data));
  } catch (...) {
    return Promise<std::shared_ptr<HybridImageSpec>>::rejected(std::current_exception());
  }
}

// ---------------------------------------------------------------------------
// ListView
// ---------------------------------------------------------------------------

namespace {

class ListCellView final : public HybridView {
public:
  ListCellView() : HybridView(ARKUI_NODE_STACK) {
    detail::setInt(_state->node, NODE_ALIGNMENT, ARKUI_ALIGNMENT_TOP_START);
  }

  void setFrame(const Frame& frame) override {
    _measuredWidth = frame.width;
    _measuredHeight = frame.height;
    applyCell();
  }

  void setCellFrame(double x, double y, double width, double height) {
    _cellX = x;
    _cellY = y;
    _cellWidth = width;
    _cellHeight = height;
    applyCell();
  }

  void applyCell() {
    double width = _cellWidth > 0 ? _cellWidth : _measuredWidth;
    double height = _cellHeight > 0 ? _cellHeight : _measuredHeight;
    _state->applyFrame(Frame{_cellX, _cellY, width, height});
  }

  double measuredWidth() const { return _measuredWidth; }
  double measuredHeight() const { return _measuredHeight; }

private:
  double _measuredWidth = 0;
  double _measuredHeight = 0;
  double _cellX = 0;
  double _cellY = 0;
  double _cellWidth = 270;
  double _cellHeight = 60;
};

} // namespace

HybridListView::HybridListView(Callback<void(const Callback<void()>&)> queueMicrotask)
    : HybridView(ARKUI_NODE_REFRESH), _queueMicrotask(std::move(queueMicrotask)) {
  auto* api = nativeApi();
  _scrollNode = api->createNode(ARKUI_NODE_SCROLL);
  if (_scrollNode == nullptr) throw std::runtime_error("Failed to create the list scroll node.");
  api->setUserData(_scrollNode, _state.get());
  detail::setInt(_scrollNode, NODE_ALIGNMENT, ARKUI_ALIGNMENT_TOP_START);
  api->addChild(_state->node, _scrollNode);
  api->registerNodeEvent(_scrollNode, NODE_SCROLL_EVENT_ON_SCROLL, 0, _state.get());
  _contentNode = api->createNode(ARKUI_NODE_STACK);
  if (_contentNode == nullptr) throw std::runtime_error("Failed to create the list content node.");
  detail::setInt(_contentNode, NODE_ALIGNMENT, ARKUI_ALIGNMENT_TOP_START);
  api->addChild(_scrollNode, _contentNode);
  detail::setInt(_scrollNode, NODE_SCROLL_ENABLE_SCROLL_INTERACTION, 1);
  detail::setInt(_scrollNode, NODE_SCROLL_SCROLL_DIRECTION, ARKUI_SCROLL_DIRECTION_VERTICAL);
  detail::setWidthHeight(_contentNode, 0, 0);
  detail::setUint(_contentNode, NODE_BACKGROUND_COLOR, 0x00000000);
  api->registerNodeEvent(_state->node, NODE_REFRESH_ON_REFRESH, 0, _state.get());
  detail::setFloat(_state->node, NODE_REFRESH_OFFSET, 64.0f);
  detail::setFloat(_state->node, NODE_REFRESH_MAX_PULL_DOWN_DISTANCE, 160.0f);
  detail::setInt(_state->node, NODE_REFRESH_PULL_TO_REFRESH, 0);
  applyListAttributes();
}

std::shared_ptr<HybridListView> HybridListView::constructor(const Callback<void(const Callback<void()>&)>& queueMicrotask) {
  return std::make_shared<HybridListView>(queueMicrotask);
}

bool HybridListView::getShowsVerticalScrollIndicator() { return _showsVertical; }
void HybridListView::setShowsVerticalScrollIndicator(bool value) {
  _showsVertical = value;
  applyListAttributes();
}
bool HybridListView::getShowsHorizontalScrollIndicator() { return _showsHorizontal; }
void HybridListView::setShowsHorizontalScrollIndicator(bool value) {
  _showsHorizontal = value;
  applyListAttributes();
}

void HybridListView::setHorizontal(bool horizontal) {
  if (_horizontal == horizontal) return;
  _horizontal = horizontal;
  _scrollX = 0;
  _scrollY = 0;
  _scrollDirty = true;
  applyListAttributes();
  scheduleApply();
}

void HybridListView::triggerRefresh() {
  if (!_hasRefresh || _horizontal) return;
  if (!_onRefresh.isValid()) return;
  try {
    auto callback = _onRefresh;
    callback.callSync();
  } catch (...) {
    GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
  }
}

void HybridListView::setRefreshControl(const Callback<void()>& onRefresh, bool refreshing, double offset, const std::optional<double>& tint) {
  if (!std::isfinite(offset)) throw std::runtime_error("List refresh indicator offset must be finite.");
  _hasRefresh = true;
  _refreshing = refreshing;
  _refreshOffset = std::max(16.0, 64.0 + offset);
  _refreshTint = tint;
  _onRefresh = onRefresh;
  applyListAttributes();
}

void HybridListView::clearRefreshControl() {
  _hasRefresh = false;
  _refreshing = false;
  _refreshTint.reset();
  _onRefresh = Callback<void()>{};
  applyListAttributes();
}

void HybridListView::setEstimatedItemSize(const std::optional<double>& size) {
  if (size.has_value() && (!std::isfinite(*size) || *size <= 0)) {
    throw std::runtime_error("List estimatedItemSize must be positive and finite.");
  }
  _estimatedItemSize = size;
  if (!_items.empty() && !_hasPendingSnapshot) {
    _scrollDirty = true;
    scheduleApply();
  }
}

void HybridListView::setAnchorItemId(const std::optional<std::string>& id, const std::optional<double>& alignment) {
  _anchorId = id;
  _anchorAlignment = alignment.value_or(0.0);
  _anchorPending = id.has_value();
  if (!_anchorPending || _items.empty()) return;
  _scrollDirty = true;
  scheduleApply();
}

void HybridListView::setContentPadding(const EdgeInsets& padding) {
  if (!std::isfinite(padding.top) || !std::isfinite(padding.right) || !std::isfinite(padding.bottom) || !std::isfinite(padding.left) ||
      padding.top < 0 || padding.right < 0 || padding.bottom < 0 || padding.left < 0) {
    throw std::runtime_error("List contentPadding edges must be finite and non-negative.");
  }
  _contentPadding = padding;
  if (!_items.empty() && !_hasPendingSnapshot) {
    _scrollDirty = true;
    scheduleApply();
  }
}

void HybridListView::setFrame(const Frame& frame) {
  HybridView::setFrame(frame);
  if (_scrollNode != nullptr) {
    detail::setWidthHeight(_scrollNode, frame.width, frame.height);
  }
  double width = frame.width;
  double height = frame.height;
  if (width != _lastListWidth || height != _lastListHeight) {
    _lastListWidth = width;
    _lastListHeight = height;
    if (!_items.empty() && !_hasPendingSnapshot) {
      _scrollDirty = true;
      scheduleApply();
    }
  }
}

void HybridListView::syncViewportFromNode() {
  if (_scrollNode == nullptr || _state == nullptr) return;
  auto* nodeApi = nativeApi();
  if (nodeApi == nullptr) return;
  ArkUI_IntSize size{};
  if (OH_ArkUI_NodeUtils_GetLayoutSize(_scrollNode, &size) != 0 || size.width <= 0 || size.height <= 0) return;
  ArkUI_IntOffset position{};
  if (OH_ArkUI_NodeUtils_GetLayoutPositionInWindow(_scrollNode, &position) != 0) return;
  const double density = _state->density > 0 ? _state->density : 1.0;
  const auto viewport = ::margelo::nitro::harmony_runtime::viewportSize();
  double left = static_cast<double>(position.x);
  double top = static_cast<double>(position.y);
  double right = left + static_cast<double>(size.width);
  double bottom = top + static_cast<double>(size.height);
  left = std::max(left, 0.0);
  top = std::max(top, 0.0);
  right = std::min(right, viewport.width * density);
  bottom = std::min(bottom, viewport.height * density);
  for (ArkUI_NodeHandle ancestor = nodeApi->getParent(_scrollNode); ancestor != nullptr; ancestor = nodeApi->getParent(ancestor)) {
    ArkUI_IntSize ancestorSize{};
    ArkUI_IntOffset ancestorPosition{};
    if (OH_ArkUI_NodeUtils_GetLayoutSize(ancestor, &ancestorSize) != 0 || ancestorSize.width <= 0 || ancestorSize.height <= 0) continue;
    if (OH_ArkUI_NodeUtils_GetLayoutPositionInWindow(ancestor, &ancestorPosition) != 0) continue;
    left = std::max(left, static_cast<double>(ancestorPosition.x));
    top = std::max(top, static_cast<double>(ancestorPosition.y));
    right = std::min(right, static_cast<double>(ancestorPosition.x + ancestorSize.width));
    bottom = std::min(bottom, static_cast<double>(ancestorPosition.y + ancestorSize.height));
  }
  if (right <= left || bottom <= top) return;
  _lastListWidth = (right - left) / density;
  _lastListHeight = (bottom - top) / density;
}

void HybridListView::handleScroll(double offsetX, double offsetY) {
  // The scroll event payload is the per-frame delta on this platform, while
  // NODE_SCROLL_OFFSET returns the absolute offset.
  bool hasAbsolute = false;
  if (_scrollNode != nullptr) {
    if (const ArkUI_AttributeItem* item = nativeApi()->getAttribute(_scrollNode, NODE_SCROLL_OFFSET)) {
      if (item->value != nullptr && item->size >= 2) {
        offsetX = item->value[0].f32;
        offsetY = item->value[1].f32;
        hasAbsolute = true;
      }
    }
  }
  if (!hasAbsolute) {
    offsetX = _scrollX + offsetX;
    offsetY = _scrollY + offsetY;
  }
  _scrollX = std::max(0.0, offsetX);
  _scrollY = std::max(0.0, offsetY);
  if (_anchorPending) return;
  _scrollDirty = true;
  if (!_applyScheduled) {
    scheduleApply();
  }
}

void HybridListView::applyListAttributes() {
  if (!_state || _state->node == nullptr) return;
  if (_scrollNode != nullptr) {
    const bool showsBars = _horizontal ? _showsHorizontal : _showsVertical;
    detail::setInt(_scrollNode, NODE_SCROLL_BAR_DISPLAY_MODE,
                   showsBars ? ARKUI_SCROLL_BAR_DISPLAY_MODE_AUTO : ARKUI_SCROLL_BAR_DISPLAY_MODE_OFF);
    detail::setInt(_scrollNode, NODE_SCROLL_SCROLL_DIRECTION,
                   _horizontal ? ARKUI_SCROLL_DIRECTION_HORIZONTAL : ARKUI_SCROLL_DIRECTION_VERTICAL);
  }
  applyRefreshAttributes();
}

void HybridListView::applyRefreshAttributes() {
  if (!_state || _state->node == nullptr) return;
  const bool enabled = _hasRefresh && !_horizontal;
  detail::setInt(_state->node, NODE_REFRESH_PULL_TO_REFRESH, enabled ? 1 : 0);
  detail::setInt(_state->node, NODE_REFRESH_REFRESHING, _refreshing ? 1 : 0);
  detail::setFloat(_state->node, NODE_REFRESH_OFFSET, static_cast<float>(std::max(16.0, _refreshOffset)));
}

double HybridListView::fallbackItemSize() const {
  double sum = 0.0;
  size_t count = 0;
  for (double height : _itemHeights) {
    if (height > 0) {
      sum += height;
      ++count;
    }
  }
  if (count > 0) return sum / static_cast<double>(count);
  return _horizontal ? _estimatedItemSize.value_or(200.0) : _estimatedItemSize.value_or(64.0);
}

double HybridListView::itemAxisSize(size_t index, double fallback) const {
  if (index >= _items.size()) return fallback;
  const auto& descriptor = _items[index];
  if (_horizontal) {
    if (descriptor.width.has_value()) return *descriptor.width;
  } else if (descriptor.height.has_value()) {
    return *descriptor.height;
  }
  if (index < _itemHeights.size() && _itemHeights[index] > 0) return _itemHeights[index];
  return fallback;
}

bool HybridListView::applyAnchor() {
  if (!_anchorId.has_value() || _items.empty() || _state == nullptr || _state->node == nullptr) return false;
  syncViewportFromNode();
  size_t index = _items.size();
  for (size_t i = 0; i < _items.size(); ++i) {
    if (_items[i].id == *_anchorId) {
      index = i;
      break;
    }
  }
  if (index == _items.size()) return false;
  const bool horizontal = _horizontal;
  const double viewportFull = horizontal ? (_lastListWidth > 0 ? _lastListWidth : ::margelo::nitro::harmony_runtime::viewportSize().width)
                                         : (_lastListHeight > 0 ? _lastListHeight : ::margelo::nitro::harmony_runtime::viewportSize().height);
  const EdgeInsets padding = _contentPadding.value_or(EdgeInsets{0, 0, 0, 0});
  const double paddingStart = horizontal ? padding.left : padding.top;
  const double paddingEnd = horizontal ? padding.right : padding.bottom;
  const double viewport = std::max(0.0, viewportFull - paddingStart - paddingEnd);
  double initial = horizontal ? _scrollX : _scrollY;
  double desired = initial;
  auto* api = nativeApi();
  for (int pass = 0; pass < 4; ++pass) {
    const double fallback = fallbackItemSize();
    double itemStart = 0.0;
    double itemSize = 0.0;
    double total = 0.0;
    for (size_t i = 0; i < _items.size(); ++i) {
      const double axis = itemAxisSize(i, fallback);
      if (i == index) {
        itemStart = total;
        itemSize = axis;
      }
      total += axis;
    }
    const double contentExtent = paddingStart + total + paddingEnd;
    const double maximum = std::max(0.0, contentExtent - viewportFull);
    const double shift = (viewport - itemSize) * _anchorAlignment;
    desired = std::clamp(itemStart - shift, 0.0, maximum);
    const double current = horizontal ? _scrollX : _scrollY;
    if (pass > 0 && std::abs(desired - current) < 0.5) break;
    ArkUI_NumberValue values[3]{};
    values[0].f32 = static_cast<float>(horizontal ? desired : 0.0);
    values[1].f32 = static_cast<float>(horizontal ? 0.0 : desired);
    values[2].i32 = 0;
    ArkUI_AttributeItem item{};
    item.value = values;
    item.size = 3;
    if (_scrollNode != nullptr) api->setAttribute(_scrollNode, NODE_SCROLL_OFFSET, &item);
    _scrollX = horizontal ? desired : 0.0;
    _scrollY = horizontal ? 0.0 : desired;
    bindVisibleCells();
    layoutBoundCells();
    updateContentSize();
  }
  _anchorPending = false;
  return std::abs(desired - initial) >= 0.5;
}

void HybridListView::updateLayoutMetrics() {
  double density = _state->density > 0 ? _state->density : 1.0;
  (void)density;
}

void HybridListView::applySnapshot(
    const std::vector<ListItemDescriptor>& items, bool _, const Callback<void(double cellId, const std::shared_ptr<HybridViewSpec>& container, const std::string& itemId, double index)>& renderer,
    const Callback<void()>& onApplied) {
  _pendingItems = items;
  _renderer = renderer;
  _onApplied = onApplied;
  _hasPendingSnapshot = true;
  _needsClear = false;
  _scrollDirty = false;
  scheduleApply();
}

void HybridListView::clearDataSource() {
  _snapshotGeneration++;
  _pendingItems.reset();
  _hasPendingSnapshot = false;
  _needsClear = true;
  _cells.clear();
  _items.clear();
  _itemOffsets.clear();
  _itemHeights.clear();
  _itemBound.clear();
  _anchorId.reset();
  _anchorPending = false;
  _renderer = Callback<void(double, const std::shared_ptr<HybridViewSpec>&, const std::string&, double)>{};
  _onApplied = Callback<void()>{};
  scheduleApply();
}

void HybridListView::scheduleApply() {
  if (_applyScheduled) return;
  _applyScheduled = true;
  auto weak = std::weak_ptr<HybridListView>(std::dynamic_pointer_cast<HybridListView>(shared()));
  auto run = [weak]() {
    auto self = weak.lock();
    if (!self) return;
    self->_applyScheduled = false;
    self->applyPending();
  };
  if (_queueMicrotask.isValid()) {
    _queueMicrotask.callSync(Callback<void()>::make(run));
  } else {
    ::margelo::nitro::harmony_runtime::postToMainThread(run);
  }
}

void HybridListView::applyPending() {
  if (_isApplying) return;
  _isApplying = true;
  struct Guard {
    bool& flag;
    ~Guard() { flag = false; }
  } guard{_isApplying};
  try {
    if (_needsClear) {
      _needsClear = false;
      for (auto& cell : _cells) {
        if (cell.containerView && cell.containerView->viewState() && _contentNode) {
          auto* api = nativeApi();
          if (api->getParent(cell.containerView->viewState()->node) == _contentNode) {
            api->removeChild(_contentNode, cell.containerView->viewState()->node);
          }
        }
      }
      _cells.clear();
      _items.clear();
      _itemOffsets.clear();
      _itemHeights.clear();
      _itemBound.clear();
      updateContentSize();
    }
    if (_hasPendingSnapshot) {
      std::vector<ListItemDescriptor> next = _pendingItems.value_or(std::vector<ListItemDescriptor>{});
      Callback<void(double, const std::shared_ptr<HybridViewSpec>&, const std::string&, double)> renderer = _renderer;
      Callback<void()> onApplied = _onApplied;
      _pendingItems.reset();
      _hasPendingSnapshot = false;
      _renderer = renderer;
      _onApplied = onApplied;
      // Remove prior cells from the native content node.
      auto* api = nativeApi();
      for (auto& cell : _cells) {
        if (cell.containerView && cell.containerView->viewState() && _contentNode) {
          if (api->getParent(cell.containerView->viewState()->node) == _contentNode) {
            api->removeChild(_contentNode, cell.containerView->viewState()->node);
          }
        }
      }
      _cells.clear();
      _items = std::move(next);
      _itemOffsets.clear();
      _itemHeights.clear();
      _itemBound.clear();
      _itemOffsets.resize(_items.size());
      _itemHeights.resize(_items.size());
      _itemBound.assign(_items.size(), false);
      double viewportWidth = _lastListWidth > 0 ? _lastListWidth : ::margelo::nitro::harmony_runtime::viewportSize().width;
      double viewportHeight = _lastListHeight > 0 ? _lastListHeight : ::margelo::nitro::harmony_runtime::viewportSize().height;
      const EdgeInsets padding = _contentPadding.value_or(EdgeInsets{0, 0, 0, 0});
      double cross = _horizontal ? std::max(0.0, viewportHeight - padding.top - padding.bottom)
                                 : std::max(0.0, viewportWidth - padding.left - padding.right);
      double offset = 0;
      for (size_t i = 0; i < _items.size(); ++i) {
        const auto& descriptor = _items[i];
        double axis = descriptor.height.value_or(0);
        if (_horizontal) {
          axis = descriptor.width.value_or(_estimatedItemSize.value_or(200.0));
          _itemHeights[i] = descriptor.width.value_or(0);
        } else {
          axis = descriptor.height.value_or(_estimatedItemSize.value_or(64.0));
          _itemHeights[i] = descriptor.height.value_or(0);
        }
        _itemOffsets[i] = offset;
        offset += axis;
      }
      (void)cross;
      bindVisibleCells();
      layoutBoundCells();
      updateContentSize();
      if (_anchorPending) applyAnchor();
      if (onApplied.isValid()) {
        try {
          onApplied.callSync();
        } catch (...) {
          GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
        }
      }
      return;
    }
    if (_scrollDirty) {
      _scrollDirty = false;
      if (_anchorPending) {
        applyAnchor();
      } else {
        bindVisibleCells();
        layoutBoundCells();
        updateContentSize();
      }
    }
  } catch (...) {
    GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
  }
}

void HybridListView::bindVisibleCells() {
  syncViewportFromNode();
  if (_items.empty() || _contentNode == nullptr) return;
  double viewportWidth = _lastListWidth > 0 ? _lastListWidth : ::margelo::nitro::harmony_runtime::viewportSize().width;
  double viewportHeight = _lastListHeight > 0 ? _lastListHeight : ::margelo::nitro::harmony_runtime::viewportSize().height;
  const EdgeInsets padding = _contentPadding.value_or(EdgeInsets{0, 0, 0, 0});
  double cross = _horizontal ? std::max(0.0, viewportHeight - padding.top - padding.bottom)
                             : std::max(0.0, viewportWidth - padding.left - padding.right);
  double scroll = _horizontal ? _scrollX : _scrollY;
  double viewport = _horizontal ? viewportWidth : viewportHeight;
  double overscan = 300.0;
  auto* api = nativeApi();
  const double fallback = fallbackItemSize();
  for (size_t i = 0; i < _items.size(); ++i) {
    double start = _itemOffsets[i];
    double axisSize = _horizontal ? (17.0 + itemAxisSize(i, fallback)) : itemAxisSize(i, fallback);
    double end = start + axisSize;
    if (end < scroll - overscan) continue;
    if (start > scroll + viewport + overscan) break;
    if (i < _itemBound.size() && _itemBound[i]) continue;
    auto cellView = std::make_shared<ListCellView>();
    double widthValue = _items[i].width.value_or(_horizontal ? std::numeric_limits<float>::quiet_NaN() : cross);
    double heightValue = _items[i].height.value_or(_horizontal ? cross : std::numeric_limits<float>::quiet_NaN());
    NLSetWidth(cellView->viewState()->layoutNode, static_cast<float>(widthValue), NLPoint);
    NLSetHeight(cellView->viewState()->layoutNode, static_cast<float>(heightValue), NLPoint);
    double cellId = static_cast<double>(_nextCellId++);
    _cells.push_back(CellEntry{_items[i], i, cellId, std::static_pointer_cast<HybridViewSpec>(cellView), cellView, 0, 0, 0, 0, 0, 0});
    api->addChild(_contentNode, cellView->viewState()->node);
    api->setUserData(cellView->viewState()->node, cellView->viewState().get());
    if (_itemBound.size() > i) _itemBound[i] = true;
    try {
      _renderer.callSync(cellId, std::static_pointer_cast<HybridViewSpec>(cellView), _items[i].id, static_cast<double>(i));
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
    }
    // The portal layout solve assigned the measured size through the frame callback.
    double measuredW = cellView->measuredWidth();
    double measuredH = cellView->measuredHeight();
    if (measuredW <= 0) measuredW = _items[i].width.value_or(_horizontal ? _estimatedItemSize.value_or(200.0) : cross);
    if (measuredH <= 0) measuredH = _items[i].height.value_or(_estimatedItemSize.value_or(64.0));
    if (_horizontal) {
      _itemHeights[i] = _items[i].width.has_value() ? *_items[i].width : measuredW;
    } else {
      _itemHeights[i] = _items[i].height.has_value() ? *_items[i].height : measuredH;
    }
  }
  // Recompute cumulative offsets using measured sizes.
  double offset = 0;
  const double updatedFallback = fallbackItemSize();
  for (size_t i = 0; i < _items.size(); ++i) {
    _itemOffsets[i] = offset;
    offset += itemAxisSize(i, updatedFallback);
  }
  (void)cross;
}

void HybridListView::layoutBoundCells() {
  if (_cells.empty()) return;
  syncViewportFromNode();
  double viewportWidth = _lastListWidth > 0 ? _lastListWidth : ::margelo::nitro::harmony_runtime::viewportSize().width;
  double viewportHeight = _lastListHeight > 0 ? _lastListHeight : ::margelo::nitro::harmony_runtime::viewportSize().height;
  const EdgeInsets padding = _contentPadding.value_or(EdgeInsets{0, 0, 0, 0});
  double cross = _horizontal ? std::max(0.0, viewportHeight - padding.top - padding.bottom)
                             : std::max(0.0, viewportWidth - padding.left - padding.right);
  for (auto& cell : _cells) {
    if (cell.index >= _itemOffsets.size()) continue;
    auto cellView = std::dynamic_pointer_cast<ListCellView>(cell.containerView);
    if (!cellView) continue;
    double offset = _itemOffsets[cell.index];
    double x = _horizontal ? padding.left + offset : padding.left;
    double y = _horizontal ? padding.top : padding.top + offset;
    double width = _horizontal ? (cell.descriptor.width.value_or(cellView->measuredWidth() > 0 ? cellView->measuredWidth() : _estimatedItemSize.value_or(200.0)))
                               : cell.descriptor.width.value_or(cross);
    double height = _horizontal ? cell.descriptor.height.value_or(cross)
                                : cell.descriptor.height.value_or(cellView->measuredHeight() > 0 ? cellView->measuredHeight() : _estimatedItemSize.value_or(64.0));
    cellView->setCellFrame(x, y, width, height);
  }
}

void HybridListView::updateContentSize() {
  if (_contentNode == nullptr) return;
  syncViewportFromNode();
  double viewportWidth = _lastListWidth > 0 ? _lastListWidth : ::margelo::nitro::harmony_runtime::viewportSize().width;
  double viewportHeight = _lastListHeight > 0 ? _lastListHeight : ::margelo::nitro::harmony_runtime::viewportSize().height;
  const EdgeInsets padding = _contentPadding.value_or(EdgeInsets{0, 0, 0, 0});
  double total = 0;
  const double fallback = fallbackItemSize();
  for (size_t i = 0; i < _items.size(); ++i) {
    total += itemAxisSize(i, fallback);
  }
  if (_horizontal) {
    detail::setWidthHeight(_contentNode, padding.left + total + padding.right, viewportHeight);
  } else {
    detail::setWidthHeight(_contentNode, viewportWidth, padding.top + total + padding.bottom);
  }
  nativeApi()->resetAttribute(_contentNode, NODE_POSITION);
}

// ---------------------------------------------------------------------------
// TextInput
// ---------------------------------------------------------------------------

HybridTextInput::HybridTextInput(bool multiline)
    : HybridView(multiline ? ARKUI_NODE_TEXT_AREA : ARKUI_NODE_TEXT_INPUT), _multiline(multiline) {
  auto* api = nativeApi();
  detail::setInt(_state->node, NODE_FOCUSABLE, 1);
  detail::setUint(_state->node, NODE_FONT_COLOR, detail::colorToArgb(0x000000ff));
  detail::setFloat(_state->node, NODE_FONT_SIZE, 17.0f);
  (void)api;
  auto eventType = _multiline ? NODE_TEXT_AREA_ON_CHANGE : NODE_TEXT_INPUT_ON_CHANGE;
  api->registerNodeEvent(_state->node, eventType, 0, _state.get());
  auto selectionEvent = _multiline ? NODE_TEXT_AREA_ON_TEXT_SELECTION_CHANGE : NODE_TEXT_INPUT_ON_TEXT_SELECTION_CHANGE;
  api->registerNodeEvent(_state->node, selectionEvent, 0, _state.get());
  api->registerNodeEvent(_state->node, NODE_ON_FOCUS, 0, _state.get());
  api->registerNodeEvent(_state->node, NODE_ON_BLUR, 0, _state.get());
  _state->setMeasure([this](float width, NLConstraintMode widthMode, float height, NLConstraintMode heightMode) {
    if (auto measured = _state->measureIntrinsic(width, widthMode, height, heightMode)) {
      if (measured->width > 0 || measured->height > 0) return *measured;
    }
    double naturalWidth = std::max(40.0, static_cast<double>(_text.size()) * 17.0 * 0.58);
    double resultWidth = widthMode == NLMeasureExactly ? width : (widthMode == NLMeasureAtMost ? std::min(naturalWidth + 16.0, static_cast<double>(width)) : naturalWidth + 16.0);
    double resultHeight = heightMode == NLMeasureExactly ? height : (_multiline ? 120.0 : 44.0);
    if (heightMode == NLMeasureAtMost) resultHeight = std::min(resultHeight, static_cast<double>(height));
    return Size{std::max(0.0, resultWidth), std::max(0.0, resultHeight)};
  });
}

HybridTextInput::~HybridTextInput() {
  if (_restoreTimer != 0) {
    ::margelo::nitro::harmony_runtime::cancelTimer(_restoreTimer);
    _restoreTimer = 0;
  }
}

namespace {

std::vector<std::weak_ptr<HybridTextInput>>& liveTextInputs() {
  static auto* inputs = new std::vector<std::weak_ptr<HybridTextInput>>();
  return *inputs;
}

} // namespace

std::shared_ptr<HybridTextInput> HybridTextInput::create(bool multiline) {
  auto input = std::make_shared<HybridTextInput>(multiline);
  liveTextInputs().push_back(input);
  return input;
}

std::weak_ptr<HybridTextInput> focusedTextInput() {
  auto& inputs = liveTextInputs();
  std::weak_ptr<HybridTextInput> found;
  for (auto it = inputs.begin(); it != inputs.end();) {
    if (auto input = it->lock()) {
      if (input->getIsFocused()) found = input;
      ++it;
    } else {
      it = inputs.erase(it);
    }
  }
  return found;
}

void HybridTextInput::setShowKeyboardOnFocus(bool show) {
  if (!_state || _state->node == nullptr) return;
  const auto attr = _multiline ? NODE_TEXT_AREA_SHOW_KEYBOARD_ON_FOCUS : NODE_TEXT_INPUT_SHOW_KEYBOARD_ON_FOCUS;
  detail::setInt(_state->node, attr, show ? 1 : 0);
  _keyboardSuppressed = !show;
  if (show && _restoreTimer != 0) {
    ::margelo::nitro::harmony_runtime::cancelTimer(_restoreTimer);
    _restoreTimer = 0;
  }
}

bool HybridTextInput::refocusWithoutKeyboard() {
  if (!_state || _state->node == nullptr) return false;
  return OH_ArkUI_FocusRequest(_state->node) == ARKUI_ERROR_CODE_NO_ERROR;
}

bool HybridTextInput::getMultiline() { return _multiline; }
std::string HybridTextInput::getText() { return _text; }
std::optional<TextRange> HybridTextInput::readNativeSelection() {
  if (_state == nullptr || _state->node == nullptr) return std::nullopt;
  auto* api = nativeApi();
  if (api == nullptr) return std::nullopt;
  auto attr = _multiline ? NODE_TEXT_AREA_TEXT_SELECTION : NODE_TEXT_INPUT_TEXT_SELECTION;
  const ArkUI_AttributeItem* item = api->getAttribute(_state->node, attr);
  if (item == nullptr || item->value == nullptr || item->size < 2) return std::nullopt;
  int32_t start = item->value[0].i32;
  int32_t end = item->value[1].i32;
  if (start < 0 || end < 0) return std::nullopt;
  if (start > end) std::swap(start, end);
  int32_t length = static_cast<int32_t>(_text.size());
  start = std::clamp(start, 0, length);
  end = std::clamp(end, 0, length);
  return TextRange{static_cast<double>(start), static_cast<double>(end)};
}

std::optional<TextRange> HybridTextInput::getSelectedTextRange() {
  if (auto native = readNativeSelection()) {
    _selection = native;
    return _selection;
  }
  return _selection;
}

std::optional<TextRange> HybridTextInput::getMarkedTextRange() { return std::nullopt; }
std::optional<std::string> HybridTextInput::getPlaceholder() { return _placeholder; }

void HybridTextInput::setPlaceholder(const std::optional<std::string>& placeholder) {
  _placeholder = placeholder;
  auto* api = nativeApi();
  (void)api;
  auto attr = _multiline ? NODE_TEXT_AREA_PLACEHOLDER : NODE_TEXT_INPUT_PLACEHOLDER;
  if (placeholder.has_value()) {
    detail::setString(_state->node, attr, *placeholder);
  } else {
    detail::reset(_state->node, attr);
  }
  NLMarkDirty(_state->layoutNode);
  notifyLayoutInvalidated();
}

bool HybridTextInput::getIsFocused() { return _focused; }

void HybridTextInput::setText(const std::string& text) {
  if (text == _text) return;
  _text = text;
  auto attr = _multiline ? NODE_TEXT_AREA_TEXT : NODE_TEXT_INPUT_TEXT;
  detail::setString(_state->node, attr, _text);
  NLMarkDirty(_state->layoutNode);
  notifyLayoutInvalidated();
}

void HybridTextInput::setOnBeforeTextChange(const std::optional<Callback<std::string(const TextInputEdit& edit)>>& callback) {
  _beforeChange = callback;
}

bool HybridTextInput::focus() {
  if (_keyboardSuppressed) {
    // An explicit focus() from JS (or a tap that reaches it) shows the keyboard again.
    setShowKeyboardOnFocus(true);
  }
  auto result = OH_ArkUI_FocusRequest(_state->node);
  return result == ARKUI_ERROR_CODE_NO_ERROR;
}

bool HybridTextInput::blur() {
  OH_ArkUI_FocusClear(::margelo::nitro::harmony_runtime::uiContext());
  return true;
}

ListenerSubscription HybridTextInput::addOnTextChangedListener(const Callback<void(const TextInputChange& change)>& listener) {
  auto entry = std::make_shared<Callback<void(const TextInputChange&)>>(listener);
  _textListeners.push_back(entry);
  auto* list = &_textListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

ListenerSubscription HybridTextInput::addOnSelectionChangedListener(const Callback<void(const TextInputChange& change)>& listener) {
  auto entry = std::make_shared<Callback<void(const TextInputChange&)>>(listener);
  _selectionListeners.push_back(entry);
  auto* list = &_selectionListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

ListenerSubscription HybridTextInput::addOnLayoutInvalidatedListener(const Callback<void()>& listener) {
  auto entry = std::make_shared<Callback<void()>>(listener);
  _layoutListeners.push_back(entry);
  auto* list = &_layoutListeners;
  return ListenerSubscription{Callback<void()>::make([list, entry]() {
    auto it = std::find(list->begin(), list->end(), entry);
    if (it != list->end()) list->erase(it);
  })};
}

void HybridTextInput::notifyLayoutInvalidated() {
  auto listeners = _layoutListeners;
  for (auto& listener : listeners) {
    if (listener && listener->isValid()) {
      try {
        listener->callSync();
      } catch (...) {
      }
    }
  }
}

void HybridTextInput::handleTextChange(const std::string& nextText) {
  if (nextText == _text) return;
  std::string finalText = nextText;
  if (_beforeChange.has_value() && _beforeChange->isValid()) {
    try {
      std::string result = _beforeChange->callSync(TextInputEdit{_text, nextText});
      if (result == _text) {
        auto attr = _multiline ? NODE_TEXT_AREA_TEXT : NODE_TEXT_INPUT_TEXT;
        detail::setString(_state->node, attr, _text);
        NLMarkDirty(_state->layoutNode);
        return;
      }
      if (result == nextText) {
        finalText = nextText;
      } else {
        finalText = result;
        auto attr = _multiline ? NODE_TEXT_AREA_TEXT : NODE_TEXT_INPUT_TEXT;
        detail::setString(_state->node, attr, finalText);
      }
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
      auto attr = _multiline ? NODE_TEXT_AREA_TEXT : NODE_TEXT_INPUT_TEXT;
      detail::setString(_state->node, attr, _text);
      return;
    }
  }
  if (finalText == _text) return;
  _text = finalText;
  NLMarkDirty(_state->layoutNode);
  notifyLayoutInvalidated();
  if (!_selection.has_value() || _focused) {
    if (auto native = readNativeSelection()) _selection = native;
  }
  TextInputChange change;
  change.text = _text;
  change.selectedTextRange = _selection;
  auto listeners = _textListeners;
  for (auto& listener : listeners) {
    if (listener && listener->isValid()) {
      try {
        listener->callSync(change);
      } catch (...) {
        GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
      }
    }
  }
}

void HybridTextInput::handleFocus(bool focused) {
  _focused = focused;
  if (focused) {
    if (auto native = readNativeSelection()) _selection = native;
    if (_restoreTimer != 0) {
      ::margelo::nitro::harmony_runtime::cancelTimer(_restoreTimer);
      _restoreTimer = 0;
    }
  } else if (_keyboardSuppressed && _restoreTimer == 0) {
    // Keyboard.dismiss({ keepFocus }) blurs and refocuses this input while the IME
    // stays hidden. Restore keyboard-on-focus for later focus changes unless the
    // dismissal refocuses it first.
    std::weak_ptr<HybridTextInput> weak = std::dynamic_pointer_cast<HybridTextInput>(shared());
    _restoreTimer = ::margelo::nitro::harmony_runtime::scheduleTimer(700.0, 0.0, [weak]() {
      auto input = weak.lock();
      if (!input) return;
      input->_restoreTimer = 0;
      if (!input->_focused && input->_keyboardSuppressed) {
        input->setShowKeyboardOnFocus(true);
      }
    });
  }
}

void HybridTextInput::handleSelectionChange(int32_t start, int32_t end) {
  if (start < 0 || end < 0) return;
  if (start > end) std::swap(start, end);
  int32_t length = static_cast<int32_t>(_text.size());
  start = std::clamp(start, 0, length);
  end = std::clamp(end, 0, length);
  TextRange range{static_cast<double>(start), static_cast<double>(end)};
  if (_selection.has_value() && _selection->start == range.start && _selection->end == range.end) return;
  _selection = range;
  notifySelectionChanged();
}

void HybridTextInput::notifySelectionChanged() {
  TextInputChange change;
  change.text = _text;
  change.selectedTextRange = _selection;
  auto listeners = _selectionListeners;
  for (auto& listener : listeners) {
    if (listener && listener->isValid()) {
      try {
        listener->callSync(change);
      } catch (...) {
        GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Gestures
// ---------------------------------------------------------------------------

std::shared_ptr<HybridGestureRecognizerSpec> HybridGestureRecognizer::sharedSpec() {
  return std::dynamic_pointer_cast<HybridGestureRecognizerSpec>(shared());
}

void HybridGestureRecognizer::cancelTimer() {
  if (_timer != 0) {
    ::margelo::nitro::harmony_runtime::cancelTimer(_timer);
    _timer = 0;
  }
}

void HybridGestureRecognizer::onTouchDown(ViewState&, double x, double y, double time) {
  _startX = x;
  _startY = y;
  _lastX = x;
  _lastY = y;
  _downTime = time;
}
void HybridGestureRecognizer::onTouchMove(ViewState&, double x, double y, double time) {
  _lastX = x;
  _lastY = y;
}
void HybridGestureRecognizer::onTouchUp(ViewState&, double, double, double) {}
void HybridGestureRecognizer::onTouchCancel(ViewState&, double, double, double) {}
void HybridGestureRecognizer::reset() {
  cancelTimer();
  _state = GestureRecognizerState::POSSIBLE;
  _numberOfTouches = 0;
}

std::shared_ptr<HybridTapGestureRecognizer> HybridTapGestureRecognizer::constructor() {
  return std::make_shared<HybridTapGestureRecognizer>();
}

double HybridTapGestureRecognizer::getNumberOfTapsRequired() { return _tapsRequired; }
void HybridTapGestureRecognizer::setNumberOfTapsRequired(double value) {
  if (!std::isfinite(value) || value < 1 || std::floor(value) != value) throw std::runtime_error("numberOfTapsRequired must be a positive integer.");
  _tapsRequired = value;
}
double HybridTapGestureRecognizer::getNumberOfTouchesRequired() { return _touchesRequired; }
void HybridTapGestureRecognizer::setNumberOfTouchesRequired(double value) {
  if (!std::isfinite(value) || value < 1 || std::floor(value) != value) throw std::runtime_error("numberOfTouchesRequired must be a positive integer.");
  _touchesRequired = value;
}
std::optional<Callback<bool(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> HybridTapGestureRecognizer::getGestureRecognizerShouldBegin() { return _shouldBeginCb; }
void HybridTapGestureRecognizer::setGestureRecognizerShouldBegin(const std::optional<Callback<bool(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& value) { _shouldBeginCb = value; }
std::optional<Callback<void(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> HybridTapGestureRecognizer::getOnTap() { return _onTap; }
void HybridTapGestureRecognizer::setOnTap(const std::optional<Callback<void(const std::shared_ptr<HybridTapGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& value) { _onTap = value; }

void HybridTapGestureRecognizer::onTouchDown(ViewState& state, double x, double y, double time) {
  if (!_isEnabled) return;
  HybridGestureRecognizer::onTouchDown(state, x, y, time);
  _state = GestureRecognizerState::POSSIBLE;
  _numberOfTouches = 1;
  (void)state;
}

void HybridTapGestureRecognizer::onTouchMove(ViewState&, double, double, double) {
  if (!_isEnabled) return;
}

void HybridTapGestureRecognizer::onTouchUp(ViewState& state, double x, double y, double time) {
  if (!_isEnabled) return;
  _numberOfTouches = 0;
  double distance = std::hypot(x - _startX, y - _startY);
  auto view = state.owner ? state.owner->sharedSpec() : nullptr;
  if (distance <= 20.0) {
    if (_tapsRequired <= 1.0) {
      _state = GestureRecognizerState::ENDED;
      if (_onTap.has_value() && _onTap->isValid() && view) {
        try {
          _onTap->callSync(std::dynamic_pointer_cast<HybridTapGestureRecognizerSpec>(shared()), view);
        } catch (...) {
          GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
        }
      }
      _state = GestureRecognizerState::POSSIBLE;
    } else {
      if (time - _lastUpTime < 400.0) {
        _taps++;
      } else {
        _taps = 1;
      }
      _lastUpTime = time;
      if (_taps >= static_cast<int>(_tapsRequired)) {
        _taps = 0;
        _state = GestureRecognizerState::ENDED;
        if (_onTap.has_value() && _onTap->isValid() && view) {
          try {
            _onTap->callSync(std::dynamic_pointer_cast<HybridTapGestureRecognizerSpec>(shared()), view);
          } catch (...) {
            GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
          }
        }
        _state = GestureRecognizerState::POSSIBLE;
      }
    }
  } else {
    _state = GestureRecognizerState::FAILED;
    _state = GestureRecognizerState::POSSIBLE;
  }
  (void)time;
}

void HybridTapGestureRecognizer::onTouchCancel(ViewState&, double, double, double) {
  _numberOfTouches = 0;
  _state = GestureRecognizerState::CANCELLED;
  _state = GestureRecognizerState::POSSIBLE;
}

void HybridTapGestureRecognizer::reset() {
  HybridGestureRecognizer::reset();
  _taps = 0;
}

HybridLongPressGestureRecognizer::~HybridLongPressGestureRecognizer() {
  cancelTimer();
}

std::shared_ptr<HybridLongPressGestureRecognizer> HybridLongPressGestureRecognizer::constructor() {
  return std::make_shared<HybridLongPressGestureRecognizer>();
}

double HybridLongPressGestureRecognizer::getMinimumPressDuration() { return _minimumPressDuration; }
void HybridLongPressGestureRecognizer::setMinimumPressDuration(double value) {
  if (!std::isfinite(value) || value < 0) throw std::runtime_error("minimumPressDuration must be finite and non-negative.");
  _minimumPressDuration = value;
}
double HybridLongPressGestureRecognizer::getAllowableMovement() { return _allowableMovement; }
void HybridLongPressGestureRecognizer::setAllowableMovement(double value) {
  if (!std::isfinite(value) || value < 0) throw std::runtime_error("allowableMovement must be finite and non-negative.");
  _allowableMovement = value;
}
double HybridLongPressGestureRecognizer::getNumberOfTapsRequired() { return _tapsRequired; }
void HybridLongPressGestureRecognizer::setNumberOfTapsRequired(double value) { _tapsRequired = value; }
double HybridLongPressGestureRecognizer::getNumberOfTouchesRequired() { return _touchesRequired; }
void HybridLongPressGestureRecognizer::setNumberOfTouchesRequired(double value) { _touchesRequired = value; }
std::optional<Callback<bool(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> HybridLongPressGestureRecognizer::getGestureRecognizerShouldBegin() { return _shouldBeginCb; }
void HybridLongPressGestureRecognizer::setGestureRecognizerShouldBegin(const std::optional<Callback<bool(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& value) { _shouldBeginCb = value; }
std::optional<Callback<void(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> HybridLongPressGestureRecognizer::getOnLongPress() { return _onLongPress; }
void HybridLongPressGestureRecognizer::setOnLongPress(const std::optional<Callback<void(const std::shared_ptr<HybridLongPressGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& value) { _onLongPress = value; }

void HybridLongPressGestureRecognizer::emit(ViewState& state, GestureRecognizerState next) {
  _state = next;
  auto view = state.owner ? state.owner->sharedSpec() : nullptr;
  if (_onLongPress.has_value() && _onLongPress->isValid() && view) {
    try {
      _onLongPress->callSync(std::dynamic_pointer_cast<HybridLongPressGestureRecognizerSpec>(shared()), view);
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
    }
  }
}

void HybridLongPressGestureRecognizer::begin(ViewState& state) {
  if (_state != GestureRecognizerState::POSSIBLE) return;
  auto view = state.owner ? state.owner->sharedSpec() : nullptr;
  if (!_shouldBegin(_shouldBeginCb, view)) {
    _state = GestureRecognizerState::FAILED;
    return;
  }
  emit(state, GestureRecognizerState::BEGAN);
}

void HybridLongPressGestureRecognizer::onTouchDown(ViewState& state, double x, double y, double time) {
  cancelTimer();
  if (!_isEnabled) return;
  HybridGestureRecognizer::onTouchDown(state, x, y, time);
  _state = GestureRecognizerState::POSSIBLE;
  _numberOfTouches = 1;
  _taps = 0;
  auto weakOwner = state.owner ? std::weak_ptr<HybridLongPressGestureRecognizer>(std::dynamic_pointer_cast<HybridLongPressGestureRecognizer>(shared())) : std::weak_ptr<HybridLongPressGestureRecognizer>();
  (void)weakOwner;
  if (_minimumPressDuration <= 0.0) {
    begin(state);
  } else {
    auto self = std::dynamic_pointer_cast<HybridLongPressGestureRecognizer>(shared());
    auto weak = std::weak_ptr<HybridLongPressGestureRecognizer>(self);
    _timer = ::margelo::nitro::harmony_runtime::scheduleTimer(_minimumPressDuration * 1000.0, 0.0, [weak, &state]() {
      auto lock = weak.lock();
      if (!lock) return;
      lock->_timer = 0;
      if (lock->_state == GestureRecognizerState::POSSIBLE) lock->begin(state);
    });
  }
}

void HybridLongPressGestureRecognizer::onTouchMove(ViewState& state, double x, double y, double time) {
  if (std::hypot(x - _startX, y - _startY) > _allowableMovement) {
    cancelTimer();
    if (_state == GestureRecognizerState::BEGAN) {
      emit(state, GestureRecognizerState::CANCELLED);
    }
    _state = GestureRecognizerState::FAILED;
  } else if (_state == GestureRecognizerState::BEGAN) {
    (void)state;
    (void)time;
  }
  HybridGestureRecognizer::onTouchMove(state, x, y, time);
}

void HybridLongPressGestureRecognizer::onTouchUp(ViewState& state, double x, double y, double time) {
  cancelTimer();
  _numberOfTouches = 0;
  if (_state == GestureRecognizerState::BEGAN) {
    emit(state, GestureRecognizerState::ENDED);
  } else if (_state == GestureRecognizerState::POSSIBLE) {
    _state = GestureRecognizerState::FAILED;
  }
  _state = GestureRecognizerState::POSSIBLE;
  (void)x;
  (void)y;
  (void)time;
}

void HybridLongPressGestureRecognizer::onTouchCancel(ViewState& state, double x, double y, double time) {
  cancelTimer();
  _numberOfTouches = 0;
  if (_state == GestureRecognizerState::BEGAN) {
    emit(state, GestureRecognizerState::CANCELLED);
  }
  _state = GestureRecognizerState::POSSIBLE;
  (void)x;
  (void)y;
  (void)time;
}

void HybridLongPressGestureRecognizer::reset() {
  HybridGestureRecognizer::reset();
  _taps = 0;
}

std::shared_ptr<HybridPanGestureRecognizer> HybridPanGestureRecognizer::constructor() {
  return std::make_shared<HybridPanGestureRecognizer>();
}

double HybridPanGestureRecognizer::getMaximumNumberOfTouches() { return _maximumNumberOfTouches; }
void HybridPanGestureRecognizer::setMaximumNumberOfTouches(double value) {
  if (!std::isfinite(value) || value < 1) throw std::runtime_error("maximumNumberOfTouches must be at least 1.");
  _maximumNumberOfTouches = value;
}
double HybridPanGestureRecognizer::getMinimumNumberOfTouches() { return _minimumNumberOfTouches; }
void HybridPanGestureRecognizer::setMinimumNumberOfTouches(double value) {
  if (!std::isfinite(value) || value < 1) throw std::runtime_error("minimumNumberOfTouches must be at least 1.");
  _minimumNumberOfTouches = value;
}
std::optional<Callback<bool(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> HybridPanGestureRecognizer::getGestureRecognizerShouldBegin() { return _shouldBeginCb; }
void HybridPanGestureRecognizer::setGestureRecognizerShouldBegin(const std::optional<Callback<bool(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& value) { _shouldBeginCb = value; }
std::optional<Callback<void(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>> HybridPanGestureRecognizer::getOnPan() { return _onPan; }
void HybridPanGestureRecognizer::setOnPan(const std::optional<Callback<void(const std::shared_ptr<HybridPanGestureRecognizerSpec>& recognizer, const std::shared_ptr<HybridViewSpec>& view)>>& value) { _onPan = value; }

Point HybridPanGestureRecognizer::mapVector(const std::shared_ptr<HybridViewSpec>&, double x, double y) {
  return Point{x, y};
}

Point HybridPanGestureRecognizer::translation(const std::shared_ptr<HybridViewSpec>& inParent) {
  (void)inParent;
  return Point{_dx, _dy};
}

Point HybridPanGestureRecognizer::velocity(const std::shared_ptr<HybridViewSpec>& inParent) {
  (void)inParent;
  return Point{_vx, _vy};
}

void HybridPanGestureRecognizer::emit(ViewState& state, GestureRecognizerState next) {
  _state = next;
  auto view = state.owner ? state.owner->sharedSpec() : nullptr;
  if (_onPan.has_value() && _onPan->isValid() && view) {
    try {
      _onPan->callSync(std::dynamic_pointer_cast<HybridPanGestureRecognizerSpec>(shared()), view);
    } catch (...) {
      GlobalErrorHandler::reportError(ErrorSource::UICallback, std::current_exception());
    }
  }
}

void HybridPanGestureRecognizer::onTouchDown(ViewState& state, double x, double y, double time) {
  if (!_isEnabled) return;
  HybridGestureRecognizer::onTouchDown(state, x, y, time);
  _state = GestureRecognizerState::POSSIBLE;
  _numberOfTouches = 1;
  _dx = _dy = _vx = _vy = 0;
  _previousX = x;
  _previousY = y;
  _previousTime = time;
}

void HybridPanGestureRecognizer::onTouchMove(ViewState& state, double x, double y, double time) {
  if (!_isEnabled) return;
  _lastX = x;
  _lastY = y;
  _dx = x - _startX;
  _dy = y - _startY;
  double dt = (time - _previousTime) / 1000.0;
  if (dt > 0.001) {
    _vx = (x - _previousX) / dt;
    _vy = (y - _previousY) / dt;
  }
  _previousX = x;
  _previousY = y;
  _previousTime = time;
  if (_state == GestureRecognizerState::POSSIBLE) {
    if (std::hypot(_dx, _dy) > 2.0) {
      auto view = state.owner ? state.owner->sharedSpec() : nullptr;
      if (!_shouldBegin(_shouldBeginCb, view)) {
        _state = GestureRecognizerState::FAILED;
        return;
      }
      emit(state, GestureRecognizerState::BEGAN);
      emit(state, GestureRecognizerState::CHANGED);
    }
  } else if (_state == GestureRecognizerState::BEGAN || _state == GestureRecognizerState::CHANGED) {
    emit(state, GestureRecognizerState::CHANGED);
  }
}

void HybridPanGestureRecognizer::onTouchUp(ViewState& state, double, double, double time) {
  if (!_isEnabled) return;
  _numberOfTouches = 0;
  if (_state == GestureRecognizerState::BEGAN || _state == GestureRecognizerState::CHANGED) {
    emit(state, GestureRecognizerState::ENDED);
  }
  _state = GestureRecognizerState::POSSIBLE;
  _vx = _vy = 0;
  (void)time;
}

void HybridPanGestureRecognizer::onTouchCancel(ViewState& state, double x, double y, double time) {
  _numberOfTouches = 0;
  if (_state == GestureRecognizerState::BEGAN || _state == GestureRecognizerState::CHANGED) {
    emit(state, GestureRecognizerState::CANCELLED);
  }
  _state = GestureRecognizerState::POSSIBLE;
  (void)x;
  (void)y;
  (void)time;
}

void HybridPanGestureRecognizer::reset() {
  HybridGestureRecognizer::reset();
  _dx = _dy = _vx = _vy = 0;
}

} // namespace margelo::nitro::renderer::harmony
