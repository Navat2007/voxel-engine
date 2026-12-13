#include "Physics.h"

namespace planet {
namespace {
constexpr size_t WorkLimit=4096;
constexpr int HeadLimit=32*Density;
inline bool open(Material m) { return m==Air || herb(m); }

// Find connected water above a low spillway. A single column is insufficient
// when the free surface is on the other side of a submerged obstruction.
Cell pressureSource(const Physics& physics,Cell p,int64_t outlet,const CellSet& moved) {
    constexpr int reach=9,width=reach*2+1;
    std::array<Cell,384> queue;
    std::array<bool,width*width*width> seen{};
    queue[0]=p;
    size_t tail=1;
    seen[seen.size()/2]=true;
    for(size_t i=0;i<tail && tail<queue.size();i++) {
        for(Cell d:Neighbours) {
            Cell neighbour=queue[i]+d;
            Cell v=neighbour-p;
            if(std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)})>reach) continue;
            const int id=(v.x+reach)+width*((v.y+reach)+width*(v.z+reach));
            if(seen[id]) continue;
            seen[id]=true;
            if(!water(physics.at(neighbour))) continue;
            if(neighbour.energy()>outlet && !moved.contains(neighbour)) return neighbour;
            queue[tail++]=neighbour;
            if(tail==queue.size()) break;
        }
    }
    return p;
}
}
void Physics::wake(Cell p) {
    if(water(at(p)) && queued.insert(p).second) activeWater.push_back(p);
}
void Physics::wakeAround(Cell p) {
    for(Cell d:Neighbours) wake(p+d);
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
        if(dot(off,off)>radius*radius || !open(at(p))) continue;
        write(p,Lagoon);
        wake(p);
        wakeAround(p);
        ++count;
    }
    if(count) gust(point,radius+6,10);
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
        if(!ground || !open(at(above))) continue;
        write(above,Lagoon);
        wake(above);
        wakeAround(above);
        ++placed;
    }
    return placed;
}

void Physics::flow() {
    // Each water voxel carries a single conserved unit. Active cells alone
    // are visited. The queue is FIFO and newly activated work waits one tick.
    const size_t count=std::min(activeWater.size(),WorkLimit);
    int searches=48;
    transported.clear();
    for(size_t i=0;i<count;++i) {
        Cell p=activeWater.front();
        activeWater.pop_front();
        queued.erase(p);
        if(!water(at(p))) continue;
        if(transported.contains(p)) { wake(p); continue; }
        Cell source=p, dest=p;
        const int64_t height=p.energy();
        int64_t best=height;
        int first=int(key(p.x,p.y,p.z,uint32_t(ticks))%6);
        Cell outlet=p;
        for(int j=0;j<6;++j) {
            Cell q=p+Neighbours[(first+j)%6];
            if(!q.valid() || !open(at(q))) continue;
            if(outlet==p || q.energy()<outlet.energy()) outlet=q;
            if(q.energy()<best) { best=q.energy(); dest=q; }
        }
        if(outlet==p) continue;
        const int radius=int(radial(p.center())*Density);

        // At a ledge the steepest route can cross two faces. At least one
        // face-connected path must be open, so a sealed corner cannot leak.
        if(height-best<radius*.9f) {
            for(int j=0;j<6;++j) {
                Cell axis=Neighbours[(first+j)%6];
                Cell via=p+axis;
                if(!via.valid() || !open(at(via)) || via.energy()>height+int(radius*.8f)) continue;
                for(Cell d:Neighbours) {
                    if(d==axis) continue;
                    Cell q=via+d;
                    if(q.valid() && q.energy()<best && open(at(q))) {
                        best=q.energy(); dest=q;
                    }
                }
            }
        }

        // A column with a free side can push one unit out at its base. Take
        // that unit from the top, which transmits pressure through connected
        // water without copying the entire column or inventing a source.
        if(dest==p) {
            Cell top=p;
            for(int depth=0;depth<HeadLimit;++depth) {
                Cell higher=top;
                for(Cell d:Neighbours) {
                    Cell q=top+d;
                    if(q.energy()>higher.energy() && water(at(q)) && !transported.contains(q))
                        higher=q;
                }
                if(higher==top) break;
                top=higher;
            }
            if(top.energy()>outlet.energy()) {
                source=top; dest=outlet;
            } else if(outlet.energy()-height<radius*1.35f) {
                if(searches==0) { wake(p); continue; }
                --searches;
                Cell donor=pressureSource(*this,p,outlet.energy(),transported);
                if(donor!=p) { source=donor; dest=outlet; }
            }
        }
        if(dest==p) continue;
        auto m=at(source);
        if(herb(at(dest)) && forces.size()<24) gust(dest.center(),6,8);
        write(source,Air);
        write(dest,m);
        ++motion.transfers;
        transported.insert(dest);
        wakeAround(source);
        wakeAround(dest);
        wake(dest);
        if(source!=p) wake(p);
    }
}
} // namespace planet
