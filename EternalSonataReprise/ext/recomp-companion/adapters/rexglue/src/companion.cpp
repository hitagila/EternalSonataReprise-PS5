#include <rcomp/rexglue.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <unordered_set>

#include <imgui.h>
#include <rcomp/rcomp.h>
#include <rex/net/http.h>
#include <rex/runtime.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/presenter.h>

#if defined(__has_include)
#if __has_include(<SDL3/SDL_misc.h>)
#include <SDL3/SDL_misc.h>
#define RCOMP_REXGLUE_HAVE_SDL_OPENURL 1
#endif
#endif

namespace rcomp::rexglue {

namespace {

constexpr const char* kBindShot = "bind_rcomp_screenshot";
constexpr const char* kBindShotPad = "bind_rcomp_screenshot_pad";
constexpr const char* kBindDialog = "bind_rcomp_dialog";

const char* DefaultPlatform() {
#if defined(_WIN32)
#if defined(_M_ARM64)
  return "win-arm64";
#else
  return "win-amd64";
#endif
#elif defined(__ANDROID__)
  return "android-arm64";
#elif defined(__APPLE__)
  return "macos";
#elif defined(__aarch64__)
  return "linux-arm64";
#else
  return "linux-amd64";
#endif
}

bool StartsWith(const char* s, const char* prefix) { return std::strncmp(s, prefix, std::strlen(prefix)) == 0; }

// FILETIME (100 ns since 1601) to Unix seconds; 0 stays 0.
int64_t FileTimeToUnix(uint64_t ft) {
  constexpr uint64_t kEpochDiff = 11644473600ull;
  const uint64_t secs = ft / 10000000ull;
  return secs > kEpochDiff ? static_cast<int64_t>(secs - kEpochDiff) : 0;
}

// Replaces each "{key}" in `text` with its value.
std::string Subst(std::string text, std::initializer_list<std::pair<const char*, std::string>> values) {
  for (const auto& [key, value] : values) {
    const std::string token = std::string("{") + key + "}";
    for (size_t at = text.find(token); at != std::string::npos; at = text.find(token, at + value.size()))
      text.replace(at, token.size(), value);
  }
  return text;
}

}  // namespace

class PairDialog;

struct Companion::Impl {
  Options opt;
  bool inited = false;
  bool shut_down = false;
  rex::Runtime* runtime = nullptr;
  rex::ui::ImGuiDrawer* drawer = nullptr;
  rex::net::CancelToken cancel;

  // Live location stream: own cancel token per call, armed with a deadline because
  // rex::net has no per call timeout. A watchdog cancels the call when it expires.
  std::mutex live_mu;
  std::condition_variable live_cv;
  std::shared_ptr<rex::net::CancelToken> live_tok;
  std::chrono::steady_clock::time_point live_deadline{};
  bool wd_quit = false;
  bool live_aborted = false;  // sticky: a call that starts after the abort must not run
  std::thread wd;

  void Watchdog() {
    std::unique_lock lock(live_mu);
    while (!wd_quit) {
      if (!live_tok) {
        live_cv.wait(lock);
      } else if (live_cv.wait_until(lock, live_deadline) == std::cv_status::timeout && live_tok &&
                 std::chrono::steady_clock::now() >= live_deadline) {
        live_tok->Cancel();
        live_tok.reset();
      }
    }
  }

  void StopWatchdog() {
    {
      std::lock_guard lock(live_mu);
      wd_quit = true;
      if (live_tok) live_tok->Cancel();
    }
    live_cv.notify_all();
    if (wd.joinable()) wd.join();
  }

