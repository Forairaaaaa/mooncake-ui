#include "scanout_damage.h"

#include <array>
#include <cstdio>

namespace {

bool AlternatingBuffersKeepDamage() {
  constexpr int16_t kWidth = 3;
  constexpr int16_t kHeight = 2;
  constexpr uint32_t kPitch = 16;
  constexpr mcui::render::Rect kLeft{0, 0, 1, 1};
  constexpr mcui::render::Rect kRight{2, 1, 1, 1};

  constexpr std::size_t kSourceStride = 4;
  std::array<uint16_t, kSourceStride * kHeight> source_pixels{};
  const auto source = mcui::render::Surface::FromBytes(
      source_pixels.data(), kWidth, kHeight, kSourceStride * sizeof(uint16_t),
      mcui::render::PixelFormat::kRgb565);
  using Scanout = std::array<uint8_t, kPitch * kHeight>;
  std::array<Scanout, 2> scanout{};
  for (auto& buffer : scanout) {
    buffer.fill(0x55);
  }
  mcui::examples::ScanoutDamage damage;

  source_pixels[0] = 0xf800;
  damage.Mark({0, 0, kWidth, kHeight});
  damage.Sync(1, source, scanout[1].data(), kPitch);
  if (scanout[1] != Scanout{
          0, 0, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x55, 0x55, 0x55, 0x55,
          0, 0,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x55, 0x55, 0x55, 0x55}) {
    return false;
  }

  source_pixels[kSourceStride + 2] = 0x07e0;
  damage.Mark(kRight);
  damage.Sync(0, source, scanout[0].data(), kPitch);
  if (scanout[0] != Scanout{
          0, 0, 255, 0, 0, 0, 0, 0, 0,   0, 0, 0, 0x55, 0x55, 0x55, 0x55,
          0, 0,   0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0x55, 0x55, 0x55, 0x55}) {
    return false;
  }

  source_pixels[0] = 0x001f;
  damage.Mark(kLeft);
  damage.Sync(1, source, scanout[1].data(), kPitch);
  if (scanout[1] != Scanout{
          255, 0, 0, 0, 0, 0, 0, 0, 0,   0, 0, 0, 0x55, 0x55, 0x55, 0x55,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0x55, 0x55, 0x55, 0x55}) {
    return false;
  }

  const auto unchanged = scanout[1];
  source_pixels[0] = 0xffff;
  damage.Sync(1, source, scanout[1].data(), kPitch);
  return scanout[1] == unchanged;
}

}

int main() {
  if (!AlternatingBuffersKeepDamage()) {
    std::fputs("Alternating scanout buffers lost damage or wrote unexpected pixels.\n", stderr);
    return 1;
  }
  return 0;
}
