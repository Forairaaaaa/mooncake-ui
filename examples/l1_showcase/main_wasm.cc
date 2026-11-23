#include <emscripten/emscripten.h>

#include <cstdlib>
#include <new>

#include "mooncake_ui/render/std_allocator.h"
#include "showcase_compare.h"
#include "showcase_runner.h"
#include "wasm_showcase_backend.h"

namespace {

using namespace mcui::showcase;

uint64_t Now() { return static_cast<uint64_t>(emscripten_get_now() * 1000); }

class Workbench {
 public:
  ~Workbench() { std::free(report_text_); }

  bool Resize(int w, int h, ShowcaseMaskShape shape, bool inject) {
    if (!ValidSize(w, h)) return false;
    const auto previous = runner_ ? runner_->viewport() : ShowcaseViewport{};
    const bool had_viewport = runner_.has_value();
    if (!Release()) return false;
    if (Init(w, h, shape, inject)) {
      report_ = {};
      std::free(report_text_);
      report_text_ = nullptr;
      return true;
    }
    if (!Release()) return false;
    if (had_viewport) {
      const bool restored = Init(previous.width, previous.height, previous.mask_shape, false);
      if (!restored) Release();
    }
    return false;
  }

  bool Select(int scene) {
    if (!runner_ || scene < 0 || scene >= static_cast<int>(kPageCount)) return false;
    if (!runner_->StartPreview(runner_->GetScene(scene), *backend_) || Step() != 1) return false;
    selection_ = scene;
    return true;
  }

  int Step() {
    if (!runner_ || !backend_ || !backend_->valid()) return -1;
    const auto status = runner_->StepPreview();
    return status == RenderStatus::kOk ? 1 : status == RenderStatus::kIdle ? 0 : -1;
  }

  bool RunShowcase(bool perf) {
    if (!runner_) return false;
    runner_->StopPreview();
    const auto& v = runner_->viewport();
    report_ = {};
    report_.platform = "wasm";
    report_.abi = "wasm32";
    report_.build_type = MCUI_SHOWCASE_BUILD_TYPE;
    report_.clock_source = "emscripten_get_now";
    report_.transfer_mode = "canvas_rgba";
    report_.width = v.width;
    report_.height = v.height;
    report_.mask_shape = v.mask_shape;
    report_.visible_pixels = v.visible_pixels;
    report_.mode = perf ? ShowcaseMode::kPerf : ShowcaseMode::kCorrectness;
    bool passed = true;
    for (std::size_t i = 0; i < kPageCount; ++i) {
      passed &= runner_->Run(runner_->GetScene(i), report_.scenes[i], report_.mode, &*backend_);
      ++report_.scene_count;
    }
    report_.all_gates_passed =
        passed && backend_->valid() && allocator_.Stats(Account::kScene).blocks == 0;
    std::free(report_text_);
    report_text_ = nullptr;
    std::size_t size = 0;
    FILE* file = open_memstream(&report_text_, &size);
    const bool written = file != nullptr && WriteReport(file, report_);
    const bool closed = file != nullptr && std::fclose(file) == 0;
    const bool restored = Select(selection_);
    return written && closed && restored && report_.all_gates_passed;
  }

  const ShowcaseViewport* view() const { return runner_ ? &runner_->viewport() : nullptr; }
  const WasmShowcaseBackend* display() const { return backend_ ? &*backend_ : nullptr; }
  const char* report_text() const { return report_text_; }
  std::size_t live_bytes() const { return allocator_.Stats(Account::kViewport).bytes; }

 private:
  bool Init(int w, int h, ShowcaseMaskShape mask, bool inject) {
    runner_.emplace(allocator_, Now);
    if (!runner_->Init(w, h, mask, MemoryDomain::kDefault, false)) return false;
    backend_.emplace();
    return backend_->Init(allocator_, runner_->viewport(), inject) && Select(selection_);
  }

  bool Release() {
    runner_.reset();
    backend_.reset();
    return allocator_.Empty();
  }

  StdHeapAllocator heap_;
  ShowcaseAllocator allocator_{heap_};
  ShowcaseReport report_;
  std::optional<WasmShowcaseBackend> backend_;
  std::optional<ShowcaseRunner> runner_;
  char* report_text_ = nullptr;
  int selection_ = 0;
};

}  // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE Workbench* showcase_create() { return new (std::nothrow) Workbench; }
EMSCRIPTEN_KEEPALIVE void showcase_destroy(Workbench* app) { delete app; }
EMSCRIPTEN_KEEPALIVE int showcase_resize(Workbench* app, int w, int h, int round, int inject) {
  return app->Resize(w, h, round ? ShowcaseMaskShape::kRound : ShowcaseMaskShape::kRect,
                     inject != 0);
}
EMSCRIPTEN_KEEPALIVE int showcase_select(Workbench* app, int scene) { return app->Select(scene); }
EMSCRIPTEN_KEEPALIVE int showcase_step(Workbench* app) { return app->Step(); }
EMSCRIPTEN_KEEPALIVE int showcase_run(Workbench* app, int perf) {
  return app->RunShowcase(perf != 0);
}
EMSCRIPTEN_KEEPALIVE const char* showcase_report(Workbench* app) { return app->report_text(); }
EMSCRIPTEN_KEEPALIVE int showcase_width(Workbench* app) {
  return app->view() ? app->view()->width : 0;
}
EMSCRIPTEN_KEEPALIVE int showcase_height(Workbench* app) {
  return app->view() ? app->view()->height : 0;
}
EMSCRIPTEN_KEEPALIVE int showcase_round(Workbench* app) {
  return app->view() && app->view()->round();
}
EMSCRIPTEN_KEEPALIVE uint32_t showcase_visible(Workbench* app) {
  return app->view() ? app->view()->visible_pixels : 0;
}
EMSCRIPTEN_KEEPALIVE const uint8_t* showcase_rgba(Workbench* app) {
  return app->display() ? app->display()->rgba() : nullptr;
}
EMSCRIPTEN_KEEPALIVE std::size_t showcase_rgba_bytes(Workbench* app) {
  return app->display() ? app->display()->rgba_bytes() : 0;
}
EMSCRIPTEN_KEEPALIVE const Rect* showcase_dirty(Workbench* app) {
  static_assert(sizeof(Rect) == 8);
  return app->display() ? app->display()->dirty() : nullptr;
}
EMSCRIPTEN_KEEPALIVE std::size_t showcase_dirty_count(Workbench* app) {
  return app->display() ? app->display()->dirty_count() : 0;
}
EMSCRIPTEN_KEEPALIVE std::size_t showcase_live_bytes(Workbench* app) { return app->live_bytes(); }
}
