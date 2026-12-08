#pragma once

#include "core/types.hpp"

namespace gz {

struct Vec2 {
  f32 x = 0.0f;
  f32 y = 0.0f;

  constexpr Vec2 operator+(Vec2 o) const noexcept { return {x + o.x, y + o.y}; }
  constexpr Vec2 operator-(Vec2 o) const noexcept { return {x - o.x, y - o.y}; }
  constexpr Vec2 operator*(f32 s) const noexcept { return {x * s, y * s}; }
};

struct Vec3 {
  f32 x = 0.0f;
  f32 y = 0.0f;
  f32 z = 0.0f;

  constexpr Vec3 operator+(Vec3 o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
  constexpr Vec3 operator-(Vec3 o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
  constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
  constexpr Vec3 operator*(f32 s) const noexcept { return {x * s, y * s, z * s}; }
  constexpr Vec3& operator+=(Vec3 o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
  constexpr Vec3& operator-=(Vec3 o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
  constexpr Vec3& operator*=(f32 s) noexcept { x *= s; y *= s; z *= s; return *this; }

  constexpr f32 dot(Vec3 o) const noexcept { return x * o.x + y * o.y + z * o.z; }
  constexpr f32 len_sq() const noexcept { return dot(*this); }
  constexpr Vec3 cross(Vec3 o) const noexcept {
    return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
  }
};

struct Vec4 {
  f32 x = 0.0f;
  f32 y = 0.0f;
  f32 z = 0.0f;
  f32 w = 0.0f;
};

// Row-major 3x4 affine transform matrix (matches sead::Matrix34f).
struct Mat34 {
  f32 m[3][4] = {
      {1.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 1.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 1.0f, 0.0f},
  };

  constexpr Vec3 transform_point(Vec3 p) const noexcept {
    return {
        m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3],
        m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3],
        m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + m[2][3],
    };
  }

  constexpr Vec3 translation() const noexcept { return {m[0][3], m[1][3], m[2][3]}; }
};

// Row-major 4x4 matrix (matches sead::Matrix44f).
struct Mat44 {
  f32 m[4][4] = {
      {1.0f, 0.0f, 0.0f, 0.0f},
      {0.0f, 1.0f, 0.0f, 0.0f},
      {0.0f, 0.0f, 1.0f, 0.0f},
      {0.0f, 0.0f, 0.0f, 1.0f},
  };

  static constexpr Mat44 zero() noexcept { return {{{}}}; }

  constexpr Vec4 mul(Vec4 v) const noexcept {
    return {
        m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z + m[0][3] * v.w,
        m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z + m[1][3] * v.w,
        m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z + m[2][3] * v.w,
        m[3][0] * v.x + m[3][1] * v.y + m[3][2] * v.z + m[3][3] * v.w,
    };
  }
};

template <typename T>
constexpr T clamp(T value, T lo, T hi) noexcept {
  return value < lo ? lo : (value > hi ? hi : value);
}

constexpr f32 clampf(f32 value, f32 lo, f32 hi) noexcept { return clamp(value, lo, hi); }

constexpr f32 abs_f(f32 v) noexcept { return v < 0.0f ? -v : v; }
constexpr f64 abs_d(f64 v) noexcept { return v < 0.0 ? -v : v; }

inline f32 fast_sqrtf(f32 v) noexcept {
  if (v <= 0.0f)
    return 0.0f;
#if defined(__aarch64__)
  f32 r;
  __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(v));
  return r;
#else
  return __builtin_sqrtf(v);
#endif
}

constexpr f32 lerp(f32 a, f32 b, f32 t) noexcept { return a + (b - a) * t; }

}  // namespace gz
