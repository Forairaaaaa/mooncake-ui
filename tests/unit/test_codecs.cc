#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <span>
#include <utility>
#include <vector>

#include "media_test_assets.h"
#include "mooncake_ui/render/codecs.h"

#if MCUI_RENDER_CODEC_GIF
#include "headless_backend.h"
#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"
#endif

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

struct Input {
  const uint8_t* data;
  std::size_t size;
  std::size_t chunk;
  std::size_t pos = 0;
  std::size_t fault = SIZE_MAX;
  bool overread = false;
  bool forbidden = false;
  bool read_after_cancel = false;
  int seeks = 0;

  static int32_t Read(void* user, uint8_t* dst, std::size_t max_bytes) {
    auto& self = *static_cast<Input*>(user);
    if (self.forbidden) {
      self.read_after_cancel = true;
      return -1;
    }
    if (self.pos >= self.fault) {
      return self.overread ? static_cast<int32_t>(max_bytes + 1) : -1;
    }
    const auto count =
        std::min({self.size - self.pos, self.chunk, max_bytes, self.fault - self.pos});
    std::memcpy(dst, self.data + self.pos, count);
    self.pos += count;
    return static_cast<int32_t>(count);
  }

  static bool Seek(void* user, std::size_t offset) {
    auto& self = *static_cast<Input*>(user);
    ++self.seeks;
    if (offset > self.size) {
      return false;
    }
    self.pos = offset;
    return true;
  }

  ReadStream Stream(bool seekable = false) { return {Read, seekable ? Seek : nullptr, this}; }
};

template <class Stream>
concept CanUseAsStream = requires(Stream&& stream) { std::forward<Stream>(stream).AsStream(); };

static_assert(CanUseAsStream<MemoryReadStream&>);
static_assert(!CanUseAsStream<MemoryReadStream&&>);

bool MemoryStream() {
  constexpr uint8_t kData[] = {1, 3, 7};
  MemoryReadStream memory{kData, sizeof(kData)};
  auto stream = memory.AsStream(false);
  CHECK(stream.Valid() && !stream.Seekable());
  uint8_t output[3];
  CHECK(stream.read(stream.user_data, output, 1) == 1 && output[0] == 1);
  CHECK(stream.read(stream.user_data, output, 3) == 2 && output[0] == 3 && output[1] == 7);
  CHECK(stream.read(stream.user_data, output, 3) == 0);
  stream = memory.AsStream();
  CHECK(stream.Seekable() && stream.seek(stream.user_data, 0));
  CHECK(!stream.seek(stream.user_data, 4) && memory.pos == 0);
  CHECK(stream.read(stream.user_data, output, 3) == 3 &&
        std::memcmp(output, kData, sizeof(kData)) == 0);
  CHECK(stream.read(stream.user_data, nullptr, 1) == -1);
  memory.data = nullptr;
  CHECK(stream.read(stream.user_data, output, 3) == -1);
  return true;
}

#if MCUI_RENDER_CODEC_JPEG || MCUI_RENDER_CODEC_PNG
struct CancelRow {
  static bool Stop(int16_t, const uint8_t*, int16_t, PixelFormat, void* user) {
    static_cast<Input*>(user)->forbidden = true;
    return false;
  }
};

template <class Probe>
bool StreamErrors(const uint8_t* bytes, std::size_t length, Probe probe) {
  for (const auto cut : {length / 2, length - 2, length - 1}) {
    Input truncated{bytes, cut, 3};
    CHECK(probe(truncated.Stream()) == CodecStatus::kInvalidData);
    for (const bool overread : {false, true}) {
      Input broken{.data = bytes, .size = length, .chunk = 3, .fault = cut, .overread = overread};
      CHECK(probe(broken.Stream(true)) == CodecStatus::kIoError);
      CHECK(broken.seeks == 0);
    }
  }
  return true;
}

constexpr ImageInfo kSentinelInfo{12, 34, 5, PixelFormat::kAlpha8};

bool SameImageInfo(const ImageInfo& a, const ImageInfo& b) {
  return a.width == b.width && a.height == b.height && a.channels == b.channels &&
         a.native_format == b.native_format;
}

template <class Probe>
bool HeaderStreamErrors(std::span<const uint8_t> prefix, Probe probe) {
  bool unchanged = true;
  CHECK(StreamErrors(prefix.data(), prefix.size(), [&](ReadStream stream) {
    ImageInfo info = kSentinelInfo;
    const auto status = probe(stream, info);
    unchanged &= SameImageInfo(info, kSentinelInfo);
    return status;
  }));
  CHECK(unchanged);
  return true;
}
#endif

#if MCUI_RENDER_CODEC_PNG
bool PngReadStream() {
  uint8_t memory[64 * 1024];
  const CodecScratch scratch{memory + 1, PngStreamDecoderScratchBytes(4)};
  const CodecScratch old{memory + 1, PngDecoderScratchBytes(4)};
  for (const std::size_t chunk : {1, 3, 256}) {
    for (const auto format : kFormats) {
      Input input{kTestPngRgba, sizeof(kTestPngRgba), chunk};
      ImageInfo info;
      CHECK(ProbePng(input.Stream(), info, scratch) == CodecStatus::kOk);
      CHECK(info.width == 4 && info.height == 3 && info.channels == 4);
      alignas(uint32_t) uint8_t pixels[48]{};
      alignas(uint32_t) uint8_t expected[48]{};
      const auto target = Surface::FromBytes(pixels, 4, 3, 16, format);
      const auto reference = Surface::FromBytes(expected, 4, 3, 16, format);
      CHECK(DecodePngToSurface(kTestPngRgba, sizeof(kTestPngRgba), reference, old, true) ==
            CodecStatus::kOk);
      input.pos = 0;
      CHECK(DecodePngToSurface(input.Stream(true), target, scratch, true) == CodecStatus::kOk);
      CHECK(input.seeks == 0 && std::memcmp(pixels, expected, sizeof(pixels)) == 0);
      input.pos = 0;
      std::memset(pixels, 0, sizeof(pixels));
      Rows rows{.output = target, .limit = 4};
      CHECK(DecodePngStream(input.Stream(), format, scratch, Rows::Capture, &rows, true) ==
            CodecStatus::kOk);
      CHECK(rows.valid && rows.next == 3 && std::memcmp(pixels, expected, sizeof(pixels)) == 0);
    }
  }
  for (const std::size_t chunk : {1, 3}) {
    uint32_t streamed[12]{};
    uint32_t expected[12]{};
    const auto target = Surface::FromArgb8888(streamed, 4, 3, 4);
    const auto reference = Surface::FromArgb8888(expected, 4, 3, 4);
    Input indexed{kTestPngIndexed, sizeof(kTestPngIndexed), chunk};
    CHECK(DecodePngToSurface(kTestPngIndexed, sizeof(kTestPngIndexed), reference, old) ==
          CodecStatus::kOk);
    CHECK(DecodePngToSurface(indexed.Stream(), target, scratch) == CodecStatus::kOk);
    CHECK(std::memcmp(streamed, expected, sizeof(streamed)) == 0);
    CHECK(streamed[0] == Color{210, 101, 17, 128}.ToPremulArgb8888() && streamed[2] == 0);
  }
  ImageInfo info;
  CHECK(StreamErrors(kTestPngRgba, sizeof(kTestPngRgba),
                     [&](ReadStream stream) { return ProbePng(stream, info, scratch); }));
  auto invalid = std::to_array(kTestPngRgba);
  invalid.back() ^= 1;
  Input corrupt{invalid.data(), invalid.size(), 3};
  CHECK(ProbePng(corrupt.Stream(), info, scratch) == CodecStatus::kInvalidData);
  Input input{kTestPngRgba, sizeof(kTestPngRgba), 1};
  CHECK(ProbePng(input.Stream(), info, {scratch.data, scratch.size_bytes - 1}) ==
        CodecStatus::kScratchExhausted);
  input.pos = 0;
  CHECK(DecodePngStream(input.Stream(), PixelFormat::kArgb8888, scratch, CancelRow::Stop, &input) ==
        CodecStatus::kOk);
  CHECK(input.forbidden && !input.read_after_cancel && input.pos < input.size);
  return true;
}
#endif

