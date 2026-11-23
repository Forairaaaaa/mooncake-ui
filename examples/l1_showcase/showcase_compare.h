#pragma once

#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "showcase_types.h"

namespace mcui::showcase {

inline constexpr auto kGateFields = std::to_array<std::pair<const char*, Gate Gates::*>>(
    {{"direct_strip_equal", &Gates::direct_strip_equal},
     {"fullframe_ref_equal", &Gates::fullframe_ref_equal},
     {"independent_assertions", &Gates::independent_assertions},
     {"motion_bounds_verified", &Gates::motion_bounds_verified},
     {"idle_frame_verified", &Gates::idle_frame_verified}});

inline constexpr auto kTimingFields = std::to_array<std::pair<const char*, double Timing::*>>(
    {{"enter_total", &Timing::enter_total},
     {"enter_decode", &Timing::enter_decode},
     {"enter_filter", &Timing::enter_filter},
     {"cold_frame_total", &Timing::cold_frame_total},
     {"idle_frame_total", &Timing::idle_frame_total},
     {"record_avg", &Timing::record_avg},
     {"prepare_avg", &Timing::prepare_avg},
     {"render_frame_wall_avg", &Timing::render_frame_wall_avg},
     {"backend_wait_avg", &Timing::backend_wait_avg},
     {"render_us", &Timing::render_us},
     {"present_wait_us", &Timing::present_wait_us},
     {"end_frame_wait_us", &Timing::end_frame_wait_us},
     {"scheduler_wait_us", &Timing::scheduler_wait_us},
     {"total_p50", &Timing::total_p50},
     {"total_p95", &Timing::total_p95},
     {"total_max", &Timing::total_max}});

inline constexpr auto kPeakFields = std::to_array<std::pair<const char*, std::size_t Peaks::*>>(
    {{"enter_peak_bytes", &Peaks::enter_peak_bytes},
     {"steady_bytes", &Peaks::steady_bytes},
     {"max_single_alloc_bytes", &Peaks::max_single_alloc_bytes},
     {"arena_bytes", &Peaks::arena_bytes},
     {"vector_scratch_bytes", &Peaks::vector_scratch_bytes},
     {"effects_scratch_bytes", &Peaks::effects_scratch_bytes},
     {"ttf_atlas_bytes", &Peaks::ttf_atlas_bytes},
     {"ttf_slot_meta_bytes", &Peaks::ttf_slot_meta_bytes},
     {"ttf_scratch_bytes", &Peaks::ttf_scratch_bytes},
     {"ttf_used_slots", &Peaks::ttf_used_slots},
     {"ttf_evictions", &Peaks::ttf_evictions},
     {"viewport_bytes", &Peaks::viewport_bytes},
     {"viewport_board_bytes", &Peaks::viewport_board_bytes},
     {"strip_peak_board_bytes", &Peaks::strip_peak_board_bytes},
     {"host_verification_bytes", &Peaks::host_verification_bytes}});

inline constexpr auto kIdleFields = std::to_array<std::pair<const char*, uint32_t IdleCheck::*>>(
    {{"dirty_rect_count", &IdleCheck::dirty_rect_count},
     {"dirty_pixels", &IdleCheck::dirty_pixels},
     {"replayed_pixels", &IdleCheck::replayed_pixels},
     {"backend_begin_delta", &IdleCheck::backend_begin_delta},
     {"backend_present_delta", &IdleCheck::backend_present_delta},
     {"backend_end_delta", &IdleCheck::backend_end_delta}});

inline constexpr auto kAllocationFields =
    std::to_array<std::pair<const char*, std::size_t Gates::*>>(
        {{"showcase_hot_path_allocs", &Gates::showcase_hot_path_allocs},
         {"global_hot_path_allocs", &Gates::global_hot_path_allocs},
         {"live_allocs_after_exit", &Gates::live_allocs_after_exit}});

inline const char* GateName(Gate gate) {
  return gate == Gate::kPass ? "pass" : gate == Gate::kFail ? "fail" : "not_run";
}

inline const char* StatusName(RenderStatus status) {
  switch (status) {
    case RenderStatus::kIdle:
      return "kIdle";
    case RenderStatus::kOk:
      return "kOk";
    case RenderStatus::kInvalidConfig:
      return "kInvalidConfig";
    case RenderStatus::kScratchExhausted:
      return "kScratchExhausted";
  }
  return "unknown";
}

inline const char* MaskName(ShowcaseMaskShape shape) {
  return shape == ShowcaseMaskShape::kRect ? "rect" : "round";
}

inline const char* ModeName(ShowcaseMode mode) {
  return mode == ShowcaseMode::kCorrectness ? "correctness" : "perf";
}

inline const char* JsonBool(bool value) { return value ? "true" : "false"; }

inline void WriteIdle(FILE* file, const char* key, const IdleCheck& idle) {
  std::fprintf(file, "\"%s\":{\"status\":\"%s\"", key, StatusName(idle.status));
  for (auto [name, field] : kIdleFields) {
    std::fprintf(file, ",\"%s\":%" PRIu32, name, idle.*field);
  }
  std::fputc('}', file);
}

inline const char* SampleExpectation(bool idle) { return idle ? "must_stay_same" : "must_change"; }

inline void WriteScene(FILE* file, const PageMetrics& s) {
  std::fprintf(file,
               "    {\"id\":\"%s\",\"animated_frames\":%" PRIu32
               ",\"idle_frame_included\":%s,"
               "\"pixel_hashes_status\":\"%s\",",
               s.id, s.animated_frames, JsonBool(s.idle_frame_included),
               s.pixel_hashes_status == HashStatus::kRecorded ? "recorded" : "not_run");
  if (s.has_scene_hash) {
    std::fprintf(file, "\"scene_pixel_hash_fnv64\":\"0x%016" PRIx64 "\",",
                 s.scene_pixel_hash_fnv64);
  }
  std::fputs("\"samples\":[", file);
  for (std::size_t i = 0; i < s.sequence_size; ++i) {
    const auto& sample = s.samples[i];
    std::fprintf(
        file, "%s{\"sample_index\":%" PRIu32 ",\"logical_frame\":%" PRIu32 ",\"is_idle\":%s",
        i == 0 ? "" : ",", sample.sample_index, sample.logical_frame, JsonBool(sample.is_idle));
    std::fprintf(file, ",\"expectation\":\"%s\"", SampleExpectation(sample.is_idle));
    if (sample.has_hash) {
      std::fprintf(file, ",\"hash\":\"0x%016" PRIx64 "\"", sample.hash);
    }
    std::fputc('}', file);
  }
  std::fputs("],", file);
  WriteIdle(file, "idle_check", s.idle_check);
  if (s.has_direct_idle) {
    std::fputc(',', file);
    WriteIdle(file, "direct_idle_check", s.direct_idle_check);
  }
  std::fputs(",\"gates\":{", file);
  for (std::size_t i = 0; i < kGateFields.size(); ++i) {
    const auto [name, field] = kGateFields[i];
    std::fprintf(file, "%s\"%s\":\"%s\"", i == 0 ? "" : ",", name, GateName(s.gates.*field));
  }
  for (auto [name, field] : kAllocationFields) {
    std::fprintf(file, ",\"%s\":%zu", name, s.gates.*field);
  }
  std::fprintf(file, "},\"timing_us\":{\"sample_count\":%" PRIu32, s.timing.sample_count);
  for (auto [name, field] : kTimingFields) {
    std::fprintf(file, ",\"%s\":%.6f", name, s.timing.*field);
  }
  std::fprintf(file,
               "},\"dirty_transfer_ratio_avg\":%.9f,\"dirty_visible_ratio_avg\":%.9f,"
               "\"replayed_pixels_avg\":%.6f,\"culled_cmds_avg\":%.6f,\"peaks\":{",
               s.dirty_transfer_ratio_avg, s.dirty_visible_ratio_avg, s.replayed_pixels_avg,
               s.culled_cmds_avg);
  for (std::size_t i = 0; i < kPeakFields.size(); ++i) {
    const auto [name, field] = kPeakFields[i];
    std::fprintf(file, "%s\"%s\":%zu", i == 0 ? "" : ",", name, s.peaks.*field);
  }
  std::fputs("}}", file);
}

inline bool WriteReport(FILE* file, const ShowcaseReport& report) {
  if (file == nullptr) {
    return false;
  }
  double weighted_ms = 0, fps = 0;
  Peaks peaks{};
  for (std::size_t i = 0; i < report.scene_count; ++i) {
    const auto& s = report.scenes[i];
    weighted_ms += s.timing.render_us / 1000;
    const double elapsed = s.timing.record_avg + s.timing.render_frame_wall_avg;
    fps += elapsed > 0 ? 1000000 / elapsed : 0;
    for (auto [name, field] : kPeakFields) {
      peaks.*field = std::max(peaks.*field, s.peaks.*field);
    }
  }
  const double n = std::max<std::size_t>(1, report.scene_count);
  std::fprintf(file,
               "{\n  \"schema_version\":%" PRIu32
               ",\"asset_script_version\":\"%s\","
               "\"platform\":\"%s\",\"abi\":\"%s\",\"build_type\":\"%s\",\"mode\":\"%s\","
               "\"timing_path\":\"%s\",\"clock_source\":\"%s\",\"width\":%d,\"height\":%d,"
               "\"mask_shape\":\"%s\",\"visible_pixels\":%" PRIu32
               ",\"sizeof_draw_cmd\":%zu,"
               "\"scene_selection\":\"%s\",\"all_gates_passed\":%s,\n"
               "  \"summary\":{\"scene_count\":%zu,\"avg_fps\":%.6f,\"weighted_render_ms\":%.6f,"
               "\"max_arena_peak_bytes\":%zu,\"max_vector_scratch_peak_bytes\":%zu,"
               "\"max_effects_scratch_peak_bytes\":%zu,\"max_ttf_scratch_peak_bytes\":%zu},\n"
               "  \"transfer_mode\":\"%s\",\"free_internal_ram\":%zu,\"min_free_ram\":%zu,"
               "\"largest_free_block\":%zu,\"stack_high_water_bytes\":%zu,\n  \"scenes\":[\n",
               report.schema_version, report.asset_script_version, report.platform, report.abi,
               report.build_type, ModeName(report.mode), report.timing_path, report.clock_source,
               report.width, report.height, MaskName(report.mask_shape), report.visible_pixels,
               report.sizeof_draw_cmd, report.scene_selection, JsonBool(report.all_gates_passed),
               report.scene_count, fps / n, weighted_ms / n, peaks.arena_bytes,
               peaks.vector_scratch_bytes, peaks.effects_scratch_bytes, peaks.ttf_scratch_bytes,
               report.transfer_mode, report.free_internal_ram, report.min_free_ram,
               report.largest_free_block, report.stack_high_water_bytes);
  for (std::size_t i = 0; i < report.scene_count; ++i) {
    WriteScene(file, report.scenes[i]);
    std::fputs(i + 1 == report.scene_count ? "\n" : ",\n", file);
  }
  std::fputs("  ]\n}\n", file);
  return std::ferror(file) == 0;
}

}  // namespace mcui::showcase

