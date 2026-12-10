/**
 * @file        input/ps5/scepad_input_driver.cpp
 * @brief       PS5 controller input straight from the system's scePad library.
 *
 * @license     BSD 3-Clause License
 */

#include <rex/input/ps5/scepad_input_driver.h>

#include <array>
#include <cstring>
#include <ctime>

#include <rex/logging.h>
#include <rex/ui/virtual_key.h>

// System libraries (libSceUserService, libScePad), loaded for every title.
extern "C" {
int sceUserServiceInitialize(const void* params);
int sceUserServiceGetInitialUser(int32_t* user);
int scePadInit(void);
int scePadOpen(int32_t user, int32_t type, int32_t index, const void* param);
int scePadReadState(int32_t handle, void* data);
int scePadSetVibration(int32_t handle, const void* param);
}

namespace rex::input::ps5 {

namespace {

constexpr DeviceId kPadDevice = static_cast<DeviceId>(0x50533550);  // "PS5P"

// ScePadData: buttons u32 at 0, sticks LX LY RX RY at 4..7, L2 R2 at 8, 9.
enum : uint32_t {
  kL3 = 0x2, kR3 = 0x4, kOptions = 0x8,
  kUp = 0x10, kRight = 0x20, kDown = 0x40, kLeft = 0x80,
  kL2 = 0x100, kR2 = 0x200, kL1 = 0x400, kR1 = 0x800,
  kTriangle = 0x1000, kCircle = 0x2000, kCross = 0x4000, kSquare = 0x8000,
  kTouchPad = 0x100000,
};

struct ButtonMap {
  uint32_t pad;
  uint16_t xinput;
};
// Xbox layout by position: Cross is A, Circle B, Square X, Triangle Y.
constexpr std::array<ButtonMap, 14> kButtons = {{
    {kUp, X_INPUT_GAMEPAD_DPAD_UP},
    {kDown, X_INPUT_GAMEPAD_DPAD_DOWN},
    {kLeft, X_INPUT_GAMEPAD_DPAD_LEFT},
    {kRight, X_INPUT_GAMEPAD_DPAD_RIGHT},
    {kOptions, X_INPUT_GAMEPAD_START},
    {kTouchPad, X_INPUT_GAMEPAD_BACK},
    {kL3, X_INPUT_GAMEPAD_LEFT_THUMB},
    {kR3, X_INPUT_GAMEPAD_RIGHT_THUMB},
    {kL1, X_INPUT_GAMEPAD_LEFT_SHOULDER},
    {kR1, X_INPUT_GAMEPAD_RIGHT_SHOULDER},
    {kCross, X_INPUT_GAMEPAD_A},
    {kCircle, X_INPUT_GAMEPAD_B},
    {kSquare, X_INPUT_GAMEPAD_X},
    {kTriangle, X_INPUT_GAMEPAD_Y},
}};

int16_t Axis(uint8_t v, bool invert) {
  int value = (int(v) - 128) * 256;  // -32768 .. 32512
  if (invert) {
    value = -value - 1;  // down (255) is negative on the 360 pad
  }
  if (value > 32767) value = 32767;
  if (value < -32768) value = -32768;
  return static_cast<int16_t>(value);
}

uint64_t NowNs() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

}  // namespace

ScePadInputDriver::ScePadInputDriver(rex::ui::Window* window, size_t window_z_order)
    : InputDriver(window, window_z_order) {}

ScePadInputDriver::~ScePadInputDriver() = default;

X_STATUS ScePadInputDriver::Setup() {
  // Already initialised by the system for some titles; that error is fine.
  int r = sceUserServiceInitialize(nullptr);
  int u = sceUserServiceGetInitialUser(&user_);
  int p = scePadInit();
  REXLOG_INFO("scePad: user service 0x{:x}, initial user 0x{:x} ({}), scePadInit 0x{:x}",
              uint32_t(r), uint32_t(user_), uint32_t(u), uint32_t(p));
  std::lock_guard lock(mutex_);
  EnsureOpen();
  return X_STATUS_SUCCESS;
}

bool ScePadInputDriver::EnsureOpen() {
  if (handle_ >= 0) {
    return true;
  }
  uint64_t now = NowNs();
  if (now < next_open_attempt_ns_) {
    return false;
  }
  next_open_attempt_ns_ = now + 1000000000ull;
  if (user_ < 0 && sceUserServiceGetInitialUser(&user_) != 0) {
    return false;
  }
  int h = scePadOpen(user_, 0, 0, nullptr);
  if (h >= 0) {
    handle_ = h;
    REXLOG_INFO("scePad: opened the pad of user 0x{:x}: handle {}", uint32_t(user_), h);
  } else if (!logged_failure_) {
    REXLOG_WARN("scePad: scePadOpen for user 0x{:x} failed: 0x{:x}", uint32_t(user_),
                uint32_t(h));
    logged_failure_ = true;
  }
  return handle_ >= 0;
}

bool ScePadInputDriver::Read(X_INPUT_GAMEPAD& out) {
  std::memset(&out, 0, sizeof(out));
  if (!EnsureOpen()) {
    return false;
  }
  alignas(16) uint8_t data[512] = {};
  int r = scePadReadState(handle_, data);
  if (r != 0) {
    if (!logged_failure_) {
      REXLOG_WARN("scePad: scePadReadState failed: 0x{:x}", uint32_t(r));
      logged_failure_ = true;
    }
    return false;
  }
  uint32_t pad;
  std::memcpy(&pad, data, sizeof(pad));
  uint16_t buttons = 0;
  for (const auto& b : kButtons) {
    if (pad & b.pad) {
      buttons |= b.xinput;
    }
  }
  out.buttons = buttons;
  out.thumb_lx = Axis(data[4], false);
  out.thumb_ly = Axis(data[5], true);
  out.thumb_rx = Axis(data[6], false);
  out.thumb_ry = Axis(data[7], true);
  out.left_trigger = data[8];
  out.right_trigger = data[9];
  if (buttons != last_buttons_) {
    ++packet_number_;
    last_buttons_ = buttons;
  }
  return true;
}

void ScePadInputDriver::EnumerateDevices(std::vector<DeviceInfo>& out) {
  DeviceInfo info;
  info.id = kPadDevice;
  info.name = "DualSense";
  info.guid = "ps5-scepad";
  info.kind = DeviceKind::kController;
  out.push_back(info);
}

X_RESULT ScePadInputDriver::GetDeviceCapabilities(DeviceId id, uint32_t flags,
                                                  X_INPUT_CAPABILITIES* out_caps) {
  if (id != kPadDevice) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }
  if (out_caps) {
    std::memset(out_caps, 0, sizeof(*out_caps));
    out_caps->type = 0x01;      // XINPUT_DEVTYPE_GAMEPAD
    out_caps->sub_type = 0x01;  // XINPUT_DEVSUBTYPE_GAMEPAD
    out_caps->gamepad.buttons = 0xF3FF;
    out_caps->gamepad.left_trigger = 0xFF;
    out_caps->gamepad.right_trigger = 0xFF;
    out_caps->gamepad.thumb_lx = static_cast<int16_t>(0xFFC0);
    out_caps->gamepad.thumb_ly = static_cast<int16_t>(0xFFC0);
    out_caps->gamepad.thumb_rx = static_cast<int16_t>(0xFFC0);
    out_caps->gamepad.thumb_ry = static_cast<int16_t>(0xFFC0);
    out_caps->vibration.left_motor_speed = 0xFFFF;
    out_caps->vibration.right_motor_speed = 0xFFFF;
  }
  return X_ERROR_SUCCESS;
}

