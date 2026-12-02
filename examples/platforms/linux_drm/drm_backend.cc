#include "drm_backend.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>

#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <drm_fourcc.h>
#include <xf86drm.h>

namespace mcui::examples {
namespace {

using Crtc = std::unique_ptr<drmModeCrtc, decltype(&drmModeFreeCrtc)>;

uint32_t AttachedCrtc(int fd, uint32_t encoder_id) {
  const std::unique_ptr<drmModeEncoder, decltype(&drmModeFreeEncoder)> encoder(
      encoder_id == 0 ? nullptr : drmModeGetEncoder(fd, encoder_id), drmModeFreeEncoder);
  return encoder ? encoder->crtc_id : 0;
}

Crtc FindCrtc(int fd, const drmModeRes& resources, const drmModeConnector& connector) {
  const uint32_t active_crtc = AttachedCrtc(fd, connector.encoder_id);
  if (active_crtc != 0) {
    for (int i = 0; i < resources.count_connectors; ++i) {
      if (resources.connectors[i] == connector.connector_id) {
        continue;
      }
      const std::unique_ptr<drmModeConnector, decltype(&drmModeFreeConnector)> other(
          drmModeGetConnectorCurrent(fd, resources.connectors[i]), drmModeFreeConnector);
      if (!other || AttachedCrtc(fd, other->encoder_id) == active_crtc) {
        return {nullptr, drmModeFreeCrtc};
      }
    }
    return {drmModeGetCrtc(fd, active_crtc), drmModeFreeCrtc};
  }

  for (int i = 0; i < connector.count_encoders; ++i) {
    const std::unique_ptr<drmModeEncoder, decltype(&drmModeFreeEncoder)> encoder(
        drmModeGetEncoder(fd, connector.encoders[i]), drmModeFreeEncoder);
    if (!encoder) {
      continue;
    }
    for (int j = 0; j < resources.count_crtcs && j < 32; ++j) {
      if ((encoder->possible_crtcs & (1u << j)) != 0) {
        Crtc crtc(drmModeGetCrtc(fd, resources.crtcs[j]), drmModeFreeCrtc);
        if (crtc && !crtc->mode_valid) {
          return crtc;
        }
      }
    }
  }
  return {nullptr, drmModeFreeCrtc};
}

drmModeModeInfo PreferredMode(const drmModeConnector& connector) {
  for (int i = 0; i < connector.count_modes; ++i) {
    if ((connector.modes[i].type & DRM_MODE_TYPE_PREFERRED) != 0) {
      return connector.modes[i];
    }
  }
  return connector.modes[0];
}

}

DrmBackend::~DrmBackend() {
  Restore();
  for (auto& buffer : buffers_) {
    DestroyBuffer(buffer);
  }
  if (fd_ >= 0) {
    close(fd_);
  }
}

bool DrmBackend::Open(const char* device, uint32_t connector_id) {
  if (device != nullptr) {
    if (TryDevice(device, connector_id)) {
      return true;
    }
    std::fprintf(stderr, "Cannot use DRM display on %s. Check the card, connector and DRM master."
                         "\n", device);
    return false;
  }

  glob_t cards{};
  const int result = glob("/dev/dri/card[0-9]*", 0, nullptr, &cards);
  bool opened = false;
  for (std::size_t i = 0; result == 0 && i < cards.gl_pathc; ++i) {
    if (TryDevice(cards.gl_pathv[i], connector_id)) {
      opened = true;
      break;
    }
  }
  globfree(&cards);
  if (!opened) {
    std::fputs(
        "No usable DRM display. Run from a console with access to a DRM card "
        "and a connected display.\n",
        stderr);
  }
  return opened;
}

bool DrmBackend::TryDevice(const char* device, uint32_t connector_id) {
  const int fd = open(device, O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    return false;
  }
  uint64_t dumb_buffers = 0;
  if (drmIsMaster(fd) &&
      drmGetCap(fd, DRM_CAP_DUMB_BUFFER, &dumb_buffers) == 0 && dumb_buffers != 0) {
    const std::unique_ptr<drmModeRes, decltype(&drmModeFreeResources)> resources(
        drmModeGetResources(fd), drmModeFreeResources);
    for (int i = 0; resources && i < resources->count_connectors; ++i) {
      const uint32_t id = resources->connectors[i];
      if (connector_id != 0 && id != connector_id) {
        continue;
      }
      const std::unique_ptr<drmModeConnector, decltype(&drmModeFreeConnector)> connector(
          drmModeGetConnector(fd, id), drmModeFreeConnector);
      if (!connector || connector->connection != DRM_MODE_CONNECTED ||
          connector->count_modes == 0) {
        continue;
      }
      const auto mode = PreferredMode(*connector);
      constexpr int kMaxSize = std::numeric_limits<int16_t>::max();
      if (mode.hdisplay == 0 || mode.vdisplay == 0 ||
          mode.hdisplay > kMaxSize || mode.vdisplay > kMaxSize) {
        continue;
      }
      const auto crtc = FindCrtc(fd, *resources, *connector);
      if (crtc) {
        fd_ = fd;
        connector_id_ = id;
        saved_crtc_ = *crtc;
        mode_ = mode;
        caps_.width = static_cast<int16_t>(mode.hdisplay);
        caps_.height = static_cast<int16_t>(mode.vdisplay);
        std::printf("DRM %s connector %u, %dx%d\n", device, id, caps_.width, caps_.height);
        return true;
      }
    }
  }
  close(fd);
  return false;
}

bool DrmBackend::CreateBuffer(Buffer& buffer) {
  drm_mode_create_dumb request{};
  request.width = mode_.hdisplay;
  request.height = mode_.vdisplay;
  request.bpp = 32;
  if (drmIoctl(fd_, DRM_IOCTL_MODE_CREATE_DUMB, &request) != 0) {
    std::perror("DRM create dumb buffer");
    return false;
  }
  buffer.handle = request.handle;
  if (request.pitch < request.width * 4 ||
      request.size < uint64_t{request.pitch} * request.height ||
      request.size > std::numeric_limits<std::size_t>::max()) {
    std::fputs("DRM returned an invalid buffer layout.\n", stderr);
    return false;
  }
  buffer.size = static_cast<std::size_t>(request.size);
  buffer.pitch = request.pitch;

  const uint32_t handles[4] = {buffer.handle};
  const uint32_t pitches[4] = {buffer.pitch};
  const uint32_t offsets[4] = {};
  if (drmModeAddFB2(fd_, request.width, request.height, DRM_FORMAT_XRGB8888,
                    handles, pitches, offsets, &buffer.id, 0) != 0) {
    std::perror("DRM add XRGB8888 framebuffer");
    return false;
  }

  drm_mode_map_dumb mapping{};
  mapping.handle = buffer.handle;
  if (drmIoctl(fd_, DRM_IOCTL_MODE_MAP_DUMB, &mapping) != 0) {
    std::perror("DRM map dumb buffer");
    return false;
  }
  void* pixels = mmap(nullptr, buffer.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_,
                      mapping.offset);
  if (pixels == MAP_FAILED) {
    std::perror("DRM mmap");
    return false;
  }
  buffer.pixels = static_cast<uint8_t*>(pixels);
  std::memset(buffer.pixels, 0, buffer.size);
  return true;
}

void DrmBackend::DestroyBuffer(Buffer& buffer) {
  if (buffer.pixels != nullptr) {
    munmap(buffer.pixels, buffer.size);
  }
  if (buffer.id != 0) {
    drmModeRmFB(fd_, buffer.id);
  }
  if (buffer.handle != 0) {
    drm_mode_destroy_dumb request{};
    request.handle = buffer.handle;
    drmIoctl(fd_, DRM_IOCTL_MODE_DESTROY_DUMB, &request);
  }
}

bool DrmBackend::Start(const render::Surface& shadow) {
  shadow_ = shadow;
  if (!CreateBuffer(buffers_[0]) || !CreateBuffer(buffers_[1])) {
    return false;
  }
  if (drmModeSetCrtc(fd_, saved_crtc_.crtc_id, buffers_[front_].id, 0, 0,
                     &connector_id_, 1, &mode_) != 0) {
    std::perror("DRM set mode");
    return false;
  }
  modeset_ = true;
  return true;
}

bool DrmBackend::Restore() {
  if (!modeset_) {
    return true;
  }
  const bool flipped = WaitForFlip();
  modeset_ = false;
  const bool active = saved_crtc_.mode_valid != 0;
  if (drmModeSetCrtc(fd_, saved_crtc_.crtc_id, active ? saved_crtc_.buffer_id : 0,
                     saved_crtc_.x, saved_crtc_.y, active ? &connector_id_ : nullptr,
                     active ? 1 : 0, active ? &saved_crtc_.mode : nullptr) != 0) {
    std::perror("DRM restore display");
    return false;
  }
  return flipped;
}

void DrmBackend::Present(const render::Rect& area, const render::Surface&) {
  damage_.Mark(area);
}

void DrmBackend::EndFrame() {
  if (!ok_) {
    return;
  }
  const auto start = std::chrono::steady_clock::now();
  const auto back = 1 - front_;
  damage_.Sync(back, shadow_, buffers_[back].pixels, buffers_[back].pitch);
  if (drmModePageFlip(fd_, saved_crtc_.crtc_id, buffers_[back].id,
                      DRM_MODE_PAGE_FLIP_EVENT, this) != 0) {
    std::perror("DRM page flip");
    ok_ = false;
    return;
  }
  flip_pending_ = true;
  ok_ = WaitForFlip();
  present_time_ = std::chrono::steady_clock::now() - start;
}

bool DrmBackend::WaitForFlip() {
  if (!flip_pending_) {
    return true;
  }
  pollfd event{fd_, POLLIN, 0};
  int ready;
  do {
    ready = poll(&event, 1, 1000);
  } while (ready < 0 && errno == EINTR);
  if (ready <= 0 || (event.revents & POLLIN) == 0) {
    std::fputs("Could not wait for the DRM page flip.\n", stderr);
    return false;
  }

  drmEventContext context{};
  context.version = 2;
  context.page_flip_handler = FlipComplete;
  if (drmHandleEvent(fd_, &context) != 0 || flip_pending_) {
    std::fputs("Did not receive the DRM page flip completion event.\n", stderr);
    return false;
  }
  return true;
}

void DrmBackend::FlipComplete(int, unsigned, unsigned, unsigned, void* data) {
  auto& backend = *static_cast<DrmBackend*>(data);
  backend.front_ = 1 - backend.front_;
  backend.flip_pending_ = false;
}

}
