#include "Physics.h"
#include <algorithm>
#include <unordered_map>

namespace planet {
namespace {
// The model of the Desmos graph, scaled to the 0.1 voxel. Its kernel reaches
// two spacings, so the range, the gravity and both clamps shrink with the
// spacing the graph used (0.25). Density, pressure and the pair term are
// dimensionless and stay as they are. Two constants are retuned: the graph
// keeps a cohesive droplet whose own weight cannot spread it in three
// dimensions, so the gravity is four times the graph's and the attraction
// clamp is shallower. That lets the water run through a breach and level a
// tank, at about half the speed of the cell automaton it replaces.
constexpr float KernelRange=2*VoxelSize, Gravity=.112f*VoxelSize, Damping=.997f,
                SpeedClamp=.8f*VoxelSize, StepClamp=.4f*VoxelSize,
                Pressure=.028f, Crowded=1.75f, Sparse=-.2f, Pair=.09f;
constexpr int Reach=2;
// The body stops being simulated once every drop has stayed below this speed
// for Rest steps. Levelling water creeps at about a hundredth of a cell per
// step, so a threshold above that would freeze a tank half way through.
constexpr float RestSpeed=.004f*VoxelSize;
// A particle is drawn as a drop whose radius grows with the density around it,
// so a crowded fluid still covers the cells between its particles.
constexpr float DropBase=.3f*VoxelSize, DropFull=1.05f*VoxelSize;
inline bool open(Material m) { return m==Air || herb(m); }
inline float kernel(float d) { return std::max(0.f,1.f-d/KernelRange); }
inline Vec pairPush(float a,Vec z,float o) { return z*(a*(o+Pair*a)/(1.00001f-a)); }
inline Vec damp(Vec v) { return v*(Damping*std::min(1.f,SpeedClamp/(length(v)+1e-6f))); }
}

void Physics::wake(Cell p) {
    if(!water(at(p))) return;
    // Anything that touches the water wakes the whole body; the cells around a
    // drop belong to its blob and never become particles of their own.
    quiet=0;
    if(dropIndex.count(p) || paintedSet.contains(p)) return;
    // Standing water that nothing represents yet becomes a particle.
    dropIndex.emplace(p,uint32_t(drops.size()));
    drops.push_back({p.center(),{},0.f});
}
void Physics::wakeAround(Cell p) {
    for(Cell d:Neighbours) wake(p+d);
}

// Water is drawn as the drops: every particle paints the cells within its
// radius. A cell that was painted last step and is not painted now goes back
// to air, and a drop at rest keeps painting, so standing water stays put.
void Physics::paint() {
    CellSet covered;
    for(auto& d:drops) {
        const float r=DropBase+(DropFull-DropBase)*std::clamp(d.e/.5f,0.f,1.f);
        const int reach=int(r/VoxelSize);
        const Cell c=Cell::from(d.p);
        // The cell the particle is in always counts, wherever it sits inside it.
        covered.insert(c);
        for(int dz=-reach;dz<=reach;++dz) for(int dy=-reach;dy<=reach;++dy) for(int dx=-reach;dx<=reach;++dx) {
            const Cell q=c+Cell{dx,dy,dz};
            const Vec off=q.center()-d.p;
            if(dot(off,off)<=r*r) covered.insert(q);
        }
    }
    // Only free cells and the cells already ours are painted: a drop next to
    // the ground must not turn the ground itself into water.
    CellSet paintable;
    // A cell that turned solid since the last step (a falling block, a built
    // one) is not ours any more: painting it would turn the ground into water.
    for(Cell c:covered) if(open(at(c)) || (paintedSet.contains(c) && !fixture(at(c)))) paintable.insert(c);
    for(Cell c:painted) if(!paintable.contains(c) && water(at(c))) write(c,Air);
    painted.clear();
    painted.reserve(paintable.size());
    paintedSet.clear();
    for(Cell c:paintable) {
        if(herb(at(c)) && forces.size()<24) gust(c.center(),6,8);
        write(c,Lagoon);
        painted.push_back(c);
        paintedSet.insert(c);
    }
    dropIndex.clear();
    for(uint32_t i=0;i<drops.size();++i) dropIndex.emplace(Cell::from(drops[i].p),i);
}

unsigned Physics::pour(Vec point,float radius) {
    if(!(radius>0 && radius<=12) || radial(point)>Limit-radius) return 0;
    restoreGrass();
    unsigned count=0;
    for(int z=voxel(point.z-radius);z<=voxel(point.z+radius);++z)
    for(int y=voxel(point.y-radius);y<=voxel(point.y+radius);++y)
    for(int x=voxel(point.x-radius);x<=voxel(point.x+radius);++x) {
        Cell p{x,y,z};
        Vec off=p.center()-point;
        if(dot(off,off)>radius*radius || !open(at(p)) || dropIndex.count(p)) continue;
        dropIndex.emplace(p,uint32_t(drops.size()));
        drops.push_back({p.center(),{},0.f});
        ++count;
    }
    if(count) { quiet=0; paint(); gust(point,radius+6,10); }
    return count;
}

unsigned Physics::rain(Vec centre,float radius,unsigned count) {
    if(!(radius>0 && radius<=200) || !count) return 0;
    const Vec up=upAt(centre);
    Random rng{w.seed^uint32_t(ticks)*2654435761u};
    unsigned placed=0;
    for(unsigned i=0;i<count;++i) {
        Vec q=centre+Vec{rng.range(-radius,radius),rng.range(-radius,radius),rng.range(-radius,radius)};
        // Walk down to the ground: the drop lands in the last open cell above it.
        Cell above;
        bool ground=false,air=false;
        for(int step=0;step<800;++step) {
            Cell c=Cell::from(q);
            if(!c.valid()) break;
            Material m=at(c);
            // A drop that starts inside the ground has no open cell above it.
            if(m!=Air) { ground=air && fixture(m); break; }
            above=c;
            air=true;
            q=q-up*VoxelSize;
        }
        if(!ground || !open(at(above)) || dropIndex.count(above)) continue;
        dropIndex.emplace(above,uint32_t(drops.size()));
        drops.push_back({above.center(),{},0.f});
        ++placed;
    }
    if(placed) { quiet=0; paint(); }
    return placed;
}

void Physics::flow() {
    if(drops.empty()) { if(!painted.empty()) paint(); return; }
    if(quiet>=Rest) return;
    // The graph's step: measure the density around every particle, push the
    // crowded ones apart, pull the sparse ones together, then keep the result
    // out of the ground and of standing water.
    std::unordered_map<Cell,std::vector<uint32_t>,CellHash> grid;
    for(uint32_t i=0;i<drops.size();++i) grid[Cell::from(drops[i].p)].push_back(i);
    // The graph predicts every position first and measures both the density
    // and the pair forces between the predicted ones.
    std::vector<Vec> pred(drops.size());
    for(uint32_t i=0;i<drops.size();++i) {
        const Vec p=drops[i].p;
        pred[i]=p+damp(drops[i].v)-upAt(p)*Gravity;
    }
    std::vector<float> pressure(drops.size());
    for(uint32_t i=0;i<drops.size();++i) {
        const Cell c=Cell::from(drops[i].p);
        float density=0.f;
        for(int dz=-Reach;dz<=Reach;++dz) for(int dy=-Reach;dy<=Reach;++dy) for(int dx=-Reach;dx<=Reach;++dx) {
            auto g=grid.find(c+Cell{dx,dy,dz});
            if(g==grid.end()) continue;
            for(uint32_t j:g->second) {
                if(j!=i) { const float k=kernel(length(pred[i]-pred[j])); density+=k*k; }
            }
        }
        drops[i].e=density-1.f;
        pressure[i]=Pressure*std::max(drops[i].e-Crowded,Sparse);
    }
    auto free=[&](Vec q) {
        const Cell c=Cell::from(q);
        return c.valid() && !fixture(at(c)) && (!water(at(c)) || paintedSet.contains(c));
    };
    std::vector<Cell> moved;
    // The targets are collected first and applied afterwards, so the step does
    // not depend on the order of the drops.
    std::vector<Vec> next(drops.size());
    for(uint32_t i=0;i<drops.size();++i) {
        const Vec p=drops[i].p;
        const Vec X=pred[i];
        Vec D{};
        const Cell c=Cell::from(p);
        for(int dz=-Reach;dz<=Reach;++dz) for(int dy=-Reach;dy<=Reach;++dy) for(int dx=-Reach;dx<=Reach;++dx) {
            auto g=grid.find(c+Cell{dx,dy,dz});
            if(g==grid.end()) continue;
            for(uint32_t j:g->second) {
                if(j==i) continue;
                const Vec z=X-pred[j];
                D=D+pairPush(kernel(length(z)),z,pressure[i]+pressure[j]);
            }
        }
        D=D*2.f;
        const Vec Y=X+D*std::min(1.f,StepClamp/(length(D)+1e-6f));
        // Slide along whatever blocks the move, one axis at a time.
        Vec target=Y;
        if(!free(Y)) {
            const Vec sx{p.x+(Y.x-p.x),p.y,p.z}, sy{p.x,p.y+(Y.y-p.y),p.z}, sz{p.x,p.y,p.z+(Y.z-p.z)};
            target=free(sx) ? sx : free(sy) ? sy : free(sz) ? sz : p;
        }
        if(Cell::from(target)!=Cell::from(p)) {
            ++motion.transfers;
            // A moving drop disturbs what it leaves and what it reaches.
            moved.push_back(Cell::from(p));
            moved.push_back(Cell::from(target));
        }
        next[i]=target;
    }
    for(uint32_t i=0;i<drops.size();++i) {
        drops[i].v=next[i]-drops[i].p;
        drops[i].p=next[i];
    }
    bool still=true;
    for(uint32_t i=0;i<drops.size();++i) if(length(drops[i].v)>=RestSpeed) { still=false; break; }
    quiet=still?quiet+1:0;
    for(Cell c:moved) wakeAround(c);
    paint();
}
} // namespace planet
