#pragma once

#include <array>
#include <span>
#include <string_view>

#include "core/types.hpp"
#include "game/patch_abi.hpp"

namespace gz::game {

struct LinkPath {
  u32 global = 0;
  u32 member = 0;
};

struct LockStore {
  u32 off = 0;
  u32 original = 0;
  u32 bit = 0;
};

// X and Y share one stp instruction; patched to single-register stores when one axis is held.
struct LockPair {
  u32 off = 0;
  u32 original = 0;  // stp d0, d1, [x23, #0x10]
  u32 x_held = 0;    // str d1, [x23, #0x18] (Y only)
  u32 y_held = 0;    // str d0, [x23, #0x10] (X only)
};

// Relocatable main offsets for one supported game build (program 0400486024DEC000).
// Every u32 offset must be non-zero unless explicitly listed in `absent` (checked at compile time!).
// TODO(PORT_TODO PT-13): Replace raw u32 + string-matched `absent` + manual validate_build()
// with strong ReqOff (non-default-constructible consteval non-zero) and OptOff (std::optional<u32>)
// types so forgetting a field or misspelling an absent name is impossible.
struct BuildOffsets {
  std::string_view version;
  std::string_view build_id;
  u32 revision = 0;
  std::string_view absent;  // space-separated field names intentionally absent in this build

  u32 nnmain = 0;
  u32 mod0 = 0;
  u32 cave_start = 0;
  u32 cave_end = 0;
  u32 hook_slot = 0;
  u32 lock_slot = 0;
  const LockPair* pair = nullptr;
  std::span<const LockStore> stores{};

  u32 frame_site = 0;
  u32 gd_unlock = 0;
  u32 gd_mgr_ptr = 0;
  u32 gd_getint = 0;
  u32 gd_setint = 0;
  u32 vt_int_field = 0;
  u32 vt_bool_type = 0;
  u32 vt_float_type = 0;
  u32 vt_enum_type = 0;

  u32 pouch_mgr_ptr = 0;
  u32 pouch_add = 0;
  u32 pouch_notify = 0;
  u32 pouch_notify_ptr = 0;
  u32 pouch_remove = 0;
  u32 equip_slot_fn = 0;
  u32 equip_all_fn = 0;
  u32 vt_equip = 0;
  u32 vt_equip_owner = 0;

  u32 ui_mgr_ptr = 0;
  u32 vt_dpad = 0;
  u32 vt_hud = 0;
  u32 vt_map_screen = 0;

  u32 event_mgr_ptr = 0;
  u32 actor_handle_entry = 0;
  u32 event_req_starter_mtx = 0;
  u32 event_req_ctor = 0;
  u32 event_req_submit = 0;
  u32 event_req_sub_dtor = 0;
  u32 event_req_sub_vt = 0;

  u32 vt_linkobj = 0;
  u32 vt_param = 0;
  u32 disp_ptr = 0;
  u32 camera_ptr = 0;
  u32 frame_counter = 0;
  u32 actor_mgr_ptr = 0;
  u32 vt_life = 0;

  u32 vt_cct_property = 0;
  u32 vt_cct_body = 0;
  u32 vt_rigid_body = 0;
  u32 cct_force_no_hit = 0;
  u32 cct_set_position = 0;
  u32 cct_set_velocity = 0;
  u32 phive_mgr_ptr = 0;

  u32 scene_mgr_ptr = 0;
  u32 vt_autosave = 0;
  u32 vt_safety_mgr = 0;
  u32 hs_hit_vt = 0;
  u32 safety_search = 0;
  u32 abyss_check = 0;
  u32 trail_site = 0;
  u32 trail_slot = 0;

  u32 voxel_mgr_ptr = 0;
  u32 voxel_formats = 0;
  u32 phive_raycast = 0;
  u32 vt_raycast_hit = 0;
  u32 vt_raycast_filter = 0;

  u32 event_state_ptr = 0;
  u32 event_flows = 0;
  u32 ragdoll_controller = 0;

  u32 caption_mgr_ptr = 0;
  u32 caption_empty = 0;
  u32 caption_request = 0;
  u32 caption_update = 0;
  u32 caption_empty_entry = 0;
  u32 vt_load_list = 0;
  u32 load_list_hide_rows = 0;
  u32 vt_save_load_confirm = 0;

