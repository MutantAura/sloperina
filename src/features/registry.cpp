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
#include "features/debug/voidphase.hpp"
#include "features/link/age.hpp"
#include "features/link/cheats.hpp"
#include "features/link/hsstore.hpp"
#include "features/link/lank.hpp"
#include "features/link/levitate.hpp"
#include "features/link/link_menu.hpp"
#include "features/link/position.hpp"
#include "features/link/ragdoll.hpp"
#include "features/link/title.hpp"
#include "features/saves/memfile.hpp"
#include "features/saves/savebackup.hpp"
#include "features/scene/quests.hpp"
#include "features/scene/scene.hpp"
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

namespace {

// Registration order defines the menu item & submenu sequence.
constinit const std::array<Feature*, 36> kRegistry{
    &features::g_cheats,
    &features::g_inventory,
    &features::g_watches,
    &features::g_warp,
    &features::g_scene,
    &features::g_placer,
    &features::g_position,
    &features::g_levitate,
    &features::g_ragdoll,
    &features::g_hsstore,
    &features::g_age,
    &features::g_lank,
    &features::g_memfile,
    &features::g_savebackup,
    &features::g_airwall,
    &features::g_guardview,
    &features::g_interactview,
    &features::g_hitview,
    &features::g_voidmap,
    &features::g_savepos,
    &features::g_enemyhp,
    &features::g_drownview,
    &features::g_trail,
    &features::g_freecam,
    &features::g_actors_menu,
    &features::g_markers,
    &features::g_divetest,
    &features::g_cuccotest,
    &features::g_voidphase,
    &features::g_debuginfo,
    &features::g_memview,
    &features::g_flaglog,
    &features::g_quests,
    &features::g_title,
    &features::g_frametrace,
    &features::g_physdump,
};

using K = FrameStepKind;

// The frame's order: the actor browser right after the menu; the views
// before the air walls draw what they found; levitate before position (a position load's settle
// hold is counted from the next frame) and both before the locks; return to title right after the
// warp, before event skip and the memfiles; cheats and the inventory after every feature; the
// settings, the log and the flag log's second pass after them. Of the last four only the memory
// viewer has frame work (its arrow kept on its row).
// Only the cucco test and the flag log have end-of-frame work.
constinit const std::array<FrameStep, 38> kFrameOrder{{
    {K::Frame, &features::g_actors_menu},
    {K::Frame, &features::g_placer},
    {K::Frame, &features::g_voidmap},
    {K::Frame, &features::g_guardview},
    {K::Frame, &features::g_interactview},
    {K::Frame, &features::g_hitview},
    {K::Frame, &features::g_drownview},
    {K::Frame, &features::g_trail},
    {K::Frame, &features::g_airwall},
    {K::Frame, &features::g_enemyhp},
    {K::Frame, &features::g_debuginfo},
    {K::Frame, &features::g_watches},
    {K::Frame, &features::g_levitate},
    {K::Frame, &features::g_savepos},
    {K::Frame, &features::g_hsstore},
    {K::Frame, &features::g_ragdoll},
    {K::Frame, &features::g_position},
    {K::Frame, &features::g_freecam},
    {K::Frame, &features::g_divetest},
    {K::Frame, &features::g_cuccotest},
    {K::FrameEnd, &features::g_cuccotest},
    {K::Frame, &features::g_voidphase},
    {K::Frame, &features::g_warp},
    {K::Frame, &features::g_title},
    {K::Frame, &features::g_scene},
    {K::Frame, &features::g_age},
    {K::Frame, &features::g_lank},
    {K::GamePatch},
    {K::Frame, &features::g_memfile},
    {K::Frame, &features::g_cheats},
    {K::Frame, &features::g_inventory},
    {K::Jobs},
    {K::GameImage},
    {K::Settings},
    {K::Frame, &features::g_markers},
    {K::LogFlush},
    {K::FrameEnd, &features::g_flaglog},
    {K::Frame, &features::g_savebackup},
}};

constinit const std::array<FeatureVerb, 46> kFeatureVerbs{{
    feature_verb("spawn", &features::g_actors_menu, &features::ActorsMenuFeature::remote_spawn),
    feature_verb("flaglog", &features::g_flaglog, &features::FlagLogFeature::remote_flaglog),
    feature_verb("frametrace", &features::g_frametrace, &features::FrameTraceFeature::remote_frametrace),
    feature_verb("rtlist", &features::g_frametrace, &features::FrameTraceFeature::remote_rtlist),
    feature_verb("freecam", &features::g_freecam, &features::FreecamFeature::remote_freecam),
    feature_verb("memview", &features::g_memview, &features::MemViewFeature::remote_memview),
    feature_verb("physdump", &features::g_physdump, &features::PhysDumpFeature::remote_physdump),
    feature_verb("placer", &features::g_placer, &features::PlacerFeature::remote_placer),
    feature_verb("age", &features::g_age, &features::AgeFeature::remote_age),
    feature_verb("reload", &features::g_age, &features::AgeFeature::remote_reload),
    feature_verb("cheat", &features::g_cheats, &features::CheatsFeature::remote_cheat),
    feature_verb("hsstore", &features::g_hsstore, &features::HsStoreFeature::remote_hsstore),
    feature_verb("lank", &features::g_lank, &features::LankFeature::remote_lank),
    feature_verb("levitate", &features::g_levitate, &features::LevitateFeature::remote_levitate),
    feature_verb("give", &features::g_inventory, &features::InventoryFeature::remote_give),
    feature_verb("remove", &features::g_inventory, &features::InventoryFeature::remote_remove),
    feature_verb("equip", &features::g_inventory, &features::InventoryFeature::remote_equip),
    feature_verb("button", &features::g_inventory, &features::InventoryFeature::remote_button),
    feature_verb("pos", &features::g_position, &features::PositionFeature::remote_pos),
    feature_verb("place", &features::g_position, &features::PositionFeature::remote_place),
    feature_verb("lock", &features::g_position, &features::PositionFeature::remote_lock),
    feature_verb("ragdoll", &features::g_ragdoll, &features::RagdollFeature::remote_ragdoll),
    feature_verb("tpose", &features::g_ragdoll, &features::RagdollFeature::remote_tpose),
    feature_verb("title", &features::g_title, &features::TitleFeature::remote_title),
    feature_verb("memfile", &features::g_memfile, &features::MemfileFeature::remote_memfile),
    feature_verb("savebackup", &features::g_savebackup, &features::SaveBackupFeature::remote_savebackup),
    feature_verb("quest", &features::g_quests, &features::QuestsFeature::remote_quest),
    feature_verb("eventskip", &features::g_scene, &features::SceneFeature::remote_eventskip),
    feature_verb("skip", &features::g_scene, &features::SceneFeature::remote_eventskip),
    feature_verb("time", &features::g_scene, &features::SceneFeature::remote_time),
    feature_verb("warp", &features::g_warp, &features::WarpFeature::remote_warp),
    feature_verb("airwalls", &features::g_airwall, &features::AirwallFeature::remote_airwalls),
    feature_verb("drown", &features::g_drownview, &features::DrownViewFeature::remote_drown),
    feature_verb("aidump", &features::g_drownview, &features::DrownViewFeature::remote_aidump),
    feature_verb("enemyhp", &features::g_enemyhp, &features::EnemyHpFeature::remote_enemyhp),
    feature_verb("guardview", &features::g_guardview, &features::GuardViewFeature::remote_guardview),
    feature_verb("hitview", &features::g_hitview, &features::HitViewFeature::remote_hitview),
    feature_verb("hitparts", &features::g_hitview, &features::HitViewFeature::remote_hitparts),
    feature_verb("hitlist", &features::g_hitview, &features::HitViewFeature::remote_hitlist),
    feature_verb("doortimer", &features::g_interactview, &features::InteractViewFeature::remote_doortimer),
    feature_verb("interactview", &features::g_interactview, &features::InteractViewFeature::remote_interactview),
    feature_verb("markers", &features::g_markers, &features::MarkersFeature::remote_markers),
    feature_verb("voidmap", &features::g_voidmap, &features::VoidMapFeature::remote_voidmap),
    feature_verb("watch", &features::g_watches, &features::WatchesFeature::remote_watch),
    feature_verb("watches", &features::g_watches, &features::WatchesFeature::remote_watches),
    feature_verb("timer", &features::g_watches, &features::WatchesFeature::remote_timer),
}};

}  // namespace

std::span<Feature* const> feature_registry() noexcept { return kRegistry; }

std::span<const FeatureVerb> feature_verbs() noexcept { return kFeatureVerbs; }

std::span<const FrameStep> frame_order() noexcept { return kFrameOrder; }

}  // namespace gz::app
