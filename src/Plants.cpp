#include "World.h"
#include "Parallel.h"
#include <bit>

namespace planet {
namespace {

struct Stamp {
    Vec centre,up;
    float r,flatten;
    Material material;
    bool leaves() const { return material>=Pine && material<=Scarlet; }
    bool covers(int x,int y,int z,uint32_t seed) const {
        Vec v=Vec{x+.5f,y+.5f,z+.5f}-centre;
        float h=dot(v,up);
        float d=(dot(v,v)+flatten*h*h)/(r*r);
        return d<=1 && (!leaves() || d<=.63f || d<=.63f+.44f*uniform(key(x,y,z,seed)));
    }
};

struct Bin {
    std::vector<uint32_t> stamps;
};
struct Patch {
    uint64_t mask{};
    std::vector<Brick> added;
};

// Placement reads pending shapes in order. Rasterization is partitioned by chunk,
// so trees crossing a boundary get identical leaves on either side.
struct Forest {
    World& world;
    std::vector<Stamp> shapes;
    std::vector<int> lookup;
    std::vector<Bin> bins;
    std::vector<int> active;
    explicit Forest(World& w):world(w),lookup(w.chunks.size(),-1) {}
    // A window on a large planet puts trees right at the edge of the cube, so
    // a crown reaches past it. Keep the chunk inside the window.
    static int chunkOf(float c) { return std::clamp(cell(c)>>5,WindowX,WindowX+Grid-1); }
    Material at(Vec p) const {
        Material m=world.at(p);
        if(m!=Air) return m;
        p=p*GroupDensity;
        int index=lookup[chunkSlot(chunkOf(p.x),chunkOf(p.y),chunkOf(p.z))];
        if(index<0) return Air;
        auto& bin=bins[index];
        for(auto id:bin.stamps) {
            auto& shape=shapes[id];
            if(shape.covers(cell(p.x),cell(p.y),cell(p.z),world.seed)) return shape.material;
        }
        return Air;
    }
    void raster(int id,Patch& patch) {
        // Existing mixed bricks have a unique owner. Defer allocation for uniform air
        // until all workers have stopped using pointers into the packed array.
        uint32_t chunk=world.chunks[id];
        if(chunk<Link && chunk!=Air) return;
        int ox=slotChunk(id%Grid,WindowX)*32,oy=slotChunk(id/Grid%Grid,WindowY)*32,oz=slotChunk(id/(Grid*Grid),WindowZ)*32;
        std::array<Brick,64> scratch{};
        std::array<Brick*,64> dst{};
        uint64_t original=0;
        for(int i=0;i<64;i++) {
            uint32_t ref=chunk<Link ? 0 : world.pages[chunk-Link].ref[i];
            if(ref==0) dst[i]=&scratch[i];
            else if(ref>=Link && ref<Packed) {
                dst[i]=&world.bricks[ref-Link];
                original|=1ull<<i;
            }
        }
        for(auto index:bins[lookup[id]].stamps) {
            const auto& s=shapes[index];
            Vec p=s.centre;
            const int xmax=std::min(ox+31,cell(p.x+s.r));
            const int ymax=std::min(oy+31,cell(p.y+s.r));
            const int zmax=std::min(oz+31,cell(p.z+s.r));
            for(int z=std::max(oz,cell(p.z-s.r));z<=zmax;z++)
            for(int y=std::max(oy,cell(p.y-s.r));y<=ymax;y++)
            for(int x=std::max(ox,cell(p.x-s.r));x<=xmax;x++) {
                if(!s.covers(x,y,z,world.seed)) continue;
                int b=(x-ox)/8+4*((y-oy)/8)+16*((z-oz)/8);
                if(!dst[b]) continue;
                auto& v=dst[b]->cell[(x&7)+8*(y&7)+64*(z&7)];
                if(v==Air || (!s.leaves() && v>=Pine && v<=Scarlet)) {
                    v=s.material;
                    patch.mask|=1ull<<b;
                }
            }
        }
        patch.mask&=~original;
        patch.added.reserve(std::popcount(patch.mask));
        for(auto mask=patch.mask;mask;mask&=mask-1) patch.added.push_back(scratch[std::countr_zero(mask)]);
    }
    void bake(unsigned workers) {
        std::vector<Patch> patches(active.size());
        parallelFor(int(active.size()),workers,[&](int i) { raster(active[i],patches[i]); });
        for(size_t i=0;i<active.size();++i) {
            auto& patch=patches[i];
            if(!patch.mask) continue;
            auto& ref=world.chunks[active[i]];
            if(ref==Air) {
                ref=Link+uint32_t(world.pages.size());
                world.pages.push_back({});
            }
            auto& page=world.pages[ref-Link];
            for(auto& brick:patch.added) {
                page.ref[std::countr_zero(patch.mask)]=Link+uint32_t(world.bricks.size());
                world.bricks.push_back(brick);
                patch.mask&=patch.mask-1;
            }
        }
    }
};

void mass(Forest& w,Vec p,Vec up,float r,float aspect,Material m) {
    p=p*GroupDensity;
    r*=GroupDensity;
    uint32_t index=uint32_t(w.shapes.size());
    w.shapes.push_back({p,up,r,1.f/(aspect*aspect)-1,m});
    for(int z=Forest::chunkOf(p.z-r);z<=Forest::chunkOf(p.z+r);z++)
    for(int y=Forest::chunkOf(p.y-r);y<=Forest::chunkOf(p.y+r);y++)
    for(int x=Forest::chunkOf(p.x-r);x<=Forest::chunkOf(p.x+r);x++) {
        int id=chunkSlot(x,y,z);
        if(w.lookup[id]<0) {
            w.lookup[id]=int(w.bins.size());
            w.bins.emplace_back();
            w.active.push_back(id);
        }
        auto& bin=w.bins[w.lookup[id]];
        bin.stamps.push_back(index);
    }
}
void limb(Forest& w,Vec from,Vec to,float base,Material m) {
    // Thin tips need more samples than a thick, nearly cylindrical trunk.
    float end=std::max(.46f,base*.54f);
    int steps=int(length(to-from)/std::min(.82f,end*.71f))+1;
    for(int i=0;i<=steps;i++) {
        float t=float(i)/steps;
        mass(w,from+(to-from)*t,{},mix(base,end,t),1,m);
    }
}
void conifer(Forest& w,Vec root,Vec n,Random& rng) {
    const Vec u=tangent(n),v=cross(n,u);
    float h=rng.range(29,56),width=h*rng.range(.145f,.202f),angle=rng.range(0,6.28f);
    limb(w,root-n*2,root+n*(h*.89f),h*.048f,Bark);
    // Keep the narrow upper tiers connected above the end of the trunk.
    limb(w,root+n*(h*.84f),root+n*h,2.2f,Pine);
    for(int i=0;i<9;++i) {
        float t=i/8.f;
        Vec centre=root+n*(h*(.24f+.75f*t));
        float r=width*(1.12f-.91f*t);
        mass(w,centre,n,r,.62f,Pine);
        for(int j=0;j<5;++j) {
            Vec offset=(u*std::cos(angle)+v*std::sin(angle))*(r*.69f)-n*(r*.26f);
            mass(w,centre+offset,n,r*.57f,.65f,Pine);
            angle+=1.29f;
        }
    }
    ++w.world.treeCount;
}

void acacia(Forest& w,Vec root,Vec n,Random& rng) {
    Vec u=tangent(n),v=cross(n,u);
    float h=rng.range(17,30),angle=rng.range(0,6.28f);
    Vec fork=root+n*(h*.49f)+u*rng.range(-4,4);
    limb(w,root-n*2,fork,2.1f,Bark);
    for(int i=0;i<5;++i) {
        Vec offset=(u*std::cos(angle)+v*std::sin(angle))*rng.range(4,12);
        Vec tip=fork+offset+n*rng.range(.34f*h,.59f*h);
        limb(w,fork,tip,1.35f,Bark);
        mass(w,tip,n,rng.range(7,12),.34f,i==0 ? Lime : Leaf);
        angle+=2.4f;
    }
    ++w.world.treeCount;
}

void tree(Forest& w,Vec root,Vec n,Random& rng,float hue,bool tropical) {
    const Vec u=tangent(n), v=cross(n,u);
    const float h=tropical ? rng.range(41,63) : rng.range(26,48);
    const float spread=h*rng.range(.23f,.35f);
    const Vec lean=u*rng.range(-5,5)+v*rng.range(-5,5);
    const Vec crown=root+n*h+lean;
    const Material bark=!tropical && rng.next()<.23f ? Birch : Bark;
    Material leaf=hue<-.66f ? Scarlet : hue<-.55f ? Amber : hue<-.39f ? Gold :
                  hue<.035f ? Lime : hue<.64f ? Leaf : Pine;
    if(tropical) leaf=hue<.15f ? Leaf : Pine;
    limb(w,root-n*2,crown,h*.061f,bark);
    float phase=rng.range(0,6.28f);
    for(int i=0;i<8;i++) {
        float t=i/8.f;
        float angle=phase+i*2.39996f;
        Vec radial=u*std::cos(angle)+v*std::sin(angle);
        Vec branch=root+(crown-root)*(.25f+t*.48f);
        Vec tip=crown+radial*(spread*rng.range(.57f,1.08f)) - n*(h*(.34f-t*.38f));
        Vec elbow=(branch+tip)*.5f+radial*2.f-n*2;
        limb(w,branch,elbow,h*.028f,bark);
        limb(w,elbow,tip,.89f,bark);
        Vec side=cross(n,radial);
        for(float sign:{-1.f,1.f}) {
            Vec fork=elbow+(tip-elbow)*.41f;
            Vec twig=tip+side*(sign*spread*.46f)-n*(spread*.23f);
            limb(w,fork,twig,.59f,bark);
            mass(w,twig,n,spread*.23f,.72f,leaf);
        }
        float r=spread*rng.range(.56f,.87f);
        mass(w,tip,n,r,.80f,leaf);
        for(int bud=0;bud<4;bud++) {
            Vec offset=rng.ball()*r;
            mass(w,tip+offset,n,r*.54f,.85f,(bud==0 && leaf==Leaf) ? Lime : leaf);
        }
    }
    mass(w,crown+n*2,n,spread*.82f,.9f,leaf);
    ++w.world.treeCount;
}

} // namespace
void scatterTrees(World& world,unsigned workers) {
    Forest w(world);
    Random rng{world.seed+983};
    // Sample area uniformly. Keep a separate stream per candidate so changing
    // a tree's crown does not relocate every subsequent tree on the planet.
    // A window on a larger planet cannot draw directions from the whole sphere,
    // because every one of them would miss: there they come from the loaded
    // cube, and the count follows the area so the density stays the same.
    const bool whole=fitsWindow(Sea,PlanetCentre);
    const double area=whole ? 4*3.14159265358979*double(Sea)*Sea
                            : double(2*Half*GroupSize)*double(2*Half*GroupSize);
    const int count=int(72500.0*area/(4*3.14159265358979*1536.0*1536.0));
    // Sixty-four bits: seventy thousand samples times fifty-one thousand
    // overflows a thirty-two bit int and silently drops the forest tail.
    const int forestFrom=int(int64_t(count)*51000/72500);
    for(int i=0;i<count;++i) {
        Vec n=whole ? unit(rng.ball())
                    : upAt(Vec{rng.range(-1,1),rng.range(-1,1),rng.range(-1,1)}*(Half*GroupSize));
        Material floor;
        float r=world.floorRadius(n,&floor)-SurfaceClearance;
        if(!grassland(floor) && floor!=Dune && floor!=Snow) continue;
        if(i>=forestFrom && floor!=Podzol && floor!=Humus && floor!=Turf) continue;
        Vec root=atRadius(n,double(r));
        if(w.at(root+n*5)!=Air) continue;
        Random plant{hash(world.seed+uint32_t(i)*137u)};
        float forest=smooth(-.52f,.40f,noise(root/113,world.seed+42));
        float chance=plant.next();
        if(chance<.035f || (floor==Moss && chance<.11f)) {
            mass(w,root,n,plant.range(2,7),.76f,Stone);
            continue;
        }
        if(floor==Moss || floor==Snow || floor==Dune || floor==Alpine) continue;
        float density=0;
        switch(floor) {
            case Meadow: density=.032f+.13f*forest; break;
            case Turf: density=.39f+.55f*forest; break;
            case Podzol: density=.44f+.52f*forest; break;
            case Humus: density=.76f+.24f*forest; break;
            case Ochre: density=.11f+.10f*forest; break;
            case Silt: density=.18f+.36f*forest; break;
            case Steppe: density=.03f; break;
            default: break;
        }
        if(chance>.035f+density) continue;
        if(chance<.088f) {
            mass(w,root+n*1.6f,n,plant.range(3,7),.75f,floor==Podzol ? Pine : Leaf);
        } else if(w.at(root+n*23)==Air && w.at(root+n*37)==Air) {
            if(floor==Podzol) conifer(w,root,n,plant);
            else if(floor==Ochre) acacia(w,root,n,plant);
            else {
                float hue=noise(root/92,world.seed+71)+plant.range(-.21f,.21f)+.10f;
                tree(w,root,n,plant,hue,floor==Humus);
            }
        }
    }
    w.bake(workers);
}

namespace {
void wildflower(World& w,Vec p,Vec n,uint32_t h,Material petals) {
    Flower flower{int16_t(groupIndex(p.x)),int16_t(groupIndex(p.y)),int16_t(groupIndex(p.z)),0,uint32_t(w.flowerCells.size())};
    auto place=[&](int x,int y,int z,Material m) {
        if(!w.grow(x,y,z,m)) return;
        w.flowerCells.push_back({int8_t(x-flower.x),int8_t(y-flower.y),int8_t(z-flower.z),m});
        ++flower.count;
    };
    // Bridge every crossed face, including diagonal steps. Fine templates
    // use these adjacencies to grow narrow stems into the petals.
    auto connect=[&](Vec a,Vec b,Material m) {
        int x=groupIndex(a.x),y=groupIndex(a.y),z=groupIndex(a.z);
        int steps=int(length(b-a)*Density)+1;
        for(int i=1;i<=steps;++i) {
            Vec q=a+(b-a)*(float(i)/steps);
            int X=groupIndex(q.x),Y=groupIndex(q.y),Z=groupIndex(q.z);
            if(x!=X) { x=X; place(x,y,z,m); }
            if(y!=Y) { y=Y; place(x,y,z,m); }
            if(z!=Z) { z=Z; place(x,y,z,m); }
        }
    };
    float height=3.2f+uniform(hash(h))*2.2f;
    Vec top=p+n*height;
    Vec u=tangent(n), v=cross(n,u);
    place(groupIndex(top.x),groupIndex(top.y),groupIndex(top.z),Sun);
    connect(p,top,Stem);
    for(int i=0;i<6;i++) {
        float angle=i*1.047198f+uniform(h);
        Vec axis=u*std::cos(angle)+v*std::sin(angle);
        connect(top,top+axis*.88f+n*.18f,petals);
    }
    for(float sign:{-1.f,1.f}) {
        Vec joint=p+n*(height*(.45f+sign*.09f));
        connect(joint,joint+n*.384f+u*(sign*.8f),Stem);
    }
    w.flowers.push_back(flower);
    ++w.flowerCount;
}
struct Shoot {
    int16_t x,y,z;
    Material soil;
    float patch;
};
void grass(World& w,const Shoot& shoot) {
    Vec p=groupCentre(shoot.x,shoot.y,shoot.z);
    uint32_t h=key(shoot.x,shoot.y,shoot.z,w.seed);
    Vec n=upAt(p);
    // A neighbouring blade or petal may already occupy this cell.
    if(w.at(p+n*(1.12f*GroupSize))!=Air) return;
    float patch=shoot.patch;
    const Material soil=shoot.soil;
    const bool flowers=soil==Meadow || soil==Turf || soil==Alpine || soil==Silt;
    if (flowers && patch>.23f && ((h>>8)&127)<(soil==Meadow ? 6u : 3u)) {
        int kind=std::min(5,int((noise(p/23,w.seed+87)+1)*3));
        constexpr Material petals[]={Iris,Daisy,Rose,Poppy,Sun,Iris};
        wildflower(w,p,n,h,petals[kind]);
    } else {
        float height=1.05f+uniform(hash(h))*2.25f+patch;
        Material m=(h&32) ? Grass : LightGrass;
        if(soil==Ochre) m=patch<-.24f ? Sage : Straw;
        if(soil==Steppe) { m=patch>.26f ? Straw : Sage; height*=.8f; }
        if(soil==Meadow && patch<-.32f) m=Sage;
        if(soil==Podzol || soil==Silt || soil==Humus) m=Fern;
        if(soil==Moss || soil==Alpine) { m=Sage; height*=.72f; }
        if(soil==Silt) height+=.85f;
        Blade blade{shoot.x,shoot.y,shoot.z,0,m};
        auto path=blade.path();
        unsigned bit=1;
        for(float t=RootHeight;t<=height && bit<=UINT16_MAX;t+=StemStep,bit<<=1) {
            Vec q=path.point(t);
            if(w.grow(groupIndex(q.x),groupIndex(q.y),groupIndex(q.z),m)) blade.mask|=uint16_t(bit);
        }
        if(blade.mask) w.blades.push_back(blade);
    }
}
} // namespace

void findShoots(const World& w,int slice,std::vector<Shoot>& shoots) {
    for(int id=slice*Grid*Grid;id<(slice+1)*Grid*Grid;++id) {
        const auto top=w.chunks[id];
        if(top<Link) continue;
        const int ox=slotChunk(id%Grid,WindowX)*32,oy=slotChunk(id/Grid%Grid,WindowY)*32,oz=slotChunk(id/(Grid*Grid),WindowZ)*32;
        for(int b=0;b<64;b++) {
            const auto leaf=w.pages[top-Link].ref[b];
            if(leaf<Link || leaf>=Packed) continue;
            const int bx=ox+b%4*8,by=oy+b/4%4*8,bz=oz+b/16*8;
            for(int i=0;i<512;i++) {
                Material soil=decodeMaterial(w.bricks[leaf-Link].cell[i]);
                if(!grassland(soil)) continue;
                int x=bx+i%8,y=by+i/8%8,z=bz+i/64;
                uint32_t h=key(x,y,z,w.seed);
                uint32_t density=(soil==Meadow || soil==Silt) ? 4 : (soil==Moss || soil==Steppe ? 1 : 2);
                if((h&7)>=density) continue;
                Vec p=groupCentre(x,y,z);
                if(w.at(p+upAt(p)*(1.12f*GroupSize))==Air)
                    shoots.push_back({int16_t(x),int16_t(y),int16_t(z),soil,noise(p/15,w.seed+341)});
            }
        }
    }
}
void growPlants(World& w,unsigned workers) {
    std::array<std::vector<Shoot>,Grid> shoots;
    parallelFor(Grid,workers,[&](int i){ findShoots(w,i,shoots[i]); });
    w.firstBlade.resize(w.chunks.size()+1);
    size_t candidates=0;
    for(auto& batch:shoots) candidates+=batch.size();
    w.blades.reserve(candidates);
    size_t next=0;
    for(auto& batch:shoots) for(const auto& shoot:batch) {
        size_t id=chunkSlot(shoot.x>>5,shoot.y>>5,shoot.z>>5);
        while(next<=id) w.firstBlade[next++]=uint32_t(w.blades.size());
        grass(w,shoot);
    }
    while(next<w.firstBlade.size()) w.firstBlade[next++]=uint32_t(w.blades.size());
}
} // namespace planet
