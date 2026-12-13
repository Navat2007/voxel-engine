#pragma once
#include "World.h"
#include <deque>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace planet {
struct Cell {
    int x{},y{},z{};
    static Cell from(Vec p) { return {voxel(p.x),voxel(p.y),voxel(p.z)}; }
    Vec center() const { return centreOf(x,y,z); }
    Cell operator+(Cell b) const { return {x+b.x,y+b.y,z+b.z}; }
    Cell operator-(Cell b) const { return {x-b.x,y-b.y,z-b.z}; }
    bool operator==(const Cell&) const=default;
    bool valid() const {
        return unsigned(x+FineHalf)<2*FineHalf && unsigned(y+FineHalf)<2*FineHalf &&
               unsigned(z+FineHalf)<2*FineHalf;
    }
    // Squared radius around the planet centre in cell units, minus 3/4, exact
    // on the integer lattice. Sixty-four bits: a large planet overflows 32.
    int64_t energy() const {
        const int64_t dx=int64_t(x)-CentreCellX, dy=int64_t(y)-CentreCellY, dz=int64_t(z)-CentreCellZ;
        return dx*(dx+1)+dy*(dy+1)+dz*(dz+1);
    }
};
struct CellHash {
    size_t operator()(Cell c) const { return key(c.x,c.y,c.z,0); }
};
using CellSet=std::unordered_set<Cell,CellHash>;
inline constexpr Cell Neighbours[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
inline constexpr float StepSeconds=1.f/30;
inline constexpr float HalfFovTangent=.515f;
enum class Tool { Dig, Pour, Gust, Chip, Blast, Build };

// One particle of water. The model of the Desmos graph: a soft drop that
// feels gravity, damping and the pressure of its neighbours.
// Steps a body of water stays still before it stops being simulated.
inline constexpr unsigned Rest=24;
struct Drop { Vec p, v; float e{}; };
struct Motion {
    unsigned loose{}, detached{}, landed{}, transfers{}, crushed{}, bent{};
    float peakBend{};
};
class Physics {
    struct Part { Cell p; Material m; };
    struct Body {
        std::vector<Part> cells;
        Vec offset{},velocity{};
        unsigned impacts{};
    };
    struct Spring { uint32_t id; Vec displacement{},velocity{}; };
    struct Force { Vec origin; float radius,strength; };
    World& w;
    std::vector<Body> bodies;
    // Active particles, the cells they occupy and the cells they painted.
    std::vector<Drop> drops;
    std::unordered_map<Cell,uint32_t,CellHash> dropIndex;
    CellSet paintedSet;
    std::vector<Cell> painted;
    unsigned quiet{};
    std::vector<Spring> springs;
    struct Pose { int x,y,z; Material m; };
    std::vector<Pose> restore;
    std::vector<Force> forces;
    Vec patchCentre{},poolCentre{},lastEye{},gustCentre{};
    unsigned gustTime{};
    bool refreshGrass=false;
    uint64_t ticks{};
    bool windEnabled=true;

    bool write(Cell p,Material m);
    void wake(Cell p);
    void wakeAround(Cell p);
    void detach(const std::vector<Cell>& rim,float supportRadius);
    enum class Contact { Free, Obstacle, Support };
    Contact moveOne(Body& body,Cell delta,const CellSet& mobile);
    void moveBodies();
    void flow();
    void paint();
    void selectGrass(Vec focus);
    void bendGrass(Vec eye);
    void clearRoots(Vec point,float radius,size_t firstBody);
public:
    explicit Physics(World& world):w(world) {}
    Physics(const Physics&)=delete;
    Physics& operator=(const Physics&)=delete;
    ~Physics() { restoreGrass(); }
    Changes dirty;
    Motion motion;
    // At a scene boundary the owner can flush the restored pose before
    // releasing the simulation, including if it was paused mid-gust.
    void restoreGrass();
    Material at(Cell p) const { return w.fineAt(p.x,p.y,p.z); }
    std::optional<Cell> pick(Vec origin,Vec direction,bool throughWater=false) const;
    // Puts a solid block against the surface under the cursor.
    bool place(Vec origin,Vec direction,Material m);
    bool interact(Tool tool,Vec origin,Vec direction);
    unsigned excavate(Vec centre,float radius);
    unsigned pour(Vec centre,float radius);
    // Rain drops single water cells onto the surface around a point.
    unsigned rain(Vec centre,float radius,unsigned count);
    void gust(Vec centre,float radius=19.f,float impulse=30.f);
    void wind(bool enable) { windEnabled=enable; }
    bool wind() const { return windEnabled; }
    bool awake() const {
        return !bodies.empty() || (!drops.empty() && quiet<Rest) || !forces.empty() || gustTime ||
               (windEnabled && !springs.empty()) || motion.peakBend>.001f || !restore.empty();
    }
    const std::vector<Drop>& particles() const { return drops; }
    // Every drop is integrated while any of them still moves: freezing single
    // drops turns the water into a solid that stops levelling.
    size_t liquidQueue() const { return quiet>=Rest ? 0 : drops.size(); }
    size_t falling() const { return bodies.size(); }
    void step(Vec eye);
};
} // namespace planet
