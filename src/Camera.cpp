#include "Camera.h"

namespace planet {
namespace {
int distanceToTree(const World& w, Vec p, Vec dir) {
    for(int t=3;t<=135;t+=2) {
        Material m=w.at(p+dir*float(t));
        if(solid(m)) return t;
    }
    return 140;
}
bool wooded(Biome b) {
    return b==Biome::Forest || b==Biome::Taiga || b==Biome::Rainforest;
}
float lookoutHeight(Biome b) {
    if(b==Biome::Floodplain) return 94.f;
    if(b==Biome::Beach) return 66.f;
    return wooded(b) ? 86.f : 49.f;
}

// Inspect the scene in front of an overlook, not just the voxel under it.
// Prefer broad regions with characteristic vegetation in the field of view.
float vista(const World& w,Vec n,float r,Vec dir,Biome type) {
    Vec right=cross(dir,n);
    float view=-std::abs(dot(dir,sunlight())+.32f)*2;
    int wet=0,trees=0,matching=0;
    Vec eye=atRadius(n,double(r)+lookoutHeight(type));
    for(float side:{-.51f,0.f,.51f}) {
        Vec look=unit(dir+right*side);
        int clear=distanceToTree(w,eye,unit(look-n*.48f));
        if(clear<39) view-=5;
        if(clear<23) view-=8;
        if(type==Biome::Beach && clear<75) view-=5;
        for(float step:{34.f,74.f,115.f,167.f}) {
            Vec q=upAt(atRadius(n,double(r))+look*step);
            Material other;
            float h=w.floorRadius(q,&other);
            matching+=biome(other)==type;
            wet+=water(other);
            if(type==Biome::Beach && side==0 && step<=74 && water(other)) view+=1.5f;
            if(h>r+step*.28f) view-=3;
            if(wooded(type) || type==Biome::Savanna) {
                for(float a:{15.f,24.f,36.f}) {
                    Material m=w.at(atRadius(q,double(h)+a));
                    if(m>=Bark && m<=Scarlet) { ++trees; break; }
                }
            }
        }
    }
    if(type==Biome::Ocean) view-=1.4f*std::abs(wet-9);
    else if(type==Biome::Beach || type==Biome::Floodplain)
        view+=.7f*matching-1.1f*std::abs(wet-5);
    else view+=matching*.83f+std::min(trees,5)*1.1f;
    return view;
}
} // namespace

Camera::Camera(const World& world) {
    // Collect daylight overlooks from the actual voxel surface. No baked
    // coordinates: the same search works after changing the world seed.
    Random rng{world.seed+777};
    std::array<unsigned,BiomeCount> seen{};
    float best=-1e9f;
    // A window on a larger planet takes its directions from the loaded cube,
    // and it cannot demand daylight: the window may sit on the night side.
    const bool whole=fitsWindow(Sea,PlanetCentre);
    for(int i=0;i<24000;++i) {
        Vec normal=whole ? unit(rng.ball())
                         : upAt(Vec{rng.range(-1,1),rng.range(-1,1),rng.range(-1,1)}*(Half*GroupSize));
        float light=whole ? dot(normal,sunlight()) : .7f;
        if(light<.12f) continue;
        Material soil;
        float r=world.floorRadius(normal,&soil);
        if(soil==Air) continue;
        Biome type=biome(soil);
        auto index=size_t(type);
        Vec x=tangent(normal), y=cross(normal,x);
        if(seen[index]<190) {
            ++seen[index];
            float score=light*3;
            // Latitude and axis alignment only mean something while the whole
            // planet sits in the window.
            if(whole && type==Biome::Beach) score-=std::abs(normal.y)*4;
            if(type==Biome::Cliffs || type==Biome::Snow) score+=(r-Sea)*.043f;
            Vec dir=x;
            float bestView=-1e9f;
            for(int j=0;j<8;++j) {
                Vec d=x*std::cos(j*.78539816f)+y*std::sin(j*.78539816f);
                float view=vista(world,normal,r,d,type);
                if(view>bestView) { bestView=view; dir=d; }
                score+=view*.073f;
            }
            auto& place=lookouts[index];
            if(score+bestView>place.score) place={normal,dir,score+bestView};
        }

        // Even a seed with very little grass gets a dry, unobstructed fallback.
        if(!fixture(soil)) continue;
        Vec p=atRadius(normal,double(r)+EyeHeight);
        if(world.at(p)!=Air) continue;
        if(best< -1e8f) { best=-1000; home=normal; bearing=x; }
        if((soil!=Turf && soil!=Meadow) || light<.43f || light>.94f) continue;
        if(distanceToTree(world,p,sunlight())<80 || distanceToTree(world,p,normal)<60) continue;
        bool blocked=false;
        for(float t=0;t<95;t+=.4f*GroupSize) if(solid(world.at(p+normal*t))) { blocked=true; break; }
        if(blocked) continue;
        float flowers=0,grass=0;
        for(int j=0;j<80;++j) {
            Vec sample=atRadius(normal,double(r)+2.6f)+x*rng.range(-14,14)+y*rng.range(-14,14);
            auto m=world.at(sample);
            if(m>=Stem && m<=Poppy) ++flowers;
            if(herb(m)) ++grass;
        }
        if(grass<5 && best> -1000) continue;
        for(int j=0;j<12;++j) {
            float angle=j*.52359878f;
            Vec dir=x*std::cos(angle)+y*std::sin(angle);
            Vec right=cross(dir,normal);
            int ahead=distanceToTree(world,p,dir);
            if(ahead<118 || distanceToTree(world,p,unit(dir-normal*.26f))<34) continue;
            Material foreground;
            float nearHeight=world.floorRadius(upAt(p+dir*18),&foreground);
            if(!grassland(foreground) || std::abs(nearHeight-r)>2.5f) continue;
            float score=std::min(flowers,5.f)*.31f-std::abs(light-.73f)*6;
            score+=std::min(grass,22.f)*.075f-std::abs(dot(dir,sunlight())+.22f)*3;
            if(soil==Meadow) score+=1.4f;
            if(whole) score+=6*std::max({std::abs(normal.x),std::abs(normal.y),std::abs(normal.z)});
            // Avoid facing a slope or a solid wall of foliage immediately at spawn.
            for(float side : {-.30f,0.f,.30f}) {
                Vec look=unit(dir+right*side+normal*.18f);
                if(distanceToTree(world,p,look)<105) score-=4;
                float h=world.floorRadius(upAt(p+(dir+right*side)*58));
                score-=.14f*std::abs(h-r+5);
            }
            float ridge=0;
            for(float side : {-1.f,0.f,1.f}) {
                Vec look=unit(dir+right*(.59f*side));
                if(side!=0) {
                    int d=distanceToTree(world,p,look);
                    score-=.032f*std::abs(d-80);
                    if(d>=48 && d<105) {
                        auto m=world.at(p+look*float(d));
                        score+=m>=Bark && m<=Scarlet ? 4.5f : 1.f;
                    }
                    if(d<40) score-=3;
                    float slope=world.floorRadius(upAt(p+look*33))-r;
                    score-=.3f*std::max(0.f,std::abs(slope)-3);
                }
                Material distant;
                float high=world.floorRadius(upAt(p+look*205),&distant);
                ridge=std::max(ridge,high-r);
                if(water(distant)) score+=.6f;
            }
            score+=std::min(103.f,ridge)*.051f;
            if(score>best) { best=score; home=normal; bearing=dir; }
        }
    }
    if(best< -1e8f) throw std::runtime_error("No dry surface for the camera");
    preset(View::Meadow,true);
}

bool Camera::visit(Biome type) {
    size_t index=size_t(type);
    if(index>=lookouts.size() || lookouts[index].score< -1e8f) return false;
    stop=index;
    n=lookouts[index].normal;
    heading=lookouts[index].direction;
    height=target=lookoutHeight(type);
    pitchOffset=wooded(type) ? .095f : .235f;
    duration=flightTime=0;
    return true;
}
void Camera::nextBiome() {
    for(size_t offset=1;offset<=BiomeCount;++offset)
        if(visit(Biome((stop+offset)%BiomeCount))) return;
}
Biome Camera::currentBiome(const World& world) const {
    Material soil;
    world.floorRadius(n,&soil);
    return biome(soil);
}
void Camera::preset(View view,bool instant) {
    if(instant) { n=home; heading=bearing; stop=size_t(Biome::Meadow); }
    target=view==View::Orbit ? OrbitHeight : view==View::Hills ? 125.f : EyeHeight;
    flightTime=duration=0;
    if(instant) height=target;
    else if(height!=target) {
        flightFrom=height;
        duration=.45f+.53f*std::abs(std::log(target/height));
    }
    pitchOffset=0;
}
void Camera::orbit(float lateral,float forward) {
    Vec side=cross(heading,n);
    Vec step=side*lateral+heading*forward;
    if(dot(step,step)<1e-14f) return;
    Vec old=n;
    n=unit(n+step);
    // Parallel transport keeps motion continuous at poles and across the equator.
    heading=unit(heading-(old+n)*(dot(heading,n)/(1+dot(old,n))));
}
void Camera::turn(float yaw,float pitch) {
    heading=unit(heading*std::cos(yaw)+cross(heading,n)*std::sin(yaw));
    pitchOffset=std::clamp(pitchOffset+pitch,-1.50f,1.49f);
}
void Camera::zoom(float ticks) {
    if(duration>0) { duration=0; target=height; }
    flightFrom=height;
    flightTime=0;
    target=std::clamp(target*std::exp(-ticks*.19f),3.5f,MaxAltitude);
}
void Camera::update(float seconds) {
    if(duration>0) {
        flightTime+=seconds;
        if(flightTime>=duration) { height=target; duration=0; }
        else height=std::exp(mix(std::log(flightFrom),std::log(target),smooth(flightTime/duration)));
    } else if(height!=target) {
        // Interpolate from the original height. Reusing the rounded result at high
        // refresh rates can stall short of the target and keep the GPU awake.
        flightTime+=seconds;
        height=std::exp(mix(std::log(flightFrom),std::log(target),1-std::exp(-flightTime*8.f)));
        if(std::abs(height-target)<.01f) height=target;
    }
}
Frame Camera::frame(const World& world) const {
    // Remove terrain-induced shake from distant orbit.
    float base=height>=360 ? Sea : mix(world.floorRadius(n),Sea,smooth(105,360,height));
    Vec p=atRadius(n,double(base)+height);
    // Leave any solid group, not just a solid cell: a crown is full of air
    // holes, and an eye inside one looks out through the leaves.
    for(int i=0;i<170*Density && (world.fineAt(p)!=Air || solid(world.at(p)));++i) p=p+n*VoxelSize;
    float pitch=std::clamp(.108f+1.46279633f*smooth(16,221,height)+pitchOffset,-1.49f,1.57079633f);
    Vec front=unit(heading*std::cos(pitch)-n*std::sin(pitch));
    Vec right=unit(cross(heading,n));
    return {p,front,right,unit(cross(right,front)),sunAt(timeOfDay)};
}
} // namespace planet
