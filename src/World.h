#pragma once

#include "PlanetMath.h"
#include <array>
#include <span>
#include <vector>

namespace planet {
// A 5^3 group is a node of the sparse hierarchy, not the unit of simulation.
constexpr int GroupDensity=2;
constexpr float GroupSize=1.f/GroupDensity, SurfaceClearance=.65f*GroupSize;
constexpr int Side = 4096*GroupDensity, Half = Side / 2, ChunkSide = 32, Grid = Side / ChunkSide;
constexpr float MinLand = -78.f, MaxLand = 152.f;
static_assert((Side & (Side-1)) == 0);
inline int groupIndex(float world) { return cell(world*GroupDensity); }
inline Vec groupCentre(int x,int y,int z) { return Vec{x+.5f,y+.5f,z+.5f}*GroupSize; }
constexpr int Sub=5, Density=GroupDensity*Sub, FineHalf=Half*Sub;
constexpr float VoxelSize=1.f/Density;
constexpr float DetailDistance=400.f;
static_assert(Density==10 && FineHalf==20480);
// The window's lowest chunk coordinate on each axis. A chunk slot is addressed
// by its world chunk coordinate modulo Grid, so the window can move without
// moving the cube of chunks; the shift by Grid/2 keeps a window centred on the
// origin in the slots it always had.
inline int WindowX=-Grid/2, WindowY=-Grid/2, WindowZ=-Grid/2;
inline int chunkSlot(int cx,int cy,int cz) {
    return ((cx+Grid/2)&(Grid-1))+Grid*(((cy+Grid/2)&(Grid-1))+Grid*((cz+Grid/2)&(Grid-1)));
}
// The world chunk coordinate a slot holds on one axis.
inline int slotChunk(int slot,int window) {
    return window+((slot-Grid/2-window)%Grid+Grid)%Grid;
}
inline bool insideWindow(int x,int y,int z) {
    return ((uint32_t(x)-uint32_t(WindowX*ChunkSide))|(uint32_t(y)-uint32_t(WindowY*ChunkSide))|
            (uint32_t(z)-uint32_t(WindowZ*ChunkSide)))<uint32_t(Side);
}
// The fine bound is not a power of two, so the three axes are compared one
// by one: a single masked sum would pass cells that are outside on one axis.
inline bool insideFineWindow(int x,int y,int z) {
    return uint32_t(x-WindowX*ChunkSide*Sub)<uint32_t(2*FineHalf) &&
           uint32_t(y-WindowY*ChunkSide*Sub)<uint32_t(2*FineHalf) &&
           uint32_t(z-WindowZ*ChunkSide*Sub)<uint32_t(2*FineHalf);
}
// The planet is a sphere of radius Sea around PlanetCentre, while the cube of
// chunks stays centred on the local origin: a window anywhere on a large planet
// is just a different centre. Radial arithmetic runs in double, because at a
// radius of 153 600 float would quantise positions to 0,016 units and blur the
// 0,1 voxel grid.
inline Vec PlanetCentre{0,0,0};
inline float Sea = 1536.f, Limit = Sea+280.f;
inline int SeaCells = int(Sea*Density);
// The same centre in fine cells, for the integer lattices of water and edits.
inline int64_t CentreCellX=0, CentreCellY=0, CentreCellZ=0;
// The camera envelope follows the planet while the planet fits the cube; a
// window on a larger one keeps the camera inside the loaded region.
inline float OrbitHeight=Sea*1.94f, MaxAltitude=Sea*3.2f;
inline bool fitsWindow(float radius,Vec centre) {
    return length(centre)+radius+MaxLand<Half*GroupSize;
}
// A window on a larger planet has to sit on the band of terrain heights: any
// further off and most of the cube is solid rock or open air. The band is
// asymmetric, from MinLand below the sea radius to MaxLand above it. The
// centre is a float vector, so at a radius of 153 600 its height is only good
// to a few hundredths: the band is widened by that much.
inline bool centreOnTerrain(float radius,Vec centre) {
    const double x=double(centre.x),y=double(centre.y),z=double(centre.z);
    const double height=std::sqrt(x*x+y*y+z*z)-double(radius);
    const double slack=double(radius)*3e-7;
    return height>=MinLand-slack && height<=MaxLand+slack;
}
inline void setPlanet(float radius,Vec centre={0,0,0}) {
    Sea=radius; Limit=radius+280.f; SeaCells=int(radius*Density); PlanetCentre=centre;
    WindowX=WindowY=WindowZ=-Grid/2;
    CentreCellX=std::llround(double(centre.x)*Density);
    CentreCellY=std::llround(double(centre.y)*Density);
    CentreCellZ=std::llround(double(centre.z)*Density);
    const bool fits=fitsWindow(radius,centre);
    OrbitHeight=fits ? radius*1.94f : 900.f;
    MaxAltitude=fits ? radius*3.2f : 1500.f;
}
inline double radial(Vec p) {
    const double x=double(p.x)-double(PlanetCentre.x),y=double(p.y)-double(PlanetCentre.y),z=double(p.z)-double(PlanetCentre.z);
    return std::sqrt(x*x+y*y+z*z);
}
inline Vec upAt(Vec p) {
    const double x=double(p.x)-double(PlanetCentre.x),y=double(p.y)-double(PlanetCentre.y),z=double(p.z)-double(PlanetCentre.z);
    const double r=std::sqrt(x*x+y*y+z*z);
    return {float(x/r),float(y/r),float(z/r)};
}
inline Vec atRadius(Vec n,double r) {
    return {float(double(PlanetCentre.x)+double(n.x)*r),float(double(PlanetCentre.y)+double(n.y)*r),float(double(PlanetCentre.z)+double(n.z)*r)};
}
// The point of the reference sphere in the direction of p. The climate field
// lives there, independent of where the window sits.
inline Vec project(Vec p) {
    const double x=double(p.x)-double(PlanetCentre.x),y=double(p.y)-double(PlanetCentre.y),z=double(p.z)-double(PlanetCentre.z);
    const double k=Sea/std::sqrt(x*x+y*y+z*z);
    return {float(x*k),float(y*k),float(z*k)};
}
inline int voxel(float world) { return cell(world*Density); }
inline Vec centreOf(int x,int y,int z) { return Vec{x+.5f,y+.5f,z+.5f}*VoxelSize; }
// Floor division including negative grid coordinates.
inline int parent(int i) { return (i-((i%Sub)+Sub)%Sub)/Sub; }
constexpr uint32_t DefaultSeed = 3407;
constexpr uint32_t GeneratorVersion = 6;
enum Material : uint8_t {
    Air, Rock, Earth, Sand, Turf, Meadow, Alpine, Snow, Lagoon=8, SeaBlue=16, Ocean=31,
    Bark, Birch, Pine, Leaf, Lime, Gold, Amber, Scarlet,
    Grass, LightGrass, Stem, Daisy, Sun, Iris, Rose, Poppy, Stone,
    Dune, Ochre, Humus, Podzol, Moss, Steppe, Silt, Straw, Fern, Sage,
    Coal, Iron, Copper, Crystal, Count
};
inline bool water(Material m) { return m >= Lagoon && m <= Ocean; }
inline bool ground(Material m) { return (m > Air && m <= Ocean) || (m>=Stone && m<=Silt) || (m>=Coal && m<=Crystal); }
inline bool solid(Material m) { return ground(m) || (m >= Bark && m <= Scarlet); }
inline bool fixture(Material m) { return solid(m) && !water(m); }
inline bool herb(Material m) { return (m>=Grass && m<=Poppy) || (m>=Straw && m<=Sage); }
constexpr bool grassland(Material m) {
    return (m>=Turf && m<=Alpine) || (m>=Ochre && m<=Silt);
}

// A group at the surface stores its material together with the number of 0,1
// layers cut from the top: 64 + slot*4 + trim. Without this the height is
// quantised to whole 0,5 groups and every slope shows a staircase.
constexpr uint8_t SurfaceBase=64, SurfaceSlots=15, SurfaceTrim=4;
inline constexpr Material SurfaceList[SurfaceSlots]={
    Rock,Earth,Sand,Turf,Meadow,Alpine,Snow,Stone,Dune,Ochre,Humus,Podzol,Moss,Steppe,Silt};
inline uint8_t surfaceSlot(Material m) {
    for(uint8_t i=0;i<SurfaceSlots;++i) if(SurfaceList[i]==m) return i;
    return SurfaceSlots;
}
inline bool encoded(uint32_t raw) {
    return raw>=SurfaceBase && raw<SurfaceBase+SurfaceSlots*SurfaceTrim;
}
inline Material decodeMaterial(uint32_t raw) {
    if(encoded(raw)) return SurfaceList[(raw-SurfaceBase)/SurfaceTrim];
    return Material(raw&127);
}
inline int decodeTrim(uint32_t raw) { return encoded(raw) ? int((raw-SurfaceBase)%SurfaceTrim) : 0; }
inline uint8_t encodeSurface(Material m,int trim) {
    const uint8_t slot=surfaceSlot(m);
    return slot<SurfaceSlots ? uint8_t(SurfaceBase+slot*SurfaceTrim+trim) : uint8_t(m);
}

// Coordinates and successful sample bits preserve ownership when neighbouring
// blades overlap. The original plant remains the rest shape of the spring.
struct Blade {
    int16_t x,y,z;
    uint16_t mask;
    Material material;
    Vec base() const { return groupCentre(x,y,z); }
    struct Path {
        Vec base,up,bend;
        Vec point(float t) const { return base+(up+bend*(.35f+.24f*t))*t; }
    };
    Path path() const {
        Vec p=base(),n=upAt(p);
        auto h=key(x,y,z,739);
        Vec v{uniform(h)-.5f,uniform(hash(h))-.5f,uniform(hash(h+1))-.5f};
        return {p,n,(v-n*dot(n,v))*.62f};
    }
};
static_assert(sizeof(Blade)==10);
struct Flower {
    int16_t x,y,z;
    uint16_t count;
    uint32_t start;
};
struct FlowerCell { int8_t x,y,z; Material m; };
constexpr float RootHeight=.75f*GroupSize, StemStep=.68f*GroupSize;

// One key names a packed 32-bit word. New blocks also need the words
// containing the original uniform material, even if they were not edited.
struct Changes {
    static constexpr uint32_t PageBit=1u<<30, BrickBit=2u<<30, FineBit=3u<<30, TileBit=FineBit+(1u<<29);
    std::vector<uint32_t> words;
    void compact();
private:
    std::vector<uint32_t> scratch;
};

// A reference below 256 represents an entire uniform region.
// Otherwise subtract 256 for a page (32^3) or editable brick (8^3).
// Static brick references carry a palette mode and an offset in 32-bit words.
constexpr uint32_t Link = 256;
constexpr uint32_t Packed=1u<<31, OffsetMask=(1u<<29)-1;
struct Page { std::array<uint32_t,64> ref; };
struct Brick { std::array<uint8_t,512> cell; };
static_assert(sizeof(Brick) == 512 && sizeof(Page) == 256);

uint32_t encodeBrick(const Brick& b,std::vector<uint32_t>& out);
struct Storage {
    std::vector<uint32_t> atlas;
    std::vector<Page> pages;
    std::vector<Brick> bricks;
};
constexpr uint8_t Split=128;
// The surface encoding must not collide with the plain materials or with the
// divided flag. Bytes 124..127 stay unused: nothing writes them, the plan says so.
static_assert(SurfaceBase>=Count && SurfaceBase+SurfaceSlots*SurfaceTrim<=Split);
struct alignas(4) FineTile {
    std::array<uint8_t,125> cell;
    uint8_t original,solidCount,waterCount;
};
static_assert(sizeof(FineTile)==128 && Count<Split);
using Shape=std::array<uint32_t,4>;
using ShapeTable=std::array<Shape,8*64*SurfaceTrim>;
const ShapeTable& shapes();

struct World : Storage {
    uint32_t seed{};
    uint32_t staticCount{};
    struct Temporary { uint32_t pageWord,original; };
    std::vector<Temporary> poses;
    std::vector<uint32_t> freeBricks;
    std::vector<uint32_t> chunks = std::vector<uint32_t>(Grid*Grid*Grid, Air);
    std::vector<Blade> blades;
    std::vector<uint32_t> firstBlade;
    std::vector<Flower> flowers;
    std::vector<FlowerCell> flowerCells;
    uint32_t treeCount{}, flowerCount{};

