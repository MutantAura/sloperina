/* Cucco teleport trail: Link's path through the physics substeps of a Cucco teleport's pull (FINDINGS 9.51), drawn
 * with the air walls' lines until the next teleport.
 *
 * The patch sends the character integrator's store of a body's new position (main+0x18DF5EC in 1.1.1, 0x1899D8C in 1.0.0: stp d4, d3,
 * [x26, #0x10], x26 the hknpMotion, its position doubles at +0x10 and velocity floats at +0x4C, z x y) through a stub
 * that, while [main+trail_slot] holds a function, calls it with the motion and the new X, Y and Z (mkips.c's
 * trail_stub). That runs once per substep for every character body, maybe on a physics thread, so it does as
 * little as it can: the slot is empty (the stub skips the call) except while a switched-on Cucco (trail_own) fades
 * out or is hidden after drowning (before it's put back: the teleport; as the drown watches tell it, drownview.c)
 * and GRACE_FRAMES after. While it's set, trail_step returns at once for any other body and, until the pull starts,
 * for Link's too: the pull is his first substep in that window faster than TRIGGER_SPEED or longer than TRIGGER_STEP. From it, TRAIL_FRAMES game
 * frames are kept (frame_counter: the frames the game ran), each substep's start, end and velocity, then the slot is
 * emptied again. The trail stays drawn until the next. */
#include "trail.h"

#include <stdio.h>
#include <string.h>

#include "airwall.h"
#include "cct.h"
#include "drownview.h"
#include "enemyhp.h" /* actor_read, actor_instance_id, actor_find_instance, actors_near, actor_pack_name */
#include "lang.h"
#include "link.h"
#include "memfile.h" /* memfile_loading */
#include "ootgz_version.h"
#include "sys.h"
#include "z64hd.h"

#define TRAIL_FRAMES 8         /* frames kept from the pull's first */
#define TRIGGER_SPEED 50.0f    /* units/s: running is under 10, a teleport's pull hundreds */
#define MAX_STEPS 128          /* 5 substeps a frame at most, and the undone frames' again */
#define NODE_SIZE 0.06f        /* half a node cross's arm, metres */
#define JUMP_MIN 0.01          /* a step starting this far from where the last ended is drawn as a jump */

#define GRACE_FRAMES 30        /* armed while the cucco fades out and is hidden, and this many frames after */
#define TRIGGER_STEP 0.5       /* metres in one substep: the pull too (running moves a tenth of that) */
#define REBIND_FRAMES 60       /* frames after a memfile load to find a switched-on cucco again */
#define OWN_MAX 4

#define CONTACT_MIN 20.0f      /* units/s of velocity a contact takes away, at least, to be drawn (gravity is 0.3) */
#define DISC_R 0.08f           /* a contact disc's radius, metres */
#define DISC_SIDES 12
#define NORMAL_LEN 0.25f       /* the line out of a disc along its normal */
#define MAX_CONTACTS 32
#define TARGET_R 0.25f         /* the cucco diamond's half size, metres */

typedef struct {
  double from[3], to[3];
  float v[3];     /* the velocity it moved with */
  uint32_t frame; /* 0: the pull's first */
} step_t;

/* a bounce the steps show: the velocity changed between two steps of a frame (at the end of the first, on its
 * node). The normal is the effective one (several contacts at once blend), facing Link. A contact at a frame's start
 * can't be told: the velocity the frame asked for is already cleared here (motion+0x34 reads 0) */
typedef struct {
  int step;        /* the step it's on */
  float n[3];
  float in, out;   /* the velocity along the normal before and after */
  double at[3];    /* its node */
} contact_t;

enum { IDLE, ARMED, CAPTURING, DONE };

static bool hooked;
static step_t steps[MAX_STEPS];
static volatile int n_steps;
static int state = IDLE; /* the stub's and the game thread's: changed with __atomic */
static volatile uintptr_t armed_motion;   /* Link's hknpMotion */
static volatile uint32_t start_frame;     /* frame_counter() at the pull's first substep */
static uintptr_t slot_now;                /* what's in the slot */
static uintptr_t armed_cucco;             /* the cucco it armed for */
/* the cucco the kept capture is of (and its Banc InstanceId, to know it after a memfile load): it's drawn only while
 * that cucco's switch is on */