#if !defined(ESP_PLATFORM) && !defined(__EMSCRIPTEN__)

#include <charconv>
#include <cstdlib>
#include <string>
#include <vector>

namespace mcui::showcase {

struct JsonValue {
  enum class Kind { kNull, kBool, kNumber, kString, kObject, kArray };
  Kind kind = Kind::kNull;
  std::string atom;
  std::vector<std::string> keys;
  std::vector<JsonValue> items;

  const JsonValue* Find(std::string_view name) const {
    for (std::size_t i = 0; i < keys.size(); ++i) {
      if (keys[i] == name) {
        return &items[i];
      }
    }
    return nullptr;
  }
};

class JsonReader {
 public:
  explicit JsonReader(std::string_view data) : data_(data) {}

  bool Read(JsonValue& out) {
    if (!Value(out, 0)) {
      return false;
    }
    Space();
    return data_.empty();
  }

 private:
  void Space() {
    while (!data_.empty() &&
           std::string_view(" \t\r\n").find(data_.front()) != std::string_view::npos) {
      data_.remove_prefix(1);
    }
  }

  bool Take(char c) {
    Space();
    if (data_.empty() || data_.front() != c) {
      return false;
    }
    data_.remove_prefix(1);
    return true;
  }

  bool String(std::string& out) {
    if (!Take('"')) {
      return false;
    }
    while (!data_.empty()) {
      const char ch = data_.front();
      data_.remove_prefix(1);
      if (ch == '"') {
        return true;
      }
      if (static_cast<unsigned char>(ch) < 32) {
        return false;
      }
      if (ch == '\\') {
        if (data_.empty()) {
          return false;
        }
        constexpr std::string_view kEscapes = "\"\\/bfnrt";
        constexpr std::string_view kValues = "\"\\/\b\f\n\r\t";
        const auto index = kEscapes.find(data_.front());
        if (index == std::string_view::npos) {
          return false;
        }
        out += kValues[index];
        data_.remove_prefix(1);
      } else {
        out += ch;
      }
    }
    return false;
  }

