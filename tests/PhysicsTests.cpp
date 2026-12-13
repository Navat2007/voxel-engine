#include "Physics.h"
#include "Camera.h"
#include <cstdio>
#include <chrono>
#include <stdexcept>

using namespace planet;
#define VERIFY(x) do { if(!(x)) throw std::runtime_error(#x); } while(false)

static void box(World& w,Cell a,Cell b,Material m) {
    for(int z=a.z;z<=b.z;z++) for(int y=a.y;y<=b.y;y++) for(int x=a.x;x<=b.x;x++)
        w.setFine(x,y,z,m);
}
static unsigned volume(const World& w) {
    unsigned count=0;
    for(auto& b:w.tiles) for(auto m:b.cell) count+=water(Material(m));
    return count; // All fixtures in this test start as sparse individual voxels.
}
static void subdivision() {
    World w;
    Physics p(w);
    VERIFY(voxel(-.001f)==-1 && parent(-1)==-1 && parent(-5)==-1 && parent(-6)==-2);
    VERIFY(voxel(.099f)==0 && voxel(.1f)==1 && VoxelSize==.1f && SeaCells==15360);
    for(int q:{-FineHalf,-6,-5,-1,0,1,4,5,FineHalf-1}) {
        VERIFY(w.setFine(q,q,q,Gold));
        VERIFY(w.fineAt(centreOf(q,q,q))==Gold && w.fineAt(q,q+1,q)==Air);
    }
    VERIFY(!w.setFine(FineHalf,0,0,Rock) && !w.setFine(-FineHalf-1,0,0,Rock));
    for(int z=-5;z<0;++z) for(int x=-5;x<0;++x) for(int y=14995;y<15000;++y)
        VERIFY(w.setFine(x,y,z,Stone));
    box(w,{-5,14990,-5},{-1,14994,-1},Rock);
    Cell top{-3,14999,-3};
    auto origin=top.center()+Vec{0,2,0};
    VERIFY(p.pick(origin,{0,-1,0})==top);
    VERIFY(p.interact(Tool::Chip,origin,{0,-1,0}));
    VERIFY(p.pick(origin,{0,-1,0})==top+Cell(0,-1,0));
    p.step(origin);
    VERIFY(!p.falling());
    int left=0;
    for(int z=-5;z<0;++z) for(int x=-5;x<0;++x) for(int y=14995;y<15000;++y)
        left+=w.fineAt(x,y,z)==Stone;
    VERIFY(left==124 && w.fineAt(top.center())==Air);
    VERIFY(p.pour(top.center(),.04f)==1 && water(w.fineAt(top.center())));
    // A generated group expands to exactly the same shape when edited.
    w.set(20,3000,0,Rock);
    w.set(21,3000,0,Rock);
    auto read=[&] {
        std::vector<Material> cells;
        for(int x=100;x<110;x++) for(int y=15000;y<15005;y++) for(int z=0;z<5;z++)
            cells.push_back(w.fineAt(x,y,z));
        return cells;
    };
    auto before=read();
    VERIFY(before[0]==Air && w.fineAt(104,15002,2)==Rock);
    VERIFY(w.setFine(104,15002,2,Air));
    before[4*25+2*5+2]=Air;
    VERIFY(before==read());
    w.set(0,3071,0,Ocean);
    w.set(0,3072,0,Lagoon);
    VERIFY(water(w.fineAt(0,SeaCells-1,0)) && w.fineAt(0,SeaCells,0)==Air);
    std::puts("0.1 grid: 1 of 125 removed, 124 preserved, fill, cut seam, sea and signed boundaries OK");
}
static void fineGrid() {
    World w;
    Physics p(w);
    box(w,{-1,1590,-1},{0,1600,0},Rock);
    Cell top{0,1600,0};
    auto origin=top.center()+Vec{0,3,0};
    VERIFY(p.pick(origin,{0,-1,0})==top);
    VERIFY(p.interact(Tool::Chip,origin,{0,-1,0}));
    VERIFY(w.fineAt(top.center())==Air && w.fineAt(-1,1600,0)==Rock && w.fineAt(0,1600,-1)==Rock);
    VERIFY(p.pick(origin,{0,-1,0})==top+Cell(0,-1,0));
    VERIFY(p.pour({0,160.8f,0},.09f)==8 && volume(w)==8);
    VERIFY(p.pick(origin+Vec{0,2,0},{0,-1,0})==Cell(0,1608,0));
    std::puts("fine grid: single-cell dig and pick, eight independent water cells in a 0.2 cube OK");
}
static void tank(World& w) {
    box(w,{-9,759,-7},{9,766,7},Rock);
    for(int side:{-1,1}) {
        box(w,{side*8,767,-6},{side*8,775,6},Rock);
        box(w,{-8,767,side*6},{8,775,side*6},Rock);
    }
}
static void liquid() {
    World w;
    tank(w);
    box(w,{0,767,-6},{0,775,6},Stone);
    Physics p(w);
    auto amount=p.pour(Vec{-4.f,772,0}*VoxelSize,3.45f*VoxelSize);
    VERIFY(amount>120 && p.particles().size()==amount);
    auto right=[&] {
        unsigned count=0;
        for(auto& d:p.particles()) count+=d.p.x>0;
        return count;
    };
    for(int i=0;i<400;i++) p.step({0,1400,0});
    VERIFY(right()==0 && p.particles().size()==amount && !p.liquidQueue());
    VERIFY(water(w.fineAt(-4,767,0)) && w.fineAt(-4,772,0)==Air);
    VERIFY(p.excavate(centreOf(0,768,0),1.7f*VoxelSize)>0);
    // The particle water needs about twice the steps the cell automaton took,
    // so the breach gets forty seconds instead of twenty.
    // The synchronous step of the graph levels the tank in about a minute,
    // three times what the cell automaton needed.
    for(int i=0;i<2000;i++) p.step({0,1400,0});
    // Cohesive water keeps a deeper layer behind the breach, so about a third
    // of it is what crosses. A quarter still shows the breach no longer holds
    // it, and the water has to be at rest by then.
    VERIFY(p.particles().size()==amount && right()>amount/4 && right()<amount/2 && !p.liquidQueue());
    VERIFY(p.pour(Vec{0,765,0}*VoxelSize,.95f*VoxelSize)==0);
    std::printf("dam: %u particles, before=0 after=%u across breach, stable, conserved\n",amount,right());
}

