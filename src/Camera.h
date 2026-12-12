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
// Weather: cloud cover, precipitation and haze. Auto drifts with a slow noise
// so the sky changes on its own; the presets hold one state.
enum class Sky : uint8_t { Auto, Clear, Cloudy, Rain, Snow, Fog, Count };
struct Weather { float cloud=.35f, rain=0.f, snow=0.f, haze=0.f; };
inline constexpr const wchar_t* SkyNames[]={L"Авто",L"Ясно",L"Облачно",L"Дождь",L"Снег",L"Туман"};
inline constexpr const wchar_t* SkyIds[]={L"auto",L"clear",L"cloudy",L"rain",L"snow",L"fog"};
inline Weather weather(Sky mode,float seconds) {
    switch(mode) {
        case Sky::Clear: return {.1f,0.f,0.f,0.f};
        case Sky::Cloudy: return {.75f,0.f,0.f,.1f};
        case Sky::Rain: return {.95f,1.f,0.f,.45f};
        case Sky::Snow: return {.9f,0.f,1.f,.5f};
        case Sky::Fog: return {.6f,0.f,0.f,1.f};
        default: break;
    }
    const float n=noise({seconds/90.f,3.7f,11.1f},901);
    const float cloud=saturate(.55f+n*.9f);
    return {cloud,smooth(.62f,.9f,cloud),0.f,smooth(.5f,.95f,cloud)*.6f};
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
