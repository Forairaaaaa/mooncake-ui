#include "drm_display.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm.h>
#include <drm_fourcc.h>

namespace mcui::examples {
namespace {

constexpr uint32_t kConnectorConnected = 1;
constexpr uint64_t kPrimaryPlaneType = 1;
constexpr uint64_t kFlipCookie = 1;
constexpr uint32_t kFmtRgb565 = 1u << 0;
constexpr uint32_t kFmtXrgb8888 = 1u << 1;
constexpr unsigned kQueryAttempts = 3;

int Ioctl(int fd, unsigned long request, void* arg = nullptr) {
  int rc;
  do {
    rc = ioctl(fd, request, arg);
  } while (rc < 0 && errno == EINTR);
  return rc;
}

uint64_t UapiPtr(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }

bool IsUnsupported(int err) {
  return err == EINVAL || err == ENOTTY || err == EOPNOTSUPP || err == ENOSYS;
}

bool ReportError(const char* op) {
  std::fprintf(stderr, "DRM %s failed (%s).\n", op, std::strerror(errno));
  return false;
}

bool UsableMode(const drm_mode_modeinfo& m) {
  constexpr auto kMax = std::numeric_limits<int16_t>::max();
  return m.hdisplay > 0 && m.vdisplay > 0 && m.hdisplay <= kMax && m.vdisplay <= kMax;
}

struct OutputChoice {
  uint32_t connector_id = 0;
  uint32_t crtc_id = 0;
  uint32_t crtc_bit = 0;
  drm_mode_modeinfo mode{};
};

bool ReadResources(int fd, std::vector<uint32_t>& crtcs, std::vector<uint32_t>& connectors) {
  drm_mode_card_res counts{};
  if (Ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &counts) < 0) {
    return false;
  }
  for (unsigned attempt = 0; attempt < kQueryAttempts; ++attempt) {
    crtcs.resize(counts.count_crtcs);
    connectors.resize(counts.count_connectors);
    drm_mode_card_res query{};
    query.count_crtcs = static_cast<uint32_t>(crtcs.size());
    query.count_connectors = static_cast<uint32_t>(connectors.size());
    query.crtc_id_ptr = UapiPtr(crtcs.data());
    query.connector_id_ptr = UapiPtr(connectors.data());
    if (Ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &query) < 0) {
      return false;
    }
    if (query.count_crtcs <= crtcs.size() && query.count_connectors <= connectors.size()) {
      crtcs.resize(query.count_crtcs);
      connectors.resize(query.count_connectors);
      return true;
    }
    counts = query;
  }
  errno = EAGAIN;
  return false;
}

bool ReadConnector(int fd, uint32_t id, drm_mode_get_connector& conn,
                   std::vector<drm_mode_modeinfo>& modes, std::vector<uint32_t>& encoders) {
  conn.connector_id = id;
  if (Ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) {
    return false;
  }
  for (unsigned attempt = 0; attempt < kQueryAttempts; ++attempt) {
    if (conn.connection != kConnectorConnected || conn.count_modes == 0) {
      return false;
    }
    modes.resize(conn.count_modes);
    encoders.resize(conn.count_encoders);
    conn = {};
    conn.connector_id = id;
    conn.count_modes = static_cast<uint32_t>(modes.size());
    conn.count_encoders = static_cast<uint32_t>(encoders.size());
    conn.modes_ptr = UapiPtr(modes.data());
    conn.encoders_ptr = UapiPtr(encoders.data());
    if (Ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) {
      return false;
    }
    if (conn.count_modes <= modes.size() && conn.count_encoders <= encoders.size()) {
      modes.resize(conn.count_modes);
      encoders.resize(conn.count_encoders);
      return conn.connection == kConnectorConnected && !modes.empty();
    }
  }
  return false;
}