  static int PostJsonTimed(void* user, const char* url, const char* body, size_t len, int timeout_ms,
                           char** out, size_t* out_len) {
    auto* self = static_cast<Impl*>(user);
    if (!StartsWith(url, "https://"))
      return self->builtin ? rcomp_builtin_post_timed(url, body, len, timeout_ms, out, out_len) : 0;
    auto tok = std::make_shared<rex::net::CancelToken>();
    {
      std::lock_guard lock(self->live_mu);
      if (self->wd_quit || self->live_aborted) return 0;
      if (!self->wd.joinable()) self->wd = std::thread([self] { self->Watchdog(); });
      self->live_tok = tok;
      self->live_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    }
    self->live_cv.notify_all();
    auto res = rex::net::HttpPostJson(url, std::string_view(body, len), tok.get());
    {
      std::lock_guard lock(self->live_mu);
      if (self->live_tok == tok) self->live_tok.reset();
    }
    if (!res.error.empty()) return 0;
    *out = static_cast<char*>(std::malloc(res.body.size() + 1));
    if (!*out) return 0;
    std::memcpy(*out, res.body.data(), res.body.size());
    (*out)[res.body.size()] = 0;
    *out_len = res.body.size();
    return static_cast<int>(res.status);
  }

  static void AbortLive(void* user) {
    auto* self = static_cast<Impl*>(user);
    std::lock_guard lock(self->live_mu);
    self->live_aborted = true;
    if (self->live_tok) self->live_tok->Cancel();
  }
  rcomp_transport transport{};
  const rcomp_transport* builtin = nullptr;

  std::mutex ach_mu;
  std::unordered_set<uint32_t> seen;  // unlocks already mirrored (and shot)
  bool baseline_pending = true;
  bool achievements_defined = false;
  rex::system::AchievementListenerHandle listener = 0;
  std::chrono::steady_clock::time_point next_poll{};

  PairDialog* dialog = nullptr;  // owned by the drawer, clears itself on close

  mutable std::mutex strings_mu;
  Strings strings;
  Strings CurrentStrings() const {
    std::lock_guard lock(strings_mu);
    return strings;
  }

  void Log(int level, const char* msg) const {
    if (opt.log) opt.log(level, msg);
  }

  static int PostJson(void* user, const char* url, const char* body, size_t len, char** out,
                      size_t* out_len) {
    auto* self = static_cast<Impl*>(user);
    if (StartsWith(url, "https://")) {
      auto res = rex::net::HttpPostJson(url, std::string_view(body, len), &self->cancel);
      if (!res.error.empty()) return 0;
      *out = static_cast<char*>(std::malloc(res.body.size() + 1));
      if (!*out) return 0;
      std::memcpy(*out, res.body.data(), res.body.size());
      (*out)[res.body.size()] = 0;
      *out_len = res.body.size();
      return static_cast<int>(res.status);
    }
    // rex::net is https only; plain http (local servers) goes through rcomp's own.
    if (!self->builtin) return 0;
    return self->builtin->post_json(self->builtin->user, url, body, len, out, out_len);
  }

  // Both paths hand out malloc'd memory (the built-in free_body is free()).
  static void FreeBody(void*, char* body) { std::free(body); }

  bool EnsureInit() {
    if (inited) return true;
    if (opt.server_url.empty() || opt.game_id.empty()) return false;
    builtin = rcomp_builtin_transport();
    transport.post_json = &Impl::PostJson;
    transport.free_body = &Impl::FreeBody;
    transport.user = this;
    rcomp_config cfg{};
    cfg.struct_size = sizeof(cfg);
    cfg.server_url = opt.server_url.c_str();
    cfg.game_id = opt.game_id.c_str();
    cfg.game_version = opt.game_version.c_str();
    const std::string platform = opt.platform.empty() ? DefaultPlatform() : opt.platform;
    cfg.platform = platform.c_str();
    cfg.device_name = opt.device_name.empty() ? nullptr : opt.device_name.c_str();
    cfg.data_dir = opt.data_dir.empty() ? nullptr : opt.data_dir.c_str();
    cfg.transport = &transport;
    cfg.post_json_timed = &Impl::PostJsonTimed;
    cfg.abort_live = &Impl::AbortLive;
    {
      std::lock_guard lock(live_mu);  // a later init after a shutdown streams again
      wd_quit = false;
      live_aborted = false;
    }
    cfg.log = [](void* user, int level, const char* msg) { static_cast<Impl*>(user)->Log(level, msg); };
    cfg.log_user = this;
    const int rc = rcomp_init(&cfg);
    if (rc != RCOMP_OK) {
      Log(RCOMP_LOG_ERROR, "rcomp_init failed");
      return false;
    }
    inited = true;
    return true;
  }