  u32 challenge_mgr_ptr = 0;
  u32 challenge_set_step = 0;
  u32 gd_request_save = 0;
  u32 gd_request_load = 0;

  u32 wm_ptr = 0;
  u32 wm_set_time = 0;
  u32 wm_on_save = 0;
  u32 wm_on_load = 0;

  u32 navi_scene_ptr = 0;
  u32 navi_get = 0;
  u32 navi_on_load = 0;

  u32 player_camera_holder = 0;
  u32 player_camera_component = 0;
  u32 player_camera_state = 0;
  u32 player_camera_snap = 0;
  u32 player_camera_arrive = 0;
  u32 player_nayru_reset = 0;

  u32 vt_warp_mgr = 0;
  u32 warp_mgr_place = 0;
  u32 challenge_select_saved = 0;

  u32 actor_force_set_pos = 0;
  u32 actor_request_delete = 0;
  u32 preactor_update_flags = 0;

  u32 global_random_ptr = 0;
  u32 vt_timer_mgr = 0;
  u32 vt_minigame_mgr = 0;

  u32 link_velocity = 0;
  u32 player_zr_item = 0;
  u32 player_held_kind = 0;
  u32 player_lock_state = 0;
  u32 player_on_ground = 0;
  u32 player_actions_1 = 0;
  u32 player_actions_2 = 0;
  u32 player_actions_3 = 0;
  u32 action_main_slot = 0;
  u32 action_weapon_slot = 0;
  u32 action_id = 0;

  u32 gd_set_string16 = 0;
  u32 death_request = 0;
  u32 actor_delete = 0;
  u32 actor_create_mgr_ptr = 0;
  u32 actor_create = 0;
  u32 actor_handle_take = 0;
  u32 actor_handle_cancel = 0;
  u32 actor_handle_release = 0;
  u32 owned_horse_mgr_get = 0;
  u32 owned_horse_register = 0;

  u32 guard_param = 0;
  u32 guard_alert_mode = 0;
  u32 guard_in_dark = 0;
  u32 guard_on_duty = 0;
  u32 guard_los_range = 0;
  u32 guard_los_below = 0;
  u32 guard_los_above = 0;
  u32 guard_los_angle = 0;
  u32 bone_find = 0;

  u32 door_close_node_vtable = 0;
  u32 frame_counter_node_vtable = 0;
  u32 generic_counter_node_vtable = 0;
  u32 pause_mgr_ptr = 0;

  u32 ui_screen_name = 0;
  u32 msgdlg_state = 0;
  u32 msgdlg_cursor = 0;
  u32 msgdlg_message = 0;
  u32 ui_screen_phase = 0;

  u32 actor_link_set = 0;
  u32 lifter_drop = 0;
  u32 lifter_force_lift = 0;
  u32 player_lift_anim = 0;
  u32 bsa_set_action_verb = 0;
  u32 ai_controller_update = 0;
  u32 aal_system_ptr = 0;

