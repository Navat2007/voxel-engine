#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace planet {
struct Vec {
    float x{}, y{}, z{};
    Vec operator-() const { return {-x, -y, -z}; }
    Vec operator+(Vec b) const { return {x+b.x, y+b.y, z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x, y-b.y, z-b.z}; }
    Vec operator*(float s) const { return {x*s, y*s, z*s}; }
    Vec operator/(float s) const { return *this * (1.0f/s); }
};
inline float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec cross(Vec a, Vec b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
inline float length(Vec v) { return std::sqrt(dot(v,v)); }
inline Vec unit(Vec v) { return v / std::max(1e-8f, length(v)); }
inline Vec tangent(Vec n) {
    return unit(cross(n, std::abs(n.z) < .85f ? Vec{0,0,1} : Vec{1,0,0}));
}
inline float mix(float a, float b, float t) { return a+(b-a)*t; }
inline float saturate(float t) { return std::clamp(t, 0.0f, 1.0f); }
inline float smooth(float t) { return t*t*(3-2*t); }
inline float smooth(float a, float b, float x) { return smooth(saturate((x-a)/(b-a))); }
inline int cell(float x) { return static_cast<int>(std::floor(x)); }

inline uint32_t hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
inline uint32_t key(int x, int y, int z, uint32_t seed) {
    return hash(uint32_t(x)*73856093u ^ uint32_t(y)*19349663u ^ uint32_t(z)*83492791u ^ seed);
}
inline float uniform(uint32_t bits) { return float(bits >> 8) * (1.f/16777216.f); }
struct Random {
    uint32_t state;
    float next() { state += 0x9e3779b9u; return uniform(hash(state)); }
    float range(float a, float b) { return mix(a,b,next()); }
    Vec ball() {
        for (;;) {
            Vec p = {range(-1,1), range(-1,1), range(-1,1)};
            if (float r = dot(p,p); r <= 1 && r > .0001f) return p;
        }
    }
};
} // namespace planet
