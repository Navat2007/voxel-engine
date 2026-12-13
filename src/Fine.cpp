#include "World.h"

namespace planet {
namespace {
constexpr int directions[][3]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
bool insideFine(int x,int y,int z) {
    return unsigned(x+FineHalf)<2*FineHalf && unsigned(y+FineHalf)<2*FineHalf &&
           unsigned(z+FineHalf)<2*FineHalf;
}
int offset(int x,int y,int z) {
    return (x+FineHalf)%Sub + Sub*((y+FineHalf)%Sub + Sub*((z+FineHalf)%Sub));
}
bool underSea(int x,int y,int z) {
    // Squared radius around the planet centre in fine cells, minus 3/4. The
    // offset keeps the lattice exact on a planet a hundred times larger.
    const int64_t dx=int64_t(x)-CentreCellX, dy=int64_t(y)-CentreCellY, dz=int64_t(z)-CentreCellZ;
    return dx*(dx+1)+dy*(dy+1)+dz*(dz+1)<int64_t(SeaCells)*SeaCells;
}
bool contains(const Shape& shape,int i) {
    return (shape[i>>5]>>(i&31))&1;
}
// See shapeId in Planet.hlsl. The occupancy bits themselves are built once
// and shared with Direct3D, including at the seam between negative groups.
int family(int m) {
    if(m==Air || water(Material(m))) return -1;
    if(m==Bark || m==Birch) return 1;
    if(m>=Pine && m<=Scarlet) return 2;
    if(m>=Daisy && m<=Poppy) return 3;
    if(m==Stem) return 5;
    return herb(Material(m)) ? 4 : 0;
}
bool filled(int kind,int flags,int i,int trim) {
    int p[]={i%5-2,i/5%5-2,i/25-2};
    // The trim shortens a flat top only: a group with exactly one side open to
    // the air. A neighbour at another level stays joined, so it never counts
    // as an open side and never gets cut.
    if(trim && kind==0) {
        int open=0,dir=0;
        for(int k=0;k<6;++k) if(!(flags&(1<<k))) { ++open; dir=k; }
        if(open==1 && p[dir/2]*(dir%2 ? -1 : 1)>2-trim) return false;
    }
    if(kind>=3 && kind!=4) {
        // Petals have a thin radial profile, stems have a narrow central
        // core. Connect both to the matching face of every adjacent piece.
        int axis=kind==3 ? 0 : kind==6 ? 1 : 2;
        int r=p[0]*p[0]+p[1]*p[1]+p[2]*p[2];
        if(kind!=5 && r<=5 && std::abs(p[axis])<=1) return true;
        if(r<=1) return true;
        for(int d=0;d<6;++d) if(flags&(1<<d)) {
            int along=p[d/2]*(d%2 ? -1 : 1);
            if(along>=0 && r-along*along<=(kind==5 ? 1 : 2)) return true;
        }
        return false;
    }
    if(kind==4) {
        int axis=(flags/16)%3;
        int h=p[axis]*(flags&8 ? -1 : 1);
        int a=p[(axis+1)%3],b=p[(axis+2)%3];
        if(flags&1) std::swap(a,b);
        if(flags&2) a=-a;
        // A central blade and two tapering leaves. The root and tip meet
        // the next section on the centreline of their shared face.
        bool tip=flags&4;
        if(a==0 && b==0) return true;
        if(h<1 && (!tip || h<0) && a==0 && b==1) return true;
        if(tip) return (a==(h+3)/2 && b==0) || (a==0 && b==-(h+2)/2);
        return (a==1 && b==0) || (a==-1 && b==0 && h<1) ||
               (a==-1 && b==-1 && h>=0) || (a==-2 && b==-1 && h==2);
    }
    int sum=0,square=0;
    for(int k=0;k<6;++k) if(!(flags&(1<<k))) {
        const int d=std::max(0,p[k/2]*(k%2 ? -1 : 1));
        sum+=d; square+=d*d;
    }
    if(kind==0) return sum<=2;
    if(kind==1) return square<=5;
    return square<=5 || (square<=8 && (hash(uint32_t(i+flags*131))&3)==0);
}
} // namespace

const ShapeTable& shapes() {
    static const ShapeTable table=[] {
        ShapeTable result{};
        for(int kind=0;kind<8;++kind) for(int flags=0;flags<64;++flags) for(int trim=0;trim<SurfaceTrim;++trim)
            for(int i=0;i<125;++i) if(filled(kind,flags,i,trim))
                result[(kind*64+flags)*SurfaceTrim+trim][i>>5]|=1u<<(i&31);
        return result;
    }();
    return table;
}
uint32_t World::originalRaw(int x,int y,int z) const {
    auto n=readGroup(x,y,z);
    if(n.material<Split) return n.material;
    return tiles[fineLinks[n.address]].original;
}
Material World::original(int x,int y,int z) const {
    return decodeMaterial(originalRaw(x,y,z));
}
const Shape& World::shapeAt(int x,int y,int z,uint32_t raw) const {
    const Material m=decodeMaterial(raw);
    int kind=family(m), flags=0;
    if(kind==3 || kind==4) {
        int p[]={2*x+1,2*y+1,2*z+1};
        int axis=std::abs(p[0])>=std::abs(p[1]) ? 0 : 1;
        if(std::abs(p[2])>std::abs(p[axis])) axis=2;
        if(kind==4) {
            int dir=2*axis+(p[axis]<0);
            const auto& d=directions[dir];
            bool tip=family(original(x+d[0],y+d[1],z+d[2]))!=kind;
            flags=dir*8+(tip ? 4 : 0)+int((uint32_t(x)*13u+uint32_t(y)*7u+uint32_t(z)*3u)&3);
        } else if(axis!=0) kind=5+axis;
    }
    if(kind!=4) for(int i=0;i<6;++i) {
        const auto& d=directions[i];
        int other=family(original(x+d[0],y+d[1],z+d[2]));
        bool joined=kind>=3 ? other==3 || other==5 : other==kind;
        if(joined) flags|=1<<i;
    }
    return shapes()[(kind*64+flags)*SurfaceTrim+decodeTrim(raw)];
}

Material World::fineAt(int x,int y,int z) const {
    if(!insideFine(x,y,z)) return Air;
    int a=parent(x),b=parent(y),c=parent(z);
    auto n=readGroup(a,b,c);
    if(n.material==Air) return Air;
    int i=offset(x,y,z);
    if(n.material>=Split) return Material(tiles[fineLinks[n.address]].cell[i]);
    Material m=decodeMaterial(n.material);
    if(water(m)) return underSea(x,y,z) ? m : Air;
    return contains(shapeAt(a,b,c,n.material),i) ? m : Air;
}

bool World::setFine(int x,int y,int z,Material m,Changes* dirty) {
    if(m>=Count || !insideFine(x,y,z)) return false;
    int a=parent(x),b=parent(y),c=parent(z),i=offset(x,y,z);
    auto n=readGroup(a,b,c);
    if(n.material<Split) {
        Material base=decodeMaterial(n.material);
        const Shape* mask=base==Air || water(base) ? nullptr : &shapeAt(a,b,c,n.material);
        auto occupied=[&](int j) {
            if(mask) return contains(*mask,j);
            return base!=Air && underSea(a*5+j%5,b*5+j/5%5,c*5+j/25);
        };
        if((occupied(i) ? base : Air)==m) return false;
        // Links are indexed by the address of the editable base byte.
        // Allocate them lazily, without expanding the immutable planet.
        if(tiles.size()>=(1u<<22)) throw std::runtime_error("Fine edit buffer exceeds 512 MiB");
        n.address=writable(a,b,c,dirty,false);
        if(n.address>=(1u<<27)) throw std::runtime_error("Fine link buffer exceeds 512 MiB");
        if(fineLinks.size()<=n.address) fineLinks.resize(size_t(n.address/512+1)*512);
        fineLinks[n.address]=uint32_t(tiles.size());
        auto& t=tiles.emplace_back();
        // The raw byte, trim included: neighbours read it to rebuild their own
        // shapes, and a decoded copy would tell them the level is zero.
        t.original=uint8_t(n.material);
        unsigned count=0;
        for(int j=0;j<125;++j) {
            t.cell[j]=occupied(j) ? base : Air;
            count+=t.cell[j]!=Air;
        }
        t.solidCount=fixture(base) ? uint8_t(count) : 0;
        t.waterCount=water(base) ? uint8_t(count) : 0;
        if(dirty) dirty->words.push_back(Changes::FineBit+n.address);
    }
    uint32_t id=fineLinks[n.address];
    auto& t=tiles[id];
    auto old=Material(t.cell[i]);
    if(old==m) return false;
    t.cell[i]=m;
    t.solidCount=uint8_t(t.solidCount+fixture(m)-fixture(old));
    t.waterCount=uint8_t(t.waterCount+water(m)-water(old));
    // Keep an inexpensive material for surface queries and distant rays.
    auto& group=bricks[n.address/512].cell[n.address%512];
    Material coarse=decodeMaterial(group);
    if(t.solidCount) {
        if(!fixture(coarse)) coarse=m;
    } else if(t.waterCount) coarse=water(coarse) ? coarse : Lagoon;
    else if(herb(m)) coarse=m;
    else if(herb(Material(t.original))) {
        coarse=Air;
        for(auto v:t.cell) if(herb(Material(v))) { coarse=Material(v); break; }
    } else coarse=Air;
    uint8_t value=uint8_t(Split|coarse);
    if(dirty) {
        if(value!=group) dirty->words.push_back(Changes::BrickBit+n.address/4);
        dirty->words.push_back(Changes::TileBit+id*32+i/4);
        if(fixture(m)!=fixture(old) || water(m)!=water(old))
            dirty->words.push_back(Changes::TileBit+id*32+31);
    }
    group=value;
    return true;
}

void World::eraseHerbs(int a,int b,int c,Changes& dirty) {
    auto n=readGroup(a,b,c);
    if(n.material<Split) {
        if(herb(decodeMaterial(n.material))) set(a,b,c,Air,&dirty);
        return;
    }
    auto& t=tiles[fineLinks[n.address]];
    for(int i=0;i<125;++i) if(herb(Material(t.cell[i])))
        setFine(5*a+i%5,5*b+i/5%5,5*c+i/25,Air,&dirty);
}
} // namespace planet