    // Only touched groups require explicit storage. The original material
    // remains available for shaping intact neighbours after a cut.
    std::vector<uint32_t> fineLinks;
    std::vector<FineTile> tiles;
    Material fineAt(int x,int y,int z) const;
    Material fineAt(Vec p) const { return fineAt(voxel(p.x),voxel(p.y),voxel(p.z)); }
    bool setFine(int x,int y,int z,Material m,Changes* dirty=nullptr);
    bool divided(int x,int y,int z) const { return readGroup(x,y,z).material>=Split; }
    void eraseHerbs(int x,int y,int z,Changes& dirty);

    // Base groups serve climate generation, plant placement and distant LOD.
    Material at(int x, int y, int z) const;
    Material at(Vec p) const { return at(groupIndex(p.x),groupIndex(p.y),groupIndex(p.z)); }
    uint32_t sample(uint32_t ref,unsigned index) const;
    void unpack(uint32_t ref,Brick& out) const;
    void compress(unsigned workers);
    bool set(int x, int y, int z, Material m, Changes* dirty=nullptr,bool temporary=false);
    // Same as at()==Air followed by set(), in one traversal of the hierarchy.
    bool grow(int x,int y,int z,Material m);
    void releasePoses(Changes& dirty);
    uint32_t word(uint32_t key) const;
    float floorRadius(Vec normal,Material* surface=nullptr) const;
    uint64_t bytes() const;
    uint64_t fingerprint() const;
private:
    struct Node { uint32_t material,address; };
    Node readGroup(int x,int y,int z) const;
    Material original(int x,int y,int z) const;
    uint32_t originalRaw(int x,int y,int z) const;
    const Shape& shapeAt(int x,int y,int z,uint32_t raw) const;
    uint32_t writable(int x,int y,int z,Changes* dirty,bool temporary);
};

// Each bit in the result selects one client. Geometry is shared for overlapping regions.
struct Interest { uint32_t chunk; uint8_t players; };
std::vector<Interest> interests(std::span<const Vec> positions, int range);
struct GenerationStats {
    double terrainMs{}, mergeMs{}, treesMs{}, grassMs{}, packingMs{};
    // Blocks kept writable for plants, measured before the final packing.
    size_t bricks{};
};
World generate(uint32_t seed,unsigned workers=0,GenerationStats* stats=nullptr,
               float radius=1536.f,Vec centre={0,0,0});
void scatterTrees(World& world,unsigned workers);
void growPlants(World& world,unsigned workers);
float noise(Vec p, uint32_t seed);
float elevation(Vec projected, uint32_t seed);
} // namespace planet