static uintptr_t capture_cucco;
static uint64_t capture_id;

/* --- what the hold pulls toward: the cucco's own Havok body ---------------------------------------------------
 * The teleport moves the cucco's physics body, not its actor (whose position the lifter keeps at Link's hands), and
 * the hold pulls the two bodies together (both move: Link toward it, it toward Link). The stub copies the cucco's
 * hknpBody position at each frame's first substep, as the solver left it. */
#define WORLD_BODY_BLOCKS 0x48  /* hknpWorld (hitview.c's) */
#define WORLD_BODY_CAPACITY 0x130
#define BODY_SIZE 0xC0u
#define BODIES_PER_BLOCK 42u
#define MAX_BODIES 20000u
#define BODY_POS 0x30           /* hknpBody: rotation columns (4 floats each) at +0x00, then the position */
#define BODY_MOTION 0x80
#define BODY_OWNER 0xB8
#define OWNER_ACTOR 0x108       /* phive's body: [+0x108]+8 */

static volatile uintptr_t cucco_body;     /* its hknpBody, the stub reads it */
static volatile uint32_t last_step_frame; /* the stub's: the capture frame it last copied the body on */
static float cucco_at[TRAIL_FRAMES + 1][3]; /* the stub's copies */
static volatile uint32_t bodies_ok;       /* bit f: frame f's copy is in */

static uintptr_t rd(uintptr_t p, size_t o)
{
  return p && !(p & 7) && sys_mapped(p + o, 8, SYS_PERM_R) ? sys_ptr(p + o) : 0;
}

static bool sane(float f) { return f == f && f < 1e7f && f > -1e7f; }

/* the cucco's own hknpBody: its first in the first world (it has two there, about 0.5 m apart, which move
 * together; the second world's are its sensors); the candidates go to the log */
static uintptr_t find_cucco_body(uintptr_t actor)
{
  uintptr_t found = 0;
  int shown = 0;
  for (int w = 0; w < 2; w++) {
    uintptr_t holder = sys_ptr(MAIN(z64hd_game->phive_mgr_ptr));
    uintptr_t world = rd(rd(rd(holder ? sys_ptr(holder) : 0, 0xC0), 0xC8 + (size_t)w * 8), 0xE0);
    uint32_t capacity = 0;
    if (!world || !sys_read32(world + WORLD_BODY_CAPACITY, &capacity) || capacity > MAX_BODIES)
      continue;
    uintptr_t blocks = rd(world, WORLD_BODY_BLOCKS);
    unsigned n_blocks = (capacity + BODIES_PER_BLOCK - 1) / BODIES_PER_BLOCK;
    if (!blocks || !sys_mapped(blocks, n_blocks * 8, SYS_PERM_R))
      continue;
    for (unsigned b = 0; b < n_blocks; b++) {
      uintptr_t block = sys_ptr(blocks + b * 8);
      if (!block || (block & 7) || !sys_mapped(block, BODIES_PER_BLOCK * BODY_SIZE, SYS_PERM_R))
        continue;
      for (unsigned i = 0; i < BODIES_PER_BLOCK && b * BODIES_PER_BLOCK + i < capacity; i++) {
        uintptr_t body = block + i * BODY_SIZE, owner = rd(body, BODY_OWNER);
        if (!owner || rd(rd(owner, OWNER_ACTOR), 8) != actor)
          continue;
        const float *p = (const float *)(body + BODY_POS);
        uint32_t motion = 0;
        sys_read32(body + BODY_MOTION, &motion);
        if (shown++ < 8)
          log_printf("trail: cucco body %#lx world %d motion %u at (%.3f, %.3f, %.3f)", (unsigned long)body, w,
                     (unsigned)motion, (double)p[0], (double)p[1], (double)p[2]);
        if (w == 0 && !found)
          found = body;
      }
    }
  }
  if (!found)
    log_printf("trail: cucco %#lx: no body found", (unsigned long)actor);
  return found;
}

