#pragma once
#include "Climate.h"

namespace planet {
inline Vec sunlight() { return unit({.62f,.72f,.32f}); }
// The sun crosses the sky along a great circle through the pole, so every
// latitude gets both day and night. Time of day: 0 is midnight, 0.5 is noon,
// where the sun stands exactly where the overlook search expects it.
inline Vec sunAt(float timeOfDay) {
    const Vec noon=sunlight();
    const Vec axis=unit(cross(noon,Vec{0,1,0}));
    const float angle=(timeOfDay-.5f)*6.28318531f;
    return unit(noon*std::cos(angle)+cross(axis,noon)*std::sin(angle));
}
struct Frame { Vec eye, front, right, up, sun; };
enum class View { Orbit, Hills, Meadow };
constexpr float EyeHeight=12.f, OrbitHeight=Sea*1.94f, MaxAltitude=Sea*3.2f;

class Camera {
    struct Lookout { Vec normal,direction; float score=-1e9f; };
    std::array<Lookout,BiomeCount> lookouts{};
    size_t stop=size_t(Biome::Meadow);
    Vec home, bearing, n, heading;
    float height{}, target{}, pitchOffset{};
    float flightFrom{}, flightTime{}, duration{};
    float timeOfDay=.5f;
public:
    explicit Camera(const World& world);
    void setTime(float t) { timeOfDay=t-std::floor(t); }
    float time() const { return timeOfDay; }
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