#if MCUI_RENDER_CODEC_JPEG
bool JpegReadStream() {
  constexpr int kWidth = 35;
  constexpr int kHeight = 19;
  uint8_t memory[16 * 1024];
  const CodecScratch old{memory + 1, JpegDecoderScratchBytes(kWidth)};
  for (const auto scale :
       {JpegScale::kFull, JpegScale::kHalf, JpegScale::kQuarter, JpegScale::kEighth}) {
    const int divisor = 1 << static_cast<int>(scale);
    const int16_t width = (kWidth + divisor - 1) / divisor;
    const int16_t height = (kHeight + divisor - 1) / divisor;
    const CodecScratch scratch{memory + 1, JpegStreamDecoderScratchBytes(width)};
    for (const std::size_t chunk : {1, 3, 256}) {
      for (const auto format : kFormats) {
        Input input{kTestJpeg, sizeof(kTestJpeg), chunk};
        ImageInfo info;
        CHECK(ProbeJpeg(input.Stream(), info, scratch, scale) == CodecStatus::kOk);
        CHECK(info.width == width && info.height == height && info.channels == 3);
        alignas(uint32_t) uint8_t pixels[kWidth * kHeight * 4]{};
        alignas(uint32_t) uint8_t expected[sizeof(pixels)]{};
        const auto stride = width * BytesPerPixel(format);
        const auto target = Surface::FromBytes(pixels, width, height, stride, format);
        const auto reference = Surface::FromBytes(expected, width, height, stride, format);
        CHECK(DecodeJpegToSurface(kTestJpeg, sizeof(kTestJpeg), reference, old, scale) ==
              CodecStatus::kOk);
        input.pos = 0;
        CHECK(DecodeJpegToSurface(input.Stream(true), target, scratch, scale) == CodecStatus::kOk);
        CHECK(input.seeks == 0 && std::memcmp(pixels, expected, sizeof(pixels)) == 0);
        input.pos = 0;
        std::memset(pixels, 0, sizeof(pixels));
        Rows rows{.output = target, .limit = height + 1};
        CHECK(DecodeJpegStream(input.Stream(), format, scratch, Rows::Capture, &rows, scale) ==
              CodecStatus::kOk);
        CHECK(rows.valid && rows.next == height &&
              std::memcmp(pixels, expected, sizeof(pixels)) == 0);
      }
    }
  }
  const CodecScratch scratch{memory + 1, JpegStreamDecoderScratchBytes(kWidth)};
  ImageInfo info;
  CHECK(StreamErrors(kTestJpeg, sizeof(kTestJpeg),
                     [&](ReadStream stream) { return ProbeJpeg(stream, info, scratch); }));
  CHECK(StreamErrors(kTestJpegProgressive, sizeof(kTestJpegProgressive), [&](ReadStream stream) {
    return ProbeJpeg(stream, info, scratch, JpegScale::kEighth);
  }));
  for (const std::size_t chunk : {1, 3}) {
    uint32_t pixels[9]{};
    uint32_t expected[9]{};
    auto target = Surface::FromArgb8888(pixels, 3, 3, 3);
    Input progressive{kTestJpegProgressive, sizeof(kTestJpegProgressive), chunk};
    CHECK(ProbeJpeg(progressive.Stream(), info, scratch) == CodecStatus::kUnsupportedFormat);
    progressive.pos = 0;
    CHECK(DecodeJpegToSurface(progressive.Stream(), target, scratch, JpegScale::kEighth) ==
          CodecStatus::kOk);
    CHECK(DecodeJpegToSurface(kTestJpegProgressive, sizeof(kTestJpegProgressive),
                              Surface::FromArgb8888(expected, 3, 3, 3), old,
                              JpegScale::kEighth) == CodecStatus::kOk);
    CHECK(std::memcmp(pixels, expected, sizeof(pixels)) == 0);
  }
  Input input{kTestJpeg, sizeof(kTestJpeg), 1};
  CHECK(ProbeJpeg(input.Stream(), info, {scratch.data, scratch.size_bytes - 1}) ==
        CodecStatus::kScratchExhausted);
  input.pos = 0;
  CHECK(DecodeJpegStream(input.Stream(), PixelFormat::kArgb8888, scratch, CancelRow::Stop,
                         &input) == CodecStatus::kOk);
  CHECK(input.forbidden && !input.read_after_cancel && input.pos < input.size);
  return true;
}
#endif

#if MCUI_RENDER_CODEC_QOI || MCUI_RENDER_CODEC_PNG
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

#if MCUI_RENDER_CODEC_QOI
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

#if MCUI_RENDER_CODEC_PNG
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

void WritePngWord(uint8_t* data, uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    data[i] = static_cast<uint8_t>(value >> (24 - 8 * i));
  }
}

uint32_t ReadPngWord(const uint8_t* data) {
  return (uint32_t{data[0]} << 24) | (uint32_t{data[1]} << 16) | (uint32_t{data[2]} << 8) |
         data[3];
}

void UpdatePngCrc(uint8_t* chunk) {
  const auto size = ReadPngWord(chunk);
  WritePngWord(chunk + 8 + size, Crc(chunk + 4, 4 + size));
}

void AppendPngChunk(std::vector<uint8_t>& png, const char (&type)[5],
                    std::span<const uint8_t> payload) {
  const auto offset = png.size();
  png.resize(offset + 12 + payload.size());
  auto* chunk = png.data() + offset;
  WritePngWord(chunk, static_cast<uint32_t>(payload.size()));
  std::memcpy(chunk + 4, type, 4);
  if (!payload.empty()) {
    std::memcpy(chunk + 8, payload.data(), payload.size());
  }
  UpdatePngCrc(chunk);
}