static void radial() {
    for(Cell axis:Neighbours) {
        World w;
        Physics p(w);
        Vec n{float(axis.x),float(axis.y),float(axis.z)};
        Cell source=Cell::from(n*795);
        VERIFY(p.pour(source.center(),.4f*VoxelSize)==1);
        // A particle accelerates from rest, so it takes several steps to cross
        // a cell; what matters is that it falls towards the planet centre.
        for(int i=0;i<12;i++) p.step(n*1000);
        VERIFY(p.at(source)==Air && p.particles().size()==1);
        // A drop falls along its own radius, so the ray has to follow it there.
        const Vec at=p.particles().front().p;
        const Vec up=unit(at);
        VERIFY(dot(at,n)<dot(source.center(),n));
        VERIFY(!p.pick(n*890,n));
        VERIFY(p.pick(at+up*90,-up).has_value());
        VERIFY(!p.pick(at+up*90,-up,true));
    }
    std::puts("radial gravity and picking: six directions OK");
}

static void collapse() {
    World w;
    tank(w);
    box(w,{0,767,0},{0,779,0},Bark);
    box(w,{-2,780,-2},{2,780,2},Stone);
    Physics p(w);
    auto before=p.pick(centreOf(0,805,0),{0,-1,0});
    VERIFY(before && before->y==780);
    VERIFY(p.excavate(centreOf(0,774,0),1.4f*VoxelSize)>0 && p.motion.detached>=25);
    for(int i=0;i<120;i++) p.step({0,1400,0});
    VERIFY(p.falling()==0 && p.motion.landed>=25);
    VERIFY(w.fineAt(2,780,2)==Air && w.fineAt(0,766,0)==Rock);
    unsigned plate=0;
    for(int y=767;y<780;y++) for(int x=-2;x<=2;x++) for(int z=-2;z<=2;z++)
        plate+=w.fineAt(x,y,z)==Stone;
    VERIFY(plate==25);
    p.dirty.compact();
    VERIFY(!p.dirty.words.empty());
    for(auto k:p.dirty.words) (void)w.word(k);
    std::printf("support cut: %u detached, %u landed, plate=%u\n",p.motion.detached,p.motion.landed,plate);
}
static void submerged() {
    World w;
    tank(w);
    box(w,{-7,767,-5},{7,771,5},Ocean);
    // A wet pillar supports a plate. Remove its neck above the waterline.
    box(w,{0,767,0},{0,776,0},Bark);
    box(w,{-1,777,-1},{1,777,1},Stone);
    Physics p(w);
    unsigned amount=volume(w);
    VERIFY(p.excavate(centreOf(0,772,0),3.05f*VoxelSize)>0);
    // Standing water turns into particles as it wakes, so the count grows, but
    // no particle is ever destroyed and the water they cover keeps its volume.
    size_t drops=0;
    for(int i=0;i<180;i++) {
        p.step({0,1400,0});
        VERIFY(p.particles().size()>=drops);
        drops=p.particles().size();
    }
    VERIFY(volume(w)>amount*4/5 && volume(w)<amount*6/5);
    VERIFY(!p.falling() && p.motion.landed>=9);
    int wet=0;
    for(int y=767;y<=772;y++) for(int x=-1;x<=1;x++) for(int z=-1;z<=1;z++)
        wet+=w.fineAt(x,y,z)==Stone;
    VERIFY(wet==9);
    std::printf("submerged plate: %d stone cells, water %u of %u units\n",wet,volume(w),amount);
}

