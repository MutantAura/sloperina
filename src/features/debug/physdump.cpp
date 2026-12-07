#include "features/debug/physdump.hpp"

#include <array>
#include <cstdio>

#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "platform/fs.hpp"

namespace gz::features {

namespace {

constinit PhysDumpFeature g_physdump{};

}  // namespace

PhysDumpFeature& physdump_feature() noexcept { return g_physdump; }

bool PhysDumpFeature::dump(std::string_view name) noexcept {
  auto& fs = platform::sd_fs();
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir("ootgz:/sloperinaGZ/dump");

  FixedString<128> path{};
  path.append("ootgz:/sloperinaGZ/dump/");
  path.append(name.empty() ? std::string_view{"scene"} : name);
  path.append(".phd");

  FixedVec<game::ActorInfo, 128> actors{};
  (void)game::collect_actors(actors);

  std::array<char, 4096> buf{};
  usize pos = 0;
  auto write_line = [&](std::string_view s) {
    if (pos + s.size() >= buf.size())
      return;
    for (char c : s)
      buf[pos++] = c;
  };

  write_line("# sloperinaGZ physdump\n");
  if (auto lp = game::link_drawn_pos(); lp.has_value()) {
    std::array<char, 96> l{};
    const int n = std::snprintf(l.data(), l.size(), "link %.3f %.3f %.3f\n",
                                static_cast<double>(lp->x), static_cast<double>(lp->y),
                                static_cast<double>(lp->z));
    if (n > 0)
      write_line({l.data(), static_cast<usize>(n)});
  }
  for (usize i = 0; i < actors.size(); ++i) {
    std::array<char, 128> l{};
    const int n = std::snprintf(l.data(), l.size(), "actor %s %.3f %.3f %.3f\n",
                                actors[i].name.c_str(), static_cast<double>(actors[i].pos.x),
                                static_cast<double>(actors[i].pos.y),
                                static_cast<double>(actors[i].pos.z));
    if (n > 0)
      write_line({l.data(), static_cast<usize>(n)});
  }
  return fs.write_file(path.view(), {reinterpret_cast<const u8*>(buf.data()), pos}).has_value();
}

void PhysDumpFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.action("dump physics (.phd)", [this]() noexcept { (void)dump("scene"); });
  });
}

bool PhysDumpFeature::on_remote(std::string_view cmd, std::string_view args,
                                StringSink& out) noexcept {
  if (cmd != "physdump")
    return false;
  out.append(dump(args) ? "ok" : "err");
  return true;
}

}  // namespace gz::features