  // Achievements ---------------------------------------------------------

  rex::system::AchievementManager* Manager() const {
    return runtime && runtime->kernel_state() ? &runtime->kernel_state()->achievements() : nullptr;
  }

  void MirrorUnlock(uint32_t id, int64_t unix_time, const char* label, bool shoot) {
    const std::string sid = std::to_string(id);
    rcomp_set_achievement(sid.c_str(), 1, unix_time);
    if (shoot && opt.auto_screenshots) {
      const std::string trigger = "achievement:" + sid;
      const std::string caption = Subst(CurrentStrings().unlocked, {{"name", label}});
      rcomp_request_screenshot(RCOMP_SHOT_AUTO, trigger.c_str(), caption.c_str());
    }
  }

  bool Mirrored(uint32_t id) const { return opt.achievement_id_max == 0 || id <= opt.achievement_id_max; }

  void DefineAndMirrorAll(rex::system::AchievementManager& mgr) {
    for (const auto& a : mgr.ListAchievements()) {
      if (!Mirrored(a.id)) continue;
      const std::string sid = std::to_string(a.id);
      const bool secret = (a.flags & rex::system::kAchievementFlagShowUnachieved) == 0;
      if (opt.define_achievements)
        rcomp_define_achievement(sid.c_str(), a.label.c_str(), a.description.c_str(),
                                 static_cast<int>(a.gamerscore), secret ? 1 : 0);
      const bool unlocked = mgr.IsUnlocked(a.id);
      rcomp_set_achievement(sid.c_str(), unlocked ? 1 : 0, unlocked ? FileTimeToUnix(mgr.GetUnlockTime(a.id)) : 0);
    }
  }

  // Unlock callback: may fire on a guest thread.
  void OnUnlockEvent(const rex::system::AchievementEvent& e) {
    if (!Mirrored(e.achievement.id)) return;
    {
      std::lock_guard lock(ach_mu);
      if (!seen.insert(e.achievement.id).second) return;  // the poll got it first
    }
    MirrorUnlock(e.achievement.id, FileTimeToUnix(e.unlocked_at_filetime), e.achievement.label.c_str(), true);
  }

  void PollAchievements() {
    if (!opt.poll_achievements) return;
    auto* mgr = Manager();
    if (!mgr) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < next_poll) return;
    next_poll = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                          std::chrono::duration<double>(1.0 / std::max(0.1, opt.achievement_poll_hz)));