  bool Value(JsonValue& out, int depth) {
    Space();
    if (data_.empty() || depth == 24) {
      return false;
    }
    const char type = data_.front();
    if (type == '{' || type == '[') {
      const bool object = type == '{';
      const char close = object ? '}' : ']';
      out.kind = object ? JsonValue::Kind::kObject : JsonValue::Kind::kArray;
      data_.remove_prefix(1);
      if (Take(close)) {
        return true;
      }
      do {
        if (object) {
          std::string key;
          if (!String(key) || out.Find(key) != nullptr || !Take(':')) {
            return false;
          }
          out.keys.push_back(std::move(key));
        }
        out.items.emplace_back();
        if (!Value(out.items.back(), depth + 1)) {
          return false;
        }
      } while (Take(','));
      return Take(close);
    }
    if (type == '"') {
      out.kind = JsonValue::Kind::kString;
      return String(out.atom);
    }
    for (std::string_view literal : {"true", "false", "null"}) {
      if (data_.starts_with(literal)) {
        out.kind = literal == "null" ? JsonValue::Kind::kNull : JsonValue::Kind::kBool;
        out.atom = literal;
        data_.remove_prefix(literal.size());
        return true;
      }
    }
    const auto count = data_.find_first_not_of("-+0123456789.eE");
    const auto number = data_.substr(0, count);
    if (number.empty() || number.front() == '+' || number.front() == '.') {
      return false;
    }
    double parsed = 0;
    const auto end = number.data() + number.size();
    const auto result = std::from_chars(number.data(), end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(parsed)) {
      return false;
    }
    out.kind = JsonValue::Kind::kNumber;
    out.atom = number;
    data_.remove_prefix(number.size());
    return true;
  }

