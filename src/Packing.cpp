#include "World.h"
#include "Parallel.h"
#include <bitset>
#include <cstring>

namespace planet {
namespace {
// A 512-cell block stores 16*bits data words followed by the palette.
// The same layout is decoded by readBrick in Planet.hlsl. The palette holds
// raw bytes, which may carry a surface trim, so the set spans 128 values.
template<unsigned Bits>
void packIndices(const Brick& b,const std::bitset<128>& used,std::vector<uint32_t>& out) {
    constexpr unsigned fields=32/Bits, colors=1u<<Bits;
    uint8_t ids[128];
    uint32_t palette[colors>4 ? 4 : 1]{};
    unsigned next=0;
    for(unsigned m=0;m<128;++m) if(used[m]) {
        ids[m]=uint8_t(next);
        palette[next/4]|=m<<((next%4)*8);
        ++next;
    }
    for(unsigned start=0;start<512;start+=fields) {
        uint32_t data=0;
        for(unsigned j=0;j<fields;++j) data|=uint32_t(ids[b.cell[start+j]])<<(j*Bits);
        out.push_back(data);
    }
    for(auto word:palette) out.push_back(word);
}
} // namespace

uint32_t encodeBrick(const Brick& b,std::vector<uint32_t>& out) {
    std::bitset<128> used;
    for(uint8_t m:b.cell) used[m]=true;
    const unsigned n=unsigned(used.count());
    if(n==1) { for(unsigned m=0;m<128;++m) if(used[m]) return m; }
    const uint32_t start=uint32_t(out.size());
    unsigned mode=0;
    if(n==2) packIndices<1>(b,used,out);
    else if(n<=4) { mode=1; packIndices<2>(b,used,out); }
    else if(n<=16) { mode=2; packIndices<4>(b,used,out); }
    else {
        mode=3;
        out.resize(start+128);
        std::memcpy(out.data()+start,&b,sizeof(b));
    }
    return Packed|(mode<<29)|start;
}

// Returns the raw byte, which may carry a surface trim: decode it at use.
uint32_t World::sample(uint32_t ref,unsigned i) const {
    if(ref<Link) return Material(ref);
    if(ref<Packed) return Material(bricks[ref-Link].cell[i]);
    const auto* data=atlas.data()+(ref&OffsetMask);
    unsigned bits=1u<<((ref>>29)&3),offset=i*bits;
    unsigned value=(data[offset/32]>>(offset%32))&((1u<<bits)-1);
    if(bits==8) return Material(value);
    return Material((data[16*bits+value/4]>>((value%4)*8))&255);
}
void World::unpack(uint32_t ref,Brick& out) const {
    if(ref<Link) { out.cell.fill(uint8_t(ref)); return; }
    if(ref<Packed) { out=bricks[ref-Link]; return; }
    auto* data=atlas.data()+(ref&OffsetMask);
    unsigned bits=1u<<((ref>>29)&3);
    if(bits==8) { std::memcpy(&out,data,sizeof(out)); return; }
    auto* palette=reinterpret_cast<const uint8_t*>(data+16*bits);
    for(unsigned i=0;i<512;++i)
        out.cell[i]=palette[(data[i*bits/32]>>(i*bits%32))&((1u<<bits)-1)];
}

void World::compress(unsigned workers) {
    const size_t initial=atlas.size();
    if(staticCount) throw std::logic_error("Already packed");
    // Pack in parallel, then relocate once, in fixed page order. Only edited
    // blocks will subsequently need a writable 512-byte copy.
    constexpr size_t batch=1024;
    const size_t count=(pages.size()+batch-1)/batch;
    std::vector<std::vector<uint32_t>> streams(count);
    std::vector<size_t> first(count);
    std::vector<uint32_t> totals(count);
    parallelFor(int(count),workers,[&](int i) {
        auto& stream=streams[i];
        stream.reserve(16*24*batch);
        for(size_t p=i*batch;p<std::min(pages.size(),(i+1)*batch);++p) {
            for(auto& ref:pages[p].ref) if(ref>=Link) {
                if(ref<Packed) {
                    const auto& b=bricks[ref-Link];
                    ref=encodeBrick(b,stream);
                    if(ref>=Packed) ref+=uint32_t(initial);
                }
                totals[i]+=ref>=Packed;
            }
        }
    });
    std::vector<Brick>().swap(bricks);
    size_t words=0;
    for(size_t i=0;i<count;++i) {
        first[i]=words;
        words+=streams[i].size();
        staticCount+=totals[i];
    }
    if(initial+words>size_t(OffsetMask)+1) throw std::runtime_error("Packed terrain exceeds 2 GiB");
    atlas.reserve(initial+words);
    for(auto& stream:streams) {
        atlas.insert(atlas.end(),stream.begin(),stream.end());
        std::vector<uint32_t>().swap(stream);
    }
    parallelFor(int(count),workers,[&](int i) {
        for(size_t p=i*batch;p<std::min(pages.size(),(i+1)*batch);++p)
            for(auto& ref:pages[p].ref)
                if(ref>=Packed && (ref&OffsetMask)>=initial) ref+=uint32_t(first[i]);
    });
}
} // namespace planet
