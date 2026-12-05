#include "drm_egl_display.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <utility>
#include <vector>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <dlfcn.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <gbm.h>
#include <poll.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

namespace mcui::examples {
namespace {

bool Fail(const char* operation) {
  std::perror(operation);
  return false;
}

bool EglFail(const char* operation) {
  std::fprintf(stderr, "%s failed (EGL 0x%x).\n", operation, eglGetError());
  return false;
}

template <typename T, void (*Free)(T*)>
using DrmPtr = std::unique_ptr<T, decltype(Free)>;

using Resources = DrmPtr<drmModeRes, drmModeFreeResources>;
using Connector = DrmPtr<drmModeConnector, drmModeFreeConnector>;
using Encoder = DrmPtr<drmModeEncoder, drmModeFreeEncoder>;
using Crtc = DrmPtr<drmModeCrtc, drmModeFreeCrtc>;

struct Scanout {
  gbm_bo* bo = nullptr;
  uint32_t fb = 0;
};

}

struct DrmEglDisplay::State {
  int fd = -1;
  uint32_t connector = 0;
  drmModeModeInfo mode{};
  Crtc saved_crtc{nullptr, drmModeFreeCrtc};
  std::vector<uint32_t> saved_connectors;
  gbm_device* gbm = nullptr;
  gbm_surface* window = nullptr;
  EGLDisplay display = EGL_NO_DISPLAY;
  EGLContext context = EGL_NO_CONTEXT;
  EGLSurface surface = EGL_NO_SURFACE;
  Scanout front;
  Scanout next;
  bool modeset = false;
  bool pending = false;

  ~State() {
    if (pending) {
      WaitForFlip();
    }
    if (modeset) {
      const bool active = saved_crtc->mode_valid != 0;
      if (drmModeSetCrtc(fd, saved_crtc->crtc_id, active ? saved_crtc->buffer_id : 0,
                         active ? saved_crtc->x : 0, active ? saved_crtc->y : 0,
                         active ? saved_connectors.data() : nullptr,
                         active ? static_cast<int>(saved_connectors.size()) : 0,
                         active ? &saved_crtc->mode : nullptr) != 0) {
        Fail("Restore DRM CRTC");
      }
    }
    Release(front);
    Release(next);
    if (display != EGL_NO_DISPLAY) {
      eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
      if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
      eglTerminate(display);
    }
    if (window != nullptr) gbm_surface_destroy(window);
    if (gbm != nullptr) gbm_device_destroy(gbm);
    if (fd >= 0) close(fd);
  }

  bool SelectDisplay(const char* path) {
    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    Resources resources(drmModeGetResources(fd), drmModeFreeResources);
    if (!resources) return false;

    std::vector<Connector> connectors;
    std::vector<uint32_t> active_crtcs;
    for (int i = 0; i < resources->count_connectors; ++i) {
      Connector item(drmModeGetConnector(fd, resources->connectors[i]), drmModeFreeConnector);
      if (item == nullptr) continue;
      Encoder encoder(drmModeGetEncoder(fd, item->encoder_id), drmModeFreeEncoder);
      active_crtcs.push_back(encoder ? encoder->crtc_id : 0);
      connectors.push_back(std::move(item));
    }
    for (std::size_t i = 0; i < connectors.size(); ++i) {
      const auto& item = *connectors[i];
      if (item.connection != DRM_MODE_CONNECTED || item.count_modes == 0) continue;
      uint32_t selected = active_crtcs[i];
      for (int j = 0; selected == 0 && j < item.count_encoders; ++j) {
        Encoder encoder(drmModeGetEncoder(fd, item.encoders[j]), drmModeFreeEncoder);
        if (!encoder) continue;
        for (int k = 0; k < std::min(resources->count_crtcs, 32); ++k) {
          const uint32_t candidate = resources->crtcs[k];
          if ((encoder->possible_crtcs & (1u << k)) != 0 &&
              std::find(active_crtcs.begin(), active_crtcs.end(), candidate) ==
                  active_crtcs.end()) {
            selected = candidate;
            break;
          }
        }
      }
      if (selected == 0) continue;
      Crtc crtc(drmModeGetCrtc(fd, selected), drmModeFreeCrtc);
      if (!crtc) continue;

      mode = item.modes[0];
      for (int j = 0; j < item.count_modes; ++j) {
        if ((item.modes[j].type & DRM_MODE_TYPE_PREFERRED) != 0) {
          mode = item.modes[j];
          break;
        }
      }
      if (mode.hdisplay == 0 || mode.vdisplay == 0 || mode.hdisplay > INT16_MAX ||
          mode.vdisplay > INT16_MAX) {
        continue;
      }
      for (std::size_t j = 0; j < connectors.size(); ++j) {
        if (active_crtcs[j] == selected) {
          saved_connectors.push_back(connectors[j]->connector_id);
        }
      }
      saved_crtc = std::move(crtc);
      connector = item.connector_id;
      return true;
    }
    return false;
  }

