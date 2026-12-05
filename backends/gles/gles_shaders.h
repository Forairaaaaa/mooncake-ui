#pragma once

#include <array>
#include <cstddef>

#include "gl_api.h"

namespace mcui::backend::detail {

enum ProgramKind : std::size_t {
  kShape,
  kBlit,
  kKawaseDown,
  kKawaseUp,
  kBackdrop,
  kCopy,
  kProgramCount
};

enum Uniform : std::size_t {
  kViewport,
  kRoundMask,
  kHasMask,
  kClearZeroMask,
  kMaskTex,
  kMaskRect,
  kShapeKind,
  kRect,
  kParams,
  kColor,
  kBorder,
  kTex,
  kSceneTex,
  kBlurTex,
  kOpacity,
  kEdgeMode,
  kTexelSize,
  kKeepZero,
  kCoverageTex,
  kHasCoverage,
  kOffset,
  kSeed,
  kMultiplyBlend,
  kDestinationTex,
  kTestClampBounds,
  kUniformCount
};

struct Program {
  GlUint id = 0;
  std::array<GlInt, kUniformCount> uniforms{};
};

bool CreateProgram(const GlApi& gl, GlProfile profile, ProgramKind kind, Program& result,
                   char* error, GlSizei error_capacity);

}
