#include "Renderer.h"
#include "Physics.h"
#include "PhysicsCheck.h"

#include <psapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <limits>
#include <string_view>

namespace planet {
namespace {
using Clock=std::chrono::steady_clock;
constexpr unsigned Samples=9;
// A full day lasts ten minutes. The sun advances one step per wake-up, which
// is how often the accumulated frame has to be rebuilt from scratch.
constexpr float DaySeconds=600.f, SunStepDegrees=.25f;
struct Options {
    uint32_t seed=DefaultSeed;
    fs::path directory;
    UINT width=1920,height=1080;
    bool benchmark=false,physics=false,sequence=false,biomes=false,flight=false;
    View start=View::Meadow;
    float timeOfDay=.5f, radius=1536.f;
    Sky sky=Sky::Auto;
};
uint32_t parseNumber(const std::wstring& text) {
    if(text.empty() || text.find_first_not_of(L"0123456789")!=std::wstring::npos)
        throw std::invalid_argument("Expected an unsigned decimal number");
    auto n=std::stoull(text);
    if(n>UINT32_MAX) throw std::invalid_argument("Number out of range");
    return uint32_t(n);
}
Options parse(int count,wchar_t** args) {
    Options o;
    for(int i=1;i<count;i++) {
        std::wstring_view arg=args[i];
        auto value=[&]() -> std::wstring {
            if(++i>=count || !*args[i]) throw std::invalid_argument("Missing option value");
            return args[i];
        };
        if(arg==L"--seed") o.seed=parseNumber(value());
        else if(arg==L"--radius") o.radius=float(parseNumber(value()));
        else if(arg==L"--surface") o.start=View::Meadow;
        else if(arg==L"--orbit") o.start=View::Orbit;
        else if(arg==L"--capture" || arg==L"--benchmark" || arg==L"--physics" ||
                arg==L"--sequence" || arg==L"--biomes" || arg==L"--flight") {
            o.directory=value(); o.benchmark=arg==L"--benchmark";
            o.biomes=arg==L"--biomes";
            o.flight=arg==L"--flight";
            o.sequence=arg==L"--sequence";
            o.physics=arg==L"--physics" || o.sequence;
        } else if(arg==L"--size") {
            auto size=value(); auto sep=size.find(L'x');
            if(sep==std::wstring::npos) throw std::invalid_argument("Expected WIDTHxHEIGHT");
            o.width=parseNumber(size.substr(0,sep));
            o.height=parseNumber(size.substr(sep+1));
            if(o.width<320 || o.height<180 || o.width>7680 || o.height>4320)
                throw std::invalid_argument("Invalid dimensions");
        } else if(arg==L"--time") {
            auto hours=parseNumber(value());
            if(hours>24) throw std::invalid_argument("Time must be 0..24 hours");
            o.timeOfDay=hours/24.f;
        } else if(arg==L"--weather") {
            auto name=value();
            int found=-1;
            for(int k=0;k<int(Sky::Count);++k) if(name==SkyIds[k]) found=k;
            if(found<0) throw std::invalid_argument("Weather: auto clear cloudy rain snow fog");
            o.sky=Sky(found);
        } else throw std::invalid_argument("Options: --seed N --radius N --surface --orbit --capture DIR --benchmark DIR --physics DIR --sequence DIR --biomes DIR --flight DIR --size WIDTHxHEIGHT --time HOURS --weather NAME");
    }
    return o;
}

// Cold biomes turn the automatic rain into snow.
bool coldBiome(Biome b) {
    return b==Biome::Tundra || b==Biome::Snow || b==Biome::Alpine || b==Biome::Taiga;
}
struct Controls {
    Camera& camera;
    struct Action { Tool tool; int x,y; };
    std::vector<Action> actions;
    int x{},y{},mx{},my{};
    bool dragging=false,look=false,changed=true,moved=false,paused=false,wind=true,cycle=true;
    float timeOfDay=.5f;
    Vec lastSun=sunlight();
    Sky sky=Sky::Auto;
    Weather lastSky{};
    bool keys[256]{};
    explicit Controls(Camera& cam):camera(cam) {}
    void tick(float dt) {
        float speed=(keys[VK_SHIFT] ? 3.5f : 1.f)*dt;
        float z=float(keys['W'])-keys['S'];
        float xMove=float(keys['D'])-keys['A'];
        float vertical=float(keys['Q'])-keys['E'];
        if(z || xMove) {
            float stride=(17.66f+camera.altitude()*.353f)*speed/Sea;
            camera.orbit(xMove*stride,z*stride);
            changed=true;
        }
        if(vertical) camera.zoom(vertical*speed*8);
        float before=camera.altitude();
        camera.update(dt);
        changed|=camera.moving() || before!=camera.altitude();
    }
};
LRESULT CALLBACK events(HWND hwnd,UINT message,WPARAM key,LPARAM data) {
    if(message==WM_NCCREATE) {
        auto cs=reinterpret_cast<CREATESTRUCT*>(data);
        SetWindowLongPtr(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto state=reinterpret_cast<Controls*>(GetWindowLongPtr(hwnd,GWLP_USERDATA));
    if(!state) return DefWindowProc(hwnd,message,key,data);
    Controls& ctl=*state;
    switch(message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd,&ps);
        EndPaint(hwnd,&ps);
        ctl.changed=true;
        return 0;
    }
    case WM_SIZE: ctl.changed=true; return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_KILLFOCUS:
        std::fill(std::begin(ctl.keys),std::end(ctl.keys),false);
        if(GetCapture()==hwnd) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED: ctl.dragging=false; return 0;
    case WM_KEYUP:
        if(key<256) ctl.keys[key]=false;
        return 0;
    case WM_KEYDOWN:
        if(key>=256) break;
        if(!ctl.keys[key]) {
            if(key==VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
            if(key=='1') ctl.camera.preset(View::Orbit);
            if(key=='2') ctl.camera.preset(View::Hills);
            if(key=='3') ctl.camera.preset(View::Meadow);
            if(key==VK_HOME) ctl.camera.preset(View::Orbit,true);
            if(key==VK_SPACE) ctl.camera.preset(View::Meadow,true);
            if(key=='B') ctl.camera.nextBiome();
            if(key=='P') ctl.paused=!ctl.paused;
            if(key=='V') ctl.wind=!ctl.wind;
            if(key=='N') ctl.cycle=!ctl.cycle;
            if(key=='G') ctl.sky=Sky((int(ctl.sky)+1)%int(Sky::Count));
            if(key=='X' && !ctl.paused) ctl.actions.push_back({Tool::Blast,ctl.mx,ctl.my});
            if(key=='C' && !ctl.paused) ctl.actions.push_back({Tool::Build,ctl.mx,ctl.my});
            if(key==VK_OEM_4) ctl.timeOfDay-=1.f/24;
            if(key==VK_OEM_6) ctl.timeOfDay+=1.f/24;
            ctl.keys[key]=true;
            ctl.changed=true;
        }
        return 0;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN:
        SetCapture(hwnd);
        ctl.dragging=true; ctl.look=message==WM_RBUTTONDOWN; ctl.moved=false;
        ctl.x=GET_X_LPARAM(data); ctl.y=GET_Y_LPARAM(data);
        return 0;
    case WM_LBUTTONUP: case WM_RBUTTONUP:
        if(ctl.dragging && !ctl.moved && !ctl.paused && ctl.look==(message==WM_RBUTTONUP)
                && std::abs(GET_X_LPARAM(data)-ctl.x)<=3 && std::abs(GET_Y_LPARAM(data)-ctl.y)<=3)
            ctl.actions.push_back({ctl.look?Tool::Pour:ctl.keys[VK_CONTROL]?Tool::Chip:Tool::Dig,ctl.x,ctl.y});
        ctl.dragging=false;
        if(GetCapture()==hwnd) ReleaseCapture();
        return 0;
    case WM_MBUTTONDOWN:
        if(!ctl.paused) ctl.actions.push_back({Tool::Gust,GET_X_LPARAM(data),GET_Y_LPARAM(data)});
        return 0;
    case WM_MOUSEMOVE:
        ctl.mx=GET_X_LPARAM(data); ctl.my=GET_Y_LPARAM(data);
        if(ctl.dragging) {
            int x=GET_X_LPARAM(data),y=GET_Y_LPARAM(data);
            float dx=float(x-ctl.x),dy=float(y-ctl.y);
            if(!ctl.moved && std::abs(dx)<=3 && std::abs(dy)<=3) return 0;
            ctl.moved=true;
            if(ctl.look) ctl.camera.turn(dx*.004f,dy*.004f);
            else {
                float s=std::clamp(ctl.camera.altitude()*.00184f/Sea,.033f/Sea,.004f);
                ctl.camera.orbit(-dx*s,dy*s);
            }
            ctl.x=x; ctl.y=y; ctl.changed=true;
        }
        return 0;
    case WM_MOUSEWHEEL:
        ctl.camera.zoom(float(GET_WHEEL_DELTA_WPARAM(key))/WHEEL_DELTA);
        ctl.changed=true; return 0;
    }
    return DefWindowProc(hwnd,message,key,data);
}

HWND createWindow(Controls& controls,uint32_t seed) {
    WNDCLASS wc{};
    wc.lpszClassName=L"VoxelPlanetView";
    wc.lpfnWndProc=events;
    wc.hInstance=GetModuleHandle(nullptr);
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    if(!RegisterClass(&wc)) throw std::runtime_error("RegisterClass failed");
    auto title=L"Воксельная планета  /  "+std::to_wstring(seed)+
        L"     Пробел  Поляна     ЛКМ  Копать     Ctrl+ЛКМ  1 воксель     ПКМ  Вода     СКМ  Порыв     V  Ветер     P  Пауза";
    RECT rect{};
    SystemParametersInfo(SPI_GETWORKAREA,0,&rect,0);
    int w=std::min(1616,int(rect.right-rect.left)*9/10);
    int h=std::min(w*9/16+39,int(rect.bottom-rect.top)*9/10);
    HWND window=CreateWindow(wc.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW,
        (rect.left+rect.right-w)/2,(rect.top+rect.bottom-h)/2,w,h,nullptr,nullptr,wc.hInstance,&controls);
    if(!window) throw std::runtime_error("CreateWindow failed");
    return window;
}
void run(HWND window,Renderer& renderer,Controls& input,World& world) {
    Physics physics(world);
    float elapsed=0;
    const int windTitle=1, pauseTitle=2;
    int previousTitle=-1;
    ShowWindow(window,SW_SHOW);
    auto previous=Clock::now();
    float weatherClock=0;
    unsigned samples=0;
    for(;;) {
        MSG msg{};
        while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) {
            if(msg.message==WM_QUIT) {
                physics.restoreGrass();
                renderer.sync(world,physics.dirty);
                return;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        RECT r{};
        GetClientRect(window,&r);
        if(IsIconic(window) || !r.right || !r.bottom) { WaitMessage(); previous=Clock::now(); continue; }
        auto now=Clock::now();
        const float real=std::chrono::duration<float>(now-previous).count();
        float dt=std::min(.1f,real);
        input.tick(dt);
        previous=now;
        if(input.cycle) input.timeOfDay+=real/DaySeconds;
        input.timeOfDay-=std::floor(input.timeOfDay);
        input.camera.setTime(input.timeOfDay);
        const Vec sun=sunAt(input.timeOfDay);
        if(dot(sun,input.lastSun)<.99999f) { input.lastSun=sun; input.changed=true; }
        weatherClock+=real;
        auto local=input.camera.currentBiome(world);
        Weather sky=weather(input.sky,weatherClock);
        if(input.sky==Sky::Auto && coldBiome(local)) { sky.snow=sky.rain; sky.rain=0; }
        if(std::abs(sky.cloud-input.lastSky.cloud)>.02f || std::abs(sky.rain-input.lastSky.rain)>.02f
                || std::abs(sky.haze-input.lastSky.haze)>.02f) {
            input.lastSky=sky;
            input.changed=true;
        }
        const int minutes=int(input.timeOfDay*1440);
        int title=(input.wind?windTitle:0)|(input.paused?pauseTitle:0)|(int(local)<<2)
                 |((minutes/15)<<8)|(int(input.sky)<<16);
        if(title!=previousTitle) {
            wchar_t clock[8]{};
            std::swprintf(clock,8,L"%02d:%02d",minutes/60,minutes%60);
            std::wstring name=L"Воксельная планета  /  "+std::to_wstring(world.seed)+
                L"  /  "+Biomes[size_t(local)].name+L"  /  "+clock+L"  /  "+SkyNames[int(input.sky)]+
                L"     B  Следующий биом     G  Погода";
            if(input.paused) name+=L"     Физика на паузе (P)";
            name+=input.wind ? L"     Ветер включён (V)" : L"     Штиль (V)";
            name+=L"     ЛКМ  Копать     Ctrl+ЛКМ  1 воксель     ПКМ  Вода     СКМ  Порыв     Пробел  Поляна";
            SetWindowText(window,name.c_str());
            previousTitle=title;
        }
        Frame frame=input.camera.frame(world);
        // Precipitation must not fall inside a cave: one CPU ray upward tells
        // whether the camera has a roof.
        if(physics.pick(frame.eye,upAt(frame.eye),true)) { sky.rain=0; sky.snow=0; }
        renderer.environment(sky,weatherClock);
        physics.wind(input.wind);
        if(!input.paused) {
            for(auto action:input.actions) {
                float u=(2*(action.x+.5f)-r.right)*HalfFovTangent/r.bottom;
                float v=(r.bottom-2*(action.y+.5f))*HalfFovTangent/r.bottom;
                input.changed|=physics.interact(action.tool,frame.eye,frame.front+frame.right*u+frame.up*v);
            }
            if(!physics.awake() && input.changed) elapsed=StepSeconds;
            else elapsed+=dt;
            while(elapsed>=StepSeconds) {
                physics.step(frame.eye);
                // Rain leaves water on the ground around the camera.
                if(sky.rain>.05f) physics.rain(frame.eye,40.f,2);
                elapsed-=StepSeconds;
            }
            if(!physics.dirty.words.empty()) {
                renderer.sync(world,physics.dirty);
                input.changed=true;
            }
        } else elapsed=0;
        input.actions.clear();
        // Falling precipitation animates every frame, so it keeps the loop awake.
        bool running=!input.paused && (physics.awake() || sky.rain>.01f || sky.snow>.01f);
        if(input.changed) { samples=0; input.changed=false; }
        if(samples>=(running ? 2u : Samples)) {
            // A moving sun wakes the loop often enough to keep the sky current.
            const DWORD sunWait=DWORD(SunStepDegrees*DaySeconds/360.f*1000.f);
            DWORD wait=running ? DWORD(std::ceil((StepSeconds-elapsed)*1000))
                               : input.cycle ? sunWait : INFINITE;
            MsgWaitForMultipleObjectsEx(0,nullptr,wait,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(!running && !input.cycle) previous=Clock::now();
            continue;
        }
        renderer.resize(r.right,r.bottom);
        renderer.draw(input.camera.frame(world),samples++);
        renderer.present();
    }
}
void inspect(const Options& opts,Renderer& renderer,Camera& camera,World& w,double elapsed,const GenerationStats& timing) {
    std::ofstream log(opts.directory/"run.txt");
    log.exceptions(std::ios::badbit|std::ios::failbit);
    log<<std::fixed<<std::setprecision(3);
    char nameUtf8[512]{};
    WideCharToMultiByte(CP_UTF8,0,renderer.adapter().c_str(),-1,nameUtf8,sizeof(nameUtf8),nullptr,nullptr);
    renderer.environment(weather(opts.sky,0.f),0.f);
    log<<"GPU: "<<nameUtf8<<" "<<opts.width<<"x"<<opts.height<<"\n";
    // The reported grid size is the packed result. Generation holds every
    // brick unpacked, so the peak is several times larger and worth reporting.
    PROCESS_MEMORY_COUNTERS memory{sizeof(memory)};
    if(K32GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory)))
        log<<"peak_MiB="<<double(memory.PeakWorkingSetSize)/1048576.<<"\n";
    log<<"seed="<<w.seed<<" version="<<GeneratorVersion<<" generator_ms="<<elapsed
       <<" data_MiB="<<w.bytes()/1048576.<<" pages="<<w.pages.size()<<" bricks="<<w.staticCount
       <<" voxel_size="<<VoxelSize<<" radius_cells="<<int(Sea*Density)
       <<" group_size="<<GroupSize<<" fine_side="<<2*FineHalf<<" detail_distance="<<DetailDistance
       <<" packed_MiB="<<w.atlas.size()*sizeof(uint32_t)/1048576.
       <<" trees="<<w.treeCount<<" flowers="<<w.flowerCount<<" radius="<<Sea<<"\n";
    log<<"terrain_ms="<<timing.terrainMs<<" merge_ms="<<timing.mergeMs<<" trees_ms="<<timing.treesMs
       <<" grass_ms="<<timing.grassMs<<" packing_ms="<<timing.packingMs
       <<" writable_blocks="<<timing.bricks<<"\n";
    log<<"start="<<(opts.start==View::Meadow ? "surface" : "orbit")
       <<" altitude="<<camera.altitude()<<" biome="<<Biomes[size_t(camera.currentBiome(w))].id<<"\n";
    if(opts.benchmark) {
        // Also exercise the actual flip chain and the resize path on a hidden window.
        renderer.resize(640,360);
        renderer.draw(camera.frame(w),0);
        renderer.present();
        log<<"swap chain: OK\n";
    }
    renderer.resize(opts.width,opts.height);
    if(opts.biomes) {
        for(size_t i=0;i<BiomeCount;++i) {
            if(!camera.visit(Biome(i))) continue;
            auto f=camera.frame(w);
            if(camera.currentBiome(w)!=Biome(i) || w.at(f.eye)!=Air)
                throw std::runtime_error("Invalid biome overlook");
            for(unsigned s=0;s<Samples;++s) renderer.draw(f,s);
            renderer.capture(opts.directory/(std::string(Biomes[i].id)+".png"));
            log<<Biomes[i].id<<" eye="<<f.eye.x<<","<<f.eye.y<<","<<f.eye.z<<std::endl;
        }
        return;
    }
    if(opts.flight) {
        camera.preset(View::Orbit,true);
        Physics wind(w);
        for(int i=0;i<225;++i) {
            if(i==32) camera.preset(View::Meadow);
            if(i>=139) camera.turn(.0045f,0);
            camera.update(1.f/30);
            auto f=camera.frame(w);
            if(solid(w.at(f.eye))) throw std::runtime_error("Obstructed approach");
            wind.step(f.eye);
            renderer.sync(w,wind.dirty);
            for(unsigned s=0;s<4;++s) renderer.draw(f,s);
            char file[16]{};
            std::snprintf(file,sizeof(file),"%04d.png",i);
            renderer.capture(opts.directory/file);
        }
        wind.restoreGrass();
        renderer.sync(w,wind.dirty);
        return;
    }
    for(auto view:{View::Orbit,View::Hills,View::Meadow}) {
        const char* name=view==View::Orbit ? "orbit" : view==View::Hills ? "hills" : "meadow";
        camera.preset(view,true);
        Frame f=camera.frame(w);
        if(opts.benchmark) renderer.verifyRays(f);
        for(unsigned i=0;i<Samples;++i) renderer.draw(f,i);
        renderer.capture(opts.directory/(std::string(name)+".png"));
        log<<name<<std::setprecision(8)<<" eye="<<f.eye.x<<","<<f.eye.y<<","<<f.eye.z
           <<" front="<<f.front.x<<","<<f.front.y<<","<<f.front.z
           <<" right="<<f.right.x<<","<<f.right.y<<","<<f.right.z
           <<" up="<<f.up.x<<","<<f.up.y<<","<<f.up.z<<std::setprecision(3);
        if(opts.benchmark) {
            auto stats=renderer.benchmark(w,camera);
            log<<" coverage=OK gpu_ms_median="<<stats.median<<" p95="<<stats.p95<<" frames=120";
        }
        log<<std::endl;
    }
    if(opts.benchmark) {
        Physics physics(w);
        camera.preset(View::Meadow,true);
        camera.turn(0,.44f);
        auto stats=renderer.benchmark(w,camera,&physics);
        physics.restoreGrass();
        renderer.sync(w,physics.dirty);
        log<<"dynamic gpu_interval_ms_median="<<stats.median<<" p95="<<stats.p95
           <<" max="<<stats.maximum<<" frames=120 landed="<<physics.motion.landed
           <<" peak_frame="<<stats.peakFrame<<" peak_frame_sim_ms="<<stats.peakCpuMs
           <<" peak_frame_submit_ms="<<stats.peakSyncMs<<" map_ms="<<stats.peakMapMs<<std::endl;
    }
}
int app(const Options& options) {
    wchar_t file[32768];
    if(!GetModuleFileName(nullptr,file,DWORD(std::size(file)))) throw std::runtime_error("Executable path");
    auto start=Clock::now();
    GenerationStats timing;
    // A planet that fits the cube keeps its centre at the origin; a larger one
    // puts the window on its surface, under the reference sun.
    const bool fits=options.radius+MaxLand<Half*GroupSize;
    auto world=generate(options.seed,0,&timing,options.radius,fits ? Vec{} : -sunlight()*options.radius);
    double elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    Camera camera(world);
    camera.preset(options.start,true);
    camera.setTime(options.timeOfDay);
    Controls input{camera};
    const bool interactive=options.directory.empty();
    HWND window=interactive || options.benchmark ? createWindow(input,options.seed) : nullptr;
    {
        Renderer renderer(window,world,fs::path(file).parent_path()/"Planet.hlsl");
        if(interactive) run(window,renderer,input,world);
        else if(options.physics) {
            renderer.resize(options.width,options.height);
            checkPhysics(options.directory,renderer,world,camera,options.sequence);
        } else inspect(options,renderer,camera,world,elapsed,timing);
    }
    if(window && IsWindow(window)) DestroyWindow(window);
    return 0;
}
} // namespace
} // namespace planet

int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count=0;
    auto args=CommandLineToArgvW(GetCommandLine(),&count);
    if(!args) return 1;
    int result=1;
    planet::Options options;
    auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    try {
        options=planet::parse(count,args);
        if(!options.directory.empty()) std::filesystem::create_directories(options.directory);
        planet::check(init,"COM");
        result=planet::app(options);
    } catch(const std::exception& e) {
        if(!options.directory.empty()) std::ofstream(options.directory/"error.txt")<<e.what()<<'\n';
        else MessageBoxA(nullptr,e.what(),"VoxelPlanet",MB_ICONERROR);
    }
    if(SUCCEEDED(init)) CoUninitialize();
    LocalFree(args);
    return result;
}