std::size_t PngChunkOffset(std::span<const uint8_t> png, const char (&type)[5]) {
  for (std::size_t offset = 8; offset <= png.size() && png.size() - offset >= 12;) {
    const auto* chunk = png.data() + offset;
    if (std::memcmp(chunk + 4, type, 4) == 0) {
      return offset;
    }
    const auto size = ReadPngWord(chunk);
    if (size > png.size() - offset - 12) {
      break;
    }
    offset += size + 12;
  }
  return png.size();
}

bool CheckPngHeader(std::span<const uint8_t> png) {
  uint8_t storage[64 * 1024];
  ImageInfo expected;
  CHECK(ProbePng(png.data(), png.size(), expected, {storage, sizeof(storage)}) ==
        CodecStatus::kOk);
  ImageInfo info = kSentinelInfo;
  CHECK(ProbePngHeader(png.data(), png.size(), info) == CodecStatus::kOk);
  CHECK(SameImageInfo(info, expected));
  const auto idat = PngChunkOffset(png, "IDAT");
  CHECK(idat < png.size());
  const auto prefix = idat + 8;
  for (const std::size_t chunk : {1, 3, 7, 256}) {
    for (const bool seekable : {false, true}) {
      Input input{.data = png.data(), .size = png.size(), .chunk = chunk, .fault = prefix};
      info = kSentinelInfo;
      CHECK(ProbePngHeader(input.Stream(seekable), info) == CodecStatus::kOk);
      CHECK(SameImageInfo(info, expected));
      CHECK(input.pos == prefix && input.seeks == 0);
    }
  }
  return true;
}

bool PngHeaderMetadata() {
  constexpr std::size_t kHeaderEnd = 33;
  constexpr uint8_t kGrayData[] = {
      0x78, 0x9c, 0x63, 0x70, 0x0b, 0x88, 0x4a, 0x61, 0x48, 0x89, 0x0a, 0x70,
      0x63, 0xa8, 0x68, 0xea, 0x99, 0x06, 0x00, 0x1f, 0xb3, 0x04, 0xc5,
  };
  constexpr uint8_t kIndexedData[] = {
      0x78, 0x9c, 0x63, 0x08, 0x60, 0x58, 0xc0, 0xf0, 0x01, 0x00, 0x04, 0x66, 0x01, 0xe1,
  };
  constexpr uint8_t kPalette[] = {0, 0, 0, 255, 255, 255};
  constexpr uint8_t kGrayTransparency[] = {0, 70};
  constexpr uint8_t kRgbTransparency[] = {0, 210, 0, 101, 0, 17};
  CHECK(CheckPngHeader(kTestPngRgb));
  CHECK(CheckPngHeader(kTestPngRgba));
  CHECK(CheckPngHeader(kTestPngIndexed));

  std::vector<uint8_t> gray(kTestPngRgb, kTestPngRgb + kHeaderEnd);
  gray[25] = 0;
  UpdatePngCrc(gray.data() + 8);
  auto transparent_gray = gray;
  AppendPngChunk(transparent_gray, "tRNS", kGrayTransparency);
  for (auto* png : {&gray, &transparent_gray}) {
    AppendPngChunk(*png, "IDAT", kGrayData);
    AppendPngChunk(*png, "IEND", {});
    CHECK(CheckPngHeader(*png));
  }

  std::vector<uint8_t> indexed(kTestPngIndexed, kTestPngIndexed + kHeaderEnd);
  indexed[24] = 1;
  UpdatePngCrc(indexed.data() + 8);
  AppendPngChunk(indexed, "PLTE", kPalette);
  AppendPngChunk(indexed, "IDAT", kIndexedData);
  AppendPngChunk(indexed, "IEND", {});
  CHECK(CheckPngHeader(indexed));

  std::vector<uint8_t> transparent_rgb(kTestPngRgb, kTestPngRgb + kHeaderEnd);
  std::array<uint8_t, 600> text{};
  std::memcpy(text.data(), "Comment", 8);
  std::fill(text.begin() + 8, text.end(), 'a');
  AppendPngChunk(transparent_rgb, "tEXt", text);
  AppendPngChunk(transparent_rgb, "tRNS", kRgbTransparency);
  transparent_rgb.insert(transparent_rgb.end(), kTestPngRgb + kHeaderEnd, std::end(kTestPngRgb));
  CHECK(CheckPngHeader(transparent_rgb));
  return true;
}

bool PngHeaderDecode() {
  Input input{kTestPngIndexed, sizeof(kTestPngIndexed), 3};
  const auto stream = input.Stream(true);
  ImageInfo info;
  CHECK(ProbePngHeader(stream, info) == CodecStatus::kOk);
  CHECK(input.pos < input.size && input.seeks == 0);
  std::vector<uint8_t> bytes(PngStreamDecoderScratchBytes(info.width));
  const CodecScratch scratch{bytes.data(), bytes.size()};
  std::vector<uint32_t> pixels(static_cast<std::size_t>(info.width) * info.height);
  const auto target = Surface::FromArgb8888(pixels.data(), info.width, info.height, info.width);
  CHECK(stream.seek(stream.user_data, 0));
  CHECK(DecodePngToSurface(stream, target, scratch) == CodecStatus::kOk);
  CHECK(input.seeks == 1 && pixels.size() == 12);
  CHECK(pixels[0] == Color{210, 101, 17, 128}.ToPremulArgb8888() && pixels[2] == 0);
  return true;
}

bool PngHeaderErrors() {
  constexpr auto kInvalid = CodecStatus::kInvalidData;
  const auto expect_error = [](std::span<const uint8_t> png, CodecStatus status) {
    ImageInfo info = kSentinelInfo;
    CHECK(ProbePngHeader(png.data(), png.size(), info) == status);
    CHECK(SameImageInfo(info, kSentinelInfo));
    Input input{png.data(), png.size(), 3};
    CHECK(ProbePngHeader(input.Stream(true), info) == status);
    CHECK(SameImageInfo(info, kSentinelInfo) && input.seeks == 0);
    return true;
  };
  ImageInfo info = kSentinelInfo;
  CHECK(ProbePngHeader(nullptr, 1, info) == kInvalid);
  CHECK(SameImageInfo(info, kSentinelInfo));
  CHECK(ProbePngHeader(kTestPngRgb, 0, info) == kInvalid);
  CHECK(SameImageInfo(info, kSentinelInfo));
  CHECK(ProbePngHeader(ReadStream{}, info) == CodecStatus::kInvalidConfig);
  CHECK(SameImageInfo(info, kSentinelInfo));

  auto bad = std::to_array(kTestPngRgb);
  for (const auto offset : {0, 32}) {
    bad[offset] ^= 1;
    CHECK(expect_error(bad, kInvalid));
    bad[offset] ^= 1;
  }
  for (const uint8_t interlace : {1, 2}) {
    bad[28] = interlace;
    UpdatePngCrc(bad.data() + 8);
    CHECK(expect_error(bad, interlace == 1 ? CodecStatus::kUnsupportedFormat : kInvalid));
  }

  auto indexed = std::to_array(kTestPngIndexed);
  const auto plte = PngChunkOffset(indexed, "PLTE");
  const auto trns = PngChunkOffset(indexed, "tRNS");
  const auto idat = PngChunkOffset(indexed, "IDAT");
  CHECK(plte < trns && trns < idat && idat < indexed.size());
  for (const auto last_crc_byte : {trns - 1, idat - 1}) {
    indexed[last_crc_byte] ^= 1;
    CHECK(expect_error(indexed, kInvalid));
    indexed[last_crc_byte] ^= 1;
  }
  std::vector<uint8_t> missing_plte(indexed.begin(), indexed.begin() + plte);
  missing_plte.insert(missing_plte.end(), indexed.begin() + idat, indexed.end());
  CHECK(expect_error(missing_plte, kInvalid));
  indexed[24] = 1;
  UpdatePngCrc(indexed.data() + 8);
  CHECK(expect_error(indexed, kInvalid));
  CHECK(HeaderStreamErrors(std::span(kTestPngIndexed).first(idat + 8),
                           [](ReadStream stream, ImageInfo& out) {
                             return ProbePngHeader(stream, out);
                           }));
  return true;
}

