#include "Climate.h"

#include "Parallel.h"
#include <bit>
#include <chrono>

namespace planet {
namespace {
struct Field {
    float distance,temperature,moisture,exposure,valley;
};
Field blend(Field a,Field b,float t) {
    return {mix(a.distance,b.distance,t),mix(a.temperature,b.temperature,t),
            mix(a.moisture,b.moisture,t),mix(a.exposure,b.exposure,t),mix(a.valley,b.valley,t)};
}
// Tunnels: two noise fields whose zero crossings meet. A cell is carved where
// both are near zero, which gives winding passages instead of round rooms.
// The band keeps carving below the surface skin so entrances stay rare, and
// PlantReach is how far a blade or flower can write above its root.
constexpr float CaveDepth=24.f, CaveStart=.5f, CaveRadius2=.012f, PlantReach=8.f, CaveLakeDepth=14.f;
// Ore veins: a second noise on the same lattice. The deeper into the vein,
// the rarer the metal, so one vein never mixes two.
constexpr float OreDepth=5.f, OreThreshold=.7f, OreBand=.08f;
struct Lattice {
    Field f[5][5][5];
    uint32_t sample(Vec start,uint32_t seed,bool reuseLeft,float h) {
        static_assert(GroupDensity==2);
        float low=1e5f,high=-1e5f;
        // Keep the climate lattice at its original 8 world units. The new
        // half-unit surface and sea are sampled at every fine cell centre.
        for(int z=0;z<=4;z+=2) for(int y=0;y<=4;y+=2) {
            if(reuseLeft) f[z][y][0]=f[z][y][4];
            for(int x=0;x<=4;x+=2) {
                if(x || !reuseLeft) {
                    Vec p=start+Vec{float(x*8),float(y*8),float(z*8)}*GroupSize;
                    const double r=radial(p);
                    auto c=climate(project(p),seed);
                    f[z][y][x]={float(r-Sea-c.height),c.temperature,c.moisture,c.exposure,c.valley};
                }
                low=std::min(low,f[z][y][x].distance);
                high=std::max(high,f[z][y][x].distance);
            }
        }
        if(high< -CaveDepth) return Rock;
        if(low>0 && h>28*GroupSize) return Air;
        if(low>0 && h< -30*GroupSize) return Ocean;
        for(int z=0;z<=4;z+=2) for(int y=0;y<=4;y+=2) for(int x:{1,3})
            f[z][y][x]=blend(f[z][y][x-1],f[z][y][x+1],.5f);
        for(int z=0;z<=4;z+=2) for(int y:{1,3}) for(int x=0;x<=4;x++)
            f[z][y][x]=blend(f[z][y-1][x],f[z][y+1][x],.5f);
        for(int z:{1,3}) for(int y=0;y<=4;y++) for(int x=0;x<=4;x++)
            f[z][y][x]=blend(f[z-1][y][x],f[z+1][y][x],.5f);
        return Link;
    }
};

Material terrain(Field f,float level) {
    float depth=-f.distance;
    float height=level+depth;
    if(depth<0) {
        if(level>.36f) return Air;
        // Deep water is uniform. Store the seafloor depth only in the top
        // skin used by the distant shader, not in every submerged brick.
        if(level< -2*GroupSize) return Ocean;
        return Material(Lagoon+std::clamp(int(-height),0,23));
    }
    if(depth>4) return Rock;
    auto soil=surfaceMaterial(height,f.temperature,f.moisture,f.exposure,f.valley);
    if(depth<=1.85f || soil==Sand || soil==Dune || soil==Stone) return soil;
    return soil==Snow && height>60 ? Stone : Earth;
}

// Cave walls follow the climate and the depth: cold country keeps stone, wet
// country moss, dry country sand, and below twelve units everything is dark rock.
Material wallMaterial(const Field& f,float depth) {
    if(depth>12.f) return Rock;
    if(f.temperature<-.1f) return Stone;
    if(f.moisture>.35f) return Moss;
    if(f.moisture<-.3f) return Sand;
    return Earth;
}

uint32_t bakeBrick(Storage& out,const Lattice& lat,int i,int j,int k,Vec start,uint32_t seed) {
    float low=1e5f,high=-1e5f;
    for(int z=k;z<=k+1;z++) for(int y=j;y<=j+1;y++) for(int x=i;x<=i+1;x++) {
        const float d=lat.f[z][y][x].distance;
        low=std::min(low,d);
        high=std::max(high,d);
    }
    // Trilinear interpolation cannot overshoot the corner extrema.
    if(high < -CaveDepth) return Rock;
    const Vec centre=start+Vec{4,4,4}*GroupSize;
    const float h=float(radial(centre)-Sea);
    if(low>0 && h>8*GroupSize) return Air;
    if(low>0 && h< -9*GroupSize) return Ocean;

    // The cave field lives on the brick's own one-unit lattice. Interpolating
    // it keeps carving at cell resolution for a quarter of the noise work.
    // Band cells have a distance between -CaveDepth and -CaveStart, so the
    // brick needs both a deep enough and a shallow enough corner.
    // The cave field lives on the brick's own two-unit lattice. The noise
    // period is nineteen units and more, so this still oversamples it ten
    // times, and interpolating keeps carving at cell resolution.
    const bool band=low<-CaveStart && high>-CaveDepth;
    float cave[3][3][3], ore[3][3][3];
    if(band) for(int z=0;z<3;++z) for(int y=0;y<3;++y) for(int x=0;x<3;++x) {
        const Vec p=start+Vec{float(x*2),float(y*2),float(z*2)};
        const float a=noise(p/23.f,seed+101), b=noise(p/19.f,seed+103);
        cave[z][y][x]=a*a+b*b;
        ore[z][y][x]=noise(p/7.f,seed+211);
    }
    auto sample=[](const float f[3][3][3],float u,float v,float w) {
        const int xi=std::min(1,int(u)), yi=std::min(1,int(v)), zi=std::min(1,int(w));
        const float fx=u-xi, fy=v-yi, fz=w-zi;
        auto at=[&](int dz,int dy,int dx) { return f[zi+dz][yi+dy][xi+dx]; };
        const float c00=mix(at(0,0,0),at(0,0,1),fx), c10=mix(at(0,1,0),at(0,1,1),fx);
        const float c01=mix(at(1,0,0),at(1,0,1),fx), c11=mix(at(1,1,0),at(1,1,1),fx);
        return mix(mix(c00,c10,fy),mix(c01,c11,fy),fz);
    };

    Brick b;
    uint64_t used=0;
    bool carved[512]{};
    for(int z=0;z<8;++z) {
        const float w=(z+.5f)*.125f;
        auto edge=[&](int a,int t) { return blend(lat.f[k][t][a],lat.f[k+1][t][a],w); };
        const Field f00=edge(i,j), f10=edge(i+1,j), f01=edge(i,j+1), f11=edge(i+1,j+1);
        for(int y=0;y<8;++y) {
            float v=(y+.5f)*.125f;
            Field left=blend(f00,f01,v), right=blend(f10,f11,v);
            float py=start.y+(y+.5f)*GroupSize, pz=start.z+(z+.5f)*GroupSize;
            for(int x=0;x<8;++x) {
                Field f=blend(left,right,(x+.5f)*.125f);
                float px=start.x+(x+.5f)*GroupSize;
                const float level=float(radial(Vec{px,py,pz})-Sea);
                const float depth=-f.distance;
                Material m=terrain(f,level);
                if(depth>4.f && depth<CaveDepth && m==Rock) m=wallMaterial(f,depth);
                if(band && depth>CaveStart && depth<CaveDepth && fixture(m)) {
                    const float cu=(x+.5f)*.25f, cv=(y+.5f)*.25f, cw=(z+.5f)*.25f;
                    // Wet country is karst: the same noise carves wider
                    // passages there, dry country keeps them narrow.
                    const float wet=saturate(f.moisture*.5f+.5f);
                    // Passages widen with depth: the deep levels are halls.
                    const float wide=1.f+.8f*depth/CaveDepth;
                    // Deep enough below sea level the cave holds water.
                    if(sample(cave,cu,cv,cw)<CaveRadius2*(.55f+.9f*wet)*wide) {
                        m=level<-1.f && depth>CaveLakeDepth ? Lagoon : Air;
                        if(m==Air) carved[x+8*y+64*z]=true;
                    }
                }
                if(band && depth>OreDepth && fixture(m)) {
                    const float o=sample(ore,(x+.5f)*.25f,(y+.5f)*.25f,(z+.5f)*.25f);
                    if(o>OreThreshold) m=Material(Coal+std::min(3,int((o-OreThreshold)/OreBand)));
                }
                // The surface crosses this group: record how many 0,1 layers
                // stay, so the height is not quantised to whole groups.
                uint8_t raw=uint8_t(m);
                if(depth>0.f && depth<.25f && m!=Air && !water(m))
                    raw=encodeSurface(m,5-std::clamp(int((depth+.25f)*10.f),1,5));
                b.cell[x+8*y+64*z]=raw;
                used|=uint64_t(1)<<m;
            }
        }
    }
    // Ferns take root on the cave floor, where the cell below is solid rock.
    // Away from the axes the floor lies diagonally: stepping along the dominant
    // axis alone put ferns on walls up to 55 degrees off the local vertical.
    // Every axis that leans more than a third of the way down takes part.
    {
        const Vec up=upAt(start+Vec{4,4,4}*GroupSize);
        int step[3];
        for(int a=0;a<3;++a) {
            const float lean=a==0 ? up.x : a==1 ? up.y : up.z;
            step[a]=std::abs(lean)>.33f ? (lean>0 ? -1 : 1) : 0;
        }
        const int gx=groupIndex(start.x),gy=groupIndex(start.y),gz=groupIndex(start.z);
        for(int c=0;c<512;++c) {
            if(!carved[c]) continue;
            const int x=c%8+step[0],y=c/8%8+step[1],z=c/64+step[2];
            if(x<0||y<0||z<0||x>7||y>7||z>7) continue;
            if(!fixture(decodeMaterial(b.cell[x+8*y+64*z]))) continue;
            if((key(gx+c%8,gy+c/8%8,gz+c/64,seed+307)&7)>=2) continue;
            b.cell[c]=Fern;
            used|=uint64_t(1)<<Fern;
        }
    }
    // A uniform block is one raw byte, trim included.
    bool uniform=true;
    for(int c=1;c<512;++c) if(b.cell[c]!=b.cell[0]) { uniform=false; break; }
    if(uniform) return b.cell[0];
    // Plants write only into air, and only near the surface. Everything else
    // packs at source: unpacking it later would orphan its atlas entry.
    // A mossy wall is the exception, and only where the block itself holds
    // cave air or lies near the surface: moss also covers every solid rock in
    // wet country, and keeping those blocks writable costs 444 MiB of peak
    // memory for no plant at all.
    constexpr auto plantMask=[] {
        uint64_t mask=0;
        for(int i=1;i<Count;++i) if(grassland(Material(i)) && Material(i)!=Moss) mask|=1ull<<i;
        return mask;
    }();
    const bool air=used&(1ull<<Air), moss=used&(1ull<<Moss), shallow=high>-PlantReach;
    // Moss roots where plants can actually grow: cave air in the block, or a
    // top within two units of the surface, where the air lies in the block
    // above. Solid mossy rock below that stays packed.
    const bool plantable=(used&plantMask) || (air && (shallow||moss)) || (moss && high>-2.f);
    if(!plantable) return encodeBrick(b,out.atlas);
    out.bricks.push_back(b);
    return Link + uint32_t(out.bricks.size()-1);
}

uint32_t bakeChunk(Storage& out,Vec start,uint32_t seed,Lattice& lat,bool& adjacent) {
    float h=float(radial(start+Vec{16,16,16}*GroupSize)-Sea);
    if(h>MaxLand+28*GroupSize || h<MinLand-28*GroupSize-4-CaveDepth) {
        adjacent=false;
        return h>0 ? Air : Rock;
    }
    auto homogeneous=lat.sample(start,seed,adjacent,h);
    adjacent=true;
    if(homogeneous<Link) return homogeneous;
    Page page;
    uint32_t all=255,any=0;
    for(int k=0;k<4;k++) for(int j=0;j<4;j++) for(int i=0;i<4;i++) {
        uint32_t b=bakeBrick(out,lat,i,j,k,start+Vec{float(i*8),float(j*8),float(k*8)}*GroupSize,seed);
        page.ref[i+4*j+16*k]=b;
        all&=b; any|=b;
    }
    if(all==any) return all;
    out.pages.push_back(page);
    return Link+uint32_t(out.pages.size()-1);
}
} // namespace

World generate(uint32_t seed,unsigned workers,GenerationStats* stats,float radius,Vec centre) {
    using Clock=std::chrono::steady_clock;
    // A planet that does not fit the cube needs a centre that puts the window
    // on the band of terrain heights: any further off and most of the cube is
    // solid rock or open air.
    if(!fitsWindow(radius,centre) && !centreOnTerrain(radius,centre))
        throw std::invalid_argument("Planet does not fit the window: pass a centre in the band of terrain heights");
    setPlanet(radius,centre);
    auto start=Clock::now();
    World world;
    world.seed=seed;
    std::array<Storage,Grid> slices;
    parallelFor(Grid,workers,[&](int z) {
        Lattice lat;
        for(int y=0;y<Grid;y++) {
            bool adjacent=false;
            for(int x=0;x<Grid;x++) {
                const Vec origin{float((WindowX+x)*32),float((WindowY+y)*32),float((WindowZ+z)*32)};
                world.chunks[chunkSlot(WindowX+x,WindowY+y,WindowZ+z)]=bakeChunk(slices[z],origin*GroupSize,seed,lat,adjacent);
            }
        }
    });
    auto packed=Clock::now();
    // Canonical z order keeps every link identical regardless of worker scheduling.
    size_t nb=0,np=0,na=0;
    for(auto& s:slices) { nb+=s.bricks.size(); np+=s.pages.size(); na+=s.atlas.size(); }
    if(na>size_t(OffsetMask)+1) throw std::runtime_error("Packed terrain exceeds 2 GiB");
    world.atlas.reserve(na);
    world.pages.reserve(np+90000);
    world.bricks.reserve(nb+3300000);
    for(int z=0;z<Grid;++z) {
        Storage& s=slices[z];
        for(auto& p:s.pages) for(auto& v:p.ref) {
            if(v>=Packed) v+=uint32_t(world.atlas.size());
            else if(v>=Link) v+=uint32_t(world.bricks.size());
        }
        world.atlas.insert(world.atlas.end(),s.atlas.begin(),s.atlas.end());
        for(int y=0;y<Grid;++y) for(int x=0;x<Grid;++x) {
            auto& c=world.chunks[chunkSlot(WindowX+x,WindowY+y,WindowZ+z)];
            if(c>=Link) c+=uint32_t(world.pages.size());
        }
        world.pages.insert(world.pages.end(),s.pages.begin(),s.pages.end());
        world.bricks.insert(world.bricks.end(),s.bricks.begin(),s.bricks.end());
        s={};
    }
    auto merged=Clock::now();
    scatterTrees(world,workers);
    auto trees=Clock::now();
    growPlants(world,workers);
    auto plants=Clock::now();
    const size_t writable=world.bricks.size();
    world.compress(workers);
    if(stats) {
        using Ms=std::chrono::duration<double,std::milli>;
        *stats={Ms(packed-start).count(),Ms(merged-packed).count(),
                Ms(trees-merged).count(),Ms(plants-trees).count(),Ms(Clock::now()-plants).count(),writable};
    }
    return world;
}
} // namespace planet
