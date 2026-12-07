#include "features/debug/frametrace.hpp"

#include <cstdio>

#include "app/ui/builder.hpp"
#include "platform/fs.hpp"
#include "platform/log.hpp"
#include "render/nvn_hook.hpp"

namespace gz::features {

namespace {

constinit FrameTraceFeature g_frametrace{};

constinit u32 g_rt_events = 0;
constinit u32 g_draw_events = 0;
constinit u32 g_submit_events = 0;

void on_set_rt(render::NvnCommandBuffer*, int, render::NvnTexture* const*,
               const render::NvnTexture*) noexcept {
  ++g_rt_events;
}

void on_draw(render::NvnCommandBuffer*, u32, u32) noexcept { ++g_draw_events; }

void on_end_rec(render::NvnCommandBuffer*) noexcept {}

void on_submit(render::NvnQueue*, int) noexcept { ++g_submit_events; }

constexpr render::NvnTraceHooks kTraceHooks{
    .on_set_render_targets = on_set_rt,
    .on_draw = on_draw,
    .on_end_recording = on_end_rec,
    .on_queue_submit = on_submit,
};

}  // namespace

FrameTraceFeature& frametrace_feature() noexcept { return g_frametrace; }

void FrameTraceFeature::set_enabled(bool on) noexcept {
  enabled = on;
  render::nvn_set_trace_hooks(enabled ? &kTraceHooks : nullptr);
}

void FrameTraceFeature::capture_one_frame() noexcept {
  g_rt_events = 0;
  g_draw_events = 0;
  g_submit_events = 0;
  armed_ = true;
  set_enabled(true);
}

void FrameTraceFeature::flush_to_sd() noexcept {
  auto& fs = platform::sd_fs();
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir("ootgz:/sloperinaGZ/dump");
  std::array<char, 256> buf{};
  const int n = std::snprintf(buf.data(), buf.size(),
                              "frametrace: set_rt=%u draws=%u submits=%u\n", g_rt_events,
                              g_draw_events, g_submit_events);
  if (n > 0) {
    (void)fs.write_file("ootgz:/sloperinaGZ/dump/frametrace.txt",
                        {reinterpret_cast<const u8*>(buf.data()), static_cast<usize>(n)});
  }
}

void FrameTraceFeature::on_frame(bool /*menu_open*/) noexcept {
  if (armed_) {
    rt_count_ = g_rt_events;
    event_count_ = g_rt_events + g_draw_events + g_submit_events;
    flush_to_sd();
    armed_ = false;
  }
}

void FrameTraceFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.action("frame trace (dump)", [this]() noexcept { capture_one_frame(); });
  });
}

bool FrameTraceFeature::on_remote(std::string_view cmd, std::string_view args,
                                  StringSink& out) noexcept {
  if (cmd == "frametrace") {
    if (args == "off" || args == "0")
      set_enabled(false);
    else if (args == "on" || args == "1")
      set_enabled(true);
    else
      set_enabled(!enabled);
    if (enabled)
      armed_ = true;
    out.append(enabled ? "frametrace=on" : "frametrace=off");
    return true;
  }
  if (cmd == "rtlist") {
    out.append("rt=");
    out.append_int(static_cast<i64>(rt_count_));
    return true;
  }
  return false;
}

}  // namespace gz::features