bool PngHeaderVsStrictProbe() {
  auto bad = std::to_array(kTestPngRgb);
  const auto idat = PngChunkOffset(bad, "IDAT");
  CHECK(idat < bad.size());
  const auto truncated = std::span(kTestPngRgb).first(idat + 9);
  bad[idat + 8] = 0;
  UpdatePngCrc(bad.data() + idat);
  uint8_t storage[64 * 1024];
  const CodecScratch scratch{storage, sizeof(storage)};
  for (const auto png : {truncated, std::span<const uint8_t>(bad)}) {
    ImageInfo info;
    CHECK(ProbePngHeader(png.data(), png.size(), info) == CodecStatus::kOk);
    CHECK(ProbePng(png.data(), png.size(), info, scratch) == CodecStatus::kInvalidData);
    Input input{png.data(), png.size(), 3};
    CHECK(ProbePngHeader(input.Stream(), info) == CodecStatus::kOk);
    input.pos = 0;
    CHECK(ProbePng(input.Stream(), info, scratch) == CodecStatus::kInvalidData);
  }
  return true;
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

#if MCUI_RENDER_CODEC_JPEG
constexpr JpegScale kJpegScales[] = {
    JpegScale::kFull, JpegScale::kHalf, JpegScale::kQuarter, JpegScale::kEighth,
};

std::size_t JpegMarkerOffset(std::span<const uint8_t> jpeg, uint8_t marker) {
  const uint8_t bytes[] = {0xff, marker};
  return std::search(jpeg.begin(), jpeg.end(), std::begin(bytes), std::end(bytes)) - jpeg.begin();
}

bool CheckJpegHeader(std::span<const uint8_t> jpeg, JpegScale scale, uint8_t sof = 0xc0) {
  const auto frame = JpegMarkerOffset(jpeg, sof);
  CHECK(frame + 4 <= jpeg.size());
  const auto length = (std::size_t{jpeg[frame + 2]} << 8) | jpeg[frame + 3];
  const auto prefix = frame + 2 + length;
  CHECK(prefix < jpeg.size());
  uint8_t storage[16 * 1024];
  ImageInfo expected;
  CHECK(ProbeJpeg(jpeg.data(), jpeg.size(), expected, {storage, sizeof(storage)}, scale) ==
        CodecStatus::kOk);
  ImageInfo info = kSentinelInfo;
  CHECK(ProbeJpegHeader(jpeg.data(), jpeg.size(), info, scale) == CodecStatus::kOk);
  CHECK(SameImageInfo(info, expected));
  for (const std::size_t chunk : {1, 3, 7, 256}) {
    for (const bool seekable : {false, true}) {
      Input input{.data = jpeg.data(), .size = jpeg.size(), .chunk = chunk,
                  .fault = seekable ? prefix : SIZE_MAX};
      info = kSentinelInfo;
      CHECK(ProbeJpegHeader(input.Stream(seekable), info, scale) == CodecStatus::kOk);
      CHECK(SameImageInfo(info, expected));
      CHECK(input.pos >= prefix && input.pos < prefix + chunk && input.seeks == 0);
    }
  }
  return true;
}

bool JpegHeaderMetadata() {
  for (const auto scale : kJpegScales) {
    CHECK(CheckJpegHeader(kTestJpeg, scale));
    CHECK(CheckJpegHeader(kTestJpegGray, scale));
  }

  std::vector<uint8_t> long_header{0xff, 0xd8, 0xff, 0xff, 0xe2, 0x02, 0x02};
  long_header.resize(long_header.size() + 512, 0xa5);
  long_header.insert(long_header.end(), {0xff, 0xfe, 0x01, 0x2e});
  long_header.resize(long_header.size() + 300, 'a');
  long_header.insert(long_header.end(), kTestJpeg + 2, std::end(kTestJpeg));
  CHECK(CheckJpegHeader(long_header, JpegScale::kFull));

  CHECK(CheckJpegHeader(kTestJpegProgressive, JpegScale::kEighth, 0xc2));
  for (const auto scale : kJpegScales) {
    ImageInfo info = kSentinelInfo;
    Input input{kTestJpegProgressive, sizeof(kTestJpegProgressive), 7};
    const auto status = scale == JpegScale::kEighth ? CodecStatus::kOk
                                                   : CodecStatus::kUnsupportedFormat;
    const ImageInfo expected =
        status == CodecStatus::kOk ? ImageInfo{3, 3, 3, PixelFormat::kRgb565} : kSentinelInfo;
    CHECK(ProbeJpegHeader(kTestJpegProgressive, sizeof(kTestJpegProgressive), info, scale) ==
          status);
    CHECK(SameImageInfo(info, expected));
    info = kSentinelInfo;
    CHECK(ProbeJpegHeader(input.Stream(true), info, scale) == status);
    CHECK(SameImageInfo(info, expected) && input.seeks == 0);
  }
  return true;
}

bool JpegHeaderDecode() {
  constexpr auto kScale = JpegScale::kQuarter;
  Input input{kTestJpeg, sizeof(kTestJpeg), 3};
  ImageInfo info;
  CHECK(ProbeJpegHeader(input.Stream(), info, kScale) == CodecStatus::kOk);
  CHECK(input.pos < input.size && input.seeks == 0);
  std::vector<uint8_t> bytes(JpegStreamDecoderScratchBytes(info.width));
  const CodecScratch scratch{bytes.data(), bytes.size()};
  std::vector<uint32_t> pixels(static_cast<std::size_t>(info.width) * info.height);
  std::vector<uint32_t> expected(pixels.size());
  const auto target = Surface::FromArgb8888(pixels.data(), info.width, info.height, info.width);
  const auto reference =
      Surface::FromArgb8888(expected.data(), info.width, info.height, info.width);
  Input reopened{kTestJpeg, sizeof(kTestJpeg), 7};
  CHECK(DecodeJpegToSurface(reopened.Stream(), target, scratch, kScale) == CodecStatus::kOk);
  CHECK(DecodeJpegToSurface(kTestJpeg, sizeof(kTestJpeg), reference, scratch, kScale) ==
        CodecStatus::kOk);
  CHECK(pixels.size() == 45 && pixels == expected);
  return true;
}

bool JpegHeaderErrors() {
  constexpr auto kInvalid = CodecStatus::kInvalidData;
  constexpr auto kUnsupported = CodecStatus::kUnsupportedFormat;
  const auto expect_error = [](std::span<const uint8_t> jpeg, CodecStatus status,
                               JpegScale scale = JpegScale::kFull) {
    ImageInfo info = kSentinelInfo;
    CHECK(ProbeJpegHeader(jpeg.data(), jpeg.size(), info, scale) == status);
    CHECK(SameImageInfo(info, kSentinelInfo));
    Input input{jpeg.data(), jpeg.size(), 3};
    CHECK(ProbeJpegHeader(input.Stream(true), info, scale) == status);
    CHECK(SameImageInfo(info, kSentinelInfo) && input.seeks == 0);
    return true;
  };
  ImageInfo info = kSentinelInfo;
  CHECK(ProbeJpegHeader(ReadStream{}, info) == CodecStatus::kInvalidConfig);
  CHECK(SameImageInfo(info, kSentinelInfo));
  CHECK(ProbeJpegHeader(nullptr, 1, info) == kInvalid);
  CHECK(SameImageInfo(info, kSentinelInfo));
  CHECK(expect_error(std::span(kTestJpeg).first(0), kInvalid));
  CHECK(expect_error(kTestJpeg, CodecStatus::kInvalidConfig, static_cast<JpegScale>(4)));

  auto bad = std::to_array(kTestJpeg);
  bad[0] = 0;
  CHECK(expect_error(bad, kInvalid));
  constexpr uint8_t kSosBeforeFrame[] = {0xff, 0xd8, 0xff, 0xda};
  constexpr uint8_t kEoiBeforeFrame[] = {0xff, 0xd8, 0xff, 0xd9};
  CHECK(expect_error(kSosBeforeFrame, kInvalid));
  CHECK(expect_error(kEoiBeforeFrame, kInvalid));

  const auto frame = JpegMarkerOffset(kTestJpeg, 0xc0);
  CHECK(frame + 19 < bad.size());
  bad = std::to_array(kTestJpeg);
  bad[frame + 4] = 12;
  CHECK(expect_error(bad, kUnsupported));
  bad = std::to_array(kTestJpeg);
  bad[frame + 11] = 0;
  CHECK(expect_error(bad, kInvalid));
  bad = std::to_array(kTestJpeg);
  bad[frame + 13] = bad[frame + 10];
  CHECK(expect_error(bad, kInvalid));
  bad = std::to_array(kTestJpeg);
  bad[frame + 7] = 0x80;
  CHECK(expect_error(bad, kUnsupported));
  const auto prefix = std::span(kTestJpeg).first(frame + 19);
  CHECK(HeaderStreamErrors(prefix, [](ReadStream stream, ImageInfo& out) {
    return ProbeJpegHeader(stream, out);
  }));
  return true;
}

bool JpegHeaderConsumesFrameBeforeValidation() {
  for (const int components : {2, 4, 200}) {
    for (const int length_delta : {-1, 0, 1}) {
      const int payload = 6 + 3 * components + length_delta;
      const int length = payload + 2;
      std::vector<uint8_t> jpeg{0xff, 0xd8, 0xff, 0xc0, static_cast<uint8_t>(length >> 8),
                                static_cast<uint8_t>(length), 8, 0, 8, 0, 6,
                                static_cast<uint8_t>(components)};
      jpeg.resize(6 + payload);
      const auto expected =
          length_delta == 0 ? CodecStatus::kUnsupportedFormat : CodecStatus::kInvalidData;
      ImageInfo info = kSentinelInfo;
      CHECK(ProbeJpegHeader(jpeg.data(), jpeg.size(), info) == expected);
      CHECK(SameImageInfo(info, kSentinelInfo));
      for (const std::size_t chunk : {1, 3, 256}) {
        Input input{jpeg.data(), jpeg.size(), chunk};
        CHECK(ProbeJpegHeader(input.Stream(), info) == expected);
        CHECK(SameImageInfo(info, kSentinelInfo));
        CHECK(input.pos == jpeg.size() && input.seeks == 0);

        input = Input{jpeg.data(), jpeg.size() - 1, chunk};
        CHECK(ProbeJpegHeader(input.Stream(), info) == CodecStatus::kInvalidData);
        CHECK(SameImageInfo(info, kSentinelInfo) && input.pos == jpeg.size() - 1);

        input = Input{.data = jpeg.data(), .size = jpeg.size(), .chunk = chunk,
                      .fault = jpeg.size() - 1};
        CHECK(ProbeJpegHeader(input.Stream(), info) == CodecStatus::kIoError);
        CHECK(SameImageInfo(info, kSentinelInfo) && input.pos == jpeg.size() - 1);
      }
    }
  }
  return true;
}

bool JpegHeaderVsStrictProbe() {
  const auto truncated = std::span(kTestJpeg).first(sizeof(kTestJpeg) - 3);
  auto bad = std::to_array(kTestJpeg);
  const auto scan = JpegMarkerOffset(bad, 0xda);
  CHECK(scan + 4 < bad.size());
  const auto length = (std::size_t{bad[scan + 2]} << 8) | bad[scan + 3];
  const auto entropy = scan + 2 + length;
  CHECK(entropy + 2 < bad.size());
  bad[entropy] = 0xff;
  bad[entropy + 1] = 0xd9;
  uint8_t storage[16 * 1024];
  const CodecScratch scratch{storage, sizeof(storage)};
  for (const auto jpeg : {truncated, std::span<const uint8_t>(bad)}) {
    ImageInfo info;
    CHECK(ProbeJpegHeader(jpeg.data(), jpeg.size(), info) == CodecStatus::kOk);
    CHECK(ProbeJpeg(jpeg.data(), jpeg.size(), info, scratch) == CodecStatus::kInvalidData);
    Input input{jpeg.data(), jpeg.size(), 3};
    CHECK(ProbeJpegHeader(input.Stream(), info) == CodecStatus::kOk);
    input.pos = 0;
    CHECK(ProbeJpeg(input.Stream(), info, scratch) == CodecStatus::kInvalidData);
  }
  return true;
}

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

#if MCUI_RENDER_CODEC_GIF
constexpr int16_t kGifWidth = 6;
constexpr int16_t kGifHeight = 8;
constexpr int kGifPixels = kGifWidth * kGifHeight;
constexpr Color kGifColors[] = {
    {40, 80, 160, 128}, {210, 101, 17}, {80, 30, 190}, {15, 200, 118}, {204, 207, 153},
    {11, 44, 99},       {123, 83, 44},  {56, 155, 91}, {198, 60, 116},
};

uint16_t GifReference565(Color color, int x, int y, bool dither) {
  constexpr int kBayer[] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  const int bias = dither ? kBayer[(y % 4) * 4 + x % 4] : 0;
  const auto r = std::min(255, color.r + bias / 2);
  const auto g = std::min(255, color.g + bias / 4);
  const auto b = std::min(255, color.b + bias / 2);
  return static_cast<uint16_t>((r / 8 * 2048) + (g / 4 * 32) + b / 8);
}

bool GifFrames() {
  constexpr uint32_t kDelay[] = {0, 90, 655350, 20, 110};
  constexpr uint8_t kDisposal[] = {0, 2, 3, 3, 1};
  constexpr int kStride = 28;
  constexpr int kBackupBytes = kGifPixels * (4 + 1);
  CHECK(GifDecoderScratchBytes(-1) == 0);
  CHECK(GifDecoderScratchBytes() == GifDecoderScratchBytes(320));
  CHECK(GifDecoderScratchBytes(321) > GifDecoderScratchBytes());
  CHECK(GifCanvasBytes(0, 8, PixelFormat::kRgb565) == 0);
  CHECK(GifCanvasBytes(4, 8, PixelFormat::kAlpha8) == 0);
  CHECK(GifCanvasBytes(4, 8, PixelFormat::kRgb565, 3) == 0);
  CHECK(GifCanvasBytes(4, 8, PixelFormat::kRgb565, -1) == 0);
  CHECK(GifCanvasBytes(6, 8, PixelFormat::kArgb8888, 32) == 256);
  CHECK(GifDisposalBackupBytes(6, 8, PixelFormat::kArgb8888, 32) == 256 + kGifPixels);
  CHECK(GifPlayerTotalBytes(6, 8, PixelFormat::kArgb8888, true, 32) ==
        GifDecoderScratchBytes(6) + 512 + kGifPixels);
  CHECK(GifPlayerTotalBytes(6, -8, PixelFormat::kArgb8888, true) == 0);
#if SIZE_MAX == UINT32_MAX
  CHECK(GifDisposalBackupBytes(32767, 32767, PixelFormat::kArgb8888) == 0);
#endif
  uint8_t scratch_storage[24 * 1024];
  uint8_t backup[kBackupBytes];
  const CodecScratch scratch{scratch_storage + 1, GifDecoderScratchBytes(kGifWidth)};
  CHECK(scratch.size_bytes < sizeof(scratch_storage));
  for (const auto format : kFormats) {
    for (const std::size_t chunk : {1, 3, 256}) {
      alignas(uint32_t) uint8_t canvas[kStride * kGifHeight];
      std::memset(canvas, 0xa5, sizeof(canvas));
      const auto surface = Surface::FromBytes(canvas, kGifWidth, kGifHeight, kStride, format);
      const auto required = GifDisposalBackupBytes(kGifWidth, kGifHeight, format);
      Input input{kTestGif, sizeof(kTestGif), chunk};
      GifDecoder decoder;
      GifInfo info;
      CHECK(decoder.Open(input.Stream(chunk == 256), scratch, info) == CodecStatus::kOk);
      CHECK(decoder.IsOpen() && !decoder.IsFailed());
      CHECK(input.pos == 25 && info.width == kGifWidth && info.height == kGifHeight);
      CHECK(info.has_global_palette && info.has_background_color &&
            info.background_color.ToPremulArgb8888() == kGifColors[1].ToPremulArgb8888());
      CHECK(decoder.BindCanvas(surface, {nullptr, required}) == CodecStatus::kInvalidConfig);
      CHECK(decoder.BindCanvas(surface, {backup, required - 1}) == CodecStatus::kScratchExhausted);
      CHECK(decoder.BindCanvas(surface, {canvas, required}) == CodecStatus::kInvalidConfig);
      CHECK(decoder.BindCanvas(surface, scratch) == CodecStatus::kInvalidConfig);
      CHECK(decoder.BindCanvas(surface, {backup, required}, true, kGifColors[0]) ==
            CodecStatus::kOk);
      GifFrameInfo frame;
      for (std::size_t i = 0; i < std::size(kTestGifFrameReferences); ++i) {
        CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
        CHECK(frame.frame_index == i && decoder.DecodedFrameCount() == i + 1);
        CHECK(frame.delay_ms == kDelay[i] && frame.disposal_method == kDisposal[i]);
        CHECK(frame.interlaced == (i == 0 || i == 3));
        CHECK(frame.has_transparency == (i == 1 || i == 3));
        if (i == 4) {
          CHECK(frame.frame_rect.x == 4 && frame.frame_rect.y == 6 && frame.frame_rect.width == 2 &&
                frame.frame_rect.height == 2);
          CHECK(frame.dirty_rect.Area() == kGifPixels);
        }
        for (int y = 0; y < kGifHeight; ++y) {
          for (int x = 0; x < kGifWidth; ++x) {
            const auto color = kGifColors[kTestGifFrameReferences[i][y * kGifWidth + x]];
            if (format == PixelFormat::kArgb8888) {
              CHECK(surface.RowArgb8888(y)[x] == color.ToPremulArgb8888());
            } else {
              const auto word = GifReference565(color, x, y, true);
              const auto swapped = static_cast<uint16_t>((word >> 8) | (word << 8));
              CHECK(surface.RowPtr(y)[x] == (format == PixelFormat::kRgb565 ? word : swapped));
            }
          }
          CHECK(canvas[y * kStride + kStride - 1] == 0xa5);
        }
      }
      CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kEndOfStream);
      CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kEndOfStream && input.seeks == 0);
    }
  }
  return true;
}

