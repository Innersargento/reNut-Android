#pragma once
// Shared big-endian guest memory access and 4-lane vector helpers for native guest hooks.
#include <bit>
#include <cstdint>
#include <cstring>

#include "guest/guest_address.h"

#pragma clang fp contract(off)

namespace renut::guest {

template <typename T>
inline T ByteSwap(T raw) {
  if constexpr (sizeof(T) == 1) {
    return raw;
  } else if constexpr (sizeof(T) == 2) {
    return std::bit_cast<T>(__builtin_bswap16(std::bit_cast<uint16_t>(raw)));
  } else if constexpr (sizeof(T) == 4) {
    return std::bit_cast<T>(__builtin_bswap32(std::bit_cast<uint32_t>(raw)));
  } else {
    static_assert(sizeof(T) == 8);
    return std::bit_cast<T>(__builtin_bswap64(std::bit_cast<uint64_t>(raw)));
  }
}

// Big-endian scalar field for mapping guest structs directly in host memory.
template <typename T>
struct be {
  T raw;
  operator T() const { return ByteSwap(raw); }
  T get() const { return ByteSwap(raw); }
  void set(T v) { raw = ByteSwap(v); }
};

using be16 = be<uint16_t>;
using be32 = be<uint32_t>;
using bes32 = be<int32_t>;
using be64 = be<uint64_t>;
using bef32 = be<float>;

struct V4 {
  float e[4];  // guest element order: e[0] at the lowest address

  friend V4 operator+(const V4& a, const V4& b) {
    return {{a.e[0] + b.e[0], a.e[1] + b.e[1], a.e[2] + b.e[2], a.e[3] + b.e[3]}};
  }
  friend V4 operator-(const V4& a, const V4& b) {
    return {{a.e[0] - b.e[0], a.e[1] - b.e[1], a.e[2] - b.e[2], a.e[3] - b.e[3]}};
  }
  friend V4 operator*(const V4& a, const V4& b) {
    return {{a.e[0] * b.e[0], a.e[1] * b.e[1], a.e[2] * b.e[2], a.e[3] * b.e[3]}};
  }
  friend V4 operator*(const V4& a, float s) {
    return {{a.e[0] * s, a.e[1] * s, a.e[2] * s, a.e[3] * s}};
  }
  friend V4 operator*(float s, const V4& a) { return a * s; }
};

inline V4 Splat(float f) { return {{f, f, f, f}}; }

// vmaddfp as recompiled: product rounded, then sum.
inline V4 MulAdd(const V4& a, const V4& b, const V4& c) {
  V4 r;
  for (int i = 0; i < 4; ++i) {
    const float p = a.e[i] * b.e[i];
    r.e[i] = p + c.e[i];
  }
  return r;
}

inline V4 MulAdd(const V4& a, float s, const V4& c) { return MulAdd(a, Splat(s), c); }
inline V4 MulAdd(float s, const V4& b, const V4& c) { return MulAdd(Splat(s), b, c); }

// vmsum4fp as recompiled: four products rounded, then (e3 + e2) + (e1 + e0).
inline float Dot4(const V4& a, const V4& b) {
  const float p0 = a.e[0] * b.e[0], p1 = a.e[1] * b.e[1];
  const float p2 = a.e[2] * b.e[2], p3 = a.e[3] * b.e[3];
  return (p3 + p2) + (p1 + p0);
}

// vmsum3fp as recompiled: three products rounded, then e2 + (e1 + e0).
inline float Dot3(const V4& a, const V4& b) {
  const float p0 = a.e[0] * b.e[0], p1 = a.e[1] * b.e[1], p2 = a.e[2] * b.e[2];
  return p2 + (p1 + p0);
}

struct GuestMem {
  uint8_t* base;

  template <typename T>
  T* Ptr(uint32_t va) const {
    return reinterpret_cast<T*>(GuestPtr(base, va));
  }

  template <typename T>
  T Read(uint32_t va) const {
    T raw;
    std::memcpy(&raw, GuestPtr(base, va), sizeof(T));
    return ByteSwap(raw);
  }

  template <typename T>
  void Write(uint32_t va, T value) const {
    const T raw = ByteSwap(value);
    std::memcpy(GuestPtr(base, va), &raw, sizeof(T));
  }

  void Zero(uint32_t va, uint32_t bytes) const { std::memset(GuestPtr(base, va), 0, bytes); }

  V4 ReadV4(uint32_t va) const {
    return {{Read<float>(va), Read<float>(va + 4), Read<float>(va + 8), Read<float>(va + 12)}};
  }

  // lvx / stvx: address rounded down to a 16-byte boundary.
  V4 ReadV4Aligned(uint32_t va) const { return ReadV4(va & ~0xFu); }

  void WriteV4Aligned(uint32_t va, const V4& v) const {
    va &= ~0xFu;
    for (int i = 0; i < 4; ++i) Write<float>(va + 4 * i, v.e[i]);
  }
};

}  // namespace renut::guest