  bool InitEgl() {
    gbm = gbm_create_device(fd);
    if (gbm == nullptr) return Fail("Create GBM device");

    const auto platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (platform_display != nullptr) {
      display = platform_display(EGL_PLATFORM_GBM_KHR, gbm, nullptr);
    }
    if (display == EGL_NO_DISPLAY) {
      display = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(gbm));
    }
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) {
      return EglFail("Initialize GBM EGL display");
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API)) return EglFail("Bind OpenGL ES API");

    constexpr EGLint kAttributes[] = {EGL_SURFACE_TYPE,
                                      EGL_WINDOW_BIT,
                                      EGL_RENDERABLE_TYPE,
                                      EGL_OPENGL_ES3_BIT_KHR,
                                      EGL_RED_SIZE,
                                      8,
                                      EGL_GREEN_SIZE,
                                      8,
                                      EGL_BLUE_SIZE,
                                      8,
                                      EGL_NONE};
    EGLint count = 0;
    if (!eglChooseConfig(display, kAttributes, nullptr, 0, &count) || count == 0) {
      return EglFail("Find EGL GLES 3 window configuration");
    }
    std::vector<EGLConfig> configs(count);
    if (!eglChooseConfig(display, kAttributes, configs.data(), count, &count)) {
      return EglFail("List EGL window configurations");
    }

    EGLConfig config = nullptr;
    uint32_t format = 0;
    for (uint32_t wanted : {GBM_FORMAT_XRGB8888, GBM_FORMAT_ARGB8888}) {
      for (int i = 0; i < count; ++i) {
        EGLint visual = 0;
        if (eglGetConfigAttrib(display, configs[i], EGL_NATIVE_VISUAL_ID, &visual) &&
            static_cast<uint32_t>(visual) == wanted &&
            gbm_device_is_format_supported(gbm, wanted,
                                           GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT)) {
          config = configs[i];
          format = wanted;
          break;
        }
      }
      if (config != nullptr) break;
    }
    if (config == nullptr) {
      std::fputs("No EGL GLES 3 configuration supports XRGB8888 or ARGB8888 scanout.\n", stderr);
      return false;
    }

    window = gbm_surface_create(gbm, mode.hdisplay, mode.vdisplay, format,
                                GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT);
    if (window == nullptr) return Fail("Create GBM scanout surface");
    surface = eglCreateWindowSurface(display, config, reinterpret_cast<EGLNativeWindowType>(window),
                                     nullptr);
    constexpr EGLint kContextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, kContextAttributes);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(display, surface, surface, context)) {
      return EglFail("Create and bind GLES 3 context");
    }
    eglSwapInterval(display, 0);
    return true;
  }

  void Release(Scanout& scanout) {
    if (scanout.fb != 0) drmModeRmFB(fd, scanout.fb);
    if (scanout.bo != nullptr) gbm_surface_release_buffer(window, scanout.bo);
    scanout = {};
  }

  bool LockFront(Scanout& scanout) {
    scanout.bo = gbm_surface_lock_front_buffer(window);
    if (scanout.bo == nullptr) return Fail("Lock GBM front buffer");
    std::array<uint32_t, 4> handles{};
    std::array<uint32_t, 4> strides{};
    std::array<uint32_t, 4> offsets{};
    std::array<uint64_t, 4> modifiers{};
    const int planes = gbm_bo_get_plane_count(scanout.bo);
    if (planes <= 0 || planes > 4) {
      std::fputs("GBM returned an unsupported plane count.\n", stderr);
      return false;
    }
    const uint64_t modifier = gbm_bo_get_modifier(scanout.bo);
    for (int i = 0; i < planes; ++i) {
      handles[i] = gbm_bo_get_handle_for_plane(scanout.bo, i).u32;
      strides[i] = gbm_bo_get_stride_for_plane(scanout.bo, i);
      offsets[i] = gbm_bo_get_offset(scanout.bo, i);
      modifiers[i] = modifier;
    }
    if (modifier != DRM_FORMAT_MOD_INVALID && modifier != DRM_FORMAT_MOD_LINEAR) {
      if (drmModeAddFB2WithModifiers(fd, mode.hdisplay, mode.vdisplay,
                                     gbm_bo_get_format(scanout.bo), handles.data(), strides.data(),
                                     offsets.data(), modifiers.data(), &scanout.fb,
                                     DRM_MODE_FB_MODIFIERS) != 0) {
        return Fail("Register GBM framebuffer with modifiers");
      }
    } else if (drmModeAddFB2(fd, mode.hdisplay, mode.vdisplay, gbm_bo_get_format(scanout.bo),
                             handles.data(), strides.data(), offsets.data(), &scanout.fb, 0) != 0) {
      return Fail("Register GBM framebuffer");
    }
    return true;
  }

  bool WaitForFlip() {
    drmEventContext events{};
    events.version = 2;
    events.page_flip_handler = [](int, unsigned, unsigned, unsigned, void* data) {
      static_cast<State*>(data)->pending = false;
    };

    while (pending) {
      pollfd watched{.fd = fd, .events = POLLIN, .revents = 0};
      const int result = poll(&watched, 1, 2000);
      if (result < 0 && errno == EINTR) continue;
      if (result <= 0 || (watched.revents & POLLIN) == 0) {
        std::fputs("Timed out or lost DRM device waiting for a page flip.\n", stderr);
        return false;
      }
      if (drmHandleEvent(fd, &events) != 0) return Fail("Handle DRM page flip");
    }
    return true;
  }

  bool Present() {
    if (!eglSwapBuffers(display, surface)) return EglFail("Swap EGL buffers");
    if (!LockFront(next)) return false;
    if (!modeset) {
      if (drmModeSetCrtc(fd, saved_crtc->crtc_id, next.fb, 0, 0, &connector, 1, &mode) != 0) {
        return Fail("Set DRM display mode (check DRM master permissions)");
      }
      modeset = true;
    } else {
      if (drmModePageFlip(fd, saved_crtc->crtc_id, next.fb, DRM_MODE_PAGE_FLIP_EVENT, this) != 0) {
        return Fail("Queue DRM page flip");
      }
      pending = true;
      if (!WaitForFlip()) return false;
    }
    Release(front);
    std::swap(front, next);
    return true;
  }
};