bool GifOpenHeaderWithVaryingScratch() {
  constexpr std::size_t kHeaderSize = 25;
  const auto required = GifDecoderScratchBytes(kGifWidth);
  std::vector<uint8_t> storage(required);
  const GifInfo sentinel{21, 17, {2, 3, 5, 7}, false, true};
  const GifInfo expected{kGifWidth, kGifHeight, kGifColors[1], true, true};
  const auto same_info = [](const GifInfo& a, const GifInfo& b) {
    return a.width == b.width && a.height == b.height &&
           a.has_global_palette == b.has_global_palette &&
           a.has_background_color == b.has_background_color &&
           a.background_color.r == b.background_color.r &&
           a.background_color.g == b.background_color.g &&
           a.background_color.b == b.background_color.b &&
           a.background_color.a == b.background_color.a;
  };
  auto invalid = std::to_array(kTestGif);
  invalid[11] = 4;
  for (const std::size_t chunk : {1, 3, 256}) {
    for (const auto size : {std::size_t{0}, std::size_t{16}, required - 1, required}) {
      const CodecScratch scratch{size == 0 ? nullptr : storage.data(), size};
      GifDecoder decoder;
      auto info = sentinel;
      Input input{kTestGif, sizeof(kTestGif), chunk};
      CHECK(decoder.Open(input.Stream(), scratch, info) ==
            (size == required ? CodecStatus::kOk : CodecStatus::kScratchExhausted));
      CHECK(input.pos == kHeaderSize && decoder.IsOpen() == (size == required));
      CHECK(same_info(info, expected) && !decoder.IsFailed());
      if (size == required) {
        CHECK(same_info(decoder.Info(), expected));
      }

      info = sentinel;
      input = Input{invalid.data(), invalid.size(), chunk};
      CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kInvalidData);
      CHECK(input.pos == kHeaderSize && !decoder.IsOpen() && same_info(info, sentinel));

      input = Input{invalid.data(), kHeaderSize - 1, chunk};
      CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kInvalidData);
      CHECK(input.pos == kHeaderSize - 1 && !decoder.IsOpen() && same_info(info, sentinel));

      input = Input{.data = invalid.data(), .size = invalid.size(), .chunk = chunk,
                    .fault = kHeaderSize - 1};
      CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kIoError);
      CHECK(input.pos == kHeaderSize - 1 && !decoder.IsOpen() && same_info(info, sentinel));
    }
  }

  std::vector<uint8_t> large_palette{'G', 'I', 'F', '8', '9', 'a', 6, 0, 8, 0, 0x87, 85, 0};
  large_palette.resize(13 + 256 * 3);
  const uint8_t rgb[]{37, 91, 143};
  std::copy(std::begin(rgb), std::end(rgb), large_palette.begin() + 13 + 85 * 3);
  GifDecoder decoder;
  auto info = sentinel;
  Input input{large_palette.data(), large_palette.size(), 256};
  CHECK(decoder.Open(input.Stream(), {}, info) == CodecStatus::kScratchExhausted);
  CHECK(input.pos == large_palette.size() && !decoder.IsOpen());
  CHECK(same_info(info, {6, 8, {37, 91, 143}, true, true}));
  return true;
}