static void diagonal() {
    World w;
    for(int x=534;x<=554;x++) for(int y=534;y<=554;y++) for(int z=-8;z<=8;z++)
        if(x+y<=1086) w.setFine(x,y,z,Rock);
    w.setFine(544,543,0,Bark);
    w.setFine(544,544,0,Stone);
    Physics p(w);
    VERIFY(p.excavate(centreOf(544,543,0),.4f*VoxelSize)==1);
    VERIFY(p.falling()==1);
    for(int i=0;i<120;i++) p.step({0,1400,0});
    std::printf("diagonal: active=%zu landed=%u source=%d idle=%d\n",
        p.falling(),p.motion.landed,int(w.fineAt(544,544,0)),int(!p.awake()));
    VERIFY(p.falling()==0 && !p.awake() && p.motion.landed==1);
    VERIFY(w.fineAt(544,544,0)==Air && w.fineAt(543,543,0)==Rock);
    VERIFY(w.fineAt(543,544,0)==Stone || w.fineAt(544,543,0)==Stone);
}

static void blast() {
    World w;
    // The block reaches below the support radius of the cut, so the ring left
    // around the crater stays attached instead of dropping as one fragment.
    box(w,{-34,740,-34},{34,800,34},Rock);
    Physics p(w);
    auto count=[&] {
        unsigned n=0;
        for(int z=-34;z<=34;z++) for(int y=740;y<=800;y++) for(int x=-34;x<=34;x++) n+=w.fineAt(x,y,z)!=Air;
        return n;
    };
    const unsigned before=count();
    VERIFY(p.interact(Tool::Blast,centreOf(0,814,0),{0,-1,0}));
    const unsigned after=count();
    VERIFY(before-after>50000);
    VERIFY(p.falling()>0);
    const size_t bodies=p.falling();
    VERIFY(before-after>50000);
    VERIFY(bodies>0);
    for(int i=0;i<120;i++) p.step({0,1400,0});
    // Debris thrown past the block keeps falling: there is no ground under it.
    std::printf("blast: %u cells removed, %zu bodies, %u landed\n",before-after,bodies,p.motion.landed);
    VERIFY(p.motion.landed>0);
}
static void rain() {
    World w;
    tank(w);
    Physics p(w);
    const unsigned before=volume(w);
    // The radius stays inside the tank walls, or the drops would miss it.
    const unsigned placed=p.rain({0,77.f,0},.5f,20);
    VERIFY(placed>10);
    // The whole body has to be still before it stops being simulated, and the
    // last drops of a shower take about half a minute to settle.
    for(int i=0;i<1200;i++) p.step({0,1400,0});
    VERIFY(p.particles().size()==before+placed);
    VERIFY(!p.liquidQueue());
    // Every drop must end up resting on the floor of the tank.
    unsigned low=0;
    for(auto& d:p.particles()) low+=d.p.y<76.9f;
    VERIFY(low==placed);
    std::printf("rain: %u drops placed, conserved, settled on the floor\n",placed);
}
static void build() {
    World w;
    tank(w);
    Physics p(w);
    const Vec origin=centreOf(0,790,0);
    VERIFY(p.interact(Tool::Build,origin,{0,-1,0}));
    VERIFY(w.fineAt(0,767,0)==Stone && w.fineAt(0,766,0)==Rock);
    // A second block stacks on the first.
    VERIFY(p.interact(Tool::Build,origin,{0,-1,0}));
    VERIFY(w.fineAt(0,768,0)==Stone && w.fineAt(0,767,0)==Stone);
    // A ray that starts inside the solid block places nothing.
    VERIFY(!p.interact(Tool::Build,centreOf(0,767,0),{0,-1,0}));
    std::puts("build: two blocks stacked on the floor, a ray from inside places nothing");
}
static void ocean(World& w) {
    Physics p(w);
    Random random{57};
    for(int i=0;i<1500;i++) {
        Vec n=unit(random.ball());
        auto surface=p.pick(n*Limit,-n);
        auto bed=p.pick(n*Limit,-n,true);
        if(!surface || !bed || !water(p.at(*surface)) || !ground(p.at(*bed))) continue;
        if(length(surface->center()-bed->center())<6) continue;
        VERIFY(p.excavate(bed->center(),.95f)>0);
        unsigned transfers=0;
        for(int j=0;j<90;j++) {
            p.step(n*Limit);
            transfers+=p.motion.transfers;
        }
        VERIFY(transfers>0);
        int refill=0;
        for(Cell d:Neighbours) refill+=water(p.at(*bed+d));
        VERIFY(refill>2);
        std::printf("generated ocean: %u transfers, %d wet neighbours after digging\n",transfers,refill);
        return;
    }
    throw std::runtime_error("Ocean sample unavailable");
}