bool PickOutput(int fd, OutputChoice& out) {
  std::vector<uint32_t> crtcs;
  std::vector<uint32_t> connectors;
  if (!ReadResources(fd, crtcs, connectors)) {
    return false;
  }

  for (uint32_t conn_id : connectors) {
    drm_mode_get_connector conn{};
    std::vector<drm_mode_modeinfo> modes;
    std::vector<uint32_t> encoders;
    if (!ReadConnector(fd, conn_id, conn, modes, encoders)) {
      continue;
    }

    drm_mode_modeinfo chosen{};
    for (const auto& mode : modes) {
      if (!UsableMode(mode)) {
        continue;
      }
      if (!UsableMode(chosen) || (mode.type & DRM_MODE_TYPE_PREFERRED) != 0) {
        chosen = mode;
        if ((mode.type & DRM_MODE_TYPE_PREFERRED) != 0) {
          break;
        }
      }
    }
    if (!UsableMode(chosen)) {
      continue;
    }

    uint32_t crtc_id = 0;
    if (conn.encoder_id != 0) {
      drm_mode_get_encoder enc{};
      enc.encoder_id = conn.encoder_id;
      if (Ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0) {
        crtc_id = enc.crtc_id;
      }
    }
    uint32_t possible_crtcs = 0;
    if (crtc_id == 0) {
      for (uint32_t enc_id : encoders) {
        drm_mode_get_encoder enc{};
        enc.encoder_id = enc_id;
        if (Ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0) {
          possible_crtcs |= enc.possible_crtcs;
        }
      }
    }

    for (std::size_t i = 0; i < crtcs.size() && i < 32; ++i) {
      const uint32_t bit = 1u << i;
      if ((crtc_id != 0 && crtcs[i] == crtc_id) || (crtc_id == 0 && (possible_crtcs & bit) != 0)) {
        out = {conn_id, crtcs[i], bit, chosen};
        return true;
      }
    }
  }
  errno = ENODEV;
  return false;
}

struct PlaneCaps {
  uint32_t formats = kFmtRgb565 | kFmtXrgb8888;
  uint32_t damage_plane = 0;
  std::array<uint32_t, 2> damage_props{};
};

PlaneCaps QueryPrimaryPlane(int fd, uint32_t crtc_bit, uint32_t crtc_id) {
  drm_set_client_cap cap{.capability = DRM_CLIENT_CAP_ATOMIC, .value = 1};
  const bool atomic = Ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) == 0;
  if (!atomic) {
    cap.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES;
    if (Ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) < 0) {
      return {};
    }
  }

  drm_mode_get_plane_res res{};
  if (Ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res) < 0) {
    return {};
  }
  std::vector<uint32_t> plane_ids(res.count_planes);
  res.plane_id_ptr = UapiPtr(plane_ids.data());
  if (Ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res) < 0 ||
      res.count_planes > plane_ids.size()) {
    return {};
  }
  plane_ids.resize(res.count_planes);

  PlaneCaps result{.formats = 0};
  bool found = false;
  for (uint32_t plane_id : plane_ids) {
    drm_mode_get_plane plane{};
    plane.plane_id = plane_id;
    if (Ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &plane) < 0 || (plane.possible_crtcs & crtc_bit) == 0) {
      continue;
    }

    drm_mode_obj_get_properties props{};
    props.obj_id = plane_id;
    props.obj_type = DRM_MODE_OBJECT_PLANE;
    if (Ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &props) < 0) {
      continue;
    }
    std::vector<uint32_t> prop_ids(props.count_props);
    std::vector<uint64_t> prop_vals(props.count_props);
    props.props_ptr = UapiPtr(prop_ids.data());
    props.prop_values_ptr = UapiPtr(prop_vals.data());
    if (Ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &props) < 0 ||
        props.count_props > prop_ids.size()) {
      continue;
    }

    bool is_primary = false;
    uint32_t fb_prop = 0;
    uint32_t damage_prop = 0;
    for (uint32_t i = 0; i < props.count_props; ++i) {
      drm_mode_get_property p{};
      p.prop_id = prop_ids[i];
      if (Ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) < 0) {
        continue;
      }
      if (std::strcmp(p.name, "type") == 0) {
        is_primary = prop_vals[i] == kPrimaryPlaneType;
      } else if (std::strcmp(p.name, "FB_ID") == 0) {
        fb_prop = p.prop_id;
      } else if (std::strcmp(p.name, "FB_DAMAGE_CLIPS") == 0) {
        damage_prop = p.prop_id;
      }
    }
    if (!is_primary) {
      continue;
    }

    std::vector<uint32_t> fmts(plane.count_format_types);
    plane.format_type_ptr = UapiPtr(fmts.data());
    if (Ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &plane) < 0 ||
        plane.count_format_types > fmts.size()) {
      continue;
    }
    fmts.resize(plane.count_format_types);
    found = true;
    for (uint32_t f : fmts) {
      if (f == DRM_FORMAT_RGB565) {
        result.formats |= kFmtRgb565;
      } else if (f == DRM_FORMAT_XRGB8888) {
        result.formats |= kFmtXrgb8888;
      }
    }
    if (atomic && fb_prop != 0 && damage_prop != 0 &&
        (plane.crtc_id == crtc_id || (plane.crtc_id == 0 && result.damage_plane == 0))) {
      result.damage_plane = plane_id;
      result.damage_props = {fb_prop, damage_prop};
    }
  }
  return found ? result : PlaneCaps{};
}