    const auto list = mgr->ListAchievements();
    std::vector<const rex::system::AchievementInfo*> fresh;
    bool baseline;
    {
      std::lock_guard lock(ach_mu);
      baseline = baseline_pending;
      if (baseline) {
        seen.clear();
        baseline_pending = false;
      }
      for (const auto& a : list) {
        if (!Mirrored(a.id) || !mgr->IsUnlocked(a.id)) continue;
        if (seen.insert(a.id).second && !baseline) fresh.push_back(&a);
      }
    }
    if (baseline) {
      DefineAndMirrorAll(*mgr);  // also picks up unlocks restored by a save load
      return;
    }
    for (const auto* a : fresh) MirrorUnlock(a->id, FileTimeToUnix(mgr->GetUnlockTime(a->id)), a->label.c_str(), true);
  }

  // Capture --------------------------------------------------------------

  struct PendingCapture {
    bool active = false;
    int kind = 0;
    int tries = 0;
    char trigger[256] = {};
    char caption[256] = {};
    char variant[24] = {};
  };
  PendingCapture pending_capture;

  void SubmitPresenterCapture(const PendingCapture& r) {
    auto* gfx = runtime ? runtime->graphics_system() : nullptr;
    auto* presenter = gfx ? gfx->presenter() : nullptr;
    if (!presenter) return;
    rex::ui::RawImage img;
    if (!presenter->CaptureGuestOutput(img) || img.data.empty() || !img.width || !img.height) return;
    // R8 G8 B8 X8: the unused byte is ignored by rcomp.
    rcomp_submit_screenshot_rgba_ex(img.data.data(), static_cast<int>(img.width), static_cast<int>(img.height),
                                    static_cast<int>(img.stride), r.kind, r.trigger, r.caption, r.variant);
  }

  void ServeCaptureRequest() {
    PendingCapture& r = pending_capture;
    bool fresh = false;
    if (!r.active) {
      if (!rcomp_poll_capture_request_ex(&r.kind, r.trigger, sizeof(r.trigger), r.caption, sizeof(r.caption), r.variant,
                                         sizeof(r.variant)))
        return;
      if (!r.variant[0]) std::strcpy(r.variant, "full");
      r.active = true;
      r.tries = 0;
      fresh = true;
    }
    if (!opt.capture) {
      r.active = false;
      SubmitPresenterCapture(r);
      return;
    }
    CapturedFrame f;
    f.variant = r.variant;
    f.fresh = fresh;
    const bool ok = opt.capture(f);
    if (ok && f.rgba && f.width > 0 && f.height > 0) {
      r.active = false;
      rcomp_submit_screenshot_layers(f.rgba, f.stride ? f.stride : f.width * 4, f.ui_rgba,
                                     f.ui_stride ? f.ui_stride : f.width * 4, f.width, f.height, r.kind, r.trigger,
                                     r.caption, r.variant);
      return;
    }
    if (f.use_presenter) {
      r.active = false;
      SubmitPresenterCapture(r);
      return;
    }
    // Bounded, so a capture that never completes does not block later requests.
    if (!f.retry || ++r.tries > 120) r.active = false;
  }

  void OpenUrl(const std::string& url) const {
    if (opt.open_url) {
      opt.open_url(url);
      return;
    }
#ifdef RCOMP_REXGLUE_HAVE_SDL_OPENURL
    SDL_OpenURL(url.c_str());
#endif
  }
};

// Pairing and status dialog -------------------------------------------------

class PairDialog final : public rex::ui::ImGuiDialog {
 public:
  PairDialog(rex::ui::ImGuiDrawer* drawer, Companion::Impl* owner) : ImGuiDialog(drawer), owner_(owner) {}

  void Detach() { owner_ = nullptr; }
  void RequestClose() { Close(); }

 protected:
  void OnClose() override {
    if (owner_) owner_->dialog = nullptr;
  }

