#include "render/gpu/gpu_context.hpp"

#include "render/scene_depth.hpp"

namespace gz::render::gpu {

void emit_overlay3d_gpu(const Overlay3DList& ov, i32 tex_w, i32 tex_h) noexcept {
  if (!ov.has_camera)
    return;

  // Reserve ~600 quads for menu/watches/input-display UI drawn afterwards.
  constexpr usize kOverlayQuadBudget = kFrameQuads > 640u ? (kFrameQuads - 640u) : 512u;
  const f32 sw = static_cast<f32>(tex_w);
  const f32 sh = static_cast<f32>(tex_h);
  const f32 px_scale = sh / 1080.0f;

  // 1. 3D translucent triangles (voidmap cells, guard cones, hitbox fills), near-plane clipped.
  constexpr f32 kNearW = 0.05f;
  auto to_screen = [&](const Vec4& c) -> Vec2 {
    const f32 inv = 1.0f / c.w;
    return {(c.x * inv * 0.5f + 0.5f) * sw, (0.5f - c.y * inv * 0.5f) * sh};
  };
  const bool layered = scene_depth_active();
  const bool behind_link = link_depth_active();
  if (layered)
    set_world_view(ov.view_proj);
  auto push_soft_tri = [&](Vec3 a, Vec3 b, Vec3 c, GpuColor col) noexcept {
    const Vec4 v[3] = {
        ov.view_proj.mul({a.x, a.y, a.z, 1.0f}),
        ov.view_proj.mul({b.x, b.y, b.z, 1.0f}),
        ov.view_proj.mul({c.x, c.y, c.z, 1.0f}),
    };
    Vec4 poly[4]{};
    int n_out = 0;
    for (int i = 0; i < 3; ++i) {
      const Vec4& cur = v[i];
      const Vec4& nxt = v[(i + 1) % 3];
      const bool cur_in = cur.w >= kNearW;
      const bool nxt_in = nxt.w >= kNearW;
      if (cur_in && n_out < 4)
        poly[n_out++] = cur;
      if (cur_in != nxt_in && n_out < 4) {
        const f32 t = (kNearW - cur.w) / (nxt.w - cur.w);
        poly[n_out++] = {
            cur.x + (nxt.x - cur.x) * t,
            cur.y + (nxt.y - cur.y) * t,
            cur.z + (nxt.z - cur.z) * t,
            kNearW,
        };
      }
    }
    if (n_out < 3)
      return;
    const Vec2 p0 = to_screen(poly[0]);
    const Vec2 p1 = to_screen(poly[1]);
    const Vec2 p2 = to_screen(poly[2]);
    auto outside = [&](const Vec2& a, const Vec2& b, const Vec2& c) {
      return (a.x < -64.0f && b.x < -64.0f && c.x < -64.0f) ||
             (a.x > sw + 64.0f && b.x > sw + 64.0f && c.x > sw + 64.0f) ||
             (a.y < -64.0f && b.y < -64.0f && c.y < -64.0f) ||
             (a.y > sh + 64.0f && b.y > sh + 64.0f && c.y > sh + 64.0f);
    };
    if (!outside(p0, p1, p2))
      push_tri_2d(p0.x, p0.y, p1.x, p1.y, p2.x, p2.y, col);
    if (n_out == 4) {
      const Vec2 p3 = to_screen(poly[3]);
      if (!outside(p0, p2, p3))
        push_tri_2d(p0.x, p0.y, p2.x, p2.y, p3.x, p3.y, col);
    }
  };
  for (const auto& tr : ov.tris) {
    if (quad_count() + 2u >= kOverlayQuadBudget)
      break;
    GpuColor col = rgba_to_gpu(tr.rgba);
    col.a *= ov.fade * (tr.hit ? ov.hit_fade : 1.0f);
    if (col.a <= 0.0f)
      continue;
    if (tr.depth_test ? layered : behind_link) {
      push_world_face(tr.a, tr.b - tr.a, tr.c - tr.a, !tr.parallelogram, col, tr.depth_test);
      continue;
    }
    if (!tr.parallelogram) {
      push_soft_tri(tr.a, tr.b, tr.c, col);
      continue;
    }
    const Vec3 far_corner = tr.b + tr.c - tr.a;
    push_soft_tri(tr.a, tr.b, far_corner, col);
    push_soft_tri(tr.a, far_corner, tr.c, col);
  }

  // 2. 3D lines (smooth rotated anti-aliased GPU quads, matching master overlayui.c): full alpha
  // within kFadeFrom metres, fading to kFadeTo over kFadeOver; the first kMaxGlows get a glow.
  constexpr f32 kFadeFrom = 15.0f;
  constexpr f32 kFadeOver = 45.0f;
  constexpr f32 kFadeTo = 0.45f;
  constexpr usize kMaxGlows = 500;
  constexpr f32 kGlowScale = 9.0f / 2.4f;
  constexpr f32 kGlowAlpha = 0.22f;
  usize n_glows = 0;
  // Scene depth of a point `ahead` units in front, moved nearer by a margin: a wide one for lines
  // the scenery hides (they lie on surfaces), a narrow one for lines only Link hides.
  const auto& vp = ov.view_proj.m;
  const f32 depth_a = vp[2][0] * vp[3][0] + vp[2][1] * vp[3][1] + vp[2][2] * vp[3][2];
  const f32 depth_b = vp[2][3] - depth_a * vp[3][3];
  auto line_depth = [&](f32 ahead, bool scene) noexcept {
    const f32 margin = scene ? 0.30f + 0.01f * ahead : 0.03f + 0.003f * ahead;
    const f32 nearer = ahead - margin;
    return nearer < 0.01f ? 0.0f : clampf(depth_a + depth_b / nearer, 0.0f, 1.0f);
  };
  for (const auto& ln : ov.lines) {
    if (quad_count() + 2u >= kOverlayQuadBudget)
      break;
    auto proj = clip_and_project_line(ov.view_proj, ln.a, ln.b, tex_w, tex_h);
    if (!proj.has_value())
      continue;
    if ((proj->a.x < -64.0f && proj->b.x < -64.0f) ||
        (proj->a.x > sw + 64.0f && proj->b.x > sw + 64.0f) ||
        (proj->a.y < -64.0f && proj->b.y < -64.0f) ||
        (proj->a.y > sh + 64.0f && proj->b.y > sh + 64.0f)) {
      continue;
    }
    const f32 w = (ln.width > 0.5f ? ln.width : 2.2f) * px_scale;
    GpuColor col = rgba_to_gpu(ln.rgba);
    f32 far = (proj->near - kFadeFrom) / kFadeOver;
    far = far < 0.0f ? 0.0f : (far > 1.0f ? 1.0f : far);
    col.a *= (1.0f - (1.0f - kFadeTo) * far) * ov.fade * (ln.hit ? ov.hit_fade : 1.0f);
    if (col.a <= 0.0f)
      continue;
    const bool tested = ln.depth_test ? layered : behind_link;
    const f32 da = tested ? line_depth(proj->wa, ln.depth_test) : 0.0f;
    const f32 db = tested ? line_depth(proj->wb, ln.depth_test) : 0.0f;
    auto draw = [&](f32 width, GpuColor c) noexcept {
      if (tested)
        push_line_tested(proj->a.x, proj->a.y, da, proj->b.x, proj->b.y, db, width, c,
                         ln.depth_test);
      else
        push_line(proj->a.x, proj->a.y, proj->b.x, proj->b.y, width, c);
    };
    if (n_glows < kMaxGlows && quad_count() + 2u < kOverlayQuadBudget) {
      GpuColor glow = col;
      glow.a *= kGlowAlpha;
      draw(w * kGlowScale, glow);
      ++n_glows;
    }
    draw(w, col);
  }

  // 3. Floating enemy HP bars (master overlayui.c style + scene_depth 4-probe occlusion).
  const u64 now = platform::monotonic_ticks();
  struct ProjectedBar {
    usize idx = 0;
    f32 sx = 0.0f;
    f32 sy = 0.0f;
    f32 dist = 0.0f;
  };
  ProjectedBar pbars[kMaxOverlayBars]{};
  usize n_pbars = 0;
  DepthBarProbe depth_probes[64]{};
  usize n_probes = 0;
  const Vec3 cam_fwd{ov.view_proj.m[3][0], ov.view_proj.m[3][1], ov.view_proj.m[3][2]};

  for (usize i = 0; i < ov.bars.size() && n_pbars < kMaxOverlayBars; ++i) {
    const auto& bar = ov.bars[i];
    const Vec4 c = ov.view_proj.mul({bar.world_pos.x, bar.world_pos.y, bar.world_pos.z, 1.0f});
    if (c.w < 0.05f)
      continue;
    const f32 inv_w = 1.0f / c.w;
    const f32 sx = (c.x * inv_w * 0.5f + 0.5f);
    const f32 sy = (0.5f - c.y * inv_w * 0.5f);
    if (sx < -0.05f || sx > 1.05f || sy < -0.05f || sy > 1.05f)
      continue;
    pbars[n_pbars++] = ProjectedBar{i, sx, sy, c.w};

    // Emit 4 depth probes along the enemy's body (25%, 50%, 75%, 100% height) for scene occlusion.
    if (!bar.xray && bar.id != 0) {
      constexpr f32 kHiddenM = 0.5f;
      constexpr f32 kHiddenShare = 0.04f;
      for (int k = 1; k <= 4 && n_probes < 64u; ++k) {
        const f32 f = static_cast<f32>(k) * 0.25f;
        const Vec3 up{
            bar.base_pos.x + (bar.world_pos.x - bar.base_pos.x) * f,
            bar.base_pos.y + (bar.world_pos.y - bar.base_pos.y) * f,
            bar.base_pos.z + (bar.world_pos.z - bar.base_pos.z) * f,
        };
        const Vec4 pc = ov.view_proj.mul({up.x, up.y, up.z, 1.0f});
        if (pc.w < 0.05f)
          continue;
        const f32 psx = (pc.x / pc.w) * 0.5f + 0.5f;
        const f32 psy = 0.5f - (pc.y / pc.w) * 0.5f;
        if (psx < 0.0f || psx > 1.0f || psy < 0.0f || psy > 1.0f)
          continue;
        const f32 margin = kHiddenM + kHiddenShare * pc.w;
        const Vec3 shifted{up.x - cam_fwd.x * margin, up.y - cam_fwd.y * margin,
                           up.z - cam_fwd.z * margin};
        const Vec4 sc = ov.view_proj.mul({shifted.x, shifted.y, shifted.z, 1.0f});
        const f32 ref_d = sc.w > 0.01f ? clampf(sc.z / sc.w, 0.0f, 1.0f) : 0.0f;
        depth_probes[n_probes++] = DepthBarProbe{bar.id, psx, psy, ref_d, pc.w};
      }
    }
  }
  scene_depth_ask_bars({depth_probes, n_probes});

  // Sort back-to-front (farthest first).
  for (usize i = 1; i < n_pbars; ++i) {
    const ProjectedBar key = pbars[i];
    usize j = i;
    while (j > 0 && pbars[j - 1].dist < key.dist) {
      pbars[j] = pbars[j - 1];
      --j;
    }
    pbars[j] = key;
  }

  const u64 freq = platform::tick_frequency();
  const u64 pulse_period = freq > 0 ? (freq * 6u / 5u) : 1u;
  const f32 pulse_t = static_cast<f32>(now % pulse_period) / static_cast<f32>(pulse_period);
  const f32 low_glow = 1.25f - 0.25f * (2.0f * (pulse_t < 0.5f ? pulse_t : 1.0f - pulse_t));

  for (usize i = 0; i < n_pbars; ++i) {
    if (quad_count() + 24u >= kOverlayQuadBudget)
      break;
    const auto& bar = ov.bars[pbars[i].idx];
    const uptr bar_id = bar.id != 0 ? bar.id : static_cast<uptr>(bar.probe_slot + 1);
    const f32 occ = (bar.xray ? 1.0f : scene_depth_bar_alpha(bar_id, now)) * ov.fade;
    if (occ <= 0.004f)
      continue;

    // Master dimensions (1080p ref): BAR_W=120, BAR_ASPECT=21/160 (~15.75px high), whole-pixel snapped.
    const f32 bw = 120.0f * px_scale;
    const f32 bh = bw * (21.0f / 160.0f);
    const f32 cx = static_cast<f32>(static_cast<i32>(pbars[i].sx * sw + 0.5f));
    const f32 x = static_cast<f32>(static_cast<i32>(cx - bw * 0.5f + 0.5f));
    const f32 y = static_cast<f32>(static_cast<i32>(pbars[i].sy * sh - bh + 0.5f));
    const f32 rim_t = (bh * 0.12f) > 1.0f ? (bh * 0.12f) : 1.0f;
    const f32 inset = bh * 0.17f;
    const f32 fx = x + inset;
    const f32 fy = y + inset;
    const f32 fw = bw - 2.0f * inset;
    const f32 fh = bh - 2.0f * inset;

    // Soft drop shadow behind meter.
    push_rect(x - 3.0f * px_scale, y - 2.5f * px_scale, bw + 6.0f * px_scale,
              bh + 5.0f * px_scale, GpuColor{0.0f, 0.0f, 0.0f, 0.42f * occ});
    // Dark grainy track (master track = {0.16, 0.13, 0.11, 0.92}).
    push_rect(x, y, bw, bh, GpuColor{0.16f, 0.13f, 0.11f, 0.92f * occ});

    const f32 hp = clampf(bar.hp_frac, 0.0f, 1.0f);
    const f32 trail = clampf(bar.trail_frac, 0.0f, 1.0f);
    // Pale gold draining damage trail (master {0.96, 0.86, 0.62}).
    if (trail > hp) {
      push_rect(fx + fw * hp, fy, fw * (trail - hp), fh,
                GpuColor{0.96f, 0.86f, 0.62f, 0.95f * occ});
    }
    // Red health fill (master {0.82, 0.17, 0.13}, pulsing gently below 25%).
    if (hp > 0.0f) {
      const f32 g = hp < 0.25f ? low_glow : 1.0f;
      push_rect(fx, fy, fw * hp, fh,
                GpuColor{clampf(0.82f * g, 0.0f, 1.0f), clampf(0.17f * g, 0.0f, 1.0f),
                         clampf(0.13f * g, 0.0f, 1.0f), occ});
    }
    // Segment dividers (master segments).
    if (bar.max_hp > 1 && bar.max_hp <= 16) {
      const GpuColor div_c{0.12f, 0.09f, 0.07f, 0.55f * occ};
      for (i32 s = 1; s < bar.max_hp; ++s) {
        const f32 sx_div = fx + fw * (static_cast<f32>(s) / static_cast<f32>(bar.max_hp));
        push_rect(sx_div, fy, 1.0f * px_scale, fh, div_c);
      }
    }
    // Warm cream/gold border frame (master rim = {0.93, 0.88, 0.76, 1}).
    const GpuColor rim{0.93f, 0.88f, 0.76f, occ};
    push_rect_outline(x, y, bw, bh, rim_t, rim);

    // Number plate above bar (master plate = {0.07, 0.06, 0.05, 0.88}, plate_rim = {0.93, 0.84, 0.58, 0.9}).
    if (!bar.label.empty()) {
      const i32 lpx = static_cast<i32>(15.0f * px_scale + 0.5f);
      const i32 use_px = lpx > 10 ? lpx : 10;
      const f32 tw = measure_text(bar.label.view(), FontFace::Bold, use_px);
      const f32 ph = 22.0f * px_scale;
      const f32 pw = tw + ph * 0.9f;
      const f32 plx = static_cast<f32>(static_cast<i32>(cx - pw * 0.5f + 0.5f));
      const f32 ply = static_cast<f32>(static_cast<i32>(y - 5.0f * px_scale - ph + 0.5f));
      const f32 pr_t = 1.2f * px_scale > 1.0f ? 1.2f * px_scale : 1.0f;
      push_rect(plx, ply, pw, ph, GpuColor{0.07f, 0.06f, 0.05f, 0.88f * occ});
      const GpuColor prim{0.93f, 0.84f, 0.58f, 0.90f * occ};
      push_rect_outline(plx, ply, pw, ph, pr_t, prim);
      const f32 tx = static_cast<f32>(static_cast<i32>(cx - tw * 0.5f + 0.5f));
      const f32 ty = static_cast<f32>(
          static_cast<i32>(ply + (ph - static_cast<f32>(use_px)) * 0.5f + 0.5f));
      push_text(tx, ty, bar.label.view(), FontFace::Bold, use_px, GpuColor{1.0f, 1.0f, 1.0f, occ});
    }
  }

  // 4. 3D world labels.
  for (const auto& lbl : ov.labels) {
    if (quad_count() + 24u >= kOverlayQuadBudget)
      break;
    auto p = project_world_point(ov.view_proj, lbl.pos, tex_w, tex_h);
    if (!p.has_value())
      continue;
    if (p->x < -120.0f || p->x > sw + 120.0f || p->y < -60.0f || p->y > sh + 60.0f)
      continue;
    const i32 lpx = static_cast<i32>(18.0f * px_scale + 0.5f);
    GpuColor col = rgba_to_gpu(lbl.rgba);
    col.a *= ov.fade;
    push_text(p->x, p->y, lbl.text.view(), FontFace::Regular, lpx > 12 ? lpx : 12, col);
  }
}


}  // namespace gz::render::gpu
