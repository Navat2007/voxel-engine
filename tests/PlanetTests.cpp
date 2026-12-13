#include "Camera.h"
#include <bit>
#include <chrono>
#include <cstdio>
#include <stdexcept>
using namespace planet;

#define CHECK(x) do { if(!(x)) throw std::runtime_error(#x); } while(false)

static void storage() {
    World w;
    CHECK(w.at(0,0,0)==Air);
    for (int i : {-Half,-1024,-33,-32,-31,-9,-8,-1,0,7,8,31,32,1023,Half-1}) {
        CHECK(w.set(i,i,i,Gold));
        CHECK(w.at(i,i,i)==Gold && w.at(i,i+1,i)==Air);
        CHECK(!w.set(i,i,i,Gold));
    }
    CHECK(!w.set(Half,0,0,Rock) && !w.set(-Half-1,0,0,Rock));
    CHECK(w.at(-Half,-Half,-Half)==Gold && w.at(Half-1,Half-1,Half-1)==Gold);
    w.chunks.front()=Rock;
    CHECK(w.set(-Half,-Half,-Half,Air));
    CHECK(w.at(1-Half,-Half,-Half)==Rock && w.at(9-Half,-Half,-Half)==Rock);
}
static void packing() {
    World w;
    CHECK(groupIndex(-.01f)==-1 && groupIndex(.49f)==0 && groupIndex(.5f)==1);
    constexpr unsigned colors[]={2,4,8,19};
    for(int b=0;b<4;++b) for(int i=0;i<512;++i)
        w.set(b*8+i%8,i/8%8,i/64,Material(i%colors[b]));
    w.compress(1);
    CHECK(w.staticCount==4 && w.bricks.empty());
    auto& page=w.pages.front();
    for(int b=0;b<4;++b) {
        auto ref=page.ref[b];
        CHECK(ref>=Packed && int((ref>>29)&3)==b);
        Brick copy;
        w.unpack(ref,copy);
        for(int i=0;i<512;++i) {
            Material expected=Material(i%colors[b]);
            CHECK(w.at(groupCentre(b*8+i%8,i/8%8,i/64))==expected);
            CHECK(copy.cell[i]==expected);
        }
    }
    Changes dirty;
    for(int i=0;i<8;++i)
        CHECK(w.set(i%2,i/2%2,i/4,Material(Grass+i),&dirty));
    CHECK(w.bricks.size()==1 && w.at(2,0,0)==Air && w.at(3,0,0)==Rock);
    for(int i=0;i<8;++i) CHECK(w.at(i%2,i/2%2,i/4)==Grass+i);
    CHECK(dirty.words.front()==Changes::PageBit && w.word(Changes::PageBit)==Link);
    CHECK((w.word(Changes::BrickBit)&0xffff)==(Grass | (LightGrass<<8)));
    auto original=page.ref[1];
    CHECK(w.set(8,0,0,Grass,&dirty,true));
    CHECK(w.set(8,0,0,Air,&dirty));
    w.releasePoses(dirty);
    CHECK(page.ref[1]==original && w.freeBricks.size()==1);
    dirty.words.clear();
    CHECK(w.set(16,0,0,Grass,&dirty,true));
    CHECK(w.bricks.size()==2 && w.freeBricks.empty());
    CHECK(w.set(16,0,0,Air,&dirty) && w.set(17,0,0,Ocean,&dirty));
    w.releasePoses(dirty);
    CHECK(w.at(17,0,0)==Ocean && w.freeBricks.empty());
    dirty.compact();
    CHECK(dirty.words.size()==129 && dirty.words.back()==Changes::BrickBit+255);
    Random rng{543};
    for(int i=0;i<20000;++i) dirty.words.push_back(rng.next()>.5f ? uint32_t(i%900) : UINT32_MAX-i);
    auto sorted=dirty.words;
    std::sort(sorted.begin(),sorted.end());
    sorted.erase(std::unique(sorted.begin(),sorted.end()),sorted.end());
    dirty.compact();
    CHECK(sorted==dirty.words);
    std::puts("packing: 1/2/4/8 bit round trips, fine edits, reuse, dirty words OK");
}
static void coop() {
    std::array<Vec,8> players{};
    for(int n=2;n<=8;n++) {
        auto a=interests(std::span(players).first(n),2);
        CHECK(a.size()==125);
        for(auto c:a) CHECK(c.players==(1<<n)-1);
    }
    for(int i=0;i<8;i++) players[i].x=float(-896+i*256);
    CHECK(interests(players,2).size()==8*125);
    players[0]={-Half*GroupSize,-Half*GroupSize,-Half*GroupSize};
    CHECK(interests(std::span(players).first(1),1).size()==8);
    players[0]={-1,0,0}; players[1]={0,0,0};
    auto a=interests(std::span(players).first(2),1);
    CHECK(a.size()==36);
    int both=0;
    for(auto c:a) both+=c.players==3;
    CHECK(both==18);
    auto invalid=std::array<Vec,9>{};
    bool rejected=false;
    try { (void)interests(invalid,1); } catch(const std::invalid_argument&) { rejected=true; }
    CHECK(rejected);
    std::printf("interest: 2..8 clients, shared=125 split=1000, partial intersection=18 OK\n");
}
static void climateBands() {
    CHECK(surfaceMaterial(22,.74f,-.5f,.2f,0)==Dune);
    CHECK(surfaceMaterial(22,.74f,.5f,.2f,0)==Humus);
    CHECK(surfaceMaterial(22,.20f,.5f,.2f,0)==Podzol);
    CHECK(surfaceMaterial(22,-.2f,.5f,.2f,0)==Snow);
    CHECK(surfaceMaterial(3,.7f,.5f,.2f,.7f)==Silt);
    CHECK(surfaceMaterial(114,.15f,.5f,.9f,0)==Snow);
    for(auto seed:{0u,DefaultSeed,82319u,UINT32_MAX}) {
        Random points{51};
        unsigned cold=0,hot=0,land=0,sea=0;
        std::array<unsigned,BiomeCount> types{};
        for(int i=0;i<20000;++i) {
            Vec n=unit(points.ball());
            auto c=climate(n*Sea,seed);
            CHECK(c.height>=MinLand && c.height<=MaxLand);
            if(c.height<0) { ++sea; continue; }
            ++land;
            auto soil=surfaceMaterial(c.height,c.temperature,c.moisture,c.exposure,c.valley);
            ++types[size_t(biome(soil))];
            if(std::abs(n.y)>.9f) { CHECK(soil!=Dune && soil!=Humus); ++cold; }
            if(std::abs(n.y)<.2f && c.height<25) { CHECK(soil!=Snow); ++hot; }
        }
        CHECK(land>0 && sea>0 && cold>0 && hot>0);
        CHECK(types[size_t(Biome::Desert)] && types[size_t(Biome::Rainforest)]);
        std::printf("climate seed=%u: land=%u sea=%u polar=%u equatorial=%u\n",seed,land,sea,cold,hot);
    }
}
static void dayCycle() {
    // Noon keeps the reference sun the overlook search was built for.
    CHECK(length(sunAt(.5f)-sunlight())<1e-6f);
    CHECK(length(sunAt(0.f)+sunlight())<1e-6f);
    CHECK(length(sunAt(1.f)+sunlight())<1e-6f);
    const Vec axis=unit(cross(sunlight(),Vec{0,1,0}));
    Random rng{4242};
    for(int i=0;i<64;++i) {
        Vec n=unit(rng.ball());
        float high=-2,low=2;
        for(int t=0;t<96;++t) {
            Vec s=sunAt(t/96.f);
            CHECK(std::abs(length(s)-1)<1e-5f && std::abs(dot(s,axis))<1e-5f);
            float e=dot(n,s);
            high=std::max(high,e); low=std::min(low,e);
        }
        CHECK(high>.05f && low<-.05f);
    }
    std::puts("day cycle: noon matches the reference sun, midnight is opposite, every point gets day and night");
}
// Solid ground within thirty-two degrees of straight down. The generator's
// worst step is 30,8 degrees, so the cone is wider than anything it plants.
static bool fernSupported(const World& w,Vec p) {
    const Vec up=unit(p);
    const int gx=groupIndex(p.x),gy=groupIndex(p.y),gz=groupIndex(p.z);
    for(int dz=-1;dz<=1;++dz) for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
        if(!dx && !dy && !dz) continue;
        if(dot(unit(Vec{float(dx),float(dy),float(dz)}),-up)<.85f) continue;
        if(fixture(w.at(gx+dx,gy+dy,gz+dz))) return true;
    }
    return false;
}
static void caves(const World& w) {
    // Share of air in the first 24 units under the surface. Guards against a
    // threshold that carves nothing and against one that hollows the planet.
    Random rng{733};
    unsigned air=0,solid=0,lake=0,fern=0,shallow=0,shallowCarved=0,deep=0,deepCarved=0;
    float worst=0.f;
    std::array<unsigned,Count> walls{};
    for(int i=0;i<3000;++i) {
        Vec n=unit(rng.ball());
        Material soil;
        const float r=w.floorRadius(n,&soil);
        // Only land: under the sea the same samples would be ocean water.
        if(soil==Air || water(soil)) continue;
        // Depth comes from the climate surface, the field the generator carves
        // by: floorRadius reports the top of a boulder as often as the ground.
        const float top=Sea+climate(n*Sea,w.seed).height;
        for(float d=1.f;d<=24.f;d+=.5f) {
            const Vec p=n*(r-d);
            const Material m=w.at(p);
            const float depth=top-length(p);
            if(m==Air) ++air;
            else if(water(m)) ++lake;
            else if(ground(m)) {
                ++solid;
                if(depth>=5.f && depth<=12.f) ++walls[m];
                // Soil and climate walls stop at twelve units: below that the
                // rock is bare, ore veins aside.
                if(m!=Rock && !(m>=Coal && m<=Crystal)) worst=std::max(worst,depth);
            } else if(m==Fern && depth>0.f) {
                // A fern stands on ground within thirty degrees of straight
                // down. Searching the neighbours instead of replaying the
                // generator's rule keeps the check independent: a fern that
                // took root on a wall fails here. Above the surface the same
                // material belongs to a grass blade, which has no floor.
                ++fern;
                CHECK(fernSupported(w,p));
            }
            if(depth>=1.f && depth<=24.f) {
                const bool below=depth>12.f;
                (below ? deep : shallow)++;
                (below ? deepCarved : shallowCarved)+=m==Air||water(m);
            }
        }
    }
    const double share=100.*air/(air+solid+lake);
    const double shallowShare=100.*shallowCarved/shallow, deepShare=100.*deepCarved/deep;
    CHECK(share>.5 && share<25);
    CHECK(lake>0 && lake<(air+solid+lake)/50);
    // Passages widen with depth, so the deep half holds more carved space. Most
    // of it is flooded: lakes only start fourteen units down.
    CHECK(deepShare>shallowShare*1.1);
    // Wall material follows the climate between five and twelve units down.
    CHECK(walls[Earth]>0 && walls[Moss]>0 && walls[Stone]>0 && walls[Sand]>0);
    // The climate lattice is coarser than the cells, so twelve units of rule
    // show up as at most fifteen and a half of measured depth.
    CHECK(worst<16.f);
    CHECK(fern>0);
    std::printf("caves: %.1f%% air, %u lake cells of %u samples under the surface, carved shallow %.2f%% deep %.2f%%, ferns %u, deepest soil %.2f\n",
                share,lake,air+solid+lake,shallowShare,deepShare,fern,worst);
}
static void fernAudit(const World& w) {
    // caves() meets a few dozen ferns. This walks four times as many columns
    // and checks every fern it finds, so a rule that plants ferns on walls
    // cannot hide behind a thin sample.
    Random rng{911};
    unsigned ferns=0,unsupported=0;
    for(int i=0;i<12000;++i) {
        Vec n=unit(rng.ball());
        Material soil;
        const float r=w.floorRadius(n,&soil);
        if(soil==Air || water(soil)) continue;
        // Under the surface the only source of Fern is the cave floor: blades
        // of that material grow upward from the soil and stay above it.
        const float top=Sea+climate(n*Sea,w.seed).height;
        for(float d=1.f;d<=24.f;d+=.5f) {
            const Vec p=n*(r-d);
            if(w.at(p)!=Fern || top-radial(p)<=0.f) continue;
            ++ferns;
            if(!fernSupported(w,p)) ++unsupported;
        }
    }
    std::printf("ferns: %u checked, %u without support\n",ferns,unsupported);
    CHECK(ferns>250 && unsupported==0);
}
static void ores(const World& w) {
    // Veins live below the surface skin, and a vein never mixes two metals.
    Random rng{881};
    unsigned coal=0,iron=0,copper=0,crystal=0,rock=0;
    for(int i=0;i<3000;++i) {
        Vec n=unit(rng.ball());
        Material soil;
        const float r=w.floorRadius(n,&soil);
        if(soil==Air || water(soil)) continue;
        for(float d=6.f;d<=24.f;d+=.5f) {
            const Material m=w.at(n*(r-d));
            if(m==Coal) ++coal; else if(m==Iron) ++iron;
            else if(m==Copper) ++copper; else if(m==Crystal) ++crystal;
            else if(fixture(m)) ++rock;
        }
    }
    const unsigned all=coal+iron+copper+crystal;
    CHECK(coal>0 && iron>0 && copper>0 && crystal>0);
    CHECK(coal>iron && iron>copper && copper>crystal);
    const double share=100.*all/(rock+all);
    CHECK(share>.2 && share<12);
    std::printf("ores: %.1f%% of the rock 6..24 units down, coal=%u iron=%u copper=%u crystal=%u\n",
                share,coal,iron,copper,crystal);
}
static void surfaceGroups(const World& w) {
    // A trim may cut three of five layers, never all of them. An empty group
    // at the surface is a hole in the relief, and nothing else catches it:
    // the storage stays valid, only the shape is wrong.
    Random rng{419};
    unsigned empty=0,checked=0,solidBase=0;
    for(int i=0;i<4000;++i) {
        Vec n=unit(rng.ball());
        Material soil;
        const float r=w.floorRadius(n,&soil);
        if(soil==Air || water(soil)) continue;
        // floorRadius reports the surface plus a clearance; take the point it
        // actually inspected, otherwise the sample drifts into a neighbour.
        const Vec p=n*(r-SurfaceClearance);
        const int a=parent(voxel(p.x)),b=parent(voxel(p.y)),cc=parent(voxel(p.z));
        unsigned solid=0;
        for(int z=0;z<5;++z) for(int y=0;y<5;++y) for(int x=0;x<5;++x)
            solid+=w.fineAt(5*a+x,5*b+y,5*cc+z)!=Air;
        ++checked;
        if(!solid) { ++empty; if(w.at(a,b,cc)!=Air) ++solidBase; }
    }
    std::printf("surface groups: %u checked, %u empty, %u of them have a ground base\n",checked,empty,solidBase);
    CHECK(checked>1000 && empty==0);
}
static void karst(const World& w) {
    // The cave share has to follow the climate: wet country gets wider passages.
    // The bounds in caves() are wide enough that a constant multiplier would
    // pass them, so this compares the two ends directly.
    Random rng{613};
    unsigned wetAir=0,wetTotal=0,dryAir=0,dryTotal=0;
    for(int i=0;i<6000;++i) {
        Vec n=unit(rng.ball());
        Material soil;
        const float r=w.floorRadius(n,&soil);
        if(soil==Air || water(soil)) continue;
        const float moisture=climate(n*Sea,w.seed).moisture;
        if(moisture<.4f && moisture>-.4f) continue;
        const bool wet=moisture>=.4f;
        for(float d=1.f;d<=24.f;d+=.5f) {
            const Material m=w.at(n*(r-d));
            if(water(m)) continue;
            if(wet) { ++wetTotal; wetAir+=m==Air; }
            else { ++dryTotal; dryAir+=m==Air; }
        }
    }
    const double wetShare=100.*wetAir/wetTotal, dryShare=100.*dryAir/dryTotal;
    std::printf("karst: wet %.2f%% air, dry %.2f%% air\n",wetShare,dryShare);
    CHECK(wetTotal>1000 && dryTotal>1000 && wetShare>dryShare*1.15);
}
static void survey(const World& w) {
    std::array<unsigned,BiomeCount> count{};
    Random points{917};
    for(int i=0;i<14000;++i) {
        Vec n=unit(points.ball());
        Material surface;
        float height=w.floorRadius(n,&surface);
        CHECK(surface!=Air);
        ++count[size_t(biome(surface))];
        if(i<2000) {
            float r=Limit;
            while(r>Sea+MinLand-24 && !ground(w.at(n*r))) r-=.5f*GroupSize;
            CHECK(height==r+SurfaceClearance && w.at(n*r)==surface);
        }
    }
    std::printf("surface samples:");
    for(size_t i=0;i<count.size();++i) {
        std::printf(" %s=%u",Biomes[i].id,count[i]);
        CHECK(count[i]>0);
    }
    std::puts("");
}
static void bigPlanet() {
    // The same cube of chunks on a planet a hundred times larger. The window
    // sits on the surface, so the memory stays what it was and the horizon
    // from eye height is two kilometres away.
    const float radius=153600.f;
    Random pick{311};
    Vec dir=sunlight();
    for(int i=0;i<4000;++i) {
        Vec n=unit(pick.ball());
        const Climate c=climate(n*radius,DefaultSeed);
        if(c.height>40.f && c.temperature>.1f && c.temperature<.6f) { dir=n; break; }
    }
    const Vec centre=-dir*radius;
    // The band of terrain heights is asymmetric, and the tolerance is pinned at
    // both of its ends.
    CHECK(centreOnTerrain(radius,centre));
    CHECK(centreOnTerrain(radius,-dir*(radius+MaxLand-1.f)));
    CHECK(centreOnTerrain(radius,-dir*(radius+MinLand+1.f)));
    CHECK(!centreOnTerrain(radius,-dir*(radius+MaxLand+1.f)));
    CHECK(!centreOnTerrain(radius,-dir*(radius+MinLand-1.f)));
    // A planet that does not fit the cube is refused without a centre that
    // puts the window on that band, whatever the centre is. Offsets inside the
    // window but outside the band count too: the cube would be mostly rock or
    // mostly air. The last two sit just outside the band, where the check of
    // the band itself decides the refusal.
    for(Vec wrong: {Vec{},Vec{1e-3f,0,0},Vec{0,0,radius-4*Half*GroupSize},
                    Vec{0,0,radius-1024.f},Vec{0,0,radius+1800.f},
                    -dir*(radius+MaxLand+1.f),-dir*(radius+MinLand-1.f)}) {
        bool rejected=false;
        try { (void)generate(DefaultSeed,0,nullptr,radius,wrong); }
        catch(const std::invalid_argument&) { rejected=true; }
        CHECK(rejected);
    }
    // The horizon of a sphere this size at eye height has to fit the window.
    CHECK(std::sqrt(2.f*radius*EyeHeight)<Half*GroupSize);
    GenerationStats stats;
    auto w=generate(DefaultSeed,0,&stats,radius,centre);
    std::printf("big planet: radius=%g, %zu pages, %zu bricks, %u trees %u flowers %zu blades, %.1f MiB, %zu blocks writable\n",
                radius,w.pages.size(),size_t(w.staticCount),w.treeCount,w.flowerCount,w.blades.size(),
                w.bytes()/1048576.,stats.bricks);
    CHECK(w.treeCount>100 && w.flowerCount>100 && !w.blades.empty());
    CHECK(w.bytes()>600u*1048576u && w.bytes()<3000u*1048576u);
    // The origin of the window lies on the surface, and so does a point two
    // kilometres to the side: the window has to reach the horizon.
    Material soil;
    const Vec up=upAt(Vec{});
    w.floorRadius(up,&soil);
    CHECK(soil!=Air && !water(soil));
    w.floorRadius(upAt(tangent(up)*1900.f),&soil);
    CHECK(soil!=Air);
    // Caves, ores and ferns exist under the window as they do under a planet.
    Random rng{4242};
    unsigned air=0,solid=0,lake=0,fern=0,ore=0;
    for(int i=0;i<4000;++i) {
        const Vec q=Vec{rng.range(-1,1),rng.range(-1,1),rng.range(-1,1)}*(Half*GroupSize);
        const Vec n=upAt(q);
        Material floor;
        const float r=w.floorRadius(n,&floor);
        if(floor==Air || water(floor)) continue;
        for(float d=1.f;d<=24.f;d+=.5f) {
            const Material m=w.at(atRadius(n,double(r)-d));
            if(m==Air) ++air;
            else if(water(m)) ++lake;
            else if(m==Fern) ++fern;
            else if(m>=Coal && m<=Crystal) ++ore;
            else if(ground(m)) ++solid;
        }
    }
    std::printf("big planet: %u air, %u solid, %u lake, %u fern, %u ore cells under the window\n",air,solid,lake,fern,ore);
    CHECK(air>0 && solid>0 && fern>0 && ore>0);
    // The same world from a different number of threads.
    const auto hash=w.fingerprint();
    auto again=generate(DefaultSeed,2,&stats,radius,centre);
    CHECK(again.fingerprint()==hash);
    setPlanet(1536.f);
}
static uint64_t testPlanet(unsigned workers) {
    using namespace std::chrono;
    auto start=steady_clock::now();
    GenerationStats stats;
    auto w=generate(DefaultSeed,workers,&stats);
    double ms=duration<double,std::milli>(steady_clock::now()-start).count();
    auto hash=w.fingerprint();
    std::printf("workers=%u %.1f ms %.2f MiB, %zu pages, %zu bricks, %u trees %u flowers %zu blades, hash=%016llx\n",
        workers,ms,w.bytes()/1048576.,w.pages.size(),size_t(w.staticCount),w.treeCount,w.flowerCount,w.blades.size(),
        static_cast<unsigned long long>(hash));
    std::printf("terrain=%.1f merge=%.1f trees=%.1f grass=%.1f packing=%.1f ms, %zu blocks writable before packing\n",
        stats.terrainMs,stats.mergeMs,stats.treesMs,stats.grassMs,stats.packingMs,stats.bricks);
    CHECK(w.at(0,0,0)==Rock && w.at(Half-64,Half-64,Half-64)==Air);
    CHECK(w.treeCount>100 && w.flowerCount>100);
    CHECK(w.bytes()<uint64_t(Side)*Side*Side/8);
    // Blocks kept writable for plants are the hidden half of the memory
    // budget: with every mossy block unpacked there were 6.3 million of them.
    CHECK(stats.bricks<5900000);
    for (auto v:w.chunks) CHECK(v>=Link ? v-Link<w.pages.size() : decodeMaterial(uint8_t(v))<Count);
    std::array<size_t,Count> histogram{};
    size_t mixed=0,words=0;
    for(const auto& p:w.pages) for(auto v:p.ref) {
        if(v<Link) { CHECK(decodeMaterial(uint8_t(v))<Count); ++histogram[decodeMaterial(uint8_t(v))]; continue; }
        CHECK(v>=Packed);
        unsigned bits=1u<<((v>>29)&3);
        size_t length=bits*16+(bits==8 ? 0 : bits==4 ? 4 : 1);
        CHECK((v&OffsetMask)+length<=w.atlas.size());
        words+=length;
        if(++mixed%128==0) {
            Brick b;
            w.unpack(v,b);
            for(auto m:b.cell) { CHECK(decodeMaterial(m)<Count); ++histogram[decodeMaterial(m)]; }
        }
    }
    // Plants that root on a mossy cave wall can write into a block packed at
    // source, and the old atlas entry is then orphaned. The references stay
    // valid and the waste is bounded: a few hundred words of the atlas.
    const size_t orphaned=w.atlas.size()-words;
    std::printf("packing: bricks=%zu mixed=%zu static=%u words=%zu atlas=%zu orphaned=%zu\n",
                w.bricks.size(),mixed,w.staticCount,words,w.atlas.size(),orphaned);
    CHECK(w.bricks.empty() && mixed==w.staticCount && words<=w.atlas.size() && orphaned<w.atlas.size()/10000);
    for (Material m : {Ocean,Lagoon,Sand,Snow,Turf,Bark,Leaf,Grass,Daisy}) CHECK(histogram[m]>0);
    survey(w);
    caves(w);
    fernAudit(w);
    karst(w);
    ores(w);
    surfaceGroups(w);
    Random rng{529};
    // Caves may open air between the lowest land and sea level, but they
    // must not hollow a column out and must never leave water above it.
    for(int i=0;i<1000;++i) {
        Vec n=unit(rng.ball());
        unsigned hollow=0;
        for(float r=Sea+MinLand-12;r<=Sea-1;r+=.5f) {
            const Material m=w.at(n*r);
            // Ferns and herbs root on cave floors inside this range too.
            CHECK(m==Air || ground(m) || herb(m));
            hollow+=m==Air;
        }
        CHECK(hollow<40);
        CHECK(w.at(n*Limit)==Air);
    }
    Camera cam(w);
    CHECK(cam.altitude()==EyeHeight && !cam.moving());
    Frame spawn=cam.frame(w);
    Material soil;
    float r=w.floorRadius(unit(spawn.eye),&soil);
    CHECK(grassland(soil) && w.at(spawn.eye)==Air);
    CHECK(std::abs(length(spawn.eye)-r-EyeHeight)<.01f);
    CHECK(cam.currentBiome(w)==biome(soil));
    for(size_t i=0;i<BiomeCount;i++) {
        CHECK(cam.visit(Biome(i)) && cam.currentBiome(w)==Biome(i));
        CHECK(w.at(cam.frame(w).eye)==Air);
    }
    cam.nextBiome();
    CHECK(cam.currentBiome(w)==Biome::Ocean);
    cam.preset(View::Meadow,true);
    CHECK(length(cam.frame(w).eye-spawn.eye)<.01f);
    cam.preset(View::Orbit,true);
    auto origin=cam.frame(w).eye;
    cam.zoom(-3);
    for(int i=0;i<1200;i++) cam.update(1.f/240);
    std::printf("zoom at 240 Hz: height=%.6f moving=%d\n",cam.altitude(),int(cam.moving()));
    CHECK(cam.altitude()==MaxAltitude && !cam.moving());
    cam.zoom(100);
    for(int i=0;i<2000;i++) cam.update(1.f/1000);
    CHECK(cam.altitude()==3.5f && !cam.moving());
    cam.preset(View::Orbit,true);
    cam.preset(View::Meadow);
    for(int i=0;i<60;i++) cam.update(1.f/60);
    auto mid=cam.altitude();
    CHECK(mid>EyeHeight && mid<OrbitHeight);
    cam.zoom(-1);
    for(int i=0;i<180;i++) cam.update(1.f/60);
    CHECK(cam.altitude()>mid && !cam.moving());
    cam.preset(View::Orbit,true);
    CHECK(length(cam.frame(w).eye-origin)<.001f);
    cam.preset(View::Meadow);
    float previous=cam.altitude();
    for(int i=0;i<450;i++) {
        cam.update(1.f/60);
        Frame f=cam.frame(w);
        CHECK(!solid(w.at(f.eye)));
        CHECK(cam.altitude()<=previous);
        previous=cam.altitude();
        CHECK(std::abs(dot(f.front,f.right))<.0001f && std::abs(length(f.up)-1)<.0001f);
        if(i>190) cam.orbit(.001f,.026f);
    }
    CHECK(cam.altitude()==EyeHeight);
    cam.turn(.25f,.2f);
    cam.preset(View::Meadow,true);
    CHECK(dot(unit(cam.frame(w).eye),unit(origin))>.99999f);
    CHECK(!water(w.at(unit(origin)*(w.floorRadius(unit(origin))-SurfaceClearance))));
    return hash;
}
int main() {
    try {
        storage(); packing(); coop(); climateBands(); dayCycle();
        auto a=testPlanet(1);
        CHECK(testPlanet(0)==a);
        CHECK(elevation({0,0,Sea},DefaultSeed)!=elevation({0,0,Sea},DefaultSeed+1));
        bigPlanet();
        std::puts("PASS");
        return 0;
    } catch (const std::exception& e) { std::fprintf(stderr,"FAIL: %s\n", e.what()); return 1; }
}
