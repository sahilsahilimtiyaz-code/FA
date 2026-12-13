#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace drydock7 {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;

inline float degToRad(float deg) noexcept { return deg * kDegToRad; }
inline float radToDeg(float rad) noexcept { return rad * kRadToDeg; }

inline float clampf(float v, float lo, float hi) noexcept {
  return std::max(lo, std::min(hi, v));
}

inline float lerpf(float a, float b, float t) noexcept {
  return a + (b - a) * t;
}

inline float expDecay(float current, float target, float speed, float dt) noexcept {
  if (dt <= 0.0f) return current;
  const float alpha = 1.0f - std::exp(-speed * dt);
  return current + (target - current) * alpha;
}

struct Vec2 {
  float x = 0.0f;
  float y = 0.0f;

  constexpr Vec2() noexcept = default;
  constexpr Vec2(float x_, float y_) noexcept : x(x_), y(y_) {}

  constexpr Vec2 operator+(const Vec2& o) const noexcept { return {x + o.x, y + o.y}; }
  constexpr Vec2 operator-(const Vec2& o) const noexcept { return {x - o.x, y - o.y}; }
  constexpr Vec2 operator*(float s) const noexcept { return {x * s, y * s}; }
};

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;

  constexpr Vec3() noexcept = default;
  constexpr Vec3(float x_, float y_, float z_) noexcept : x(x_), y(y_), z(z_) {}

  constexpr Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
  constexpr Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
  constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
  constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
  constexpr Vec3 operator/(float s) const noexcept { return {x / s, y / s, z / s}; }

  Vec3& operator+=(const Vec3& o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
  Vec3& operator-=(const Vec3& o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
  Vec3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
};

inline constexpr Vec3 operator*(float s, const Vec3& v) noexcept { return v * s; }

inline float dot(const Vec3& a, const Vec3& b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
  return {
      a.y * b.z - a.z * b.y,
      a.z * b.x - a.x * b.z,
      a.x * b.y - a.y * b.x,
  };
}

inline float lengthSq(const Vec3& v) noexcept { return dot(v, v); }
inline float length(const Vec3& v) noexcept { return std::sqrt(lengthSq(v)); }

inline Vec3 normalize(const Vec3& v) noexcept {
  const float len = length(v);
  if (len <= 1e-6f) return {0.0f, 0.0f, 0.0f};
  return v / len;
}

inline float distanceSq(const Vec3& a, const Vec3& b) noexcept { return lengthSq(a - b); }
inline float distance(const Vec3& a, const Vec3& b) noexcept { return length(a - b); }

inline Vec3 lerp(const Vec3& a, const Vec3& b, float t) noexcept {
  return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t)};
}

struct Vec4 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float w = 1.0f;

  constexpr Vec4() noexcept = default;
  constexpr Vec4(float x_, float y_, float z_, float w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}
  constexpr Vec4(const Vec3& v, float w_) noexcept : x(v.x), y(v.y), z(v.z), w(w_) {}
};

// Column-major 4x4 matrix matching OpenGL ES 3.0 uniform/attribute layout.
struct Mat4 {
  float m[16] = {
      1.0f, 0.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f, 0.0f,
      0.0f, 0.0f, 1.0f, 0.0f,
      0.0f, 0.0f, 0.0f, 1.0f,
  };

  static Mat4 identity() noexcept { return Mat4{}; }

  static Mat4 translation(const Vec3& t) noexcept {
    Mat4 r;
    r.m[12] = t.x;
    r.m[13] = t.y;
    r.m[14] = t.z;
    return r;
  }

  static Mat4 scale(const Vec3& s) noexcept {
    Mat4 r;
    r.m[0] = s.x;
    r.m[5] = s.y;
    r.m[10] = s.z;
    return r;
  }

  // Right-handed Y-up Euler rotation applied in Y * X * Z intrinsic order.
  static Mat4 rotationYXZDeg(const Vec3& deg) noexcept {
    const float rx = degToRad(deg.x);
    const float ry = degToRad(deg.y);
    const float rz = degToRad(deg.z);

    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);

    Mat4 r;
    // Column 0 (Right axis)
    r.m[0] = cy * cz + sy * sx * sz;
    r.m[1] = cx * sz;
    r.m[2] = -sy * cz + cy * sx * sz;
    r.m[3] = 0.0f;

    // Column 1 (Up axis)
    r.m[4] = -cy * sz + sy * sx * cz;
    r.m[5] = cx * cz;
    r.m[6] = sy * sz + cy * sx * cz;
    r.m[7] = 0.0f;

    // Column 2 (Forward axis)
    r.m[8] = sy * cx;
    r.m[9] = -sx;
    r.m[10] = cy * cx;
    r.m[11] = 0.0f;

    // Column 3
    r.m[12] = 0.0f;
    r.m[13] = 0.0f;
    r.m[14] = 0.0f;
    r.m[15] = 1.0f;
    return r;
  }

  Mat4 operator*(const Mat4& b) const noexcept {
    Mat4 out;
    for (int col = 0; col < 4; ++col) {
      for (int row = 0; row < 4; ++row) {
        out.m[col * 4 + row] =
            m[0 * 4 + row] * b.m[col * 4 + 0] +
            m[1 * 4 + row] * b.m[col * 4 + 1] +
            m[2 * 4 + row] * b.m[col * 4 + 2] +
            m[3 * 4 + row] * b.m[col * 4 + 3];
      }
    }
    return out;
  }

  static Mat4 trs(const Vec3& pos, const Vec3& rotDeg, const Vec3& scl) noexcept {
    return translation(pos) * rotationYXZDeg(rotDeg) * scale(scl);
  }

  Vec3 colAxis(int col) const noexcept {
    return {m[col * 4 + 0], m[col * 4 + 1], m[col * 4 + 2]};
  }

  Vec3 transformPoint(const Vec3& p) const noexcept {
    return {
        m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
        m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
        m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14],
    };
  }
};