  std::array<LinkPath, 5> link_paths{};
};

// Compile-time completeness validator (replaces Makefile's awk z64hd_fields.h generator).
constexpr bool is_named_absent(std::string_view absent, std::string_view name) noexcept {
  usize pos = 0;
  while (pos < absent.size()) {
    while (pos < absent.size() && absent[pos] == ' ')
      ++pos;
    usize end = pos;
    while (end < absent.size() && absent[end] != ' ')
      ++end;
    // TODO(PORT_TODO PT-02): Replace .substr() with non-throwing sv_slice.
    if (absent.substr(pos, end - pos) == name)
      return true;
    pos = end;
  }
  return false;
}

consteval bool validate_build(const BuildOffsets& b) noexcept {
  auto req = [&](u32 val, std::string_view name) constexpr noexcept {
    return val != 0 || is_named_absent(b.absent, name);
  };

  if (b.version.empty() || b.build_id.empty() || b.revision == 0)
    return false;
  if (!b.pair && !is_named_absent(b.absent, "pair"))
    return false;
  if (b.stores.empty() && !is_named_absent(b.absent, "stores"))
    return false;
  for (const auto& lp : b.link_paths) {
    if ((lp.global == 0 || lp.member == 0) && !is_named_absent(b.absent, "link_paths"))
      return false;
  }

  return req(b.nnmain, "nnmain") && req(b.mod0, "mod0") && req(b.cave_start, "cave_start") &&
         req(b.cave_end, "cave_end") && req(b.hook_slot, "hook_slot") && req(b.lock_slot, "lock_slot") &&
         req(b.frame_site, "frame_site") && req(b.gd_unlock, "gd_unlock") && req(b.gd_mgr_ptr, "gd_mgr_ptr") &&
         req(b.gd_getint, "gd_getint") && req(b.gd_setint, "gd_setint") && req(b.vt_int_field, "vt_int_field") &&
         req(b.vt_bool_type, "vt_bool_type") && req(b.vt_float_type, "vt_float_type") &&
         req(b.vt_enum_type, "vt_enum_type") && req(b.pouch_mgr_ptr, "pouch_mgr_ptr") &&
         req(b.pouch_add, "pouch_add") && req(b.pouch_notify, "pouch_notify") &&
         req(b.pouch_notify_ptr, "pouch_notify_ptr") && req(b.pouch_remove, "pouch_remove") &&
         req(b.equip_slot_fn, "equip_slot_fn") && req(b.equip_all_fn, "equip_all_fn") &&
         req(b.vt_equip, "vt_equip") && req(b.vt_equip_owner, "vt_equip_owner") &&
         req(b.ui_mgr_ptr, "ui_mgr_ptr") && req(b.vt_dpad, "vt_dpad") && req(b.vt_hud, "vt_hud") &&
         req(b.vt_map_screen, "vt_map_screen") && req(b.event_mgr_ptr, "event_mgr_ptr") &&
         req(b.actor_handle_entry, "actor_handle_entry") &&
         req(b.event_req_starter_mtx, "event_req_starter_mtx") && req(b.event_req_ctor, "event_req_ctor") &&
         req(b.event_req_submit, "event_req_submit") && req(b.event_req_sub_dtor, "event_req_sub_dtor") &&
         req(b.event_req_sub_vt, "event_req_sub_vt") && req(b.vt_linkobj, "vt_linkobj") &&
         req(b.vt_param, "vt_param") && req(b.disp_ptr, "disp_ptr") && req(b.camera_ptr, "camera_ptr") &&
         req(b.frame_counter, "frame_counter") && req(b.actor_mgr_ptr, "actor_mgr_ptr") &&
         req(b.vt_life, "vt_life") && req(b.vt_cct_property, "vt_cct_property") &&
         req(b.vt_cct_body, "vt_cct_body") && req(b.vt_rigid_body, "vt_rigid_body") &&
         req(b.cct_force_no_hit, "cct_force_no_hit") && req(b.cct_set_position, "cct_set_position") &&
         req(b.cct_set_velocity, "cct_set_velocity") && req(b.phive_mgr_ptr, "phive_mgr_ptr") &&
         req(b.scene_mgr_ptr, "scene_mgr_ptr") && req(b.vt_autosave, "vt_autosave") &&
         req(b.vt_safety_mgr, "vt_safety_mgr") && req(b.hs_hit_vt, "hs_hit_vt") &&
         req(b.safety_search, "safety_search") && req(b.abyss_check, "abyss_check") &&
         req(b.trail_site, "trail_site") && req(b.trail_slot, "trail_slot") &&
         req(b.voxel_mgr_ptr, "voxel_mgr_ptr") && req(b.voxel_formats, "voxel_formats") &&
         req(b.phive_raycast, "phive_raycast") && req(b.vt_raycast_hit, "vt_raycast_hit") &&
         req(b.vt_raycast_filter, "vt_raycast_filter") && req(b.event_state_ptr, "event_state_ptr") &&
         req(b.event_flows, "event_flows") && req(b.ragdoll_controller, "ragdoll_controller") &&
         req(b.caption_mgr_ptr, "caption_mgr_ptr") && req(b.caption_empty, "caption_empty") &&
         req(b.caption_request, "caption_request") && req(b.caption_update, "caption_update") &&
         req(b.caption_empty_entry, "caption_empty_entry") && req(b.vt_load_list, "vt_load_list") &&
         req(b.load_list_hide_rows, "load_list_hide_rows") &&
         req(b.vt_save_load_confirm, "vt_save_load_confirm") &&
         req(b.challenge_mgr_ptr, "challenge_mgr_ptr") && req(b.challenge_set_step, "challenge_set_step") &&
         req(b.gd_request_save, "gd_request_save") && req(b.gd_request_load, "gd_request_load") &&
         req(b.wm_ptr, "wm_ptr") && req(b.wm_set_time, "wm_set_time") && req(b.wm_on_save, "wm_on_save") &&
         req(b.wm_on_load, "wm_on_load") && req(b.navi_scene_ptr, "navi_scene_ptr") &&
         req(b.navi_get, "navi_get") && req(b.navi_on_load, "navi_on_load") &&
         req(b.player_camera_holder, "player_camera_holder") &&
         req(b.player_camera_component, "player_camera_component") &&
         req(b.player_camera_state, "player_camera_state") &&
         req(b.player_camera_snap, "player_camera_snap") &&
         req(b.player_camera_arrive, "player_camera_arrive") &&
         req(b.player_nayru_reset, "player_nayru_reset") && req(b.vt_warp_mgr, "vt_warp_mgr") &&
         req(b.warp_mgr_place, "warp_mgr_place") && req(b.challenge_select_saved, "challenge_select_saved") &&
         req(b.actor_force_set_pos, "actor_force_set_pos") &&
         req(b.actor_request_delete, "actor_request_delete") &&
         req(b.preactor_update_flags, "preactor_update_flags") &&
         req(b.global_random_ptr, "global_random_ptr") && req(b.vt_timer_mgr, "vt_timer_mgr") &&
         req(b.vt_minigame_mgr, "vt_minigame_mgr") && req(b.link_velocity, "link_velocity") &&
         req(b.player_zr_item, "player_zr_item") && req(b.player_held_kind, "player_held_kind") &&
         req(b.player_lock_state, "player_lock_state") && req(b.player_on_ground, "player_on_ground") &&
         req(b.player_actions_1, "player_actions_1") && req(b.player_actions_2, "player_actions_2") &&
         req(b.player_actions_3, "player_actions_3") && req(b.action_main_slot, "action_main_slot") &&
         req(b.action_weapon_slot, "action_weapon_slot") && req(b.action_id, "action_id") &&
         req(b.gd_set_string16, "gd_set_string16") && req(b.death_request, "death_request") &&
         req(b.actor_delete, "actor_delete") && req(b.actor_create_mgr_ptr, "actor_create_mgr_ptr") &&
         req(b.actor_create, "actor_create") && req(b.actor_handle_take, "actor_handle_take") &&
         req(b.actor_handle_cancel, "actor_handle_cancel") &&
         req(b.actor_handle_release, "actor_handle_release") &&
         req(b.owned_horse_mgr_get, "owned_horse_mgr_get") &&
         req(b.owned_horse_register, "owned_horse_register") && req(b.guard_param, "guard_param") &&
         req(b.guard_alert_mode, "guard_alert_mode") && req(b.guard_in_dark, "guard_in_dark") &&
         req(b.guard_on_duty, "guard_on_duty") && req(b.guard_los_range, "guard_los_range") &&
         req(b.guard_los_below, "guard_los_below") && req(b.guard_los_above, "guard_los_above") &&
         req(b.guard_los_angle, "guard_los_angle") && req(b.bone_find, "bone_find") &&
         req(b.door_close_node_vtable, "door_close_node_vtable") &&
         req(b.frame_counter_node_vtable, "frame_counter_node_vtable") &&
         req(b.generic_counter_node_vtable, "generic_counter_node_vtable") &&
         req(b.pause_mgr_ptr, "pause_mgr_ptr") && req(b.ui_screen_name, "ui_screen_name") &&
         req(b.msgdlg_state, "msgdlg_state") && req(b.msgdlg_cursor, "msgdlg_cursor") &&
         req(b.msgdlg_message, "msgdlg_message") && req(b.ui_screen_phase, "ui_screen_phase") &&
         req(b.actor_link_set, "actor_link_set") && req(b.lifter_drop, "lifter_drop") &&
         req(b.lifter_force_lift, "lifter_force_lift") && req(b.player_lift_anim, "player_lift_anim") &&
         req(b.bsa_set_action_verb, "bsa_set_action_verb") &&
         req(b.ai_controller_update, "ai_controller_update") && req(b.aal_system_ptr, "aal_system_ptr");
}

}  // namespace gz::game