bool GifErrors() {
  uint8_t storage[24 * 1024];
  const CodecScratch scratch{storage + 1, GifDecoderScratchBytes(kGifWidth)};
  std::array<uint32_t, kGifPixels> canvas{};
  uint8_t backup[kGifPixels * 5];
  const Surface surface = Surface::FromArgb8888(canvas.data(), kGifWidth, kGifHeight, kGifWidth);
  GifDecoder decoder;
  GifInfo info;
  for (const auto cut : {0, 6, 12, 24}) {
    Input truncated{kTestGif, static_cast<std::size_t>(cut), 1};
    CHECK(decoder.Open(truncated.Stream(), scratch, info) == CodecStatus::kInvalidData);
    Input broken{.data = kTestGif,
                 .size = sizeof(kTestGif),
                 .chunk = 3,
                 .fault = static_cast<std::size_t>(cut),
                 .overread = true};
    CHECK(decoder.Open(broken.Stream(), scratch, info) == CodecStatus::kIoError);
  }
  auto bytes = std::to_array(kTestGif);
  Input input{bytes.data(), bytes.size(), 1};
  bytes[6] = 0;
  CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kInvalidData);
  bytes[7] = 128;
  input.pos = 0;
  CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kUnsupportedFormat);
  bytes[6] = kGifWidth;
  bytes[7] = 0;
  input.pos = 0;
  CHECK(decoder.Open(input.Stream(), {scratch.data, scratch.size_bytes - 1}, info) ==
        CodecStatus::kScratchExhausted);
  bytes[25] = 0x3b;
  input.pos = 0;
  CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kOk);
  CHECK(decoder.BindCanvas(surface) == CodecStatus::kOk);
  GifFrameInfo frame;
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kEndOfStream);

  bytes = std::to_array(kTestGif);
  input.pos = 0;
  CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kOk);
  CHECK(decoder.BindCanvas(surface) == CodecStatus::kOk);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
  const auto second = canvas;
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kUnsupportedFormat);
  CHECK(canvas == second && decoder.IsFailed());
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kInvalidConfig);
  CHECK(decoder.Rewind() == CodecStatus::kInvalidConfig && decoder.IsFailed());

  bytes[kTestGifFirstDisposal3Control] = 4 << 2;
  input.pos = 0;
  CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kOk);
  CHECK(decoder.BindCanvas(surface, {backup, sizeof(backup)}) == CodecStatus::kOk);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kUnsupportedFormat);
  CHECK(decoder.IsFailed() && canvas == second);

  bytes[kTestGifFirstDisposal3Control] = 0;
  input.pos = 0;
  input.size = kTestGifFirstDisposal3Terminator;
  CHECK(decoder.Open(input.Stream(), scratch, info) == CodecStatus::kOk);
  CHECK(decoder.BindCanvas(surface) == CodecStatus::kOk);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
  CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kInvalidData);
  CHECK(decoder.IsFailed() && decoder.DecodeNextFrame(frame) == GifStepStatus::kInvalidConfig);

  for (const auto expected : {GifStepStatus::kInvalidData, GifStepStatus::kIoError}) {
    Input fault{kTestGif, sizeof(kTestGif), 3};
    if (expected == GifStepStatus::kInvalidData) {
      fault.size = kTestGifSecondDisposal3Terminator;
    } else {
      fault.fault = kTestGifSecondDisposal3Terminator;
    }
    CHECK(decoder.Open(fault.Stream(true), scratch, info) == CodecStatus::kOk);
    CHECK(GifDisposalBackupBytes(kGifWidth, kGifHeight, PixelFormat::kArgb8888) == sizeof(backup));
    CHECK(decoder.BindCanvas(surface, {backup, sizeof(backup)}) == CodecStatus::kOk);
    for (int i = 0; i < 3; ++i) {
      CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady);
    }
    const auto before = canvas;
    uint8_t snapshot[sizeof(canvas)];
    std::memcpy(snapshot, backup, sizeof(snapshot));
    CHECK(decoder.DecodeNextFrame(frame) == expected && frame.frame_index == 2);
    CHECK(decoder.IsFailed() && decoder.DecodedFrameCount() == 3 && canvas == before);
    CHECK(std::memcmp(snapshot, backup, sizeof(snapshot)) == 0);
    CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kInvalidConfig && fault.seeks == 0);
    CHECK(decoder.Rewind() == CodecStatus::kOk && fault.seeks == 1 && !decoder.IsFailed());
    CHECK(decoder.DecodeNextFrame(frame) == GifStepStatus::kFrameReady && frame.frame_index == 0);
  }
  return true;
}

