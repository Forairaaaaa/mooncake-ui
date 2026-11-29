#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <locale>
#include <memory>
#include <ratio>
#include <string_view>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/dirty_tracker.h"
#include "mooncake_ui/render/display_list.h"

namespace mcui::examples {
namespace {

using render::Canvas;
using render::Color;
using render::DirtyResult;
using render::DirtyTracker;
using render::DisplayList;
using render::Rect;
using Clock = std::chrono::steady_clock;

constexpr int kWarmupIters = 5;
constexpr int kSamples = 30;
constexpr int kSwapPairs = 50000;
constexpr render::DisplayCaps kCaps{
    .width = 480, .height = 480, .format = render::PixelFormat::kRgb565};
constexpr auto kEvenColor = Color::FromHex(0x336699);
constexpr auto kOddColor = Color::FromHex(0xCC8844);
constexpr auto kChangedColor = Color::FromHex(0x11AA55);

struct Observation {
  uint64_t value;
  bool passed;
};

struct Measurement {
  const char* name;
  std::size_t n;
  double p50_ns;
  double p95_ns;
  double max_ns;
  double ns_per_cmd;
  bool passed;
};

using ScaleResults = std::array<Measurement, 6>;

template <typename Operation>
Measurement Measure(const char* name, std::size_t n, int iterations, int operations_per_iter,
                    volatile uint64_t& sink, Operation operation) {
  std::array<double, kSamples> samples{};
  bool passed = true;
  for (int sample = -kWarmupIters; sample < kSamples; ++sample) {
    const auto start = Clock::now();
    for (int i = 0; i < iterations; ++i) {
      const Observation observed = operation();
      sink = sink + observed.value;
      passed &= observed.passed;
    }
    const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start);
    if (sample >= 0) {
      samples[sample] = elapsed.count() / (iterations * operations_per_iter);
    }
  }
  std::sort(samples.begin(), samples.end());
  const double p50 = samples[(50 * kSamples - 1) / 100];
  return {name, n, p50, samples[(95 * kSamples - 1) / 100], samples.back(), p50 / n, passed};
}

template <std::size_t N>
bool Record(DisplayList& list, bool reorder = false) {
  list.Clear();
  Canvas canvas(list, {0, 0, kCaps.width, kCaps.height});
  for (std::size_t i = 0; i < N; ++i) {
    const std::size_t index = reorder ? i ^ 1u : i;
    const std::size_t column = index % 32;
    const Rect bounds{static_cast<int16_t>(column / 2 * 30 + column % 2 * 6),
                      static_cast<int16_t>(index / 32 * 15), 12, 12};
    const Color color = index % 2 == 0 ? kEvenColor : kOddColor;
    if (!canvas.FillRect(static_cast<uint32_t>(index + 1), bounds, color)) {
      return false;
    }
  }
  return list.Count() == N;
}

template <std::size_t N, typename Validate>
Measurement MeasureDiff(const char* name, const DisplayList& prev, const DisplayList& curr,
                        int iterations, bool recorded, volatile uint64_t& sink, Validate validate) {
  DirtyTracker tracker;
  return Measure(name, N, iterations, 1, sink, [&] {
    const DirtyResult dirty = tracker.Compute(prev, curr, kCaps);
    return Observation{dirty.count + static_cast<uint64_t>(dirty.union_rect.width),
                       recorded && validate(dirty)};
  });
}

template <std::size_t N>
ScaleResults RunScale(volatile uint64_t& sink) {
  constexpr int kIterations = std::max(16, 4096 / static_cast<int>(N));
  constexpr int kReorderIterations = std::max(4, 4096 / static_cast<int>(N));
  const auto first = std::make_unique<render::StaticDisplayList<N>>();
  const auto second = std::make_unique<render::StaticDisplayList<N>>();
  DisplayList& prev = first->List();
  DisplayList& curr = second->List();

  const auto record = Measure("D01_Record", N, kIterations, 1, sink, [&] {
    const bool recorded = Record<N>(prev);
    return Observation{prev.Count(), recorded};
  });

  const bool recorded = Record<N>(curr) && record.passed;
  const auto* prev_data = prev.Data();
  const auto* curr_data = curr.Data();
  const auto swap = Measure("D02_Swap", N, kSwapPairs, 2, sink, [&] {
    prev.Swap(curr);
    const bool swapped = prev.Data() == curr_data && curr.Data() == prev_data;
    const std::size_t count = prev.Count();
    prev.Swap(curr);
    return Observation{count, recorded && swapped && count == N && prev.Data() == prev_data &&
                                  curr.Data() == curr_data};
  });

  const auto diff_static = MeasureDiff<N>(
      "D03_DiffStatic", prev, curr, kIterations, recorded, sink,
      [](const DirtyResult& dirty) { return dirty.count == 0 && !dirty.full_frame; });

  curr.MutableData()[N / 2].color = kChangedColor;
  const auto diff_sparse = MeasureDiff<N>(
      "D04_DiffSparse", prev, curr, kIterations, recorded, sink,
      [](const DirtyResult& dirty) { return dirty.count == 1 && !dirty.full_frame; });

  for (std::size_t i = 0; i < N; i += 2) {
    curr.MutableData()[i].color = kChangedColor;
  }
  const auto has_damage = [](const DirtyResult& dirty) {
    return dirty.count > 0 || dirty.full_frame;
  };
  const auto diff_dense =
      MeasureDiff<N>("D05_DiffDense", prev, curr, kIterations, recorded, sink, has_damage);

  const bool reordered = Record<N>(curr, true) && recorded;
  const auto diff_reorder = MeasureDiff<N>("D06_DiffReorder", prev, curr, kReorderIterations,
                                           reordered, sink, has_damage);
  return {record, swap, diff_static, diff_sparse, diff_dense, diff_reorder};
}

bool WriteJson(const char* path, const std::array<ScaleResults, 4>& results, uint64_t sink,
               bool passed) {
  std::ofstream output(path);
  if (output) {
    output.imbue(std::locale::classic());
    output << std::fixed << std::setprecision(3) << "{\n  \"status\": \""
           << (passed ? "PASS" : "FAIL") << "\",\n"
           << "  \"sink\": " << sink << ",\n"
           << "  \"warmup_iters\": " << kWarmupIters << ",\n"
           << "  \"samples\": " << kSamples << ",\n"
           << "  \"results\": [";
    const char* separator = "\n";
    for (const auto& scale : results) {
      for (const auto& row : scale) {
        output << separator << "    {\"case\": \"" << row.name << "\", \"n\": " << row.n
               << ", \"p50_ns\": " << row.p50_ns << ", \"p95_ns\": " << row.p95_ns
               << ", \"max_ns\": " << row.max_ns << ", \"ns_per_cmd\": " << row.ns_per_cmd
               << ", \"passed\": " << (row.passed ? "true" : "false") << '}';
        separator = ",\n";
      }
    }
    output << "\n  ]\n}\n";
    output.close();
    if (output) {
      return true;
    }
  }
  std::fprintf(stderr, "Could not write JSON to '%s'.\n", path);
  return false;
}

int Run(const char* json_path) {
  volatile uint64_t sink = 0;
  const std::array results{RunScale<16>(sink), RunScale<64>(sink), RunScale<256>(sink),
                           RunScale<1024>(sink)};
  bool passed = true;
  std::printf("%-16s %5s %12s %12s %12s %12s %6s\n", "case", "N", "p50_ns", "p95_ns", "max_ns",
              "ns_per_cmd", "check");
  for (const auto& scale : results) {
    for (const auto& row : scale) {
      std::printf("%-16s %5zu %12.2f %12.2f %12.2f %12.2f %6s\n", row.name, row.n, row.p50_ns,
                  row.p95_ns, row.max_ns, row.ns_per_cmd, row.passed ? "PASS" : "FAIL");
      passed &= row.passed;
    }
  }
  const uint64_t checksum = sink;
  if (json_path != nullptr && !WriteJson(json_path, results, checksum, passed)) {
    passed = false;
  }
  std::printf("sink: %" PRIu64 "\nRESULT: %s\n", checksum, passed ? "PASS" : "FAIL");
  return passed ? 0 : 1;
}

}
}

int main(int argc, char** argv) {
  if (argc == 1) {
    return mcui::examples::Run(nullptr);
  }
  if (argc == 3 && std::string_view(argv[1]) == "--json") {
    const std::string_view path = argv[2];
    if (!path.empty() && !path.starts_with("--")) {
      return mcui::examples::Run(argv[2]);
    }
  }
  std::fprintf(stderr, "Usage: %s [--json PATH]\n", argv[0]);
  return 1;
}
