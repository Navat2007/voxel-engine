#include "Climate.h"

namespace planet {
float noise(Vec p, uint32_t seed) {
    const int x=cell(p.x), y=cell(p.y), z=cell(p.z);
    const float u=smooth(p.x-x), v=smooth(p.y-y), w=smooth(p.z-z);
    auto row = [&](int j, int k) {
        return mix(uniform(key(x,j,k,seed)), uniform(key(x+1,j,k,seed)),u);
    };
    return mix(mix(row(y,z),row(y+1,z),v),mix(row(y,z+1),row(y+1,z+1),v),w)*2-1;
}

Climate climate(Vec p,uint32_t seed) {
    const Vec bend{noise(p/223,seed+7),noise(p/211,seed+9),noise(p/247,seed+11)};
    const Vec q=p+bend*92;
    const float c=noise(q/543,seed)*.88f+noise(q/237,seed+1)*.34f
                 +noise(p/103,seed+2)*.14f-.045f;
    const float e=noise(q/331,seed+21)*.87f+noise(q/128,seed+22)*.35f;
    const float w=noise(q/246,seed+23)+noise(p/90,seed+24)*.22f;
    const float detail=noise(p/39,seed+3);
    const float fine=noise(p/15,seed+4);
    const float inland=smooth(-.04f,.42f,c);
    const float rough=1-smooth(-.55f,.42f,e);
    const float ridges=1-std::abs(noise(q/130,seed+5)*.84f+detail*.29f);
    const float highlands=inland*(.12f+.88f*rough)*smooth(.08f,.51f,std::abs(w));
    const float uplift=highlands*(23+91*ridges*ridges+12*fine);
    const float bed=c<0 ? 98*c-20*smooth(0,.29f,-c) : 72*c;
    const float hills=(noise(p/88,seed+6)*9+detail*4+fine*1.6f)*(.52f+.87f*rough);
    // Narrow winding lowlands cut into both banks. Only depressions below
    // sea level actually contain water, at rest under radial gravity.
    const float valley=(1-smooth(.015f,.158f,std::abs(w)))*smooth(-.07f,.04f,c)
                       *(1-smooth(.30f,.65f,c))*(.62f+.38f*smooth(-.4f,0,e));
    const float relief=mix(bed+uplift+hills,-5+fine*2,valley);
    // Compress only the tallest summits. Clipping them all to the ceiling
    // leaves a conspicuous plateau at high continentalness.
    const float height=relief>111 ? MaxLand-41.f/(1+(relief-111)/41.f) : std::max(MinLand,relief);
    const float latitude=std::abs(p.y)/Sea;
    const float temperature=.95f-1.11f*latitude*latitude-.20f*latitude
                +noise(q/424,seed+31)*.24f+noise(p/109,seed+32)*.065f+fine*.034f
                -std::max(0.f,height)*.0053f;
    const float moisture=noise(q/372,seed+33)*.90f+noise(p/159,seed+34)*.32f
                +.18f*(1-inland)-.17f*inland+.46f*valley+fine*.062f;
    return {c,e,w,height,temperature,moisture,highlands+.12f*rough+fine*.12f,valley};
}

float elevation(Vec projected,uint32_t seed) { return climate(projected,seed).height; }

Material surfaceMaterial(float h,float t,float m,float exposure,float valley) {
    if(h<0) return Sand;
    if(t<-.105f || (h+exposure*16>108 && t<.26f)) return Snow;
    if(h>64 && h+exposure*41>104) return Stone;
    if(h+exposure*14>62 && (exposure>.28f || t<.33f)) return Alpine;
    if(t<.095f) return Moss;
    if(valley>.52f && h<7 && t>.23f) return Silt;
    if(h<2.8f+exposure*3) return Sand;
    // Climate bands select ground cover, trunks and understory together.
    if(t<.32f) return m<-.34f ? Moss : Podzol;
    if(t>.635f) {
        if(m<-.30f) return Dune;
        if(m<.01f) return Ochre;
        if(m>.245f) return Humus;
    }
    if(m<-.285f) return Steppe;
    return m>.115f ? Turf : Meadow;
}

Biome biome(Material m) {
    switch(m) {
        case Sand: return Biome::Beach;
        case Silt: return Biome::Floodplain;
        case Meadow: return Biome::Meadow;
        case Turf: return Biome::Forest;
        case Humus: return Biome::Rainforest;
        case Ochre: return Biome::Savanna;
        case Steppe: return Biome::Steppe;
        case Dune: return Biome::Desert;
        case Podzol: return Biome::Taiga;
        case Moss: return Biome::Tundra;
        case Alpine: return Biome::Alpine;
        case Stone: case Rock: case Earth: return Biome::Cliffs;
        case Snow: return Biome::Snow;
        default: return Biome::Ocean;
    }
}
} // namespace planet