  std::string_view data_;
};

inline bool ExactUInt(const JsonValue* node, uint64_t& out) {
  if (node == nullptr || node->kind != JsonValue::Kind::kNumber) {
    return false;
  }
  const auto begin = node->atom.data();
  const auto end = begin + node->atom.size();
  const auto result = std::from_chars(begin, end, out);
  return result.ec == std::errc{} && result.ptr == end;
}

inline bool DecimalField(const JsonValue* node, double& out) {
  if (node == nullptr || node->kind != JsonValue::Kind::kNumber) {
    return false;
  }
  const auto begin = node->atom.data();
  const auto end = begin + node->atom.size();
  const auto result = std::from_chars(begin, end, out);
  return result.ec == std::errc{} && result.ptr == end && std::isfinite(out) && out >= 0;
}

inline const char* ReadString(const JsonValue& root, const char* key) {
  const auto* field = root.Find(key);
  return field != nullptr && field->kind == JsonValue::Kind::kString ? field->atom.c_str()
                                                                     : nullptr;
}

inline bool ReadBool(const JsonValue* field, bool& out) {
  if (field == nullptr || field->kind != JsonValue::Kind::kBool) {
    return false;
  }
  out = field->atom == "true";
  return true;
}

inline bool ReadHash(const JsonValue& root, const char* key, bool& has_hash, uint64_t& out) {
  const auto* field = root.Find(key);
  if (field == nullptr) {
    has_hash = false;
    return true;
  }
  if (field->kind != JsonValue::Kind::kString) {
    return false;
  }
  const std::string_view str = field->atom;
  has_hash = !str.empty();
  if (!has_hash) {
    return true;
  }
  if (str.size() != 18 || !str.starts_with("0x")) {
    return false;
  }
  const auto result = std::from_chars(str.data() + 2, str.data() + str.size(), out, 16);
  return result.ec == std::errc{} && result.ptr == str.data() + str.size();
}

template <typename N>
bool ReadUInt(const JsonValue& node, const char* key, N& out) {
  uint64_t value = 0;
  if (!ExactUInt(node.Find(key), value) || value > std::numeric_limits<N>::max()) {
    return false;
  }
  out = static_cast<N>(value);
  return true;
}

inline bool ReportError(std::string& error, std::string path, const char* field) {
  error = std::move(path);
  error += field;
  return false;
}

inline bool ParseIdle(const JsonValue& idle, IdleCheck& out, std::string& error,
                      const std::string& path) {
  const auto* status = ReadString(idle, "status");
  if (status == nullptr || std::strcmp(status, "kIdle") != 0)
    return ReportError(error, path, ".status");
  for (auto [name, field] : kIdleFields) {
    if (!ReadUInt(idle, name, out.*field)) return ReportError(error, path + '.', name);
  }
  out.status = RenderStatus::kIdle;
  return true;
}

inline bool ParseScene(const JsonValue& item, PageMetrics& s, std::string& e, std::string path) {
  s.id = ReadString(item, "id");
  if (s.id == nullptr) return ReportError(e, path, ".id");
  if (!ReadUInt(item, "animated_frames", s.animated_frames))
    return ReportError(e, path, ".animated_frames");
  if (!ReadBool(item.Find("idle_frame_included"), s.idle_frame_included))
    return ReportError(e, path, ".idle_frame_included");
  const auto* hashes = ReadString(item, "pixel_hashes_status");
  if (hashes == nullptr || (std::strcmp(hashes, "recorded") && std::strcmp(hashes, "not_run")))
    return ReportError(e, path, ".pixel_hashes_status");
  s.pixel_hashes_status =
      std::strcmp(hashes, "recorded") == 0 ? HashStatus::kRecorded : HashStatus::kNotRun;
  if (!ReadHash(item, "scene_pixel_hash_fnv64", s.has_scene_hash, s.scene_pixel_hash_fnv64))
    return ReportError(e, path, ".scene_pixel_hash_fnv64");
  const auto* samples = item.Find("samples");
  if (samples == nullptr || samples->kind != JsonValue::Kind::kArray ||
      samples->items.size() != kSampleCount)
    return ReportError(e, path, ".samples");
  s.sequence_size = samples->items.size();
  for (std::size_t i = 0; i < s.sequence_size; ++i) {
    auto& dst = s.samples[i];
    const auto& src = samples->items[i];
    const auto base = path + ".samples[" + std::to_string(i) + "]";
    if (!ReadUInt(src, "sample_index", dst.sample_index))
      return ReportError(e, base, ".sample_index");
    if (!ReadUInt(src, "logical_frame", dst.logical_frame))
      return ReportError(e, base, ".logical_frame");
    if (!ReadBool(src.Find("is_idle"), dst.is_idle)) return ReportError(e, base, ".is_idle");
    const auto* expectation = ReadString(src, "expectation");
    if (expectation == nullptr || std::strcmp(expectation, SampleExpectation(dst.is_idle)) != 0)
      return ReportError(e, base, ".expectation");
    if (!ReadHash(src, "hash", dst.has_hash, dst.hash)) return ReportError(e, base, ".hash");
  }
  const auto* idle = item.Find("idle_check");
  if (idle == nullptr) return ReportError(e, path, ".idle_check");
  if (!ParseIdle(*idle, s.idle_check, e, path + ".idle_check")) return false;
  if (const auto* direct = item.Find("direct_idle_check"); direct != nullptr) {
    if (!ParseIdle(*direct, s.direct_idle_check, e, path + ".direct_idle_check")) return false;
    s.has_direct_idle = true;
  }
  const auto* gates = item.Find("gates");
  if (gates == nullptr) return ReportError(e, path, ".gates");
  for (auto [name, field] : kGateFields) {
    const auto* value = ReadString(*gates, name);
    if (value == nullptr) return ReportError(e, path + ".gates.", name);
    const std::string_view text = value;
    if (text != "pass" && text != "fail" && text != "not_run")
      return ReportError(e, path + ".gates.", name);
    s.gates.*field = text == "pass" ? Gate::kPass : text == "fail" ? Gate::kFail : Gate::kNotRun;
  }
  for (auto [name, field] : kAllocationFields) {
    if (!ReadUInt(*gates, name, s.gates.*field)) return ReportError(e, path + ".gates.", name);
  }
  const auto* timing = item.Find("timing_us");
  if (timing == nullptr || !ReadUInt(*timing, "sample_count", s.timing.sample_count))
    return ReportError(e, path, ".timing_us.sample_count");
  for (auto [name, field] : kTimingFields) {
    if (timing->Find(name) == nullptr &&
        (field == &Timing::render_us || field == &Timing::present_wait_us ||
         field == &Timing::end_frame_wait_us || field == &Timing::scheduler_wait_us)) {
      continue;
    }
    if (!DecimalField(timing->Find(name), s.timing.*field))
      return ReportError(e, path + ".timing_us.", name);
  }
  const auto* peaks = item.Find("peaks");
  if (peaks == nullptr) return ReportError(e, path, ".peaks");
  for (auto [name, field] : kPeakFields) {
    if (peaks->Find(name) == nullptr &&
        (field == &Peaks::viewport_bytes || field == &Peaks::viewport_board_bytes ||
         field == &Peaks::strip_peak_board_bytes || field == &Peaks::host_verification_bytes)) {
      continue;
    }
    if (!ReadUInt(*peaks, name, s.peaks.*field)) return ReportError(e, path + ".peaks.", name);
  }
  constexpr auto kRatios = std::to_array<std::pair<const char*, double PageMetrics::*>>(
      {{"dirty_transfer_ratio_avg", &PageMetrics::dirty_transfer_ratio_avg},
       {"dirty_visible_ratio_avg", &PageMetrics::dirty_visible_ratio_avg},
       {"replayed_pixels_avg", &PageMetrics::replayed_pixels_avg},
       {"culled_cmds_avg", &PageMetrics::culled_cmds_avg}});
  for (auto [name, field] : kRatios) {
    if (!DecimalField(item.Find(name), s.*field)) return ReportError(e, path + '.', name);
  }
  return true;
}

inline bool ParseReport(const JsonValue& root, ShowcaseReport& r, std::string& e) {
  constexpr auto kStrings = std::to_array<std::pair<const char*, const char* ShowcaseReport::*>>(
      {{"asset_script_version", &ShowcaseReport::asset_script_version},
       {"platform", &ShowcaseReport::platform},
       {"abi", &ShowcaseReport::abi},
       {"build_type", &ShowcaseReport::build_type},
       {"timing_path", &ShowcaseReport::timing_path},
       {"scene_selection", &ShowcaseReport::scene_selection}});
  for (auto [name, field] : kStrings) {
    if ((r.*field = ReadString(root, name)) == nullptr || *(r.*field) == '\0')
      return ReportError(e, "$.", name);
  }
  if (!ReadUInt(root, "schema_version", r.schema_version))
    return ReportError(e, "$.", "schema_version");
  if (!ReadUInt(root, "width", r.width)) return ReportError(e, "$.", "width");
  if (!ReadUInt(root, "height", r.height)) return ReportError(e, "$.", "height");
  if (!ReadUInt(root, "visible_pixels", r.visible_pixels))
    return ReportError(e, "$.", "visible_pixels");
  if (!ReadUInt(root, "sizeof_draw_cmd", r.sizeof_draw_cmd) || r.sizeof_draw_cmd == 0)
    return ReportError(e, "$.", "sizeof_draw_cmd");
  if (!ReadBool(root.Find("all_gates_passed"), r.all_gates_passed))
    return ReportError(e, "$.", "all_gates_passed");
  const std::string_view mode = ReadString(root, "mode") ? ReadString(root, "mode") : "";
  if (mode != "correctness" && mode != "perf") return ReportError(e, "$.", "mode");
  r.mode = mode == "perf" ? ShowcaseMode::kPerf : ShowcaseMode::kCorrectness;
  const std::string_view mask =
      ReadString(root, "mask_shape") ? ReadString(root, "mask_shape") : "";
  if (mask != "round" && mask != "rect") return ReportError(e, "$.", "mask_shape");
  r.mask_shape = mask == "round" ? ShowcaseMaskShape::kRound : ShowcaseMaskShape::kRect;
  const auto* scenes = root.Find("scenes");
  if (scenes == nullptr || scenes->kind != JsonValue::Kind::kArray ||
      scenes->items.size() > kPageCount) {
    return ReportError(e, "$.", "scenes");
  }
  r.scene_count = scenes->items.size();
  uint32_t count = 0;
  const auto* summary = root.Find("summary");
  if (summary == nullptr || !ReadUInt(*summary, "scene_count", count) || count != r.scene_count) {
    return ReportError(e, "$.summary.", "scene_count");
  }
  for (std::size_t i = 0; i < r.scene_count; ++i) {
    if (!ParseScene(scenes->items[i], r.scenes[i], e, "$.scenes[" + std::to_string(i) + "]"))
      return false;
  }
  return true;
}

inline int SceneIndex(std::string_view id) {
  const auto it = std::find_if(kPageIds.begin(), kPageIds.end(),
                               [&](const char* value) { return id == value; });
  return it == kPageIds.end() ? -1 : static_cast<int>(it - kPageIds.begin());
}

inline bool Validate(const ShowcaseReport& r, std::string& error) {
  const std::string_view platform = r.platform;
  if (platform != "headless" && platform != "wasm" && platform != "esp32")
    return ReportError(error, "$.", "platform");
  if (r.schema_version != 2) return ReportError(error, "$.", "schema_version");
  if (!ValidSize(r.width, r.height)) return ReportError(error, "$.", "width/height");
  if (r.visible_pixels == 0 || r.visible_pixels > static_cast<uint32_t>(r.width * r.height))
    return ReportError(error, "$.", "visible_pixels");
  const bool host = platform == "headless";
  if (std::strcmp(r.scene_selection, "all") != 0 || r.scene_count != kPageCount)
    return ReportError(error, "$.", "scenes: scene count");
  unsigned seen = 0;
  for (std::size_t i = 0; i < r.scene_count; ++i) {
    const auto& s = r.scenes[i];
    const auto base = "$.scenes[" + std::to_string(i) + "]";
    const int index = SceneIndex(s.id);
    if (index < 0 || (seen & (1u << index)) != 0) {
      return ReportError(error, base, ".id");
    }
    seen |= 1u << index;
    if (s.animated_frames != kAnimatedFrames) return ReportError(error, base, ".animated_frames");
    if (!s.idle_frame_included || s.sequence_size != kSampleCount)
      return ReportError(error, base, ".samples: missing sample or idle");
    const bool recorded = s.pixel_hashes_status == HashStatus::kRecorded;
    if (recorded != host) return ReportError(error, base, ".pixel_hashes_status");
    for (std::size_t j = 0; j < kSampleCount; ++j) {
      const auto& sample = s.samples[j];
      const bool idle = j == kAnimatedFrames;
      const auto by_sample = base + ".samples[" + std::to_string(j) + "]";
      if (sample.sample_index != j) return ReportError(error, by_sample, ".sample_index");
      if (sample.logical_frame != (idle ? j - 1 : j))
        return ReportError(error, by_sample, ".logical_frame");
      if (idle != sample.is_idle) return ReportError(error, by_sample, ".is_idle");
      if (recorded != sample.has_hash) return ReportError(error, by_sample, ".hash");
      if (recorded && j > 0 && (sample.hash == s.samples[j - 1].hash) != idle)
        return ReportError(error, by_sample, ".expectation");
    }
    if (recorded != s.has_scene_hash || (recorded && HashSamples(s) != s.scene_pixel_hash_fnv64))
      return ReportError(error, base, ".scene_pixel_hash_fnv64");
    if (s.idle_check.status != RenderStatus::kIdle)
      return ReportError(error, base, ".idle_check.status");
    for (auto [name, field] : kIdleFields) {
      if (s.idle_check.*field != 0) return ReportError(error, base + ".idle_check.", name);
    }
    if (s.has_direct_idle != host || (host && !s.direct_idle_check.Passed()))
      return ReportError(error, base, ".direct_idle_check");
    for (auto [name, field] : kAllocationFields) {
      if (s.gates.*field != 0) return ReportError(error, base + ".gates.", name);
    }
    for (auto [name, field] : kGateFields) {
      const auto expected =
          host || field == &Gates::idle_frame_verified ? Gate::kPass : Gate::kNotRun;
      if (s.gates.*field != expected) return ReportError(error, base + ".gates.", name);
    }
  }
  return r.all_gates_passed || ReportError(error, "$.", "all_gates_passed");
}

struct CompareOptions {
  bool allow_pixel_diff = false;
  double memory_pct = 0;
  uint64_t memory_bytes = 0;
  double perf_pct = -1;
};

inline bool Compare(const ShowcaseReport& baseline, const ShowcaseReport& actual,
                    const CompareOptions& opts, std::string& error, FILE* table = nullptr) {
  const std::string_view platform = baseline.platform;
  const auto match = [&](std::string_view a, std::string_view b, const char* key) {
    return a == b || ReportError(error, "incomparable: $.", key);
  };
  if (!match(platform, actual.platform, "platform") || !match(baseline.abi, actual.abi, "abi") ||
      !match(baseline.asset_script_version, actual.asset_script_version, "asset_script_version") ||
      !match(baseline.scene_selection, actual.scene_selection, "scene_selection")) {
    return false;
  }
  if (baseline.schema_version != actual.schema_version)
    return ReportError(error, "incomparable: $.", "schema_version");
  if (baseline.width != actual.width) return ReportError(error, "incomparable: $.", "width");
  if (baseline.height != actual.height) return ReportError(error, "incomparable: $.", "height");
  if (baseline.mask_shape != actual.mask_shape)
    return ReportError(error, "incomparable: $.", "mask_shape");
  if (baseline.mode != actual.mode) return ReportError(error, "incomparable: $.", "mode");
  if (!Validate(baseline, error)) {
    error.insert(0, "baseline ");
    return false;
  }
  if (!Validate(actual, error)) {
    error.insert(0, "current ");
    return false;
  }
  const bool timing = std::strcmp(baseline.build_type, actual.build_type) == 0 &&
                      std::strcmp(baseline.timing_path, actual.timing_path) == 0;
  for (std::size_t i = 0; i < actual.scene_count; ++i) {
    const auto& now = actual.scenes[i];
    const auto it =
        std::find_if(baseline.scenes.begin(), baseline.scenes.begin() + baseline.scene_count,
                     [&](const PageMetrics& s) { return !std::strcmp(s.id, now.id); });
    const auto& old = *it;
    const auto base = std::string("$.scenes[") + now.id + ']';
    if (!opts.allow_pixel_diff && now.pixel_hashes_status == HashStatus::kRecorded) {
      for (std::size_t n = 0; n < kSampleCount; ++n) {
        if (old.samples[n].hash != now.samples[n].hash)
          return ReportError(error, base + ".samples[" + std::to_string(n) + "]", ".hash");
      }
    }
    for (auto [name, field] : kPeakFields) {
      const auto before = old.peaks.*field;
      const auto after = now.peaks.*field;
      const bool exceeded =
          before == 0 ? after > opts.memory_bytes
          : opts.memory_pct == 0
              ? after > before
              : after > before * (1 + static_cast<long double>(opts.memory_pct) / 100);
      if (exceeded) {
        return ReportError(error, base + ".peaks.", name);
      }
    }
    if (!timing) continue;
    const auto delta = [](double a, double b) { return a > 0 ? (b - a) * 100 / a : 0; };
    const double p50 = delta(old.timing.total_p50, now.timing.total_p50);
    const double p95 = delta(old.timing.total_p95, now.timing.total_p95);
    if (table != nullptr) std::fprintf(table, "%s  p50 %+.2f%%  p95 %+.2f%%\n", now.id, p50, p95);
    if (opts.perf_pct >= 0 && p50 > opts.perf_pct)
      return ReportError(error, base, ".timing_us.total_p50");
    if (opts.perf_pct >= 0 && p95 > opts.perf_pct)
      return ReportError(error, base, ".timing_us.total_p95");
  }
  return true;
}

}  // namespace mcui::showcase

#endif
