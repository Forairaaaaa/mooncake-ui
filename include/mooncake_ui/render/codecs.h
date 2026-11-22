#pragma once

#if defined(MCUI_RENDER_CODEC_QOI) || defined(MCUI_RENDER_CODEC_PNG) || \
    defined(MCUI_RENDER_CODEC_JPEG)

#include <cstddef>
#include <cstdint>

#include "mooncake_ui/render/surface.h"
#include "mooncake_ui/render/types.h"

namespace mcui::render {

struct ImageInfo {
  int16_t width = 0;
  int16_t height = 0;
  uint8_t channels = 0;
  PixelFormat native_format = PixelFormat::kRgb565;
};

struct CodecScratch {
  void* data = nullptr;
  std::size_t size_bytes = 0;

  constexpr bool Valid() const { return data != nullptr && size_bytes > 0; }
};

enum class CodecStatus : uint8_t {
  kOk = 0,
  kInvalidData = 1,
  kUnsupportedFormat = 2,
  kInvalidConfig = 3,
  kScratchExhausted = 4,
};

using DecodeRowCallback = bool (*)(int16_t y, const uint8_t* row_bytes, int16_t width,
                                   PixelFormat row_format, void* user_data);

#if defined(MCUI_RENDER_CODEC_QOI)
std::size_t QoiStreamScratchBytes(int16_t width, PixelFormat row_format);
CodecStatus ProbeQoi(const uint8_t* data, std::size_t size, ImageInfo& out_info);
CodecStatus DecodeQoiToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               bool dither = false);
CodecStatus DecodeQoiStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
#endif

#if defined(MCUI_RENDER_CODEC_PNG)
std::size_t PngDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbePng(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                     CodecScratch scratch);
CodecStatus DecodePngToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               CodecScratch scratch, bool dither = false);
CodecStatus DecodePngStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                            bool dither = false);
#endif

#if defined(MCUI_RENDER_CODEC_JPEG)
enum class JpegScale : uint8_t {
  kFull = 0,
  kHalf = 1,
  kQuarter = 2,
  kEighth = 3,
};

std::size_t JpegDecoderScratchBytes(int16_t max_width = 0);
CodecStatus ProbeJpeg(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                      CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                                CodecScratch scratch, JpegScale scale = JpegScale::kFull);
CodecStatus DecodeJpegStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                             CodecScratch scratch, DecodeRowCallback cb, void* user_data = nullptr,
                             JpegScale scale = JpegScale::kFull);
#endif

}

#endif
