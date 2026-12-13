#include "Physics.h"
#include <unordered_map>

namespace planet {
namespace {
constexpr size_t MaxFragment=65536;
constexpr size_t GravelLimit=300;
}
void Physics::detach(const std::vector<Cell>& rim,float supportRadius) {
    // Only components touching the cut can have lost support. Stop a search as
    // soon as it reaches deeper soil or an already certified support.
    // Prefer a path into the planet. A breadth-first fill around a shallow
    // cut can visit tens of thousands of cells before reaching solid ground.
    std::unordered_map<Cell,uint32_t,CellHash> visited;
    visited.reserve(rim.size()*3);
    for(const Body& body:bodies) for(auto part:body.cells) visited.emplace(part.p,0);
    float support2=supportRadius*supportRadius*Density*Density;
    uint32_t component=0;
    std::vector<uint32_t> pending;
    Body body;
    for(Cell seed:rim) {
        if(!visited.emplace(seed,++component).second) continue;
        body.cells.clear();
        body.cells.push_back({seed,at(seed)});
        pending.clear();
        pending.push_back(0);
        bool supported=false;
        while(!pending.empty() && !supported) {
            Part part=body.cells[pending.back()];
            pending.pop_back();
            if((ground(part.m) && part.p.energy()<=support2) || body.cells.size()>=MaxFragment) {
                supported=true;
                break;
            }
            size_t best=pending.size();
            int64_t low=INT64_MAX;
            for(Cell axis:Neighbours) {
                Cell q=part.p+axis;
                Material m=at(q);
                if(!fixture(m)) continue;
                auto [it,inserted]=visited.emplace(q,component);
                if(!inserted) {
                    if(it->second!=component) { supported=true; break; }
                    continue;
                }
                if(q.energy()<low) { low=q.energy(); best=pending.size(); }
                pending.push_back(uint32_t(body.cells.size()));
                body.cells.push_back({q,m});
            }
            if(best<pending.size()) std::swap(pending[best],pending.back());
        }
        if(!supported) {
            motion.detached+=unsigned(body.cells.size());
            bodies.push_back(std::move(body));
        }
    }
}

unsigned Physics::excavate(Vec point,float radius) {
    if(!(radius>0 && radius<=18) || radial(point)>Limit-radius) return 0;
    restoreGrass();
    std::vector<Cell> rim;
    std::vector<Part> grains;
    std::vector<Cell> removed;
    auto random=Random{w.seed^uint32_t(ticks)};
    for(int z=voxel(point.z-radius);z<=voxel(point.z+radius);++z)
    for(int y=voxel(point.y-radius);y<=voxel(point.y+radius);++y)
    for(int x=voxel(point.x-radius);x<=voxel(point.x+radius);++x) {
        Cell p{x,y,z};
        Vec off=p.center()-point;
        if(dot(off,off)>radius*radius) continue;
        auto m=at(p);
        if(m==Air || water(m)) continue;
        write(p,Air);
        removed.push_back(p);
        if(!fixture(m)) continue;
        if(grains.size()<72 && random.next()<.085f) grains.push_back({p,m});
        for(Cell d:Neighbours) {
            Cell q=p+d;
            Vec v=q.center()-point;
            if(dot(v,v)>radius*radius && fixture(at(q))) rim.push_back(q);
        }
    }
    if(removed.empty()) return 0;
    for(auto& body:bodies)
        std::erase_if(body.cells,[&](Part v){ return at(v.p)!=v.m; });
    std::erase_if(bodies,[](const Body& b){ return b.cells.empty(); });
    size_t firstBody=bodies.size();
    detach(rim,std::max(0.f,float(radial(point))-radius-6*VoxelSize));
    clearRoots(point,radius,firstBody);
    Vec up=upAt(point);
    // Keep narrow cuts open. A single cut voxel must never immediately grow back.
    grains.resize(std::min(grains.size(),removed.size()/10));
    for(auto g:grains) {
        if(bodies.size()>=GravelLimit) break;
        // A fraction of the cut material survives as separate rigid voxels.
        Vec push=unit(g.p.center()-point);
        Body debris;
        debris.cells.push_back(g);
        debris.velocity=up*random.range(19,38)+push*11+random.ball()*9;
        write(g.p,g.m);
        bodies.push_back(std::move(debris));
    }
    for(Cell p:removed) wakeAround(p);
    gust(point,radius+14,34);
    return unsigned(removed.size());
}

Physics::Contact Physics::moveOne(Body& b,Cell delta,const CellSet& mobile) {
    // Remove this body's old footprint so self-overlap is not a collision.
    for(auto part:b.cells) write(part.p,Air);
    std::vector<Material> displaced;
    for(auto part:b.cells) {
        Cell q=part.p+delta;
        Material m=at(q);
        if(!q.valid() || fixture(m)) {
            bool supported=false;
            for(auto piece:b.cells) {
                for(Cell d:Neighbours) {
                    Cell adjacent=piece.p+d;
                    if(adjacent.energy()<piece.p.energy()-int64_t(radial(piece.p.center())*Density*.8f)
                            && fixture(at(adjacent)) && !mobile.contains(adjacent)) {
                        supported=true;
                        break;
                    }
                }
                if(supported) break;
            }
            for(auto original:b.cells) write(original.p,original.m);
            return supported ? Contact::Support : Contact::Obstacle;
        }
        // Water a drop already represents travels with the drop, so only
        // standing water is carried into a vacated cell; waking that cell
        // then makes a particle of it instead of counting the water twice.
        if(water(m) && !paintedSet.contains(q)) displaced.push_back(m);
    }
    for(auto part:b.cells) {
        Cell q=part.p+delta;
        if(herb(at(q))) ++motion.crushed;
        write(q,part.m);
    }
    // Every incoming fluid voxel occupies one vacated cell, including
    // partial overlaps between old and new footprints of the same fragment.
    for(auto& part:b.cells) {
        if(at(part.p)==Air) {
            if(!displaced.empty()) {
                write(part.p,displaced.back());
                displaced.pop_back();
                wake(part.p);
            }
            wakeAround(part.p);
        }
        part.p=part.p+delta;
    }
    return Contact::Free;
}

void Physics::moveBodies() {
    CellSet mobile;
    for(auto& b:bodies) for(auto part:b.cells) mobile.insert(part.p);
    for(Body& b:bodies) {
        if(b.cells.empty()) continue;
        for(auto part:b.cells) mobile.erase(part.p);
        Vec up=upAt(b.cells.front().p.center());
        b.velocity=b.velocity-up*(68*StepSeconds);
        // Integrate in world units, then traverse individual grid faces.
        Vec travel=b.velocity*(StepSeconds*Density);
        int n=std::max(1,int(std::ceil(length(travel)*2.5f)));
        bool stop=false;
        for(int i=0;i<n;++i) {
            Vec offset=b.offset+travel/float(n);
            Cell pending{cell(offset.x+.5f),cell(offset.y+.5f),cell(offset.z+.5f)};
            Contact contact=Contact::Free;
            // Each substep crosses at most one face per axis. Resolve ties
            // one face at a time: a diagonal corner alone cannot hold a body.
            while(pending!=Cell{}) {
                float x=pending.x ? std::abs(offset.x) : -1;
                float y=pending.y ? std::abs(offset.y) : -1;
                float z=pending.z ? std::abs(offset.z) : -1;
                Cell d=x>=y && x>=z ? Cell{pending.x,0,0} :
                       y>=z ? Cell{0,pending.y,0} : Cell{0,0,pending.z};
                contact=moveOne(b,d,mobile);
                if(contact!=Contact::Free) break;
                offset=offset-Vec{float(d.x),float(d.y),float(d.z)};
                pending=pending-d;
            }
            if(contact==Contact::Free) { b.offset=offset; continue; }

            float normal=dot(b.velocity,up);
            if(contact==Contact::Obstacle) b.velocity=-up*3;
            else {
                if(normal>0) b.velocity=b.velocity-up*normal;
                else b.velocity=(b.velocity-up*normal)*.45f-up*(normal*.20f);
                stop=++b.impacts>=3 || length(b.velocity)<4;
            }
            b.offset={};
            if(forces.size()<24) gust(b.cells.front().p.center(),7,12);
            break;
        }
        if(stop) {
            motion.landed+=unsigned(b.cells.size());
            b.cells.clear();
        } else {
            motion.loose+=unsigned(b.cells.size());
            for(auto part:b.cells) mobile.insert(part.p);
        }
    }
    std::erase_if(bodies,[](const Body& b){ return b.cells.empty(); });
}
} // namespace planet