  void OnDraw(ImGuiIO& io) override {
    rex::ui::SetNextWindowFittedSize(io, 380.0f, 520.0f);
    bool open = true;
    s_ = owner_ ? owner_->CurrentStrings() : Strings{};
    const std::string title = s_.title + "###rcomp_companion";
    if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse)) {
      DrawBody();
    }
    ImGui::End();
    if (!open) Close();
  }

 private:
  void DrawBody() {
    rcomp_status st{};
    rcomp_pair_info pi{};
    if (rcomp_get_status(&st) != RCOMP_OK || rcomp_pair_get(&pi) != RCOMP_OK) {
      ImGui::TextUnformatted(s_.not_running.c_str());
      return;
    }
    if (st.paired) {
      Text(Subst(s_.paired_as, {{"user", pi.user_name[0] ? pi.user_name : s_.unknown_user}}));
      Text(st.online ? s_.server_online : s_.server_offline);
      if (st.last_sync > 0) {
        const long ago = static_cast<long>(std::time(nullptr) - st.last_sync);
        Text(Subst(s_.last_sync, {{"n", std::to_string(ago < 0 ? 0L : ago)}}));
      } else {
        Text(s_.last_sync_never);
      }
      if (st.auto_left >= 0 || st.manual_left >= 0)
        Text(Subst(s_.shots_left, {{"auto", std::to_string(st.auto_left)}, {"manual", std::to_string(st.manual_left)}}));
      Text(Subst(s_.shots_pending, {{"n", std::to_string(st.pending_shots)}}));
      if (st.last_error[0]) Wrapped(Subst(s_.last_error, {{"error", st.last_error}}));
      ImGui::Spacing();
      if (ImGui::Button(WithId(s_.unpair, "unpair"))) rcomp_unpair();
      return;
    }

    switch (pi.state) {
      case RCOMP_PAIR_PENDING:
        if (!pi.code[0]) {
          Text(s_.contacting);
        } else {
          DrawPending(pi);
        }
        if (ImGui::Button(WithId(s_.cancel, "cancel"))) rcomp_unpair();
        return;
      case RCOMP_PAIR_EXPIRED:
        Text(s_.expired);
        break;
      case RCOMP_PAIR_ERROR:
        Wrapped(Subst(s_.unreachable, {{"error", st.last_error}}));
        break;
      default:
        Wrapped(s_.intro);
        break;
    }
    if (ImGui::Button(WithId(s_.pair, "pair"))) rcomp_pair_begin();
  }

  void DrawPending(const rcomp_pair_info& pi) {
    if (qr_url_ != pi.url) {
      qr_url_ = pi.url;
      qr_.assign(177 * 177, 0);
      if (rcomp_qr_encode(pi.url, qr_.data(), 177, &qr_size_) != RCOMP_OK) qr_size_ = 0;
    }
#if defined(__ANDROID__)
    // The browser is on this device, so a QR code would be pointless.
    Wrapped(s_.open_hint);
    if (owner_ && ImGui::Button(WithId(s_.open_link, "open_link"), ImVec2(-FLT_MIN, 0.0f))) owner_->OpenUrl(pi.url);
    DrawCode(pi);
#else
    Wrapped(s_.scan_hint);
    DrawQr();
    DrawCode(pi);
    // For people who pair from a browser on the same PC.
#ifdef RCOMP_REXGLUE_HAVE_SDL_OPENURL
    const bool offer_open = true;
#else
    const bool offer_open = static_cast<bool>(owner_ && owner_->opt.open_url);
#endif
    if (offer_open && owner_ && ImGui::Button(WithId(s_.open_link, "open_link"))) owner_->OpenUrl(pi.url);
#endif
  }

  void DrawCode(const rcomp_pair_info& pi) {
    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextUnformatted(pi.code);
    ImGui::SetWindowFontScale(1.0f);
    Text(Subst(s_.expires_in, {{"n", std::to_string(pi.expires_in)}}));
  }

  void DrawQr() {
    if (qr_size_ <= 0) return;
    const int quiet = 4;
    const int cells = qr_size_ + 2 * quiet;
    const float avail = std::min(ImGui::GetContentRegionAvail().x, 260.0f);
    const float cell = std::max(1.0f, std::floor(avail / static_cast<float>(cells)));
    const float side = cell * static_cast<float>(cells);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(origin, ImVec2(origin.x + side, origin.y + side), IM_COL32(255, 255, 255, 255));
    for (int y = 0; y < qr_size_; y++) {
      for (int x = 0; x < qr_size_; x++) {
        if (!qr_[static_cast<size_t>(y * qr_size_ + x)]) continue;
        const ImVec2 a(origin.x + cell * static_cast<float>(x + quiet), origin.y + cell * static_cast<float>(y + quiet));
        dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), IM_COL32(0, 0, 0, 255));
      }
    }
    ImGui::Dummy(ImVec2(side, side));
  }

  static void Text(const std::string& t) { ImGui::TextUnformatted(t.c_str()); }
  static void Wrapped(const std::string& t) { ImGui::TextWrapped("%s", t.c_str()); }
  // Fixed ids keep widget state across language changes.
  static const char* WithId(const std::string& text, const char* id) {
    thread_local std::string label;
    label = text + "##" + id;
    return label.c_str();
  }

  Companion::Impl* owner_;
  Strings s_;
  std::string qr_url_;
  std::vector<uint8_t> qr_;
  int qr_size_ = 0;
};

// Companion -------------------------------------------------------------------