struct AABB {
  Vec3 min = {0.0f, 0.0f, 0.0f};
  Vec3 max = {0.0f, 0.0f, 0.0f};

  bool contains(const Vec3& p) const noexcept {
    return p.x >= min.x && p.x <= max.x &&
           p.y >= min.y && p.y <= max.y &&
           p.z >= min.z && p.z <= max.z;
  }

  bool intersects(const AABB& o) const noexcept {
    return min.x <= o.max.x && max.x >= o.min.x &&
           min.y <= o.max.y && max.y >= o.min.y &&
           min.z <= o.max.z && max.z >= o.min.z;
  }

  Vec3 center() const noexcept { return (min + max) * 0.5f; }
  Vec3 size() const noexcept { return max - min; }
};

struct OBB {
  Vec3 center = {0.0f, 0.0f, 0.0f};
  Vec3 halfExtents = {0.5f, 0.5f, 0.5f};
  Vec3 axes[3] = {
      {1.0f, 0.0f, 0.0f},
      {0.0f, 1.0f, 0.0f},
      {0.0f, 0.0f, 1.0f},
  };

  static OBB fromBox(const Vec3& pos, const Vec3& size, const Vec3& rotDeg) noexcept {
    OBB box;
    box.center = pos;
    box.halfExtents = size * 0.5f;
    const Mat4 rot = Mat4::rotationYXZDeg(rotDeg);
    box.axes[0] = normalize(rot.colAxis(0));
    box.axes[1] = normalize(rot.colAxis(1));
    box.axes[2] = normalize(rot.colAxis(2));
    return box;
  }

  AABB worldAABB() const noexcept {
    const Vec3 ext = {
        std::fabs(axes[0].x) * halfExtents.x + std::fabs(axes[1].x) * halfExtents.y + std::fabs(axes[2].x) * halfExtents.z,
        std::fabs(axes[0].y) * halfExtents.x + std::fabs(axes[1].y) * halfExtents.y + std::fabs(axes[2].y) * halfExtents.z,
        std::fabs(axes[0].z) * halfExtents.x + std::fabs(axes[1].z) * halfExtents.y + std::fabs(axes[2].z) * halfExtents.z,
    };
    return {center - ext, center + ext};
  }
};

struct Ray {
  Vec3 origin;
  Vec3 dir;  // Should be normalized.
};

inline bool rayIntersectsAABB(const Ray& ray, const AABB& box, float maxDist, float& outT) noexcept {
  float tMin = 0.0f;
  float tMax = maxDist;

  const float o[3] = {ray.origin.x, ray.origin.y, ray.origin.z};
  const float d[3] = {ray.dir.x, ray.dir.y, ray.dir.z};
  const float bMin[3] = {box.min.x, box.min.y, box.min.z};
  const float bMax[3] = {box.max.x, box.max.y, box.max.z};

  for (int i = 0; i < 3; ++i) {
    if (std::fabs(d[i]) < 1e-7f) {
      if (o[i] < bMin[i] || o[i] > bMax[i]) return false;
    } else {
      const float invD = 1.0f / d[i];
      float t1 = (bMin[i] - o[i]) * invD;
      float t2 = (bMax[i] - o[i]) * invD;
      if (t1 > t2) std::swap(t1, t2);
      tMin = std::max(tMin, t1);
      tMax = std::min(tMax, t2);
      if (tMin > tMax) return false;
    }
  }
  outT = tMin;
  return tMin >= 0.0f && tMin <= maxDist;
}

// Exact slab intersection in OBB local space (handles rotated containers and angled cover).
inline bool rayIntersectsOBB(
    const Ray& ray, const OBB& obb, float maxDist, float& outT, Vec3& outNormal) noexcept {
  const Vec3 delta = obb.center - ray.origin;
  float tMin = 0.0f;
  float tMax = maxDist;
  int hitAxis = -1;
  float hitSign = 1.0f;

  const float extents[3] = {obb.halfExtents.x, obb.halfExtents.y, obb.halfExtents.z};

  for (int i = 0; i < 3; ++i) {
    const float e = dot(obb.axes[i], delta);
    const float f = dot(obb.axes[i], ray.dir);

    if (std::fabs(f) > 1e-7f) {
      float t1 = (e - extents[i]) / f;
      float t2 = (e + extents[i]) / f;
      float sign = -1.0f;
      if (t1 > t2) {
        std::swap(t1, t2);
        sign = 1.0f;
      }
      if (t1 > tMin) {
        tMin = t1;
        hitAxis = i;
        hitSign = sign;
      }
      tMax = std::min(tMax, t2);
      if (tMin > tMax || tMax < 0.0f) return false;
    } else {
      if (-e - extents[i] > 0.0f || -e + extents[i] < 0.0f) return false;
    }
  }

  if (tMin < 0.0f || tMin > maxDist) return false;
  outT = tMin;
  if (hitAxis >= 0) {
    outNormal = obb.axes[hitAxis] * hitSign;
  } else {
    outNormal = -ray.dir;
  }
  return true;
}

}  // namespace drydock7
