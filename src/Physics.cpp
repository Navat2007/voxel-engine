#include "Physics.h"
#include <limits>

namespace planet {
bool Physics::write(Cell p,Material m) {
    return w.setFine(p.x,p.y,p.z,m,&dirty);
}

std::optional<Cell> Physics::pick(Vec origin,Vec direction,bool throughWater) const {
    // Grid DDA uses the same voxel centres and face convention as Planet.hlsl.
    if(dot(direction,direction)<1.e-10f) return {};
    Vec d=unit(direction);
    // The shell that bounds the walk hangs on the planet centre, not on the
    // origin of the window.
    const Vec o=origin-PlanetCentre;
    float closest=-dot(o,d);
    Vec offset=o+d*closest;
    float disc=Limit*Limit-dot(offset,offset);
    if(disc<0) return {};
    float near=std::max(0.f,closest-std::sqrt(disc)),far=closest+std::sqrt(disc);
    if(far<near) return {};
    Vec p=origin+d*near;
    Cell c=Cell::from(p);
    p=p*Density;
    // A pick from orbit may cross tens of thousands of cells.
    auto delta=[](float v) { return v==0 ? std::numeric_limits<double>::infinity() : 1./std::abs(v); };
    auto edge=[](int i,float v,float u) {
        return u==0 ? std::numeric_limits<double>::infinity() : (i+(u>0?1:0)-double(v))/u;
    };
    struct Crossing { double x,y,z; };
    Crossing dt{delta(d.x),delta(d.y),delta(d.z)};
    Crossing wall{edge(c.x,p.x,d.x),edge(c.y,p.y,d.y),edge(c.z,p.z,d.z)};
    while(c.valid()) {
        auto m=at(c);
        if(fixture(m) || (!throughWater && water(m))) return c;
        double next=std::min({wall.x,wall.y,wall.z});
        if(next>(far-near)*Density) break;
        if(wall.x==next) { c.x+=d.x>0?1:-1; wall.x+=dt.x; }
        if(wall.y==next) { c.y+=d.y>0?1:-1; wall.y+=dt.y; }
        if(wall.z==next) { c.z+=d.z>0?1:-1; wall.z+=dt.z; }
    }
    return {};
}

bool Physics::interact(Tool tool,Vec origin,Vec dir) {
    auto hit=pick(origin,dir,tool!=Tool::Pour && tool!=Tool::Gust);
    if(!hit) return false;
    Vec p=hit->center();
    if(tool==Tool::Chip) return excavate(p,.45f*VoxelSize)>0;
    if(tool==Tool::Dig) return excavate(p,2.1f)>0;
    // A blast takes a sphere of 34 cells and throws the debris wider.
    if(tool==Tool::Blast) return excavate(p,3.4f)>0;
    if(tool==Tool::Build) return place(origin,dir,Stone);
    if(tool==Tool::Pour) return pour(p+upAt(p)*3.1f,1.30f)>0;
    gustCentre=p;
    gustTime=65;
    refreshGrass=true;
    gust(p);
    return true;
}

bool Physics::place(Vec origin,Vec dir,Material m) {
    if(!fixture(m)) return false;
    auto hit=pick(origin,dir,true);
    if(!hit) return false;
    // Walk the ray again in half-cell steps and take the last open cell before
    // the surface: that is the face the cursor points at. A ray that starts
    // inside the solid meets it at once and places nothing.
    const Vec step=unit(dir)*VoxelSize*.5f;
    const float reach=length(hit->center()-origin)+VoxelSize;
    Vec p=origin;
    Cell target;
    bool open=false;
    for(int i=0;i<40000 && length(p-origin)<=reach;++i) {
        Cell c=Cell::from(p);
        if(!c.valid() || fixture(at(c))) break;
        target=c;
        open=true;
        p=p+step;
    }
    if(!open || at(target)!=Air) return false;
    if(!write(target,m)) return false;
    // A block placed next to sleeping water has to wake it.
    wakeAround(target);
    return true;
}

void Physics::gust(Vec p,float radius,float impulse) {
    if(radius>0) forces.push_back({p,radius,impulse});
}
void Physics::step(Vec eye) {
    restoreGrass();
    motion.loose=motion.transfers=motion.bent=0;
    motion.peakBend=0;
    ++ticks;
    moveBodies();
    flow();
    bendGrass(eye);
    if(gustTime && --gustTime==0) refreshGrass=true;
    forces.clear();
}
} // namespace planet