static void grass() {
    auto w=generate(DefaultSeed);
    VERIFY(w.blades.size()>1000 && w.firstBlade.size()==w.chunks.size()+1);
    VERIFY(std::is_sorted(w.firstBlade.begin(),w.firstBlade.end()) && w.firstBlade.back()==w.blades.size());
    Camera camera(w);
    camera.preset(View::Meadow,true);
    auto frame=camera.frame(w);
    Physics p(w);
    p.wind(false);
    Vec eye=frame.eye;
    Vec groundPos=unit(eye)*(w.floorRadius(unit(eye))-SurfaceClearance);
    p.step(eye);
    VERIFY(!p.motion.bent);
    auto sample=[&] {
        std::vector<Material> result;
        auto base=Cell::from(groundPos);
        for(int x=-18;x<=18;x++) for(int y=-18;y<=18;y++) for(int z=-18;z<=18;z++)
            result.push_back(p.at(base+Cell{x,y,z}));
        return result;
    };
    auto rest=sample();
    p.wind(true);
    unsigned moving=0;
    for(int i=0;i<55;i++) { p.step(eye); moving=std::max(moving,p.motion.bent); }
    VERIFY(moving>10 && sample()!=rest);
    p.dirty.words.clear();
    p.restoreGrass();
    VERIFY(sample()==rest && !p.dirty.words.empty());
    p.wind(false);
    for(int i=0;i<120;i++) p.step(eye);
    VERIFY(!p.motion.bent && p.motion.peakBend<.01f && sample()==rest);
    for(int i=0;i<8;i++) { eye=eye+frame.right*.32f; p.step(eye); }
    auto contact=p.motion.bent;
    VERIFY(contact>0);
    p.gust(groundPos);
    for(int i=0;i<4;i++) p.step(eye);
    VERIFY(p.motion.peakBend>1);
    for(int i=0;i<120;i++) p.step(eye);
    VERIFY(!p.motion.bent && p.motion.peakBend<.01f && sample()==rest);
    VERIFY(!w.poses.empty());
    p.step(eye*2);
    VERIFY(w.poses.empty() && w.freeBricks.size()==w.bricks.size() && sample()==rest);
    p.step(eye);
    VERIFY(p.interact(Tool::Dig,eye,-unit(eye)));
    VERIFY(w.fineAt(groundPos+frame.right*2.56f)==Air || p.falling()>0);
    p.step(eye);
    for(int i=0;i<120;i++) p.step(eye);
    VERIFY(!p.falling());
    std::printf("grass: %zu blades, wind=%u contact=%u, gust and recovery OK\n",
                w.blades.size(),moving,contact);
    ocean(w);
}

int main() {
    try { subdivision(); fineGrid(); radial(); liquid(); collapse(); diagonal(); submerged(); blast(); rain(); build(); grass(); std::puts("PHYSICS PASS"); return 0; }
    catch(const std::exception& e) { std::fprintf(stderr,"FAIL: %s\n",e.what());return 1; }
}
