#include <array>
#include <cstddef>
#include <iostream>
#include <type_traits>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace {

using namespace mcui::render;

#define CHECK(...)                                                              \
  do {                                                                          \
    if (!(__VA_ARGS__)) {                                                       \
      std::cerr << __func__ << ':' << __LINE__ << ": " << #__VA_ARGS__ << '\n'; \
      return false;                                                             \
    }                                                                           \
  } while (false)

static_assert(std::is_trivially_copyable_v<DrawCmd>);

constexpr Rect kScreen{0, 0, 16, 12};
constexpr Color kWhite = Color::FromHex(0xffffff);
constexpr Glyph kGlyphs[]{{'?', 1, 1, 0, 2, 2, 0}, {0x754c, 9, 2, -2, -4, 4, 1}};
constexpr uint8_t kBitmap[]{0x80, 0x81, 0x80, 0x40, 0x00};
constexpr BitmapFont kFont{3, 2, FontBpp::k1Bit, kGlyphs, 2, kBitmap, sizeof(kBitmap)};

bool DecodesUtf8() {
  constexpr char kText[] = "A\xc2\xa2\xe7\x95\x8c\xf0\x9f\x8c\x99";
  std::size_t cursor = 0;
  const std::size_t length = sizeof(kText) - 1;
  CHECK(DecodeUtf8Next(kText, length, cursor) == 'A' && cursor == 1);
  CHECK(DecodeUtf8Next(kText, length, cursor) == 0xa2 && cursor == 3);
  CHECK(DecodeUtf8Next(kText, length, cursor) == 0x754c && cursor == 6);
  CHECK(DecodeUtf8Next(kText, length, cursor) == 0x1f319 && cursor == length);
  CHECK(DecodeUtf8Next(kText, length, cursor) == '?' && cursor == length);

  constexpr char kInvalid[] = "\xc0\x80\xe0\x80\x80\xed\xa0\x80\xf4\x90\x80\x80\xe7X\xf0";
  for (std::size_t i = 0; i < sizeof(kInvalid) - 1; ++i) {
    cursor = i;
    CHECK(DecodeUtf8Next(kInvalid, sizeof(kInvalid) - 1, cursor) == (i == 13 ? 'X' : '?'));
    CHECK(cursor == i + 1);
  }
  return true;
}

bool MeasuresAndDrawsOneBit() {
  CHECK(kFont.FindGlyph('?') == kGlyphs);
  CHECK(kFont.FindGlyph(0x754c) == kGlyphs + 1);
  CHECK(kFont.FindGlyph('x') == nullptr);
  CHECK(BitmapFont{}.FindGlyph('?') == nullptr);
  CHECK((kFont.MeasureText("\xe7\x95\x8c!", 4).width == 6));
  CHECK(kFont.MeasureText("\xe7\x95\x8c!", 4).height == 3);
  CHECK(kFont.MeasureText("\xe7\x95\x8c!", 3).width == 4);
  CHECK(kFont.MeasureText("", 8).height == 0);
  CHECK(BitmapFont{}.MeasureText("!", 1).height == 0);

  std::array<DrawCmd, 1> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, kScreen);
  CHECK(canvas.Text(1, {5, 4}, "\xe7\x95\x8c!", kFont, kWhite));
  const auto& cmd = *list.Data();
  CHECK(cmd.payload.text.font == &kFont && cmd.payload.text.scale == 1);
  CHECK(cmd.bounds.x == 3 && cmd.bounds.y == 2 && cmd.bounds.width == 9 && cmd.bounds.height == 7);

  std::array<uint16_t, kScreen.Area()> pixels{};
  SoftwareRasterizer rasterizer;
  const Surface surface{pixels.data(), kScreen.width, kScreen.height, kScreen.width};
  rasterizer.Draw(surface, {}, kScreen, cmd, nullptr);
  for (int y = 0; y < kScreen.height; ++y) {
    for (int x = 0; x < kScreen.width; ++x) {
      const bool set =
          (y == 2 && (x == 3 || x == 10 || x == 11)) || (y == 3 && x == 4) || (y == 8 && x == 9);
      CHECK(pixels[y * kScreen.width + x] == (set ? kWhite.ToRgb565() : 0));
    }
  }

  BitmapFont other = kFont;
  DrawCmd changed = cmd;
  changed.payload.text.font = &other;
  CHECK(!DrawCmdContentEquals(cmd, changed));
  return true;
}

