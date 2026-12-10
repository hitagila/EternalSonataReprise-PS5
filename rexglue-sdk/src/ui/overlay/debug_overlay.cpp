/**
 * @file        ui/overlay/debug_overlay.cpp
 *
 * @brief       Debug overlay implementation. See debug_overlay.h for details.
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */
#include <rex/ui/overlay/debug_overlay.h>
#include <rex/platform.h>
#include <rex/ui/ui_text.h>
#include <rex/version.h>
#include <imgui.h>
#if REX_PLATFORM_PS5
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <rex/logging.h>

// libkernel. Weak, so a console whose libkernel does not give a title one of
// these leaves it null (and the overlay says n/a) instead of a call to 0.
extern "C" int sceKernelGetCpuTemperature(int* celsius) __attribute__((weak));
extern "C" int sceKernelGetSocSensorTemperature(int sensor, int* celsius) __attribute__((weak));
extern "C" uint64_t sceKernelGetCpuFrequency(void) __attribute__((weak));
#endif
#ifdef REXGLUE_ENABLE_PERF_COUNTERS
#include <rex/perf/counter.h>
#include <cinttypes>
#endif

namespace rex::ui {

DebugOverlayDialog::DebugOverlayDialog(ImGuiDrawer* imgui_drawer, FrameStatsProvider stats_provider,
                                       DetailProvider detail_provider)
    : ImGuiDialog(imgui_drawer),
      stats_provider_(std::move(stats_provider)),
      detail_provider_(std::move(detail_provider)) {}

DebugOverlayDialog::~DebugOverlayDialog() {}

void DebugOverlayDialog::OnDraw(ImGuiIO& io) {
  ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
#ifdef REXGLUE_ENABLE_PERF_COUNTERS
  ImGui::SetNextWindowSize(ImVec2(280, 360), ImGuiCond_FirstUseEver);
#else
  ImGui::SetNextWindowSize(ImVec2(220, 160), ImGuiCond_FirstUseEver);
#endif
  ImGui::SetNextWindowBgAlpha(0.5f);
#if REX_PLATFORM_PS5
  // Sized to what it shows: the temperature lines did not fit the fixed size.
  constexpr ImGuiWindowFlags kDebugWindowFlags =
      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;
#else
  constexpr ImGuiWindowFlags kDebugWindowFlags = ImGuiWindowFlags_NoCollapse;
#endif
  if (ImGui::Begin(UiLabel("debug_title", "Debug", "overlay_debug").c_str(), nullptr,
                   kDebugWindowFlags)) {
#if REX_PLATFORM_PS5
    {
      // Read once a second: they are system calls, and a degree does not move
      // faster than that.
      static auto next_read = std::chrono::steady_clock::time_point{};
      static int cpu_c = -1, soc_c = -1;
      static double cpu_ghz = 0.0;
      const auto now = std::chrono::steady_clock::now();
      if (now >= next_read) {
        next_read = now + std::chrono::seconds(1);
        int t = 0;
        cpu_c = (sceKernelGetCpuTemperature && sceKernelGetCpuTemperature(&t) == 0) ? t : -1;
        soc_c = (sceKernelGetSocSensorTemperature && sceKernelGetSocSensorTemperature(0, &t) == 0)
                    ? t
                    : -1;
        cpu_ghz = sceKernelGetCpuFrequency ? double(sceKernelGetCpuFrequency()) / 1e9 : 0.0;
        // A title is refused these readings. A helper payload sent to elfldr
        // (es-tempd.elf, not part of this build) writes them here once a second.
        if (cpu_c < 0 || soc_c < 0 || cpu_ghz <= 0.1) {
          if (FILE* f = std::fopen("/data/eternalsonata/ps5-temps.txt", "r")) {
            int c = -1, s = -1;
            long mhz = 0, stamp = 0;
            if (std::fscanf(f, "%d %d %ld %ld", &c, &s, &mhz, &stamp) == 4 &&
                std::labs(long(std::time(nullptr)) - stamp) <= 5) {
              if (cpu_c < 0) cpu_c = c;
              if (soc_c < 0) soc_c = s;
              if (cpu_ghz <= 0.1) cpu_ghz = double(mhz) / 1000.0;
            }
            std::fclose(f);
          }
        }
        static bool logged = false;
        if (!logged) {
          logged = true;
          REXLOG_INFO("debug overlay: CPU {} C, SoC {} C, CPU clock {:.2f} GHz (imports {} {} {})",
                      cpu_c, soc_c, cpu_ghz, sceKernelGetCpuTemperature != nullptr,
                      sceKernelGetSocSensorTemperature != nullptr,
                      sceKernelGetCpuFrequency != nullptr);
        }
      }
      if (cpu_c >= 0) {
        ImGui::Text("CPU: %d C", cpu_c);
      } else {
        ImGui::TextUnformatted("CPU: n/a");
      }
      ImGui::SameLine(110);
      if (soc_c >= 0) {
        ImGui::Text("SoC: %d C", soc_c);
      } else {
        ImGui::TextUnformatted("SoC: n/a");
      }
      if (cpu_ghz > 0.1) {
        ImGui::Text("CPU clock: %.2f GHz", cpu_ghz);
      }
      if (cpu_c < 0 && soc_c < 0) {
        ImGui::TextDisabled("(send es-tempd.elf for temps)");
      }
      ImGui::Separator();
    }
#endif
    ImGui::Text("%s", UiTextFormat("debug_host", "Host: %.1f FPS (%.2f ms)", io.Framerate,
                                   io.Framerate > 0.0f ? 1000.0f / io.Framerate : 0.0f)
                          .c_str());
    host_fps_history_[host_fps_history_idx_] = io.Framerate;
    host_fps_history_idx_ = (host_fps_history_idx_ + 1) % kFpsHistorySize;
    ImGui::PlotLines("##hostfps", host_fps_history_.data(), static_cast<int>(kFpsHistorySize),
                     static_cast<int>(host_fps_history_idx_), UiText("debug_host_fps", "Host FPS"),
                     0.0f, 150.0f, ImVec2(200, 40));

    if (stats_provider_) {
      auto stats = stats_provider_();
      if (stats.frame_count > 0) {
        ImGui::Text("%s", UiTextFormat("debug_guest", "Guest: %.1f FPS (%.2f ms)", stats.fps,
                                       stats.frame_time_ms)
                              .c_str());
        guest_fps_history_[guest_fps_history_idx_] = static_cast<float>(stats.fps);
        guest_fps_history_idx_ = (guest_fps_history_idx_ + 1) % kFpsHistorySize;
        ImGui::PlotLines("##guestfps", guest_fps_history_.data(), static_cast<int>(kFpsHistorySize),
                         static_cast<int>(guest_fps_history_idx_),
                         UiText("debug_guest_fps", "Guest FPS"), 0.0f, 150.0f, ImVec2(200, 40));
      }
    }


    if (detail_provider_) {
      ImGui::Separator();
      detail_provider_();
    }
#ifdef REXGLUE_ENABLE_PERF_COUNTERS
    if (show_perf_counters_) {
      ImGui::Separator();

      // Frame time graph
      auto ft_us = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kFrameTimeUs);
      float ft_ms = static_cast<float>(ft_us) / 1000.0f;
      frame_time_history_[frame_history_idx_] = ft_ms;
      frame_history_idx_ = (frame_history_idx_ + 1) % kFrameHistorySize;
      ImGui::PlotLines("##ft", frame_time_history_.data(), kFrameHistorySize,
                       static_cast<int>(frame_history_idx_), UiText("debug_frame_ms", "Frame (ms)"),
                       0.0f, 50.0f, ImVec2(200, 40));

      // GPU
      ImGui::Text("Draw: %" PRId64 "  Stalls: %" PRId64 "  Verts: %" PRId64,
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kDrawCalls),
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kCommandBufferStalls),
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kVerticesProcessed));

      // Audio
      ImGui::Text("XMA: %" PRId64 "  Lat: %.1fms  BufQ: %" PRId64,
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kXmaFramesDecoded),
                  static_cast<float>(
                      rex::perf::GetSnapshotCounter(rex::perf::CounterId::kAudioFrameLatencyUs)) /
                      1000.0f,
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kBufferQueueDepth));

      // Dispatch
      ImGui::Text("Dispatch: %" PRId64 "  IRQ: %" PRId64,
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kFunctionsDispatched),
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kInterruptDispatches));

      // Threading
      ImGui::Text("Threads: %" PRId64 "  APC: %" PRId64 "  Contention: %" PRId64,
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kActiveThreads),
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kApcQueueDepth),
                  rex::perf::GetSnapshotCounter(rex::perf::CounterId::kCriticalRegionContentions));

      // Caches
      auto tex_h = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kTextureCacheHits);
      auto tex_m = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kTextureCacheMisses);
      auto pip_h = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kPipelineCacheHits);
      auto pip_m = rex::perf::GetSnapshotCounter(rex::perf::CounterId::kPipelineCacheMisses);
      ImGui::Text("TexCache: %" PRId64 "/%" PRId64 "  PipeCache: %" PRId64 "/%" PRId64, tex_h,
                  tex_h + tex_m, pip_h, pip_h + pip_m);
    }
#endif
  }
  ImGui::End();

#if !REX_PLATFORM_PS5  // not on the PS5's TV
  // Build stamp watermark -- centered near bottom of screen
  auto text_size = ImGui::CalcTextSize(REXGLUE_BUILD_STAMP);
  float padding = ImGui::GetStyle().WindowPadding.x * 2.0f;
  float bottom_offset = io.DisplaySize.y * 0.03f;
  ImGui::SetNextWindowPos(ImVec2((io.DisplaySize.x - text_size.x - padding) * 0.5f,
                                 io.DisplaySize.y - text_size.y - bottom_offset));
  ImGui::SetNextWindowSize(ImVec2(0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, imgui_drawer()->style().debug.muted_text);
  if (ImGui::Begin("##watermark", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                       ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted(REXGLUE_BUILD_STAMP);
  }
  ImGui::End();
  ImGui::PopStyleColor();
#endif
}

}  // namespace rex::ui