Companion::Companion(Options options) : impl_(std::make_unique<Impl>()) {
  impl_->strings = options.strings;
  impl_->opt = std::move(options);
}

void Companion::SetStrings(const Strings& strings) {
  std::lock_guard lock(impl_->strings_mu);
  impl_->strings = strings;
}

Companion::~Companion() { OnShutdown(); }

void Companion::OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) {
  Impl& d = *impl_;
  d.drawer = drawer;
  if (!d.EnsureInit()) return;
  auto register_bind = [&](const char* name, const std::string& key, const char* desc, std::function<void()> cb) {
    if (!key.empty()) rex::ui::RegisterBind(name, key, desc, std::move(cb));
  };
  register_bind(kBindShot, d.opt.bind_screenshot_key, d.opt.strings.bind_screenshot.c_str(), [this] { RequestManualScreenshot(); });
  register_bind(kBindShotPad, d.opt.bind_screenshot_pad, d.opt.strings.bind_screenshot_pad.c_str(),
                [this] { RequestManualScreenshot(); });
  register_bind(kBindDialog, d.opt.bind_dialog_key, d.opt.strings.bind_dialog.c_str(), [this] { ToggleDialog(); });
}

void Companion::OnModuleLaunched(rex::Runtime* runtime) {
  Impl& d = *impl_;
  d.runtime = runtime;
  if (!d.EnsureInit()) return;
  auto* mgr = d.Manager();
  if (!mgr) return;
  {
    std::lock_guard lock(d.ach_mu);
    d.baseline_pending = true;
  }
  d.listener = mgr->RegisterUnlockCallback([&d](const rex::system::AchievementEvent& e) { d.OnUnlockEvent(e); });
  d.DefineAndMirrorAll(*mgr);
  {
    // Everything unlocked right now is the baseline.
    std::lock_guard lock(d.ach_mu);
    d.seen.clear();
    for (const auto& a : mgr->ListAchievements())
      if (d.Mirrored(a.id) && mgr->IsUnlocked(a.id)) d.seen.insert(a.id);
    d.baseline_pending = false;
  }
}

void Companion::OnFrame() {
  Impl& d = *impl_;
  if (!d.inited || d.shut_down) return;
  d.PollAchievements();
  d.ServeCaptureRequest();
}

void Companion::ResetAchievementBaseline() {
  Impl& d = *impl_;
  std::lock_guard lock(d.ach_mu);
  d.next_poll = {};
  auto* mgr = d.Manager();
  if (d.opt.poll_achievements || !mgr) {
    d.baseline_pending = true;  // the next poll rebuilds the set without shooting
    return;
  }
  d.seen.clear();  // no poll to do it: rebuild right away
  for (const auto& a : mgr->ListAchievements())
    if (d.Mirrored(a.id) && mgr->IsUnlocked(a.id)) d.seen.insert(a.id);
}

void Companion::ToggleDialog() {
  Impl& d = *impl_;
  if (!d.drawer || !d.inited) return;
  if (d.dialog) {
    d.dialog->RequestClose();
  } else {
    d.dialog = new PairDialog(d.drawer, &d);  // retained by the drawer until closed
  }
}

void Companion::RequestManualScreenshot() {
  if (impl_->inited) rcomp_request_screenshot(RCOMP_SHOT_MANUAL, "manual", "");
}

void Companion::OnShutdown() {
  Impl& d = *impl_;
  if (d.shut_down) return;
  d.shut_down = true;
  if (d.dialog) {
    d.dialog->Detach();
    d.dialog->RequestClose();
    d.dialog = nullptr;
  }
  if (d.inited) {
    rex::ui::UnregisterBind(kBindShot);
    rex::ui::UnregisterBind(kBindShotPad);
    rex::ui::UnregisterBind(kBindDialog);
    if (d.listener) {
      if (auto* mgr = d.Manager()) mgr->UnregisterCallback(d.listener);
    }
    rcomp_shutdown();
    d.cancel.Cancel();  // aborts a request that outlived the 2 s flush budget
    d.StopWatchdog();
  }
}

}  // namespace rcomp::rexglue
