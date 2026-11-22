#include "mooncake_ui/render/codecs.h"

#if defined(MCUI_RENDER_CODEC_PNG)

#include <algorithm>
#include <memory>
#include <utility>

#include "codec_internal.h"

extern "C" {
#include <inflate.h>
}

namespace mcui::render {
namespace {

#include <png.inl>

constexpr uint8_t kSignature[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
constexpr uint32_t kIhdr = 0x49484452;
constexpr uint32_t kPlte = 0x504c5445;
constexpr uint32_t kTrns = 0x74524e53;
constexpr uint32_t kIdat = 0x49444154;
constexpr uint32_t kIend = 0x49454e44;
constexpr int16_t kDefaultWidth = 320;
constexpr std::size_t kWindowBytes = 32768;

struct PngInfo {
  ImageInfo image{};
  int bit_depth = 0;
  int type = 0;
  int pitch = 0;
  const uint8_t* palette = nullptr;
  unsigned palette_count = 0;
  const uint8_t* alpha = nullptr;
  unsigned alpha_count = 0;
};

struct PngChunk {
  uint32_t type;
  const uint8_t* data;
  unsigned size;

  static bool Read(const uint8_t* bytes, std::size_t remaining, PngChunk& out) {
    if (remaining < 12) {
      return false;
    }
    const uint32_t count = detail::ReadBig32(bytes);
    if (count > 0x7fffffff || count > remaining - 12 ||
        crc32(0, bytes + 4, count + 4) != detail::ReadBig32(bytes + 8 + count)) {
      return false;
    }
    out = {detail::ReadBig32(bytes + 4), bytes + 8, count};
    return true;
  }
};

CodecStatus ParseIhdr(const PngChunk& chunk, PngInfo& info) {
  if (chunk.type != kIhdr || chunk.size != 13) {
    return CodecStatus::kInvalidData;
  }
  const auto* bytes = chunk.data;
  const uint32_t width = detail::ReadBig32(bytes);
  const uint32_t height = detail::ReadBig32(bytes + 4);
  const int depth = bytes[8];
  const int type = bytes[9];
  if (width == 0 || height == 0 || bytes[10] != 0 || bytes[11] != 0 || bytes[12] > 1) {
    return CodecStatus::kInvalidData;
  }
  if (width > INT16_MAX || height > INT16_MAX || bytes[12] != 0 || depth == 16) {
    return CodecStatus::kUnsupportedFormat;
  }
  unsigned samples = 0;
  switch (type) {
    case 0:
    case 3:
      if (depth == 1 || depth == 2 || depth == 4 || depth == 8) {
        samples = 1;
      }
      break;
    case 2:
      samples = depth == 8 ? 3 : 0;
      break;
    case 4:
      samples = depth == 8 ? 2 : 0;
      break;
    case 6:
      samples = depth == 8 ? 4 : 0;
      break;
  }
  if (samples == 0) {
    return CodecStatus::kInvalidData;
  }
  info = {{static_cast<int16_t>(width), static_cast<int16_t>(height),
           static_cast<uint8_t>(type == 3 ? 3 : samples),
           type == 4 || type == 6 ? PixelFormat::kArgb8888 : PixelFormat::kRgb565},
          depth,
          type,
          static_cast<int>((width * samples * depth + 7) / 8)};
  return CodecStatus::kOk;
}

CodecStatus ReadPng(const uint8_t* data, std::size_t size, PngInfo& info) {
  PngChunk chunk{};
  if (detail::BufferRange(data, size).Empty() || size < sizeof(kSignature) ||
      std::memcmp(data, kSignature, sizeof(kSignature)) != 0 ||
      !PngChunk::Read(data + 8, size - 8, chunk)) {
    return CodecStatus::kInvalidData;
  }
  const auto status = ParseIhdr(chunk, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  bool has_idat = false;
  bool after_idat = false;
  for (std::size_t offset = 33; PngChunk::Read(data + offset, size - offset, chunk);) {
    offset += 12 + chunk.size;
    after_idat |= has_idat && chunk.type != kIdat;
    switch (chunk.type) {
      case kPlte:
        if (has_idat || info.palette != nullptr || info.alpha != nullptr || chunk.size == 0 ||
            chunk.size > 768 || chunk.size % 3 != 0 || info.type == 0 || info.type == 4 ||
            (info.type == 3 && chunk.size / 3 > (1u << info.bit_depth))) {
          return CodecStatus::kInvalidData;
        }
        info.palette = chunk.data;
        info.palette_count = chunk.size / 3;
        break;
      case kTrns:
        if (has_idat || info.alpha != nullptr ||
            !((info.type == 3 && chunk.size > 0 && chunk.size <= info.palette_count) ||
              (info.type == 0 && chunk.size == 2) || (info.type == 2 && chunk.size == 6))) {
          return CodecStatus::kInvalidData;
        }
        info.alpha = chunk.data;
        info.alpha_count = chunk.size;
        ++info.image.channels;
        info.image.native_format = PixelFormat::kArgb8888;
        break;
      case kIdat:
        if (after_idat || (info.type == 3 && info.palette == nullptr)) {
          return CodecStatus::kInvalidData;
        }
        has_idat = true;
        break;
      case kIend:
        return has_idat && chunk.size == 0 && offset == size ? CodecStatus::kOk
                                                             : CodecStatus::kInvalidData;
      default:
        if (chunk.type == kIhdr) {
          return CodecStatus::kInvalidData;
        }
        if ((chunk.type & 0x20000000) == 0) {
          return CodecStatus::kUnsupportedFormat;
        }
        break;
    }
  }
  return CodecStatus::kInvalidData;
}

struct PngState {
  z_stream stream{};
  inflate_state inflater{};
  uint8_t window[kWindowBytes];
};

CodecStatus AllocatePng(const PngInfo& info, CodecScratch scratch, ByteRange source,
                        ByteRange target, PngState*& state) {
  const auto required = PngDecoderScratchBytes(info.image.width);
  if (!scratch.Valid() || scratch.size_bytes < required) {
    return CodecStatus::kScratchExhausted;
  }
  const auto range = detail::BufferRange(scratch.data, required);
  if (range.Empty() || range.Overlaps(source) || range.Overlaps(target)) {
    return CodecStatus::kInvalidConfig;
  }
  const auto aligned =
      std::align(alignof(PngState), sizeof(PngState), scratch.data, scratch.size_bytes);
  state = std::construct_at(static_cast<PngState*>(aligned));
  return CodecStatus::kOk;
}

bool ReadColor(const uint8_t* row, const PngInfo& info, int x, Color& out) {
  const auto* alpha = info.alpha;
  if (info.type == 2 || info.type == 6) {
    const auto* pixel = row + x * (info.type == 2 ? 3 : 4);
    out = {pixel[0], pixel[1], pixel[2], 255};
    if (info.type == 6) {
      out.a = pixel[3];
    } else if (alpha != nullptr && alpha[0] == 0 && alpha[2] == 0 && alpha[4] == 0 &&
               out.r == alpha[1] && out.g == alpha[3] && out.b == alpha[5]) {
      out.a = 0;
    }
    return true;
  }
  if (info.type == 4) {
    out = {row[x * 2], row[x * 2], row[x * 2], row[x * 2 + 1]};
    return true;
  }
  const unsigned mask = (1u << info.bit_depth) - 1;
  const int bit = x * info.bit_depth;
  const unsigned sample = (row[bit / 8] >> (8 - info.bit_depth - (bit & 7))) & mask;
  if (info.type == 0) {
    const auto gray = static_cast<uint8_t>(sample * 255 / mask);
    out = {gray, gray, gray,
           static_cast<uint8_t>(alpha != nullptr && alpha[0] == 0 && alpha[1] == sample ? 0 : 255)};
    return true;
  }
  if (sample >= info.palette_count) {
    return false;
  }
  const auto* rgb = info.palette + sample * 3;
  out = {rgb[0], rgb[1], rgb[2], sample < info.alpha_count ? alpha[sample] : uint8_t{255}};
  return true;
}

struct PngOutput {
  const Surface* target = nullptr;
  PixelFormat format = PixelFormat::kRgb565;
  DecodeRowCallback callback = nullptr;
  void* user_data = nullptr;
  bool dither = false;
};

bool DecodeRow(const PngInfo& info, PngOutput output, uint8_t* dst, const uint8_t* row, int y) {
  for (int x = 0; x < info.image.width; ++x) {
    Color color;
    if (!ReadColor(row, info, x, color)) {
      return false;
    }
    if (dst != nullptr) {
      detail::EncodePixel(dst + x * BytesPerPixel(output.format), output.format, color, x, y,
                          output.dither);
    }
  }
  return true;
}

CodecStatus DecodePng(const uint8_t* data, const PngInfo& info, PngState& state, PngOutput output) {
  auto& stream = state.stream;
  const auto row_size = static_cast<unsigned>(info.pitch + 1);
  auto* current = reinterpret_cast<uint8_t*>(&state + 1);
  auto* previous = current + row_size;
  auto* output_row = previous + row_size;
  std::memset(previous, 0, row_size);
  stream.state = reinterpret_cast<struct internal_state*>(&state.inflater);
  state.inflater.window = state.window;
  stream.zalloc = [](voidpf, uInt, uInt) -> voidpf { return nullptr; };
  stream.zfree = [](voidpf, voidpf) {};
  if (inflateInit(&stream) != Z_OK) {
    return CodecStatus::kInvalidData;
  }
  stream.next_out = current;
  stream.avail_out = row_size;
  int16_t y = 0;
  bool finished = false;
  for (const uint8_t* chunk = data + 33;;) {
    const uint32_t count = detail::ReadBig32(chunk);
    const uint32_t type = detail::ReadBig32(chunk + 4);
    const auto* payload = chunk + 8;
    chunk += count + 12;
    if (type == kIend) {
      return finished ? CodecStatus::kOk : CodecStatus::kInvalidData;
    }
    if (type != kIdat || count == 0) {
      continue;
    }
    if (finished) {
      return CodecStatus::kInvalidData;
    }
    stream.next_in = const_cast<uint8_t*>(payload);
    stream.avail_in = count;
    for (;;) {
      const unsigned before = stream.avail_in;
      const int result = inflate(&stream, Z_NO_FLUSH, 1);
      if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR) {
        return CodecStatus::kInvalidData;
      }
      if (stream.avail_out == 0) {
        if (y == info.image.height || current[0] >= PNG_FILTER_COUNT) {
          return CodecStatus::kInvalidData;
        }
        DeFilter(current, previous, info.image.width, info.pitch);
        auto* dst = output.target != nullptr     ? output.target->RowBytes(y)
                    : output.callback != nullptr ? output_row
                                                 : nullptr;
        if (!DecodeRow(info, output, dst, current + 1, y)) {
          return CodecStatus::kInvalidData;
        }
        if (output.callback != nullptr &&
            !output.callback(y, dst, info.image.width, output.format, output.user_data)) {
          return CodecStatus::kOk;
        }
        ++y;
        std::swap(current, previous);
        stream.next_out = current;
        stream.avail_out = y == info.image.height ? 1 : row_size;
      } else if (result == Z_BUF_ERROR || before == stream.avail_in) {
        if (result != Z_STREAM_END && stream.avail_in != 0) {
          return CodecStatus::kInvalidData;
        }
        if (result != Z_STREAM_END) {
          break;
        }
      }
      if (result == Z_STREAM_END) {
        if (y != info.image.height || stream.avail_in != 0) {
          return CodecStatus::kInvalidData;
        }
        finished = true;
        break;
      }
    }
  }
}

CodecStatus DecodePngImage(const uint8_t* data, std::size_t size, CodecScratch scratch,
                           PngOutput output, ImageInfo* out_info = nullptr) {
  PngInfo info;
  auto status = ReadPng(data, size, info);
  if (status != CodecStatus::kOk) {
    return status;
  }
  const auto source = detail::BufferRange(data, size);
  ByteRange target;
  if (output.target != nullptr) {
    if (!detail::MatchesTarget(*output.target, info.image, source)) {
      return CodecStatus::kInvalidConfig;
    }
    target = output.target->ByteSpan();
  }
  PngState* state;
  status = AllocatePng(info, scratch, source, target, state);
  if (status != CodecStatus::kOk) {
    return status;
  }
  status = DecodePng(data, info, *state, output);
  if (status == CodecStatus::kOk && out_info != nullptr) {
    *out_info = info.image;
  }
  return status;
}

}

std::size_t PngDecoderScratchBytes(int16_t max_width) {
  if (max_width < 0) {
    return 0;
  }
  const auto width = static_cast<std::size_t>(max_width == 0 ? kDefaultWidth : max_width);
  return alignof(PngState) - 1 + sizeof(PngState) + width * 12 + 2;
}

CodecStatus ProbePng(const uint8_t* data, std::size_t size, ImageInfo& out_info,
                     CodecScratch scratch) {
  return DecodePngImage(data, size, scratch, {}, &out_info);
}

CodecStatus DecodePngToSurface(const uint8_t* data, std::size_t size, const Surface& target,
                               CodecScratch scratch, bool dither) {
  return DecodePngImage(data, size, scratch,
                        {.target = &target, .format = target.format, .dither = dither});
}

CodecStatus DecodePngStream(const uint8_t* data, std::size_t size, PixelFormat row_format,
                            CodecScratch scratch, DecodeRowCallback cb, void* user_data,
                            bool dither) {
  if (cb == nullptr || !detail::IsCodecFormat(row_format)) {
    return CodecStatus::kInvalidConfig;
  }
  return DecodePngImage(
      data, size, scratch,
      {.format = row_format, .callback = cb, .user_data = user_data, .dither = dither});
}

}

#endif
