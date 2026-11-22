#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>

#include "media_test_assets.h"
#include "mooncake_ui/render/codecs.h"

namespace {

using namespace mcui::render;
using namespace mcui::examples;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

constexpr PixelFormat kFormats[] = {PixelFormat::kRgb565, PixelFormat::kRgb565Swapped,
                                    PixelFormat::kArgb8888};

struct Rows {
  Surface output;
  int next = 0;
  int limit = 0;
  bool valid = true;

  static bool Capture(int16_t y, const uint8_t* data, int16_t width, PixelFormat format,
                      void* user) {
    auto& self = *static_cast<Rows*>(user);
    if (y != self.next || width != self.output.width || format != self.output.format ||
        y >= self.output.height || data == nullptr) {
      self.valid = false;
      return false;
    }
    std::memcpy(self.output.RowBytes(y), data, width * BytesPerPixel(format));
    return ++self.next < self.limit;
  }
};

#if defined(MCUI_RENDER_CODEC_QOI) || defined(MCUI_RENDER_CODEC_PNG)
constexpr Color kFirst{210, 101, 17, 128};

template <typename Decode, typename Stream>
bool CheckLosslessOutputs(Decode decode, Stream stream) {
  alignas(uint32_t) std::array<uint8_t, 64> full;
  alignas(uint32_t) std::array<uint8_t, 64> streamed;
  for (const auto format : kFormats) {
    full.fill(0xa5);
    streamed.fill(0xa5);
    const auto target = Surface::FromBytes(full.data(), 4, 3, 20, format);
    Rows rows{.output = Surface::FromBytes(streamed.data(), 4, 3, 20, format), .limit = 4};
    CHECK(decode(target, true) == CodecStatus::kOk);
    CHECK(stream(format, rows, true) == CodecStatus::kOk && rows.valid && rows.next == 3);
    CHECK(full == streamed);
    if (format == PixelFormat::kArgb8888) {
      CHECK(target.RowArgb8888(0)[0] == kFirst.ToPremulArgb8888());
      CHECK(target.RowArgb8888(0)[2] == 0);
    } else {
      CHECK(target.RowPtr(0)[0] ==
            (format == PixelFormat::kRgb565 ? kFirst.ToRgb565() : kFirst.ToRgb565Swapped()));
      const auto dithered = target.RowPtr(1)[0];
      CHECK(decode(target, false) == CodecStatus::kOk);
      CHECK(dithered != target.RowPtr(1)[0]);
    }
    CHECK(full[19] == 0xa5 && full[39] == 0xa5);
    rows.next = 0;
    rows.limit = 1;
    CHECK(stream(format, rows, false) == CodecStatus::kOk && rows.valid && rows.next == 1);
  }
  return true;
}
#endif

#if defined(MCUI_RENDER_CODEC_QOI)
bool Qoi() {
  ImageInfo info;
  CHECK(ProbeQoi(kTestQoiRgb, sizeof(kTestQoiRgb), info) == CodecStatus::kOk && info.channels == 3);
  CHECK(ProbeQoi(kTestQoiRgba, sizeof(kTestQoiRgba), info) == CodecStatus::kOk &&
        info.channels == 4);
  CHECK(info.width == 4 && info.height == 3 && info.native_format == PixelFormat::kArgb8888);
  uint8_t row[16]{};
  const auto decode = [](const Surface& target, bool dither) {
    return DecodeQoiToSurface(kTestQoiRgba, sizeof(kTestQoiRgba), target, dither);
  };
  const auto stream = [&](PixelFormat f, Rows& rows, bool dither) {
    return DecodeQoiStream(kTestQoiRgba, sizeof(kTestQoiRgba), f, {row, sizeof(row)}, Rows::Capture,
                           &rows, dither);
  };
  CHECK(CheckLosslessOutputs(decode, stream));
  uint32_t pixels[12]{};
  const auto rgb = Surface::FromArgb8888(pixels, 4, 3, 4);
  CHECK(DecodeQoiToSurface(kTestQoiRgb, sizeof(kTestQoiRgb), rgb) == CodecStatus::kOk);
  CHECK(pixels[0] == 0xffd26511);
  CHECK(QoiStreamScratchBytes(4, PixelFormat::kArgb8888) == 16);
  CHECK(decode(Surface::FromArgb8888(pixels, 3, 3, 4), false) == CodecStatus::kInvalidConfig);
  CHECK(decode(Surface::FromAlpha8(row, 4, 3, 4), false) == CodecStatus::kInvalidConfig);
  CHECK(DecodeQoiStream(kTestQoiRgba, sizeof(kTestQoiRgba), PixelFormat::kArgb8888, {row, 15},
                        Rows::Capture) == CodecStatus::kScratchExhausted);
  CHECK(DecodeQoiStream(kTestQoiRgba, sizeof(kTestQoiRgba), PixelFormat::kArgb8888,
                        {row, sizeof(row)}, nullptr) == CodecStatus::kInvalidConfig);
  for (std::size_t i = 0; i < sizeof(kTestQoiRgba); ++i) {
    CHECK(ProbeQoi(kTestQoiRgba, i, info) == CodecStatus::kInvalidData);
  }
  auto corrupt = std::to_array(kTestQoiRgba);
  corrupt.front() = 0;
  CHECK(ProbeQoi(corrupt.data(), corrupt.size(), info) == CodecStatus::kInvalidData);
  return true;
}
#endif

#if defined(MCUI_RENDER_CODEC_PNG)
uint32_t Crc(const uint8_t* data, std::size_t count) {
  uint32_t crc = UINT32_MAX;
  for (std::size_t i = 0; i < count; ++i) {
    crc ^= data[i];
    for (int j = 0; j < 8; ++j) {
      crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0u);
    }
  }
  return ~crc;
}

