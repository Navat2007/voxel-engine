#pragma once
#include "World.h"

namespace planet {
// The climate is evaluated on the sphere at sea level, never on a cube face.
// Height is independent of the chosen vegetation. The signed distance to the
// surface supplies the depth coordinate when the lattice is rasterized.
struct Climate {
    float continentalness,erosion,weirdness;
    float height,temperature,moisture,exposure,valley;
};
Climate climate(Vec projected,uint32_t seed);
Material surfaceMaterial(float height,float temperature,float moisture,
                         float exposure,float valley);

enum class Biome : uint8_t {
    Ocean, Beach, Floodplain, Meadow, Forest, Rainforest, Savanna, Steppe,
    Desert, Taiga, Tundra, Alpine, Cliffs, Snow, Count
};
constexpr size_t BiomeCount=size_t(Biome::Count);
struct BiomeInfo { const char* id; const wchar_t* name; };
inline constexpr std::array<BiomeInfo,BiomeCount> Biomes{{
    {"ocean",L"Океан"}, {"beach",L"Побережье"}, {"floodplain",L"Пойма"},
    {"meadow",L"Луг"}, {"forest",L"Смешанный лес"}, {"rainforest",L"Влажный тропический лес"},
    {"savanna",L"Саванна"}, {"steppe",L"Степь"}, {"desert",L"Пустыня"},
    {"taiga",L"Тайга"}, {"tundra",L"Тундра"}, {"alpine",L"Альпийский луг"},
    {"cliffs",L"Скалы"}, {"snow",L"Снега"}
}};
Biome biome(Material surface);
} // namespace planet
