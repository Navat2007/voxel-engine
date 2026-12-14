#include "World.h"
#include <cstring>

namespace planet {
namespace {
constexpr int index(int x,int y,int z,int mask,int stride) {
    return (x & mask) + stride*((y & mask) + stride*(z & mask));
}
struct Address {
    int chunk, page, voxel;
    // World group coordinates: the slot is the chunk coordinate modulo Grid.
    Address(int x,int y,int z)
        : chunk(chunkSlot(x >> 5,y >> 5,z >> 5)),
          page(index(x >> 3,y >> 3,z >> 3,3,4)), voxel(index(x,y,z,7,8)) {}
};
} // namespace

World::Node World::readGroup(int x,int y,int z) const {
    if (!insideWindow(x,y,z)) return {Air,0};
    Address a(x,y,z);
    uint32_t c=chunks[a.chunk];
    if(c<Link) return {c,0};
    uint32_t b=pages[c-Link].ref[a.page];
    if(b<Link) return {b,0};
    if(b>=Packed) return {sample(b,a.voxel),0};
    return {bricks[b-Link].cell[a.voxel],(b-Link)*512+a.voxel};
}
Material World::at(int x,int y,int z) const {
    return decodeMaterial(readGroup(x,y,z).material);
}

void Changes::compact() {
    if(words.size()<4096) std::sort(words.begin(),words.end());
    else {
        // Wind can dirty a word many times in one frame. Three stable radix
        // passes group the addresses without sorting individual cell changes.
        scratch.resize(words.size());
        for(unsigned shift:{0u,11u,22u}) {
            uint32_t cursor[2048]{},start=0;
            for(auto k:words) ++cursor[(k>>shift)&2047];
            for(auto& c:cursor) { auto n=c; c=start; start+=n; }
            for(auto k:words) scratch[cursor[(k>>shift)&2047]++]=k;
            words.swap(scratch);
        }
    }
    words.erase(std::unique(words.begin(),words.end()),words.end());
}

uint32_t World::word(uint32_t k) const {
    if(k<Changes::PageBit) return chunks[k];
    if(k<Changes::BrickBit) return pages[(k-Changes::PageBit)/64].ref[k%64];
    uint32_t value;
    if(k>=Changes::TileBit) {
        std::memcpy(&value,reinterpret_cast<const uint8_t*>(tiles.data())+size_t(k-Changes::TileBit)*4,4);
        return value;
    }
    if(k>=Changes::FineBit) return fineLinks[k-Changes::FineBit];
    std::memcpy(&value,&bricks[(k-Changes::BrickBit)/128].cell[(k%128)*4],4);
    return value;
}

bool World::set(int x,int y,int z, Material m,Changes* dirty,bool temporary) {
    if (m >= Count || !insideWindow(x,y,z)) return false;
    auto node=readGroup(x,y,z);
    if(node.material>=Split || node.material==m) return false;
    auto index=writable(x,y,z,dirty,temporary);
    bricks[index/512].cell[index%512]=m;
    if(dirty) dirty->words.push_back(Changes::BrickBit+index/4);
    return true;
}
// Plants write one cell at a time into air, which is the hottest path of
// generation. Reading the cell and then writing it walks the hierarchy twice.
bool World::grow(int x,int y,int z,Material m) {
    if(m>=Count || !insideWindow(x,y,z)) return false;
    Address a(x,y,z);
    uint32_t c=chunks[a.chunk];
    uint32_t ref=c<Link ? c : pages[c-Link].ref[a.page];
    uint32_t raw;
    if(ref<Link) raw=ref;
    else if(ref>=Packed) raw=sample(ref,a.voxel);
    else raw=bricks[ref-Link].cell[a.voxel];
    // A divided cell whose coarse material is air reads as air but must not
    // be written, exactly as at() followed by set() would refuse it.
    if(raw!=Air) return false;
    auto index=writable(x,y,z,nullptr,false);
    bricks[index/512].cell[index%512]=m;
    return true;
}

uint32_t World::writable(int x,int y,int z,Changes* dirty,bool temporary) {
    Address a(x,y,z);
    auto& c = chunks[a.chunk];
    if (c < Link) {
        pages.emplace_back().ref.fill(c);
        c = Link + uint32_t(pages.size()-1);
        if(dirty) dirty->words.push_back(a.chunk);
    }
    auto& b = pages[c-Link].ref[a.page];
    if (b < Link || b>=Packed) {
        const uint32_t pageWord=(c-Link)*64+a.page;
        uint32_t slot;
        if(freeBricks.empty()) {
            slot=uint32_t(bricks.size());
            bricks.emplace_back();
        } else {
            slot=freeBricks.back();
            freeBricks.pop_back();
            // The GPU already owns this slot, so a tail upload won't cover it.
            if(dirty) for(unsigned i=0;i<128;++i)
                dirty->words.push_back(Changes::BrickBit+slot*128+i);
        }
        if(temporary) poses.push_back({pageWord,b});
        unpack(b,bricks[slot]);
        b=Link+slot;
        if(dirty) dirty->words.push_back(Changes::PageBit+pageWord);
    }
    return (b-Link)*512+a.voxel;
}

// Called between the rest pose and the next wind step. Digging and water
// may have touched the same brick since it was expanded. Retain all such edits.
void World::releasePoses(Changes& dirty) {
    for(auto [key,original]:poses) {
        auto& ref=pages[key/64].ref[key%64];
        Brick rest;
        unpack(original,rest);
        if(bricks[ref-Link].cell!=rest.cell) continue;
        freeBricks.push_back(ref-Link);
        ref=original;
        dirty.words.push_back(Changes::PageBit+key);
    }
    poses.clear();
}

float World::floorRadius(Vec n,Material* surface) const {
    // The ray leaves the planet centre along n. Walk the part of it that lies
    // both inside the cube of chunks and inside the shell where ground can
    // exist, from the outer end inward. Sample the live grid including edits
    // and skip empty chunks and bricks without stepping past the nearest
    // boundary on any axis.
    const Vec centre=PlanetCentre*GroupDensity;
    const float low[3]={float(WindowX*ChunkSide),float(WindowY*ChunkSide),float(WindowZ*ChunkSide)};
    float inner=0.f,outer=1e9f;
    for(int a=0;a<3;++a) {
        const float d=a==0?n.x:a==1?n.y:n.z, o=a==0?centre.x:a==1?centre.y:centre.z;
        if(std::abs(d)<1e-7f) {
            if(o<low[a] || o>=low[a]+Side) { if(surface) *surface=Air; return Sea; }
            continue;
        }
        const float a0=(low[a]-o)/d, a1=(low[a]+Side-o)/d;
        inner=std::max(inner,std::min(a0,a1));
        outer=std::min(outer,std::max(a0,a1));
    }
    // The walk covers the shell where ground can exist, clipped to the cube.
    const float top=std::min(outer,Limit*GroupDensity);
    const float bottom=std::max(inner,(Sea+MinLand-24)*GroupDensity);
    for (float r=top; r>=bottom;) {
        const Vec p=atRadius(n,double(r)*GroupSize)*GroupDensity;
        int x=cell(p.x),y=cell(p.y),z=cell(p.z);
        Address a(x,y,z);
        auto value=chunks[a.chunk];
        int mask=31;
        if(value>=Link) {
            value=pages[value-Link].ref[a.page];
            mask=7;
            if(value>=Link) {
                value=sample(value,a.voxel);
                mask=0;
            }
        }
        const Material found=decodeMaterial(uint8_t(value));
        if(ground(found)) {
            if(surface) *surface=found;
            return r*GroupSize+SurfaceClearance;
        }
        if(!mask) { r-=.5f; continue; }
        auto crossAt=[mask](int c,float d,float o) {
            if(std::abs(d)<1.e-7f) return -1.f;
            return float((c & ~mask)+(d<0 ? mask+1 : 0)-o)/d;
        };
        float boundary=std::max({crossAt(x,n.x,centre.x),crossAt(y,n.y,centre.y),crossAt(z,n.z,centre.z)});
        r-=std::max(.5f,std::floor((r-boundary)*2)*.5f);
    }
    if(surface) *surface=Air;
    return Sea;
}
uint64_t World::bytes() const {
    return (chunks.size()+atlas.size()+fineLinks.size())*sizeof(uint32_t)+tiles.size()*sizeof(FineTile)+pages.size()*sizeof(Page)+bricks.size()*sizeof(Brick);
}

uint64_t World::fingerprint() const {
    uint64_t h = (uint64_t(GeneratorVersion) << 32) | seed;
    auto add = [&h](const auto& data) {
        for (auto v : std::as_bytes(std::span(data))) {
            h = (h ^ uint8_t(v)) * 1099511628211ULL;
        }
    };
    add(chunks); add(pages); add(atlas); add(bricks); add(fineLinks); add(tiles);
    // Plants decide where the camera can stand and what a dig uncovers, so the
    // thread-count comparison has to see them as well.
    add(blades); add(firstBlade); add(flowers); add(flowerCells);
    for(uint32_t v : {treeCount,flowerCount,staticCount}) h=(h^v)*1099511628211ULL;
    return h;
}

std::vector<Interest> interests(std::span<const Vec> positions, int range) {
    if (positions.size()>8 || range<0 || range>=Grid) throw std::invalid_argument("Invalid interest region");
    std::vector<uint8_t> bits(Grid*Grid*Grid,0);
    std::vector<uint32_t> active;
    unsigned client=0;
    for (auto p : positions) {
        auto toChunk=[](float v) { return cell(v*GroupDensity)>>5; };
        const int cx=toChunk(p.x),cy=toChunk(p.y),cz=toChunk(p.z);
        for (int z=std::max(WindowZ,cz-range); z<=std::min(WindowZ+Grid-1,cz+range); ++z)
        for (int y=std::max(WindowY,cy-range); y<=std::min(WindowY+Grid-1,cy+range); ++y)
        for (int x=std::max(WindowX,cx-range); x<=std::min(WindowX+Grid-1,cx+range); ++x) {
            uint32_t id=uint32_t(chunkSlot(x,y,z));
            if (!bits[id]) active.push_back(id);
            bits[id] |= uint8_t(1u << client);
        }
        ++client;
    }
    std::vector<Interest> result;
    result.reserve(active.size());
    for (auto id : active) result.push_back({id,bits[id]});
    return result;
}
} // namespace planet