bool Png() {
  uint8_t storage[64 * 1024]{};
  const CodecScratch scratch{storage + 1, PngDecoderScratchBytes(4)};
  ImageInfo info;
  CHECK(ProbePng(kTestPngRgb, sizeof(kTestPngRgb), info, scratch) == CodecStatus::kOk);
  CHECK(info.width == 4 && info.height == 3 && info.channels == 3);
  CHECK(ProbePng(kTestPngRgba, sizeof(kTestPngRgba), info, scratch) == CodecStatus::kOk);
  CHECK(info.channels == 4 && info.native_format == PixelFormat::kArgb8888);
  const auto decode = [&](const Surface& target, bool dither) {
    return DecodePngToSurface(kTestPngRgba, sizeof(kTestPngRgba), target, scratch, dither);
  };
  const auto stream = [&](PixelFormat f, Rows& rows, bool dither) {
    return DecodePngStream(kTestPngRgba, sizeof(kTestPngRgba), f, scratch, Rows::Capture, &rows,
                           dither);
  };
  CHECK(CheckLosslessOutputs(decode, stream));
  auto corrupt = std::to_array(kTestPngRgba);
  corrupt[28] = 1;
  const uint32_t crc = Crc(corrupt.data() + 12, 17);
  for (int i = 0; i < 4; ++i) {
    corrupt[29 + i] = static_cast<uint8_t>(crc >> (24 - i * 8));
  }
  CHECK(ProbePng(corrupt.data(), corrupt.size(), info, scratch) == CodecStatus::kUnsupportedFormat);
  corrupt[28] = 0;
  CHECK(ProbePng(corrupt.data(), corrupt.size(), info, scratch) == CodecStatus::kInvalidData);
  uint32_t pixels[12]{};
  const auto target = Surface::FromArgb8888(pixels, 4, 3, 4);
  CHECK(DecodePngToSurface(kTestPngRgba, sizeof(kTestPngRgba), target,
                           {scratch.data, scratch.size_bytes - 1}) ==
        CodecStatus::kScratchExhausted);
  CHECK(std::all_of(std::begin(pixels), std::end(pixels), [](auto x) { return x == 0; }));
  CHECK(decode(Surface::FromArgb8888(pixels, 4, 2, 4), false) == CodecStatus::kInvalidConfig);
  for (std::size_t i = 0; i < sizeof(kTestPngRgba); ++i) {
    CHECK(ProbePng(kTestPngRgba, i, info, scratch) == CodecStatus::kInvalidData);
  }
  return true;
}
#endif

