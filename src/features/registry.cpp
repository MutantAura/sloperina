#include "app/feature.hpp"

#include <array>

#include "features/debug/actors_menu.hpp"
#include "features/debug/cuccotest.hpp"
#include "features/debug/debuginfo.hpp"
#include "features/debug/divetest.hpp"
#include "features/debug/flaglog.hpp"
#include "features/debug/frametrace.hpp"
#include "features/debug/freecam.hpp"
#include "features/debug/memview.hpp"
#include "features/debug/physdump.hpp"
#include "features/debug/placer.hpp"
#include "features/link/age.hpp"
#include "features/link/cheats.hpp"
#include "features/link/hsstore.hpp"
#include "features/link/lank.hpp"
#include "features/link/levitate.hpp"
#include "features/link/link_menu.hpp"
#include "features/link/lock.hpp"
#include "features/link/position.hpp"
#include "features/link/ragdoll.hpp"
#include "features/link/remake.hpp"
#include "features/link/title.hpp"
#include "features/link/tpose.hpp"
#include "features/saves/memfile.hpp"
#include "features/saves/savebackup.hpp"
#include "features/scene/eventskip.hpp"
#include "features/scene/quests.hpp"
#include "features/scene/timeofday.hpp"
#include "features/scene/warp.hpp"
#include "features/views/airwall.hpp"
#include "features/views/drownview.hpp"
#include "features/views/enemyhp.hpp"
#include "features/views/guardview.hpp"
#include "features/views/hitview.hpp"
#include "features/views/interactview.hpp"
#include "features/views/markers.hpp"
#include "features/views/savepos.hpp"
#include "features/views/trail.hpp"
#include "features/views/voidmap.hpp"
#include "features/views/watches.hpp"

namespace gz::app {

// Single central bolt-on feature registry (zero .init_array, zero heap allocation).
std::span<Feature* const> feature_registry() noexcept {
  static constinit std::array<Feature*, 39> list{};
  static constinit bool init = false;
  if (!init) {
    // Ordered to match master's exact menu item & submenu sequence.
    list[0] = &features::cheats_feature();
    list[1] = &features::inventory_feature();
    list[2] = &features::watches_feature();
    list[3] = &features::warp_feature();
    list[4] = &features::eventskip_feature();
    list[5] = &features::timeofday_feature();
    list[6] = &features::placer_feature();
    list[7] = &features::lock_feature();
    list[8] = &features::position_feature();
    list[9] = &features::levitate_feature();
    list[10] = &features::ragdoll_feature();
    list[11] = &features::tpose_feature();
    list[12] = &features::hsstore_feature();
    list[13] = &features::age_feature();
    list[14] = &features::remake_feature();
    list[15] = &features::lank_feature();
    list[16] = &features::memfile_feature();
    list[17] = &features::savebackup_feature();
    list[18] = &features::airwall_feature();
    list[19] = &features::guardview_feature();
    list[20] = &features::interactview_feature();
    list[21] = &features::hitview_feature();
    list[22] = &features::voidmap_feature();
    list[23] = &features::savepos_feature();
    list[24] = &features::enemyhp_feature();
    list[25] = &features::drownview_feature();
    list[26] = &features::trail_feature();
    list[27] = &features::freecam_feature();
    list[28] = &features::actors_menu_feature();
    list[29] = &features::markers_feature();
    list[30] = &features::divetest_feature();
    list[31] = &features::cuccotest_feature();
    list[32] = &features::debuginfo_feature();
    list[33] = &features::memview_feature();
    list[34] = &features::flaglog_feature();
    list[35] = &features::quests_feature();
    list[36] = &features::title_feature();
    list[37] = &features::frametrace_feature();
    list[38] = &features::physdump_feature();
    init = true;
  }
  return list;
}

}  // namespace gz::app
