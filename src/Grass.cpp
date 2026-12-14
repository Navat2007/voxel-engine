#include "Physics.h"
#include <bit>

namespace planet {
namespace {
constexpr float PatchRadius=52;
// Springs move sections of a plant, each containing up to 125 fine cells.
struct Section {
    int x,y,z;
    static Section from(Vec p) { return {groupIndex(p.x),groupIndex(p.y),groupIndex(p.z)}; }
    Section operator+(Section q) const { return {x+q.x,y+q.y,z+q.z}; }
    Vec center() const { return groupCentre(x,y,z); }
    bool operator==(const Section&) const=default;
};
template<class Visit>
void nearBlades(const World& world,Vec centre,float radius,Visit visit) {
    if(world.firstBlade.empty()) return;
    auto chunk=[](float v) { return std::clamp(groupIndex(v)>>5,WindowX,WindowX+Grid-1); };
    for(int z=chunk(centre.z-radius);z<=chunk(centre.z+radius);++z)
    for(int y=chunk(centre.y-radius);y<=chunk(centre.y+radius);++y)
    for(int x=chunk(centre.x-radius);x<=chunk(centre.x+radius);++x) {
        size_t id=chunkSlot(x,y,z);
        for(uint32_t i=world.firstBlade[id];i<world.firstBlade[id+1];++i) {
            Vec v=world.blades[i].base()-centre;
            if(dot(v,v)<=radius*radius) visit(i);
        }
    }
}

template<class Visit>
void eachSample(const Blade& b,Visit visit) {
    auto path=b.path();
    float t=RootHeight;
    for(unsigned mask=b.mask;mask;mask>>=1,t+=StemStep)
        if(mask&1) visit(Section::from(path.point(t)),t);
}
} // namespace

void Physics::clearRoots(Vec point,float radius,size_t firstBody) {
    CellSet loose;
    for(size_t i=firstBody;i<bodies.size();i++) for(auto part:bodies[i].cells) {
        if(!ground(part.m)) continue;
        loose.insert({parent(part.p.x),parent(part.p.y),parent(part.p.z)});
        radius=std::max(radius,length(part.p.center()-point));
    }
    nearBlades(w,point,radius+6,[&](uint32_t i) {
        const auto& b=w.blades[i];
        Section root{b.x,b.y,b.z};
        bool broken=!fixture(w.at(root.x,root.y,root.z)) || loose.contains({root.x,root.y,root.z});
        eachSample(b,[&](Section p,float) { if(w.at(p.x,p.y,p.z)!=b.material || w.divided(p.x,p.y,p.z)) broken=true; });
        if(!broken) return;
        eachSample(b,[&](Section p,float) {
            w.eraseHerbs(p.x,p.y,p.z,dirty);
        });
    });
    for(auto& flower:w.flowers) {
        Section root{flower.x,flower.y,flower.z};
        Vec v=root.center()-point;
        if(dot(v,v)>(radius+9)*(radius+9)) continue;
        bool broken=!fixture(w.at(root.x,root.y,root.z)) || loose.contains({root.x,root.y,root.z});
        for(unsigned i=0;i<flower.count && !broken;i++) {
            auto c=w.flowerCells[flower.start+i];
            auto q=root+Section{c.x,c.y,c.z};
            broken=w.at(q.x,q.y,q.z)!=c.m || w.divided(q.x,q.y,q.z);
        }
        if(!broken) continue;
        for(unsigned i=0;i<flower.count;i++) {
            auto c=w.flowerCells[flower.start+i];
            Section q=root+Section{c.x,c.y,c.z};
            w.eraseHerbs(q.x,q.y,q.z,dirty);
        }
    }
}

void Physics::restoreGrass() {
    // Undo visual poses before an edit or a fluid/rigid-body step. Only
    // reversible grass changes are in this list. Terrain edits are permanent.
    for(auto i=restore.rbegin();i!=restore.rend();++i) w.set(i->x,i->y,i->z,i->m,&dirty);
    restore.clear();
}
void Physics::selectGrass(Vec centre) {
    if(!refreshGrass && length(centre-patchCentre)<5 && !springs.empty()) return;
    refreshGrass=false;
    patchCentre=centre;
    std::vector<uint32_t> ids;
    nearBlades(w,centre,PatchRadius,[&](uint32_t id){ ids.push_back(id); });
    if(gustTime && length(centre-gustCentre)>PatchRadius-22) {
        nearBlades(w,gustCentre,22,[&](uint32_t id){ ids.push_back(id); });
        std::sort(ids.begin(),ids.end());
        ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
    }
    std::vector<Spring> next;
    next.reserve(ids.size());
    size_t cursor=0;
    for(uint32_t id:ids) {
        while(cursor<springs.size() && springs[cursor].id<id) ++cursor;
        if(cursor<springs.size() && springs[cursor].id==id) next.push_back(springs[cursor]);
        else next.push_back({id});
    }
    springs.swap(next);
}

void Physics::bendGrass(Vec eye) {
    Vec up=upAt(eye);
    float groundHeight=w.floorRadius(up);
    float altitude=float(radial(eye))-groundHeight;
    Vec focus=atRadius(up,groundHeight);
    if((altitude>95 && !gustTime) || w.blades.empty()) {
        w.releasePoses(dirty);
        springs.clear();
        lastEye=eye;
        return;
    }
    if(length(focus-poolCentre)>PatchRadius) {
        w.releasePoses(dirty);
        poolCentre=focus;
    }
    selectGrass(altitude>95 ? eye : focus);
    Vec path=eye-lastEye;
    lastEye=eye;
    bool walking=altitude<23 && length(path)>.008f && length(path)<12;
    Vec windDir=unit(tangent(up)*.84f+cross(up,tangent(up))*.54f);
    const float clock=float(ticks%360000)*StepSeconds;
    for(auto& s:springs) {
        auto& blade=w.blades[s.id];
        if(!fixture(w.at(blade.x,blade.y,blade.z))) continue;
        Vec base=blade.base();
        Vec n=upAt(base);
        Vec v=base-focus;
        float range=length(v);
        float envelope=1-smooth(PatchRadius-12,PatchRadius,range);
        float phase=dot(base,windDir);
        float breeze=windEnabled ? .75f*std::sin(phase*.105f-clock*2.7f)
             +.45f*std::sin(phase*.26f+base.y*.14f-clock*4.f)+.21f : 0;
        Vec target=windDir*(breeze*envelope);
        if(walking && range<8) {
            Vec push=unit(v+unit(path)*2);
            target=target+push*(3.7f*(1-smooth(1,8,range)));
        }
        for(const Force& force:forces) {
            Vec away=base-force.origin;
            float d=length(away);
            if(d>=force.radius) continue;
            Vec dir=unit(away-n*dot(n,away)+windDir*.85f);
            s.velocity=s.velocity+dir*(force.strength*(1-smooth(0,force.radius,d)));
        }
        // Damped, root-constrained spring in each blade's local tangent plane.
        Vec acceleration=(target-s.displacement)*99-s.velocity*11;
        s.velocity=s.velocity+acceleration*StepSeconds;
        s.velocity=s.velocity-n*dot(s.velocity,n);
        s.displacement=s.displacement+s.velocity*StepSeconds;
        float bend=length(s.displacement);
        if(bend>3.5f) { s.displacement=s.displacement*(3.5f/bend); bend=3.5f; }
        motion.peakBend=std::max(motion.peakBend,bend);
        if(bend<.42f*GroupSize) continue;
        const float h=RootHeight+(std::bit_width(unsigned(blade.mask))-1)*StemStep;
        eachSample(blade,[&](Section p,float t) {
            if(w.at(p.x,p.y,p.z)!=blade.material || w.divided(p.x,p.y,p.z)) return;
            float fraction=t/std::max(1.7f,h);
            Vec offset=s.displacement*(fraction*fraction);
            float lean=std::min(t*.72f,length(offset));
            Vec bent=p.center()+unit(offset)*lean-n*(.46f*lean*lean/t);
            Section q=Section::from(bent);
            if(p==q || w.at(q.x,q.y,q.z)!=Air || w.divided(q.x,q.y,q.z)) return;
            restore.push_back({p.x,p.y,p.z,blade.material});
            restore.push_back({q.x,q.y,q.z,Air});
            w.set(p.x,p.y,p.z,Air,&dirty,true);
            w.set(q.x,q.y,q.z,blade.material,&dirty,true);
            ++motion.bent;
        });
    }
}
} // namespace planet