bool BlendsFourBitAndSkipsMalformedBitmaps() {
  constexpr Glyph kGlyph{'A', 3, 1, 0, 0, 3, 0};
  constexpr uint8_t kGray[]{0x08, 0xf0};
  constexpr Color kBlue = Color::FromHex(0x0000ff);
  BitmapFont font{1, 0, FontBpp::k4Bit, &kGlyph, 1, kGray, sizeof(kGray)};
  std::array<DrawCmd, 1> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, {0, 0, 3, 1});
  CHECK(canvas.Text(1, {0, 0}, "A", font, Color::FromRgb(255, 255, 255, 128)));
  const DrawCmd& cmd = commands[0];
  SoftwareRasterizer rasterizer;
  std::array<uint16_t, 3> pixels;
  pixels.fill(kBlue.ToRgb565Swapped());
  const Surface surface{pixels.data(), 3, 1, 3, PixelFormat::kRgb565Swapped};
  rasterizer.Draw(surface, {}, cmd.bounds, cmd, nullptr);
  CHECK(pixels[0] == kBlue.ToRgb565Swapped());
  CHECK(pixels[1] == Color::FromRgb(68, 68, 255).ToRgb565Swapped());
  CHECK(pixels[2] == Color::FromRgb(128, 128, 255).ToRgb565Swapped());

  Glyph invalid = kGlyph;
  font.glyphs = &invalid;
  const auto unchanged = [&] {
    pixels.fill(kBlue.ToRgb565Swapped());
    rasterizer.Draw(surface, {}, cmd.bounds, cmd, nullptr);
    return pixels ==
           std::array{kBlue.ToRgb565Swapped(), kBlue.ToRgb565Swapped(), kBlue.ToRgb565Swapped()};
  };
  invalid.bitmap_offset = 3;
  CHECK(unchanged());
  invalid.bitmap_offset = 1;
  CHECK(unchanged());
  invalid.bitmap_offset = 0;
  font.bitmap_data = nullptr;
  CHECK(unchanged());
  font.bitmap_data = kGray;
  font.glyphs = nullptr;
  CHECK(unchanged());
  return true;
}

bool PreservesBuiltInGlyph() {
  constexpr uint8_t kRows[]{0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11};
  std::array<DrawCmd, 1> commands{};
  DisplayList list(commands.data(), commands.size());
  Canvas canvas(list, {0, 0, 10, 14});
  CHECK(canvas.Text(1, {}, "A", 2, kWhite));
  CHECK(commands[0].payload.text.font == nullptr);
  CHECK(commands[0].bounds.width == 10 && commands[0].bounds.height == 14);

  std::array<uint16_t, 10 * 14> pixels{};
  SoftwareRasterizer rasterizer;
  rasterizer.Draw({pixels.data(), 10, 14, 10}, {}, {0, 0, 10, 14}, commands[0], nullptr);
  for (int y = 0; y < 14; ++y) {
    for (int x = 0; x < 10; ++x) {
      const bool set = kRows[y / 2] & (1 << (4 - x / 2));
      CHECK(pixels[y * 10 + x] == (set ? kWhite.ToRgb565() : 0));
    }
  }
  return true;
}

}

bool RunTests() {
  return DecodesUtf8() && MeasuresAndDrawsOneBit() && BlendsFourBitAndSkipsMalformedBitmaps() &&
         PreservesBuiltInGlyph();
}
