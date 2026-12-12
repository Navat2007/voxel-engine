#pragma once
#include "Climate.h"

namespace planet {
inline Vec sunlight() { return unit({.62f,.72f,.32f}); }
struct Frame { Vec eye, front, right, up; };
enum class View { Orbit, Hills, Meadow };
constexpr float EyeHeight=12.f, OrbitHeight=Sea*1.94f, MaxAltitude=Sea*3.2f;

class Camera {
    struct Lookout { Vec normal,direction; float score=-1e9f; };
    std::array<Lookout,BiomeCount> lookouts{};
    size_t stop=size_t(Biome::Meadow);
    Vec home, bearing, n, heading;
    float height{}, target{}, pitchOffset{};
    float flightFrom{}, flightTime{}, duration{};
public:
    explicit Camera(const World& world);
    bool visit(Biome type);
    void nextBiome();
    Biome currentBiome(const World& world) const;
    void preset(View view,bool instant=false);
    void orbit(float lateral,float forward);
    void turn(float yaw,float pitch);
    void zoom(float ticks);
    void update(float seconds);
    Frame frame(const World& world) const;
    float altitude() const { return height; }
    bool moving() const { return duration>0 || height!=target; }
};
} // namespace planet