X_RESULT ScePadInputDriver::GetDeviceState(DeviceId id, X_INPUT_STATE* out_state) {
  if (id != kPadDevice) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }
  std::lock_guard lock(mutex_);
  X_INPUT_GAMEPAD gamepad;
  bool ok = is_active() ? Read(gamepad) : (std::memset(&gamepad, 0, sizeof(gamepad)), true);
  (void)ok;  // a pad that is off reads idle rather than unplugged
  if (out_state) {
    out_state->packet_number = packet_number_;
    out_state->gamepad = gamepad;
  }
  return X_ERROR_SUCCESS;
}

X_RESULT ScePadInputDriver::SetDeviceVibration(DeviceId id, X_INPUT_VIBRATION* vibration) {
  if (id != kPadDevice) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }
  std::lock_guard lock(mutex_);
  if (vibration && EnsureOpen()) {
    // ScePadVibrationParam: large (left) motor, then small (right), 0..255.
    uint8_t param[2] = {uint8_t(uint16_t(vibration->left_motor_speed) >> 8),
                        uint8_t(uint16_t(vibration->right_motor_speed) >> 8)};
    scePadSetVibration(handle_, param);
  }
  return X_ERROR_SUCCESS;
}

X_RESULT ScePadInputDriver::GetDeviceKeystroke(DeviceId id, uint32_t flags,
                                               X_INPUT_KEYSTROKE* out_keystroke) {
  if (id != kPadDevice) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }
  if (!out_keystroke) {
    return X_ERROR_BAD_ARGUMENTS;
  }
  // Bits 0-15 are the 360 button bits; 16 and 17 the triggers held past 30.
  static constexpr std::array<rex::ui::VirtualKey, 18> kVk = {
      rex::ui::VirtualKey::kXInputPadDpadUp,     rex::ui::VirtualKey::kXInputPadDpadDown,
      rex::ui::VirtualKey::kXInputPadDpadLeft,   rex::ui::VirtualKey::kXInputPadDpadRight,
      rex::ui::VirtualKey::kXInputPadStart,      rex::ui::VirtualKey::kXInputPadBack,
      rex::ui::VirtualKey::kXInputPadLThumbPress, rex::ui::VirtualKey::kXInputPadRThumbPress,
      rex::ui::VirtualKey::kXInputPadLShoulder,  rex::ui::VirtualKey::kXInputPadRShoulder,
      rex::ui::VirtualKey::kNone,                rex::ui::VirtualKey::kNone,
      rex::ui::VirtualKey::kXInputPadA,          rex::ui::VirtualKey::kXInputPadB,
      rex::ui::VirtualKey::kXInputPadX,          rex::ui::VirtualKey::kXInputPadY,
      rex::ui::VirtualKey::kXInputPadLTrigger,   rex::ui::VirtualKey::kXInputPadRTrigger,
  };
  std::lock_guard lock(mutex_);
  X_INPUT_GAMEPAD gamepad;
  if (!is_active() || !Read(gamepad)) {
    return X_ERROR_EMPTY;
  }
  uint32_t pressed = uint16_t(gamepad.buttons);
  if (gamepad.left_trigger > 30) pressed |= 1u << 16;
  if (gamepad.right_trigger > 30) pressed |= 1u << 17;
  uint32_t changed = pressed ^ last_pressed_;
  for (uint32_t bit = 0; bit < kVk.size(); ++bit) {
    uint32_t mask = 1u << bit;
    if (!(changed & mask)) {
      continue;
    }
    last_pressed_ ^= mask;
    if (kVk[bit] == rex::ui::VirtualKey::kNone) {
      continue;
    }
    std::memset(out_keystroke, 0, sizeof(*out_keystroke));
    out_keystroke->virtual_key = static_cast<uint16_t>(kVk[bit]);
    out_keystroke->flags =
        (pressed & mask) ? X_INPUT_KEYSTROKE_KEYDOWN : X_INPUT_KEYSTROKE_KEYUP;
    return X_ERROR_SUCCESS;
  }
  return X_ERROR_EMPTY;
}

}  // namespace rex::input::ps5