uint32_t Rgb565ToXrgb8888(uint16_t px) {
  const uint32_t r = px >> 11;
  const uint32_t g = (px >> 5) & 63u;
  const uint32_t b = px & 31u;
  return 0xff000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

}

DrmDisplay::~DrmDisplay() { Close(); }

bool DrmDisplay::Open(const char* device, int rotation, render::IAllocator& allocator) {
  if (!Close()) {
    return false;
  }
  if (device != nullptr) {
    if (!TryOpen(device, rotation, allocator, true)) {
      Close();
      return false;
    }
    return true;
  }

  glob_t cards{};
  bool found = false;
  if (glob("/dev/dri/card[0-9]*", 0, nullptr, &cards) == 0) {
    for (std::size_t i = 0; i < cards.gl_pathc; ++i) {
      if (TryOpen(cards.gl_pathv[i], rotation, allocator, false)) {
        found = true;
        break;
      }
      Close();
    }
  }
  globfree(&cards);
  if (!found) {
    std::fputs("No usable DRM card in /dev/dri. Check display connection and DRM master "
               "permissions, or pass --device.\n", stderr);
  }
  return found;
}

bool DrmDisplay::TryOpen(const char* device, int rotation, render::IAllocator& allocator,
                         bool verbose) {
  auto fail = [&](const char* msg) {
    if (verbose) {
      std::fprintf(stderr, "DRM %s: %s (%s).\n", device, msg, std::strerror(errno));
    }
    return false;
  };

  fd_ = open(device, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    return fail("could not open card");
  }
  if (Ioctl(fd_, DRM_IOCTL_SET_MASTER) < 0) {
    return fail("could not acquire DRM master");
  }
  drm_get_cap dumb{.capability = DRM_CAP_DUMB_BUFFER, .value = 0};
  if (Ioctl(fd_, DRM_IOCTL_GET_CAP, &dumb) < 0 || dumb.value == 0) {
    errno = EOPNOTSUPP;
    return fail("dumb buffers unsupported");
  }

  OutputChoice out{};
  if (!PickOutput(fd_, out)) {
    return fail("no connected display with compatible CRTC/mode");
  }
  original_ = {};
  original_.crtc_id = out.crtc_id;
  if (Ioctl(fd_, DRM_IOCTL_MODE_GETCRTC, &original_) < 0) {
    return fail("could not read original CRTC state");
  }

  const PlaneCaps planes = QueryPrimaryPlane(fd_, out.crtc_bit, out.crtc_id);
  if (planes.formats == 0) {
    errno = EOPNOTSUPP;
    return fail("primary plane supports neither RGB565 nor XRGB8888");
  }

  connector_id_ = out.connector_id;
  mode_ = out.mode;
  rotation_ = rotation;
  const bool sideways = (rotation_ == 90 || rotation_ == 270);
  caps_.width = static_cast<int16_t>(sideways ? mode_.vdisplay : mode_.hdisplay);
  caps_.height = static_cast<int16_t>(sideways ? mode_.hdisplay : mode_.vdisplay);
  if (surface_.Create(allocator, caps_.width, caps_.height, caps_.format) !=
      render::RenderStatus::kOk) {
    errno = ENOMEM;
    return fail("could not allocate persistent render surface");
  }
  const auto s = RenderSurface();
  std::memset(s.BytesData(), 0, static_cast<std::size_t>(caps_.height) * s.EffectiveStrideBytes());

  for (uint32_t bit : {kFmtRgb565, kFmtXrgb8888}) {
    if ((planes.formats & bit) == 0) {
      continue;
    }
    fourcc_ = bit == kFmtRgb565 ? DRM_FORMAT_RGB565 : DRM_FORMAT_XRGB8888;
    if (CreateBuffer(buffers_[0], fourcc_) && CreateBuffer(buffers_[1], fourcc_) &&
        SetScanout(buffers_[0].fb_id)) {
      active_ = true;
      ok_ = true;
      if (planes.damage_plane != 0) {
        drm_mode_get_plane p{};
        p.plane_id = planes.damage_plane;
        if (Ioctl(fd_, DRM_IOCTL_MODE_GETPLANE, &p) == 0 && p.crtc_id == original_.crtc_id &&
            p.fb_id == buffers_[0].fb_id) {
          damage_plane_id_ = p.plane_id;
          damage_props_ = planes.damage_props;
        }
      }
      std::printf("DRM %s: connector %u, CRTC %u, %ux%u @ %u Hz, %s\n", device, connector_id_,
                  original_.crtc_id, static_cast<unsigned>(mode_.hdisplay),
                  static_cast<unsigned>(mode_.vdisplay), mode_.vrefresh,
                  fourcc_ == DRM_FORMAT_RGB565 ? "RGB565" : "XRGB8888");
      return true;
    }
    DestroyBuffer(buffers_[1]);
    DestroyBuffer(buffers_[0]);
  }
  return fail("could not allocate dumb framebuffers or modeset CRTC");
}