#if defined(MCUI_RENDER_CODEC_JPEG)
bool Jpeg() {
  uint8_t storage[8 * 1024]{};
  constexpr int kWidth = 35;
  constexpr int kHeight = 19;
  CodecScratch scratch{storage + 1, JpegDecoderScratchBytes(kWidth)};
  ImageInfo info;
  CHECK(ProbeJpeg(kTestJpegGray, sizeof(kTestJpegGray), info, scratch) == CodecStatus::kOk);
  CHECK(info.width == kWidth && info.height == kHeight && info.channels == 1);
  CHECK(ProbeJpeg(kTestJpegProgressive, sizeof(kTestJpegProgressive), info, scratch) ==
        CodecStatus::kUnsupportedFormat);
  CHECK(ProbeJpeg(kTestJpegProgressive, sizeof(kTestJpegProgressive), info, scratch,
                  JpegScale::kEighth) == CodecStatus::kOk);
  CHECK(info.width == 3 && info.height == 3 && info.channels == 3);
  uint32_t thumbnail[9]{};
  CHECK(DecodeJpegToSurface(kTestJpegProgressive, sizeof(kTestJpegProgressive),
                            Surface::FromArgb8888(thumbnail, 3, 3, 3), scratch,
                            JpegScale::kEighth) == CodecStatus::kOk);
  CHECK((thumbnail[0] & 0xff000000) == 0xff000000);
  CHECK(ProbeJpeg(kTestJpegProgressive, sizeof(kTestJpegProgressive) - 2, info, scratch,
                  JpegScale::kEighth) == CodecStatus::kInvalidData);
  for (const auto scale :
       {JpegScale::kFull, JpegScale::kHalf, JpegScale::kQuarter, JpegScale::kEighth}) {
    const int divisor = 1 << static_cast<int>(scale);
    const int16_t width = (kWidth + divisor - 1) / divisor;
    const int16_t height = (kHeight + divisor - 1) / divisor;
    CHECK(ProbeJpeg(kTestJpeg, sizeof(kTestJpeg), info, scratch, scale) == CodecStatus::kOk);
    CHECK(info.width == width && info.height == height && info.channels == 3);
    for (const auto format : kFormats) {
      alignas(uint32_t) uint8_t pixels[kWidth * kHeight * 4]{};
      alignas(uint32_t) uint8_t streamed[sizeof(pixels)]{};
      const auto stride = width * BytesPerPixel(format);
      const auto target = Surface::FromBytes(pixels, width, height, stride, format);
      Rows rows{.output = Surface::FromBytes(streamed, width, height, stride, format),
                .limit = height + 1};
      CHECK(DecodeJpegToSurface(kTestJpeg, sizeof(kTestJpeg), target, scratch, scale) ==
            CodecStatus::kOk);
      CHECK(DecodeJpegStream(kTestJpeg, sizeof(kTestJpeg), format, scratch, Rows::Capture, &rows,
                             scale) == CodecStatus::kOk);
      CHECK(rows.next == height && rows.valid &&
            std::memcmp(streamed, pixels, sizeof(pixels)) == 0);
      rows.next = 0;
      rows.limit = 1;
      CHECK(DecodeJpegStream(kTestJpeg, sizeof(kTestJpeg), format, scratch, Rows::Capture, &rows,
                             scale) == CodecStatus::kOk &&
            rows.valid && rows.next == 1);
    }
  }
  uint32_t flat[19 * 17]{};
  const auto target = Surface::FromArgb8888(flat, 19, 17, 19);
  CHECK(DecodeJpegToSurface(kTestJpegFlat, sizeof(kTestJpegFlat), target, {storage, 10}) ==
            CodecStatus::kScratchExhausted &&
        flat[0] == 0);
  CHECK(DecodeJpegToSurface(kTestJpegFlat, sizeof(kTestJpegFlat), target, scratch) ==
        CodecStatus::kOk);
  CHECK((flat[0] & 0xff000000) == 0xff000000 && ((flat[0] >> 16) & 255) > 180 &&
        (flat[0] & 255) < 80);
  CHECK(std::all_of(std::begin(flat), std::end(flat), [&](auto x) { return x == flat[0]; }));
  auto corrupt = std::to_array(kTestJpeg);
  for (std::size_t i = 0; i < corrupt.size(); ++i) {
    CHECK(ProbeJpeg(corrupt.data(), i, info, scratch) == CodecStatus::kInvalidData);
  }
  corrupt[0] = 0;
  CHECK(ProbeJpeg(corrupt.data(), corrupt.size(), info, scratch) == CodecStatus::kInvalidData);
  return true;
}
#endif

}

bool RunTests() {
#if defined(MCUI_RENDER_CODEC_QOI)
  if (!Qoi()) {
    return false;
  }
#endif
#if defined(MCUI_RENDER_CODEC_PNG)
  if (!Png()) {
    return false;
  }
#endif
#if defined(MCUI_RENDER_CODEC_JPEG)
  if (!Jpeg()) {
    return false;
  }
#endif
  return true;
}