/* the stub's, at each capture frame's first substep: the cucco's body as the solver left it */
static void copy_body(uint32_t f)
{
  uintptr_t c = cucco_body;
  if (f > TRAIL_FRAMES || !c || !sys_mapped(c + BODY_POS, 12, SYS_PERM_R))
    return;
  memcpy(cucco_at[f], (const void *)(c + BODY_POS), sizeof(cucco_at[f]));
  __atomic_or_fetch(&bodies_ok, 1u << f, __ATOMIC_RELEASE);
}
/* while armed (for the log when it disarms): the stub's calls, Link's of them, his fastest speed squared, and the
 * last other body's motion */
static volatile uint32_t n_calls, n_link;
static volatile float fastest2, longest2;
static volatile uintptr_t other_motion;

/* the stub's: every character body's every substep while the slot is set */
static void trail_step(uintptr_t motion, double x, double y, double z)
{
  n_calls++;
  if (motion != armed_motion || motion == 0) {
    other_motion = motion;
    return;
  }
  n_link++;
  int s = __atomic_load_n(&state, __ATOMIC_SEQ_CST);
  if (s != ARMED && s != CAPTURING)
    return;
  const volatile double *p = (const volatile double *)(motion + 0x10);
  const volatile float *v = (const volatile float *)(motion + 0x4C); /* z, x, y (the watcher's "got v") */
  float vx = v[1], vy = v[2], vz = v[0];
  if (s == ARMED) {
    float sp2 = vx * vx + vy * vy + vz * vz;
    double dx = x - p[0], dy = y - p[1], dz = z - p[2];
    float d2 = (float)(dx * dx + dy * dy + dz * dz);
    if (sp2 > fastest2)
      fastest2 = sp2;
    if (d2 > longest2)
      longest2 = d2;
    if (sp2 < TRIGGER_SPEED * TRIGGER_SPEED && d2 < TRIGGER_STEP * TRIGGER_STEP)
      return;
    start_frame = frame_counter(); /* before CAPTURING shows: the game thread ends a capture by it */
    int expected = ARMED;
    if (!__atomic_compare_exchange_n(&state, &expected, CAPTURING, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
      return; /* disarmed meanwhile */
    __atomic_store_n(&n_steps, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&bodies_ok, 0, __ATOMIC_RELEASE);
    last_step_frame = ~0u;
  }
  uint32_t f = frame_counter() - start_frame;
  if (f != last_step_frame) {
    last_step_frame = f;
    copy_body(f);
  }
  int i = n_steps;
  if (i >= MAX_STEPS)
    return;
  step_t *st = &steps[i];
  st->from[0] = p[0], st->from[1] = p[1], st->from[2] = p[2];
  st->to[0] = x, st->to[1] = y, st->to[2] = z;
  st->v[0] = vx, st->v[1] = vy, st->v[2] = vz;
  st->frame = f;
  __atomic_store_n(&n_steps, i + 1, __ATOMIC_RELEASE);
}

bool trail_available(void)
{
  return hooked;
}

void trail_init(void)
{
  if (!z64hd_game->trail_site || !z64hd_game->trail_slot)
    return;
  uintptr_t site = MAIN(z64hd_game->trail_site), stub = MAIN(z64hd_game->cave_start + OOTGZ_TRAIL_OFF);
  uint32_t insn;
  uint32_t branch = 0x14000000u | (uint32_t)(((intptr_t)(stub - site) >> 2) & 0x3FFFFFF);
  if (!sys_read32(site, &insn) || insn != branch) {
    log_printf("trail: the patch's trail site isn't patched (%#x): off", (unsigned)insn);
    return;
  }
  uintptr_t slot = MAIN(z64hd_game->trail_slot);
  if (!sys_mapped(slot, 8, SYS_PERM_R | SYS_PERM_W) || *(volatile uintptr_t *)slot != 0) {
    log_printf("trail: the trail slot is unavailable: off");
    return;
  }
  hooked = true;
  log_printf("trail: hook ready");
}

static void set_slot(uintptr_t fn)
{
  if (fn == slot_now)
    return;
  *(volatile uintptr_t *)MAIN(z64hd_game->trail_slot) = fn;
  slot_now = fn;
}

/* --- each cucco's own switch ------------------------------------------------------------------------------- */

typedef struct {
  uintptr_t actor; /* 0 while it's being found again after a memfile load */
  uint64_t id;
  char pack[64];
  int rebind;
} own_t;
static own_t own[OWN_MAX];
static int n_own;

bool trail_own(uintptr_t actor)
{
  for (int i = 0; actor && i < n_own; i++)
    if (own[i].actor == actor)
      return true;
  return false;
}

void trail_toggle(uintptr_t actor)
{
  if (!actor)
    return;
  for (int i = 0; i < n_own; i++)
    if (own[i].actor == actor) {
      own[i] = own[--n_own];
      log_printf("trail: %#lx off", (unsigned long)actor);
      return;
    }
  if (n_own == OWN_MAX)
    memmove(&own[0], &own[1], sizeof(own[0]) * --n_own);
  own_t *e = &own[n_own++];
  *e = (own_t){ .actor = actor };
  actor_instance_id(actor, &e->id);
  const char *pack = actor_pack_name(actor);
  if (pack && pack[0])
    snprintf(e->pack, sizeof(e->pack), "%s", pack);
  log_printf("trail: %#lx on%s", (unsigned long)actor, hooked ? "" : " (no hook in this game version or patch)");
}

static bool str_eq(const char *a, const char *b) /* (the sdk has no strcmp to import) */
{
  while (*a && *a == *b)
    a++, b++;
  return *a == *b;
}

static uintptr_t find_again(uint64_t id, const char *pack)
{
  if (id)
    return actor_find_instance(id);
  actor_near_t near_list[16];
  int n = pack[0] ? actors_near(15.0f, near_list, 16) : 0;
  for (int i = 0; i < n; i++) {
    const char *p = actor_pack_name(near_list[i].actor);
    if (p && str_eq(p, pack))
      return near_list[i].actor;
  }
  return 0;
}

/* drownview.c's: gone ones dropped, or found again after a memfile load */
static void keep_own(void)
{
  static bool was_loading;
  bool loading = memfile_loading(), in_load = loading || was_loading;
  actor_read_t a;
  for (int i = 0; i < n_own; i++) {
    if (own[i].actor) {
      if (!actor_read(own[i].actor, &a) || a.state >= 7u) {
        if (in_load && (own[i].id || own[i].pack[0])) {
          own[i].actor = 0;
          own[i].rebind = REBIND_FRAMES;
        } else {
          own[i--] = own[--n_own];
        }
      }
    } else if (!loading) {
      uintptr_t found = find_again(own[i].id, own[i].pack);
      if (found && drownview_kind(found) == DV_CUCCO) {
        own[i].actor = found;
        own[i].rebind = 0;
        log_printf("trail: rebound %#lx (id %#lx)", (unsigned long)found, (unsigned long)own[i].id);
      } else if (--own[i].rebind <= 0) {
        own[i--] = own[--n_own];
      }
    }
  }
  was_loading = loading;
}

static float root(float x) /* (the sdk exports no sqrtf: the CPU's own instruction) */
{
  float r;
  __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(x > 0 ? x : 0));
  return r;
}

static float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/* the contacts the first n steps show, into out; how many */
static int find_contacts(int n, contact_t *out, int max)
{
  int count = 0;
  for (int i = 0; i < n && count < max; i++) {
    const step_t *s = &steps[i];
    if (i + 1 < n && steps[i + 1].frame == s->frame) {
      const float *v2 = steps[i + 1].v;
      float dv[3] = { v2[0] - s->v[0], v2[1] - s->v[1], v2[2] - s->v[2] };
      float len = root(dot3(dv, dv));
      if (len >= CONTACT_MIN) {
        contact_t *c = &out[count++];
        *c = (contact_t){ .step = i };
        for (int k = 0; k < 3; k++)
          c->n[k] = dv[k] / len, c->at[k] = s->to[k];
        c->in = dot3(s->v, c->n);
        c->out = dot3(v2, c->n);
      }
    }
  }
  return count;
}

static void log_capture(void)
{
  int n = __atomic_load_n(&n_steps, __ATOMIC_ACQUIRE);
  log_printf("trail: %d substeps over %d frames", n, TRAIL_FRAMES);
  for (int i = 0; i < n; i++) {
    const step_t *s = &steps[i];
    log_printf("trail: F%u (%.3f, %.3f, %.3f) -> (%.3f, %.3f, %.3f) v (%.1f, %.1f, %.1f)", (unsigned)s->frame + 1,
               s->from[0], s->from[1], s->from[2], s->to[0], s->to[1], s->to[2], (double)s->v[0], (double)s->v[1],
               (double)s->v[2]);
  }
  /* the cucco's body at each frame's first substep */
  uint32_t ok = __atomic_load_n(&bodies_ok, __ATOMIC_ACQUIRE);
  for (int f = 0; f <= TRAIL_FRAMES; f++)
    if (ok & (1u << f))
      log_printf("trail: F%d cucco body (%.3f, %.3f, %.3f)", f + 1, (double)cucco_at[f][0], (double)cucco_at[f][1],
                 (double)cucco_at[f][2]);
  contact_t contacts[MAX_CONTACTS];
  int nc = find_contacts(n, contacts, MAX_CONTACTS);
  for (int i = 0; i < nc; i++) {
    const contact_t *c = &contacts[i];
    log_printf("trail: F%u bounce n (%.2f, %.2f, %.2f) at (%.3f, %.3f, %.3f): in %.1f/s, out %.1f/s (%.2f)",
                 (unsigned)steps[c->step].frame + 1, (double)c->n[0], (double)c->n[1], (double)c->n[2], c->at[0],
                 c->at[1], c->at[2], (double)-c->in, (double)c->out, c->in != 0 ? (double)(c->out / c->in) : 0.0);
  }
}

void trail_frame(void)
{
  if (!hooked)
    return;
  keep_own();
  static uint32_t last_frame;
  uint32_t frame = frame_counter();
  bool ran = frame != last_frame; /* a frame the game ran (not paused, not held by frame advance) */
  last_frame = frame;
  int s = __atomic_load_n(&state, __ATOMIC_SEQ_CST);
  static int last_logged = IDLE;
  if (s == CAPTURING && last_logged != CAPTURING) {
    capture_cucco = armed_cucco;
    capture_id = 0;
    actor_instance_id(armed_cucco, &capture_id);
  }
  if (s == CAPTURING && last_logged != CAPTURING)
    log_printf("trail: pull started (frame %u)", (unsigned)start_frame);
  last_logged = s;
  bool finished = false;
  if (s == CAPTURING && frame - start_frame >= TRAIL_FRAMES) {
    __atomic_store_n(&state, DONE, __ATOMIC_SEQ_CST); /* (only the game thread leaves CAPTURING) */
    s = DONE;
    finished = true;
    log_capture();
  }
  /* the window: a switched-on cucco fading out or hidden (its drowning, before it's put back: the teleport, which
   * takes Link with it), as the drown watches tell it, and GRACE_FRAMES after. Armed in it until
   * the pull starts; once one's caught, not again until the window has closed. The drown watches follow one animal:
   * a switched-on cucco when they follow none */
  static int grace;
  static bool caught;
  uintptr_t watched = drownview_watched();
  if (!watched && n_own && own[0].actor) {
    drownview_watch(own[0].actor);
    watched = drownview_watched();
  }
  float back = trail_own(watched) ? drownview_cucco_respawn_in(watched) : -1;
  if (back >= 0)
    grace = GRACE_FRAMES;
  else if (ran && grace > 0)
    grace--;
  bool window = grace > 0;
  if (finished)
    caught = true;
  else if (!window)
    caught = false;
  int was = s;
  if (s != CAPTURING) {
    /* only if the stub hasn't started a capture meanwhile (it runs on the physics thread) */
    int want = window && !caught ? ARMED : (s == DONE ? DONE : IDLE), expected = s;
    if (!__atomic_compare_exchange_n(&state, &expected, want, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
      want = expected;
    s = want;
  }
  if (s == ARMED || s == CAPTURING) {
    uintptr_t record = cct_motion_record();
    armed_motion = record ? record - 0x10 : 0;
  }
  if (s == ARMED && was != ARMED) {
    armed_cucco = watched;
    cucco_body = find_cucco_body(watched);
    n_calls = n_link = 0, fastest2 = longest2 = 0, other_motion = 0;
    log_printf("trail: armed (cucco %#lx back in %.0f frames; Link's motion %#lx)", (unsigned long)watched,
               (double)back, (unsigned long)armed_motion);
  } else if (was == ARMED && s != ARMED && __atomic_load_n(&state, __ATOMIC_SEQ_CST) != CAPTURING) {
    float fastest = root(fastest2), longest = root(longest2);
    uintptr_t record = cct_motion_record();
    log_printf("trail: disarmed (no pull while it came back): %u calls, %u Link's, fastest %.1f/s, longest step %.3f m;"
               " his motion %#lx (now %#lx), another %#lx", (unsigned)n_calls, (unsigned)n_link, (double)fastest,
               (double)longest, (unsigned long)armed_motion, (unsigned long)(record ? record - 0x10 : 0),
               (unsigned long)other_motion);
  }
  if (s == ARMED || s == CAPTURING) {
    set_slot((uintptr_t)trail_step);
  } else {
    set_slot(0);
  }
}

/* the kept capture's cucco is switched on (found again by its InstanceId after a memfile load) */
static bool capture_shown(void)
{
  for (int i = 0; i < n_own; i++)
    if (own[i].actor && (own[i].actor == capture_cucco || (capture_id && own[i].id == capture_id)))
      return true;
  return false;
}

bool trail_active(void)
{
  return hooked && __atomic_load_n(&n_steps, __ATOMIC_ACQUIRE) > 0 && capture_shown();
}

static int add(float ends[][2][3], uint8_t colours[], int n, int max, const float a[3], const float b[3], uint8_t c)
{
  if (n >= max)
    return n;
  memcpy(ends[n][0], a, sizeof(float[3]));
  memcpy(ends[n][1], b, sizeof(float[3]));
  colours[n] = c;
  return n + 1;
}

static int add_node(float ends[][2][3], uint8_t colours[], int n, int max, const double p[3], float size)
{
  for (int axis = 0; axis < 3; axis++) {
    float a[3] = { (float)p[0], (float)p[1], (float)p[2] }, b[3] = { a[0], a[1], a[2] };
    a[axis] -= size;
    b[axis] += size;
    n = add(ends, colours, n, max, a, b, AW_TRAIL_NODE);
  }
  return n;
}

int trail_lines(float ends[][2][3], uint8_t colours[], int max)
{
  if (!trail_active())
    return 0;
  int count = __atomic_load_n(&n_steps, __ATOMIC_ACQUIRE), n = 0;
  for (int i = 0; i < count; i++) {
    const step_t *s = &steps[i];
    float a[3] = { (float)s->from[0], (float)s->from[1], (float)s->from[2] };
    float b[3] = { (float)s->to[0], (float)s->to[1], (float)s->to[2] };
    if (i == 0)
      n = add_node(ends, colours, n, max, s->from, 2 * NODE_SIZE);
    else {
      const double *last = steps[i - 1].to;
      double dx = s->from[0] - last[0], dy = s->from[1] - last[1], dz = s->from[2] - last[2];
      if (dx * dx + dy * dy + dz * dz > JUMP_MIN * JUMP_MIN) {
        float l[3] = { (float)last[0], (float)last[1], (float)last[2] };
        n = add(ends, colours, n, max, l, a, AW_TRAIL_JUMP);
        n = add_node(ends, colours, n, max, s->from, NODE_SIZE);
      }
    }
    n = add(ends, colours, n, max, a, b, s->frame & 1 ? AW_TRAIL_ODD : AW_TRAIL_EVEN);
    n = add_node(ends, colours, n, max, s->to, NODE_SIZE);
  }
  /* the cucco's own body at each frame's first substep (what the hold pulls toward): a diamond (its six points,
   * their twelve edges), joined frame to frame */
  uint32_t ok = __atomic_load_n(&bodies_ok, __ATOMIC_ACQUIRE);
  int last = -1;
  for (int f = 0; f <= TRAIL_FRAMES; f++) {
    const float *c = cucco_at[f];
    if (!(ok & (1u << f)) || !sane(c[0]) || !sane(c[1]) || !sane(c[2]))
      continue;
    float p[6][3];
    for (int k = 0; k < 6; k++) {
      memcpy(p[k], c, sizeof(p[k]));
      p[k][k / 2] += k & 1 ? -TARGET_R : TARGET_R;
    }
    for (int a = 0; a < 6; a++)
      for (int b = a + 1; b < 6; b++)
        if (a / 2 != b / 2) /* not the opposite point */
          n = add(ends, colours, n, max, p[a], p[b], AW_TRAIL_TARGET);
    if (last >= 0)
      n = add(ends, colours, n, max, cucco_at[last], c, AW_TRAIL_TARGET);
    last = f;
  }
  /* each contact's normal: a line out of its disc */
  contact_t contacts[MAX_CONTACTS];
  int nc = find_contacts(count, contacts, MAX_CONTACTS);
  for (int i = 0; i < nc; i++) {
    const contact_t *c = &contacts[i];
    float a[3] = { (float)c->at[0], (float)c->at[1], (float)c->at[2] };
    float b[3] = { a[0] + NORMAL_LEN * c->n[0], a[1] + NORMAL_LEN * c->n[1], a[2] + NORMAL_LEN * c->n[2] };
    n = add(ends, colours, n, max, a, b, AW_TRAIL_BOUNCE);
  }
  return n;
}

/* each contact's disc: centred on its node (where Link's centre was, not where he touched: his shape varies), square
 * to its normal, as a fan of triangles */
int trail_faces(aw_face_t *faces, int max)
{
  if (!trail_active())
    return 0;
  static const float cosines[DISC_SIDES + 1] = { 1, 0.8660254f, 0.5f, 0, -0.5f, -0.8660254f, -1, -0.8660254f, -0.5f,
                                                 0, 0.5f, 0.8660254f, 1 };
  int count = __atomic_load_n(&n_steps, __ATOMIC_ACQUIRE), n = 0;
  contact_t contacts[MAX_CONTACTS];
  int nc = find_contacts(count, contacts, MAX_CONTACTS);
  for (int i = 0; i < nc && n + DISC_SIDES <= max; i++) {
    const contact_t *c = &contacts[i];
    /* two directions square to the normal */
    float up[3] = { 0, 1, 0 };
    if (c->n[1] > 0.9f || c->n[1] < -0.9f)
      up[0] = 1, up[1] = 0;
    float u[3] = { c->n[1] * up[2] - c->n[2] * up[1], c->n[2] * up[0] - c->n[0] * up[2], c->n[0] * up[1] - c->n[1] * up[0] };
    float ul = root(dot3(u, u));
    for (int k = 0; k < 3; k++)
      u[k] /= ul;
    float w[3] = { c->n[1] * u[2] - c->n[2] * u[1], c->n[2] * u[0] - c->n[0] * u[2], c->n[0] * u[1] - c->n[1] * u[0] };
    float centre[3] = { (float)c->at[0], (float)c->at[1], (float)c->at[2] };
    for (int k = 0; k < DISC_SIDES; k++) {
      float c0 = cosines[k], s0 = cosines[(k + DISC_SIDES - 3) % DISC_SIDES]; /* sin = cos 90 degrees on */
      float c1 = cosines[k + 1], s1 = cosines[(k + 1 + DISC_SIDES - 3) % DISC_SIDES];
      aw_face_t *f = &faces[n++];
      for (int j = 0; j < 3; j++) {
        f->corner[j] = centre[j];
        f->u[j] = DISC_R * (c0 * u[j] + s0 * w[j]);
        f->v[j] = DISC_R * (c1 * u[j] + s1 * w[j]);
      }
      f->color = AW_TRAIL_BOUNCE;
      f->scene = false;
      f->triangle = true;
    }
  }
  return n;
}