class GifCountingAllocator final : public IAllocator {
 public:
  void* Allocate(const AllocRequest& request) override {
    if (++attempts == fail_at) {
      return nullptr;
    }
    void* result = heap.Allocate(request);
    live += result != nullptr;
    return result;
  }

  void Deallocate(void* ptr, const AllocRequest& request) override {
    --live;
    heap.Deallocate(ptr, request);
  }

  StdHeapAllocator heap;
  int attempts = 0;
  int fail_at = 0;
  int live = 0;
};

bool GifPlayerAndCompositor() {
  using mcui::backend::HeadlessBackend;
  GifCountingAllocator allocator;
  Input input{kTestGif, sizeof(kTestGif), 3};
  const GifPlayerOptions options{.format = PixelFormat::kRgb565,
                                 .enable_disposal_backup = true,
                                 .clear_color = kGifColors[0],
                                 .row_align_bytes = 32};
  GifPlayer player;
  CHECK(player.Open(allocator, input.Stream(true), options) == CodecStatus::kOk);
  CHECK(player.Valid() && allocator.attempts == 3 && allocator.live == 3 && input.seeks == 0);
  const auto* first_view = player.View().data;
  const auto first_version = player.Version();

  std::array<uint8_t, sizeof(kTestGif)> wide_bytes = std::to_array(kTestGif);
  wide_bytes[6] = 74;
  wide_bytes[7] = 1;
  for (int nth = 1; nth <= 4; ++nth) {
    Input candidate{wide_bytes.data(), wide_bytes.size(), 1};
    allocator.fail_at = allocator.attempts + nth;
    CHECK(player.Open(allocator, candidate.Stream(), options) == CodecStatus::kScratchExhausted);
    CHECK(allocator.live == 3 && input.pos == 25 && player.Valid());
    CHECK(player.View().data == first_view && player.Version() == first_version);
  }
  CHECK(player.Open(allocator, input.Stream(), options) == CodecStatus::kInvalidConfig);
  CHECK(input.pos == 25 && player.Valid() && player.View().data == first_view);
  const int attempts = allocator.attempts;
  constexpr Rect kScreen{0, 0, 320, 40};
  constexpr Color kBackground{24, 48, 80};
  HeadlessBackend direct({.width = kScreen.width, .height = kScreen.height});
  HeadlessBackend strip({.width = kScreen.width, .height = kScreen.height});
  SoftwareRasterizer raster;
  uint16_t direct_pixels[kScreen.Area()]{};
  uint16_t strip_pixels[2][320 * 16]{};
  DrawCmd histories[2][4];
  Compositor direct_comp(direct, raster,
                         {.mode = RenderMode::kDirectBuffer,
                          .primary_surface = {direct_pixels, 320, 40, 320},
                          .prev_cmd_storage = histories[0],
                          .prev_cmd_capacity = 4});
  Compositor strip_comp(strip, raster,
                        {.mode = RenderMode::kPartialStrip,
                         .primary_surface = {strip_pixels[0], 320, 16, 320},
                         .secondary_surface = {strip_pixels[1], 320, 16, 320},
                         .prev_cmd_storage = histories[1],
                         .prev_cmd_capacity = 4});
  DrawCmd commands[4];
  DisplayList list(commands, std::size(commands));
  uint32_t version = first_version;
  for (std::size_t i = 0; i < std::size(kTestGifFrameReferences); ++i) {
    GifFrameInfo frame;
    CHECK(player.Step(&frame) == GifStepStatus::kFrameReady);
    CHECK(player.Version() == ++version && frame.frame_index == i);
    CHECK(player.LastFrame().frame_index == i && player.View().data == first_view);
    const Point origin{static_cast<int16_t>(39 + i % 2), 13};
    list.Clear();
    Canvas canvas(list, kScreen);
    CHECK(canvas.Clear(1, kBackground));
    CHECK(canvas.BlitSurface(2, player.View(), origin, version));
    const auto direct_stats = direct_comp.RenderFrame(list);
    const auto strip_stats = strip_comp.RenderFrame(list);
    CHECK(direct_stats.status == RenderStatus::kOk && strip_stats.status == RenderStatus::kOk);
    std::array<uint16_t, kScreen.Area()> reference;
    reference.fill(kBackground.ToRgb565());
    for (int y = 0; y < kGifHeight; ++y) {
      for (int x = 0; x < kGifWidth; ++x) {
        const auto color = kGifColors[kTestGifFrameReferences[i][y * kGifWidth + x]];
        reference[(origin.y + y) * kScreen.width + origin.x + x] = color.ToRgb565();
      }
    }
    CHECK(std::equal(reference.begin(), reference.end(), direct.Framebuffer()));
    CHECK(std::equal(reference.begin(), reference.end(), strip.Framebuffer()));
  }
  CHECK(player.Step() == GifStepStatus::kEndOfStream && player.Version() == version);
  CHECK(player.Rewind() == CodecStatus::kOk && input.seeks == 1 && player.Version() == version);
  CHECK(player.Step() == GifStepStatus::kFrameReady && player.Version() == ++version);
  CHECK(allocator.attempts == attempts && player.LastFrame().frame_index == 0);
  CHECK(allocator.live == 3);

  GifPlayer moved(std::move(player));
  CHECK(!player.Valid() && moved.Valid() && moved.Version() == version && allocator.live == 3);
  Input wide{wide_bytes.data(), wide_bytes.size(), 1};
  CHECK(moved.Open(allocator, wide.Stream(), options) == CodecStatus::kOk);
  CHECK(moved.Info().width == 330 && moved.View().stride_bytes == 672 && allocator.live == 3);
  CHECK(wide.pos == 25 && wide.seeks == 0);
  CHECK(moved.Rewind() == CodecStatus::kInvalidConfig && moved.Valid());
  CHECK(moved.Step() == GifStepStatus::kFrameReady && moved.LastFrame().frame_index == 0);
  moved.Close();
  CHECK(!moved.Valid() && allocator.live == 0);
  return true;
}
#endif
}

bool RunTests() {
  if (!MemoryStream()) {
    return false;
  }
#if MCUI_RENDER_CODEC_QOI
  if (!Qoi()) {
    return false;
  }
#endif
#if MCUI_RENDER_CODEC_PNG
  if (!Png() || !PngReadStream() || !PngHeaderMetadata() || !PngHeaderDecode() ||
      !PngHeaderErrors() || !PngHeaderVsStrictProbe()) {
    return false;
  }
#endif
#if MCUI_RENDER_CODEC_JPEG
  if (!Jpeg() || !JpegReadStream() || !JpegHeaderMetadata() || !JpegHeaderDecode() ||
      !JpegHeaderErrors() || !JpegHeaderConsumesFrameBeforeValidation() ||
      !JpegHeaderVsStrictProbe()) {
    return false;
  }
#endif
#if MCUI_RENDER_CODEC_GIF
  if (!GifFrames() || !GifOpenHeaderWithVaryingScratch() || !GifErrors() ||
      !GifPlayerAndCompositor()) {
    return false;
  }
#endif
  return true;
}