DrmEglDisplay::DrmEglDisplay() = default;
DrmEglDisplay::~DrmEglDisplay() = default;

bool DrmEglDisplay::Init(const char* path) {
  state_.reset();
  if (path != nullptr) {
    auto candidate = std::make_unique<State>();
    if (!candidate->SelectDisplay(path)) {
      std::fprintf(stderr, "No usable DRM connector and CRTC on %s.\n", path);
      return false;
    }
    state_ = std::move(candidate);
  } else {
    for (int i = 0; i < 64; ++i) {
      char node[32];
      std::snprintf(node, sizeof(node), "/dev/dri/card%d", i);
      auto candidate = std::make_unique<State>();
      if (candidate->SelectDisplay(node)) {
        state_ = std::move(candidate);
        break;
      }
    }
    if (!state_) {
      std::fputs("No usable DRM card found. Check connected displays and /dev/dri permissions.\n",
                 stderr);
      return false;
    }
  }
  if (state_->InitEgl()) return true;
  state_.reset();
  return false;
}

bool DrmEglDisplay::Present() { return state_ && state_->Present(); }
int16_t DrmEglDisplay::width() const { return state_ ? state_->mode.hdisplay : 0; }
int16_t DrmEglDisplay::height() const { return state_ ? state_->mode.vdisplay : 0; }

void* DrmEglDisplay::LoadProc(const char* name, void*) {
  if (const auto proc = eglGetProcAddress(name)) {
    return reinterpret_cast<void*>(proc);
  }
  return dlsym(RTLD_DEFAULT, name);
}

}
