/* ReXGlue SDK glue for rcomp: achievements, frame capture, pairing dialog,
 * screenshot binds. Drive it from a host app or from an IModPlugin:
 *
 *   rcomp::rexglue::Options o;
 *   o.server_url = "https://companion.example.com";
 *   o.game_id = "nocturne";
 *   o.data_dir = (user_dir / "companion").string();
 *   companion = std::make_unique<rcomp::rexglue::Companion>(o);
 *   // OnCreateDialogs(drawer), OnModuleLaunched(runtime), OnFrame() per frame,
 *   // OnShutdown().
 */
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rex {
class Runtime;
namespace ui {
class ImGuiDrawer;
}
}  // namespace rex

namespace rcomp::rexglue {

// RGBA8 (or R8G8B8X8) pixels. `rgba` may point into `storage` or into memory
// the host keeps valid until the capture function returns. A negative stride
// means bottom-up rows (see rcomp.h).
struct CapturedFrame {
  const uint8_t* rgba = nullptr;
  int width = 0;
  int height = 0;
  int stride = 0;
  std::vector<uint8_t> storage;

  // Optional: the UI alone over transparency, straight alpha, same size as
  // `rgba`, which is then the game image without it. Kept valid like `rgba`.
  const uint8_t* ui_rgba = nullptr;
  int ui_stride = 0;

  // In: true on the first call for a request. Out: set `retry` (and return
  // false) when the pixels are not ready yet; the call is repeated each frame
  // for a bounded number of frames. Set `use_presenter` (and return false) to
  // fall back to the Presenter capture for this request.
  // In: the variant asked for ("full" by default). A host that cannot make it
  // returns false without `retry`, which drops the request.
  std::string variant = "full";
  bool fresh = false;
  bool retry = false;
  bool use_presenter = false;
};
using CaptureFn = std::function<bool(CapturedFrame& out)>;

// User-visible text. "{name}" placeholders are replaced by the adapter, so a
// translation may reorder them. Defaults are English.
struct Strings {
  std::string title = "Companion";
  std::string not_running = "Companion is not running.";
  std::string paired_as = "Paired as {user}";          // {user}
  std::string unknown_user = "(unknown)";
  std::string server_online = "Server: online";
  std::string server_offline = "Server: offline";
  std::string last_sync = "Last sync: {n} s ago";      // {n}
  std::string last_sync_never = "Last sync: not yet";
  std::string shots_left = "Screenshots left: {auto} auto, {manual} manual";  // {auto} {manual}
  std::string shots_pending = "Screenshots waiting to upload: {n}";           // {n}
  std::string last_error = "Last error: {error}";      // {error}
  std::string unpair = "Unpair";
  std::string contacting = "Contacting the companion server...";
  std::string cancel = "Cancel";
  std::string expired = "The pairing code expired.";
  std::string unreachable = "Could not reach the server. {error}";  // {error}
  std::string intro = "Pair this game with your phone to see your progress and screenshots.";
  std::string pair = "Pair";
  std::string scan_hint = "Scan the code with your phone.";
  std::string expires_in = "Expires in {n} s";         // {n}
  std::string open_hint = "Open the companion in your browser to pair this device.";
  std::string open_link = "Open in browser";
  std::string unlocked = "Unlocked: {name}";           // screenshot caption; {name}
  std::string bind_screenshot = "Companion: take a screenshot";
  std::string bind_screenshot_pad = "Companion: take a screenshot (gamepad)";
  std::string bind_dialog = "Companion: pairing and status";
};

struct Options {
  Strings strings;  // bind texts are read at OnCreateDialogs; the rest follow SetStrings
  std::string server_url;
  std::string game_id;
  std::string game_version;
  std::string platform;     // empty: derived from the build target
  std::string device_name;  // empty: hostname
  std::string data_dir;     // empty: no persistence

  // The SDK's bind registry takes one key per bind (no modifier chords), so
  // the dialog toggle defaults to its own key. An empty string skips a bind.
  std::string bind_screenshot_key = "F12";
  std::string bind_screenshot_pad = "Back+RB";  // View + right bumper
  std::string bind_dialog_key = "F11";

  // Replaces the presenter capture, for hosts with their own renderer. Called
  // from OnFrame, on the thread that may touch the renderer.
  CaptureFn capture;

  // Opens a URL in the system browser. Default: SDL_OpenURL when available.
  std::function<void(const std::string&)> open_url;

  // Optional log sink (levels follow RCOMP_LOG_*). Default: discarded.
  std::function<void(int level, const char* msg)> log;

  // The host's own catalogue (a pack) defines achievements: skip the
  // rcomp_define_achievement calls and only send unlock state.
  bool define_achievements = true;
  // Ids above this are not mirrored (mod added achievements have unstable
  // ids); 0 mirrors everything.
  uint32_t achievement_id_max = 0;

  bool auto_screenshots = true;  // shoot on achievement unlock
  // Diffs the unlocked set from OnFrame, for hosts whose unlock callback does
  // not fire on every path. The first poll is a baseline and never shoots.
  bool poll_achievements = true;
  double achievement_poll_hz = 2.0;
};

class Companion {
 public:
  explicit Companion(Options options);
  ~Companion();
  Companion(const Companion&) = delete;
  Companion& operator=(const Companion&) = delete;

  // Mirror rex::system::IModPlugin.
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer);
  void OnModuleLaunched(rex::Runtime* runtime);
  void OnFrame();
  void OnShutdown();

  // Call after the guest loads a save so unlocks restored by it are taken as
  // the new baseline instead of being screenshotted as new.
  void ResetAchievementBaseline();

  // Thread safe; takes effect on the next draw (e.g. after a language change).
  void SetStrings(const Strings& strings);

  void ToggleDialog();
  void RequestManualScreenshot();

  struct Impl;  // opaque; public so the dialog can name it

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace rcomp::rexglue