bool DrmDisplay::CreateBuffer(Buffer& buffer, uint32_t fourcc) {
  const uint32_t bpp = fourcc == DRM_FORMAT_RGB565 ? 16 : 32;
  drm_mode_create_dumb create{};
  create.width = mode_.hdisplay;
  create.height = mode_.vdisplay;
  create.bpp = bpp;
  if (Ioctl(fd_, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) {
    return false;
  }
  buffer.handle = create.handle;
  buffer.size = static_cast<std::size_t>(create.size);
  buffer.pitch = create.pitch;

  drm_mode_fb_cmd2 fb{};
  fb.width = create.width;
  fb.height = create.height;
  fb.pixel_format = fourcc;
  fb.handles[0] = create.handle;
  fb.pitches[0] = create.pitch;
  if (Ioctl(fd_, DRM_IOCTL_MODE_ADDFB2, &fb) == 0) {
    buffer.fb_id = fb.fb_id;
  } else {
    if (!IsUnsupported(errno)) {
      return false;
    }
    drm_mode_fb_cmd legacy{
        .fb_id = 0,
        .width = create.width,
        .height = create.height,
        .pitch = create.pitch,
        .bpp = bpp,
        .depth = bpp == 16 ? 16u : 24u,
        .handle = create.handle,
    };
    if (Ioctl(fd_, DRM_IOCTL_MODE_ADDFB, &legacy) < 0) {
      return false;
    }
    buffer.fb_id = legacy.fb_id;
  }

  drm_mode_map_dumb map{};
  map.handle = buffer.handle;
  if (Ioctl(fd_, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
    return false;
  }
  void* pixels = mmap(nullptr, buffer.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_,
                      static_cast<off_t>(map.offset));
  if (pixels == MAP_FAILED) {
    return false;
  }
  buffer.pixels = static_cast<uint8_t*>(pixels);
  std::memset(buffer.pixels, 0, buffer.size);
  return true;
}

void DrmDisplay::DestroyBuffer(Buffer& buffer) {
  if (buffer.pixels != nullptr) {
    munmap(buffer.pixels, buffer.size);
  }
  if (buffer.fb_id != 0) {
    Ioctl(fd_, DRM_IOCTL_MODE_RMFB, &buffer.fb_id);
  }
  if (buffer.handle != 0) {
    drm_mode_destroy_dumb destroy{.handle = buffer.handle};
    Ioctl(fd_, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
  }
  buffer = {};
}

bool DrmDisplay::SetScanout(uint32_t fb_id) const {
  drm_mode_crtc req{};
  req.set_connectors_ptr = UapiPtr(&connector_id_);
  req.count_connectors = 1;
  req.crtc_id = original_.crtc_id;
  req.fb_id = fb_id;
  req.mode_valid = 1;
  req.mode = mode_;
  return Ioctl(fd_, DRM_IOCTL_MODE_SETCRTC, &req) == 0;
}

bool DrmDisplay::Close() {
  bool restored = true;
  if (active_) {
    drm_mode_crtc restore = original_;
    if (restore.mode_valid != 0 && restore.fb_id != 0) {
      restore.set_connectors_ptr = UapiPtr(&connector_id_);
      restore.count_connectors = 1;
    } else {
      restore.fb_id = 0;
    }
    if (Ioctl(fd_, DRM_IOCTL_MODE_SETCRTC, &restore) < 0) {
      restored = ReportError("CRTC restore");
    }
  }
  DestroyBuffer(buffers_[1]);
  DestroyBuffer(buffers_[0]);
  if (fd_ >= 0) {
    close(fd_);
    fd_ = -1;
  }
  surface_.Destroy();
  caps_ = {};
  mode_ = {};
  front_ = 0;
  damage_plane_id_ = 0;
  damage_props_ = {};
  dirty_count_ = 0;
  present_time_ = {};
  use_flip_ = true;
  flip_confirmed_ = false;
  use_dirty_ = true;
  active_ = false;
  ok_ = false;
  return restored;
}

void DrmDisplay::BeginFrame(const render::Rect& damage) {
  const auto start = Clock::now();
  if (ok_) {
    // Sync back buffer with the previous frame's writes before this frame draws.
    const auto primary = RenderSurface();
    for (std::size_t i = 0; i < dirty_count_; ++i) {
      Copy(dirty_[i], primary.SubSurface(dirty_[i]));
    }
  }
  frame_damage_ = damage;
  dirty_count_ = 0;
  present_time_ = Clock::now() - start;
}

void DrmDisplay::Present(const render::Rect& area, const render::Surface& src) {
  if (!ok_) {
    return;
  }
  const auto start = Clock::now();
  Copy(area, src);
  if (dirty_count_ == dirty_.size()) {
    dirty_[0] = frame_damage_;
    dirty_count_ = 1;
  } else {
    dirty_[dirty_count_++] = area;
  }
  present_time_ += Clock::now() - start;
}

void DrmDisplay::EndFrame() {
  const auto start = Clock::now();
  if (ok_ && dirty_count_ != 0) {
    ok_ = ShowBackBuffer();
    if (ok_) {
      front_ = 1 - front_;
    }
  }
  present_time_ += Clock::now() - start;
}

uint32_t DrmDisplay::present_us() const {
  const auto us = std::chrono::duration_cast<std::chrono::microseconds>(present_time_).count();
  return static_cast<uint32_t>(std::clamp<int64_t>(us, 0, std::numeric_limits<uint32_t>::max()));
}

bool DrmDisplay::ShowBackBuffer() {
  const uint32_t fb_id = buffers_[1 - front_].fb_id;
  if (damage_plane_id_ != 0) {
    if (CommitAtomicDamage(fb_id)) {
      if (!WaitForFlip()) {
        return ReportError("page flip completion");
      }
      if (!flip_confirmed_) {
        std::puts("DRM presenting with atomic damage clips.");
        flip_confirmed_ = true;
      }
      return true;
    }
    if (!IsUnsupported(errno)) {
      return ReportError("atomic damage commit");
    }
    damage_plane_id_ = 0;
  }

  if (use_flip_) {
    drm_mode_crtc_page_flip flip{
        .crtc_id = original_.crtc_id,
        .fb_id = fb_id,
        .flags = DRM_MODE_PAGE_FLIP_EVENT,
        .reserved = 0,
        .user_data = kFlipCookie,
    };
    if (Ioctl(fd_, DRM_IOCTL_MODE_PAGE_FLIP, &flip) == 0) {
      if (!WaitForFlip()) {
        return ReportError("page flip completion");
      }
      if (!flip_confirmed_) {
        std::puts("DRM presenting with synchronized page flips.");
        flip_confirmed_ = true;
      }
      return true;
    }
    if (!IsUnsupported(errno)) {
      return ReportError("page flip");
    }
    use_flip_ = false;
    flip_confirmed_ = false;
  }

  if (!SetScanout(fb_id)) {
    return ReportError("fallback modeset");
  }
  return FlushDirty(fb_id);
}

bool DrmDisplay::CommitAtomicDamage(uint32_t fb_id) const {
  std::array<drm_mode_rect, render::DirtyResult::kMaxCapacity> clips{};
  for (std::size_t i = 0; i < dirty_count_; ++i) {
    clips[i] = ToPhysicalDamage(dirty_[i]);
  }
  drm_mode_create_blob blob{
      .data = UapiPtr(clips.data()),
      .length = static_cast<uint32_t>(dirty_count_ * sizeof(clips[0])),
      .blob_id = 0,
  };
  if (Ioctl(fd_, DRM_IOCTL_MODE_CREATEPROPBLOB, &blob) < 0) {
    return false;
  }

  const uint32_t prop_count = static_cast<uint32_t>(damage_props_.size());
  const uint64_t values[] = {fb_id, blob.blob_id};
  drm_mode_atomic commit{};
  commit.flags = DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT;
  commit.count_objs = 1;
  commit.objs_ptr = UapiPtr(&damage_plane_id_);
  commit.count_props_ptr = UapiPtr(&prop_count);
  commit.props_ptr = UapiPtr(damage_props_.data());
  commit.prop_values_ptr = UapiPtr(values);
  commit.user_data = kFlipCookie;
  const bool ok = Ioctl(fd_, DRM_IOCTL_MODE_ATOMIC, &commit) == 0;
  const int err = errno;
  drm_mode_destroy_blob destroy{.blob_id = blob.blob_id};
  Ioctl(fd_, DRM_IOCTL_MODE_DESTROYPROPBLOB, &destroy);
  errno = err;
  return ok;
}

bool DrmDisplay::WaitForFlip() const {
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (Clock::now() < deadline) {
    pollfd pfd{.fd = fd_, .events = POLLIN, .revents = 0};
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
    const int rc = poll(&pfd, 1, static_cast<int>(std::max<int64_t>(0, left.count())));
    if (rc == 0) {
      break;
    }
    if (rc < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    std::array<uint8_t, 4096> buf{};
    const ssize_t n = read(fd_, buf.data(), buf.size());
    if (n < 0) {
      if (errno == EINTR || errno == EAGAIN) {
        continue;
      }
      return false;
    }
    for (std::size_t pos = 0; pos + sizeof(drm_event) <= static_cast<std::size_t>(n);) {
      drm_event ev{};
      std::memcpy(&ev, buf.data() + pos, sizeof(ev));
      if (ev.length < sizeof(ev) || ev.length > static_cast<std::size_t>(n) - pos) {
        errno = EPROTO;
        return false;
      }
      if (ev.type == DRM_EVENT_FLIP_COMPLETE && ev.length >= sizeof(drm_event_vblank)) {
        drm_event_vblank flip{};
        std::memcpy(&flip, buf.data() + pos, sizeof(flip));
        if (flip.user_data == kFlipCookie) {
          return true;
        }
      }
      pos += ev.length;
    }
  }
  errno = ETIMEDOUT;
  return false;
}

bool DrmDisplay::FlushDirty(uint32_t fb_id) {
  if (!use_dirty_ || frame_damage_.Empty()) {
    return true;
  }
  const drm_mode_rect phys = ToPhysicalDamage(frame_damage_);
  drm_clip_rect clip{
      .x1 = static_cast<uint16_t>(phys.x1),
      .y1 = static_cast<uint16_t>(phys.y1),
      .x2 = static_cast<uint16_t>(phys.x2),
      .y2 = static_cast<uint16_t>(phys.y2),
  };
  drm_mode_fb_dirty_cmd dirty{};
  dirty.fb_id = fb_id;
  dirty.num_clips = 1;
  dirty.clips_ptr = UapiPtr(&clip);
  if (Ioctl(fd_, DRM_IOCTL_MODE_DIRTYFB, &dirty) == 0) {
    return true;
  }
  if (IsUnsupported(errno)) {
    use_dirty_ = false;
    return true;
  }
  return ReportError("dirty framebuffer update");
}

drm_mode_rect DrmDisplay::ToPhysicalDamage(const render::Rect& area) const {
  const auto a = ToPhysical(area.x, area.y);
  const auto b = ToPhysical(area.Right() - 1, area.Bottom() - 1);
  return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1};
}

render::Point DrmDisplay::ToPhysical(int16_t x, int16_t y) const {
  switch (rotation_) {
    case 90:
      return {static_cast<int16_t>(mode_.hdisplay - 1 - y), x};
    case 180:
      return {static_cast<int16_t>(mode_.hdisplay - 1 - x),
              static_cast<int16_t>(mode_.vdisplay - 1 - y)};
    case 270:
      return {y, static_cast<int16_t>(mode_.vdisplay - 1 - x)};
    default:
      return {x, y};
  }
}

void DrmDisplay::Copy(const render::Rect& area, const render::Surface& src) {
  const Buffer& back = buffers_[1 - front_];
  const bool rgb565 = fourcc_ == DRM_FORMAT_RGB565;
  const std::ptrdiff_t bpp = rgb565 ? 2 : 4;
  std::ptrdiff_t step = bpp;
  if (rotation_ == 90) {
    step = back.pitch;
  } else if (rotation_ == 180) {
    step = -bpp;
  } else if (rotation_ == 270) {
    step = -static_cast<std::ptrdiff_t>(back.pitch);
  }

  for (int16_t row = 0; row < area.height; ++row) {
    const render::Point dst = ToPhysical(area.x, area.y + row);
    uint8_t* out = back.pixels + static_cast<std::size_t>(dst.y) * back.pitch +
                   static_cast<std::size_t>(dst.x) * bpp;
    const uint16_t* in = src.RowPtr(row);
    if (rgb565 && rotation_ == 0) {
      std::memcpy(out, in, static_cast<std::size_t>(area.width) * 2);
      continue;
    }
    if (rgb565) {
      for (int16_t x = 0; x < area.width; ++x) {
        std::memcpy(out + x * step, &in[x], sizeof(uint16_t));
      }
    } else {
      for (int16_t x = 0; x < area.width; ++x) {
        const uint32_t px = Rgb565ToXrgb8888(in[x]);
        std::memcpy(out + x * step, &px, sizeof(uint32_t));
      }
    }
  }
}

}
