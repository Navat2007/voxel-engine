#include "PhysicsCheck.h"
#include "Physics.h"
#include <chrono>
#include <fstream>
#include <iomanip>

namespace planet {
void checkPhysics(const fs::path& directory,Renderer& renderer,World& w,Camera camera,bool sequence) {
    std::ofstream log(directory/"physics.txt");
    log.exceptions(std::ios::badbit|std::ios::failbit);
    log<<std::fixed<<std::setprecision(3);
    if(sequence) fs::create_directories(directory/"frames");
    camera.preset(View::Meadow,true);
    camera.turn(0,.88f);
    Frame f=camera.frame(w);
    Physics p(w);
    auto point=p.pick(f.eye,f.front,true);
    if(!point) throw std::runtime_error("No ground under physics test ray");
    log<<"seed="<<w.seed<<" root_records="<<w.blades.size()<<" root_MiB="
       <<(w.blades.size()*sizeof(Blade)+w.firstBlade.size()*sizeof(uint32_t)
         +w.flowers.size()*sizeof(Flower)+w.flowerCells.size()*sizeof(FlowerCell))/1048576.
       <<" hit="<<point->x<<","<<point->y<<","<<point->z<<"\n";
    unsigned gust=0,loose=0,moved=0,wind=0;
    size_t maxWords=0;
    std::vector<double> cpu,submit;
    using Clock=std::chrono::steady_clock;
    using Ms=std::chrono::duration<double,std::milli>;
    for(int i=0;i<210;++i) {
        const auto start=Clock::now();
        if(i==27 && !p.interact(Tool::Gust,f.eye,f.front)) throw std::runtime_error("Gust missed");
        if(i==71 && !p.interact(Tool::Dig,f.eye,f.front)) throw std::runtime_error("Cut missed");
        if(i==125 && !p.interact(Tool::Pour,f.eye,f.front)) throw std::runtime_error("Pour missed");
        if(i==169) p.wind(false);
        auto action=Clock::now();
        p.step(f.eye);
        auto tick=Clock::now();
        auto words=renderer.sync(w,p.dirty);
        auto end=Clock::now();
        cpu.push_back(Ms(tick-start).count());
        submit.push_back(Ms(end-tick).count());
        if(i==71 || i==125)
            log<<"interaction tick="<<i<<" action_ms="<<Ms(action-start).count()
               <<" step_ms="<<Ms(tick-action).count()<<" words="<<words
               <<" fine_blocks="<<w.tiles.size()<<" total_grid_MiB="<<w.bytes()/1048576.<<"\n";
        maxWords=std::max(maxWords,words);
        if(i<27) wind=std::max(wind,p.motion.bent);
        if(i>=27 && i<52) gust=std::max(gust,p.motion.bent);
        loose=std::max(loose,p.motion.loose);
        moved+=p.motion.transfers;
        const char* picture=nullptr;
        switch(i) {
        case 20: picture="grass"; break;
        case 30: picture="gust"; break;
        case 78: picture="debris"; break;
        case 119: picture="cut"; break;
        case 126: picture="pour"; break;
        case 209: picture="pool"; break;
        }
        if(picture || sequence) {
            for(unsigned s=0;s<4;s++) renderer.draw(f,s);
            if(picture) {
                renderer.capture(directory/(std::string(picture)+".png"));
                log<<picture<<" tick="<<i<<" words="<<words<<" loose="<<p.motion.loose
                   <<" flow="<<p.motion.transfers<<" queued="<<p.liquidQueue()<<" bent="<<p.motion.bent
                   <<" peak="<<p.motion.peakBend<<std::endl;
            }
            if(sequence) {
                char file[16]{};
                std::snprintf(file,sizeof(file),"%04d.png",i);
                renderer.capture(directory/"frames"/file);
            }
        } else renderer.draw(f,0);
        if(i==30 || i==78 || i==126 || i==209) {
            renderer.verify(w);
            renderer.verifyFine(w,point->center());
        }
    }
    log<<"slowest_tick="<<std::max_element(cpu.begin(),cpu.end())-cpu.begin()<<"\n";
    std::sort(cpu.begin(),cpu.end());
    std::sort(submit.begin(),submit.end());
    log<<"wind="<<wind<<" gust="<<gust<<" loose="<<loose<<" transfers="<<moved
       <<" detached="<<p.motion.detached<<" landed="<<p.motion.landed<<" max_words="<<maxWords<<"\n";
    log<<"simulation_ms median="<<cpu[105]<<" p95="<<cpu[199]<<" max="<<cpu.back()<<"\n";
    log<<"upload_submit_ms median="<<submit[105]<<" p95="<<submit[199]<<" max="<<submit.back()<<"\n";
    // Change the active area, then come back. Previously uploaded slots must
    // be fully initialized even when the new pose only edits one byte in them.
    p.step(f.eye*2);
    renderer.sync(w,p.dirty);
    size_t available=w.freeBricks.size();
    p.wind(true);
    for(int i=0;i<10;++i) {
        p.step(f.eye);
        renderer.sync(w,p.dirty);
    }
    if(!available || w.freeBricks.size()>=available) throw std::runtime_error("No wind blocks reused");
    renderer.verify(w);
    renderer.verifyFine(w,point->center());
    log<<"fine material comparisons: 5 x 32768 passed\n";
    log<<"released="<<available<<" reused="<<available-w.freeBricks.size()<<"\n";
    log<<"CPU/GPU full comparisons: 5 passed\n";
    p.restoreGrass();
    renderer.sync(w,p.dirty);
    if(!wind || !gust || !loose || !moved) throw std::runtime_error("Incomplete physics demonstration");
}
} // namespace planet
