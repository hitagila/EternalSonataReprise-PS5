#pragma once
/**
 * @file        rex/input/ps5/scepad_input_driver.h
 * @brief       PS5 controller input straight from the system's scePad library.
 *
 * SDL3 has no PS5 joystick driver, so a native PS5 title reads the
 * DualSense of the user who launched it with scePad and hands it to the game
 * as an Xbox 360 pad.
 *
 * @license     BSD 3-Clause License
 */

#include <cstdint>
#include <mutex>

#include <rex/input/input_driver.h>

namespace rex::input::ps5 {

class ScePadInputDriver final : public InputDriver {
 public:
  explicit ScePadInputDriver(rex::ui::Window* window, size_t window_z_order);
  ~ScePadInputDriver() override;

  X_STATUS Setup() override;

  void EnumerateDevices(std::vector<DeviceInfo>& out) override;
  X_RESULT GetDeviceState(DeviceId id, X_INPUT_STATE* out_state) override;
  X_RESULT GetDeviceCapabilities(DeviceId id, uint32_t flags,
                                 X_INPUT_CAPABILITIES* out_caps) override;
  X_RESULT SetDeviceVibration(DeviceId id, X_INPUT_VIBRATION* vibration) override;
  X_RESULT GetDeviceKeystroke(DeviceId id, uint32_t flags,
                              X_INPUT_KEYSTROKE* out_keystroke) override;

 private:
  bool EnsureOpen();                     // caller holds mutex_
  bool Read(X_INPUT_GAMEPAD& out);       // caller holds mutex_

  std::mutex mutex_;
  int32_t user_ = -1;
  int32_t handle_ = -1;
  uint64_t next_open_attempt_ns_ = 0;
  uint32_t packet_number_ = 0;
  uint16_t last_buttons_ = 0;
  uint32_t last_pressed_ = 0;  // keystroke state: buttons plus trigger bits
  bool logged_failure_ = false;
};

}  // namespace rex::input::ps5
