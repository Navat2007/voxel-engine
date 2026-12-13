#include "Renderer.h"
#include "Physics.h"

#include <d3dcompiler.h>
#include <chrono>

namespace planet {
namespace {
// 32 KiB per discard. Keeping the common patch small avoids exhausting the
// driver's rename pool when frames are submitted faster than they render.
constexpr UINT BatchWords=4096;
// R32_UINT views can address 2^27 words. Keep CPU links global and split
// the backing store at exact brick boundaries, including for sparse edits.
constexpr UINT BankWordBits=27;
constexpr size_t BankBytes=size_t(4)<<BankWordBits;
constexpr size_t BankBricks=BankBytes/sizeof(Brick);
struct PatchWord { uint32_t key,value; };
struct alignas(16) Constants {
    Vec eye; float invWidth;
    Vec front; float invHeight;
    Vec right; float tanHalfFov;
    Vec up; float weight;
    Vec sun; float radius;
    float offset[2]; float time, cloud;
    float rain, snow, haze, reserved;
    Vec centre; float centrePad;
};
static_assert(sizeof(Constants)==128);
ComPtr<ID3DBlob> compile(const fs::path& file,const char* entry,const char* target) {
    ComPtr<ID3DBlob> blob,errors;
    const auto side=std::to_string(Side),grid=std::to_string(Grid);
    const auto outer=std::to_string(Limit),bits=std::to_string(BankWordBits);
    const auto density=std::to_string(GroupDensity),sub=std::to_string(Sub);
    const auto detail=std::to_string(DetailDistance),sea=std::to_string(SeaCells);
    const auto maxLand=std::to_string(MaxLand),minLand=std::to_string(MinLand);
    // The surface encoding is shared with World.h instead of being repeated
    // as literals in the shader.
    std::string surface;
    for(auto m:SurfaceList) { if(!surface.empty()) surface+=','; surface+=std::to_string(unsigned(m))+'u'; }
    const auto surfaceBase=std::to_string(SurfaceBase),surfaceTrim=std::to_string(SurfaceTrim),
               surfaceSlots=std::to_string(SurfaceSlots);
    D3D_SHADER_MACRO defines[]={{"SIDE",side.c_str()},{"GRID",grid.c_str()},
        {"DENSITY",density.c_str()},{"SUB",sub.c_str()},{"SEA_CELLS",sea.c_str()},
        {"DETAIL",detail.c_str()},
        {"OUTER_RADIUS",outer.c_str()},{"BANK_BITS",bits.c_str()},
        {"MAX_LAND",maxLand.c_str()},{"MIN_LAND",minLand.c_str()},
        {"SURFACE_LIST",surface.c_str()},{"SURFACE_BASE",surfaceBase.c_str()},
        {"SURFACE_TRIM",surfaceTrim.c_str()},{"SURFACE_SLOTS",surfaceSlots.c_str()},
        {nullptr,nullptr}};
    HRESULT hr=D3DCompileFromFile(file.c_str(),defines,nullptr,entry,target,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&errors);
    if(FAILED(hr) && errors)
        throw std::runtime_error(static_cast<const char*>(errors->GetBufferPointer()));
    check(hr,"Compile Planet.hlsl");
    return blob;
}
} // namespace

Renderer::Renderer(HWND window,const World& world,const fs::path& shader):shaderPath(shader) {
    ComPtr<IDXGIFactory2> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DXGI");
    ComPtr<IDXGIFactory6> modern;
    factory.As(&modern);
    constexpr D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
    for(UINT i=0;;i++) {
        ComPtr<IDXGIAdapter1> adapter;
        HRESULT hr=modern ? modern->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS(&adapter)) : factory->EnumAdapters1(i,&adapter);
        if(hr==DXGI_ERROR_NOT_FOUND) break;
        check(hr,"EnumAdapters");
        DXGI_ADAPTER_DESC1 desc{};
        check(adapter->GetDesc1(&desc),"Get adapter");
        if(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if(SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,&level,
                1,D3D11_SDK_VERSION,&device,nullptr,&ctx))) {
            gpu=desc.Description;
            break;
        }
    }
    if(!device) throw std::runtime_error("Direct3D 11 hardware adapter required");
    if(window) {
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count=1;
        d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount=2;
        d.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        check(factory->CreateSwapChainForHwnd(device.Get(),window,&d,nullptr,nullptr,&swap),"Swap chain");
        check(factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER),"Window association");
    }
    auto vertex=compile(shader,"vsMain","vs_5_0");
    auto pixel=compile(shader,"psMain","ps_5_0");
    check(device->CreateVertexShader(vertex->GetBufferPointer(),vertex->GetBufferSize(),nullptr,&vs),"VS");
    check(device->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps),"PS");
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth=sizeof(Constants);
    cb.Usage=D3D11_USAGE_DYNAMIC;
    cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    check(device->CreateBuffer(&cb,nullptr,&constants),"Frame constants");

    D3D11_BLEND_DESC blendDesc{};
    auto& rt=blendDesc.RenderTarget[0];
    rt.BlendEnable=TRUE;
    rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;
    rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp=D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha=D3D11_BLEND_ONE;
    rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    check(device->CreateBlendState(&blendDesc,&blend),"Accumulation");

    auto compute=compile(shader,"csPatch","cs_5_0");
    check(device->CreateComputeShader(compute->GetBufferPointer(),compute->GetBufferSize(),nullptr,&scatter),"Patch CS");
    D3D11_BUFFER_DESC stream{};
    stream.ByteWidth=BatchWords*sizeof(PatchWord);
    stream.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    stream.Usage=D3D11_USAGE_DYNAMIC;
    stream.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    check(device->CreateBuffer(&stream,nullptr,&patches),"Patch buffer");
    D3D11_SHADER_RESOURCE_VIEW_DESC pv{};
    pv.Format=DXGI_FORMAT_R32G32_UINT;
    pv.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
    pv.Buffer.NumElements=BatchWords;
    check(device->CreateShaderResourceView(patches.Get(),&pv,&patchView),"Patch view");
    ctx->CSSetShader(scatter.Get(),nullptr,0);
    extend(grid,world.chunks.data(),world.chunks.size()*sizeof(uint32_t),0);
    extend(pages,world.pages.data(),world.pages.size()*sizeof(Page),1024*1024);
    uploadBricks(world);
    for(UINT i=0;i<BrickBankCount;++i) {
        size_t first=size_t(i)<<BankWordBits;
        if(first>=world.atlas.size()) break;
        const auto words=std::min(BankBytes/4,world.atlas.size()-first);
        auto& dst=atlas[i];
        D3D11_BUFFER_DESC desc{};
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        desc.ByteWidth=UINT(words*4);
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA data{world.atlas.data()+first,0,0};
        check(device->CreateBuffer(&desc,&data,&dst.buffer),"Packed terrain");
        dst.size=dst.capacity=desc.ByteWidth;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R32_UINT;
        view.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
        view.Buffer.NumElements=UINT(words);
        check(device->CreateShaderResourceView(dst.buffer.Get(),&view,&dst.view),"Terrain view");
        ctx->PSSetShaderResources(7+i,1,dst.view.GetAddressOf());
    }
    extend(patterns,shapes().data(),sizeof(ShapeTable),0);
    ctx->PSSetShaderResources(13,1,patterns.view.GetAddressOf());
    bindWorld();
    ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
    ctx->VSSetShader(vs.Get(),nullptr,0);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void Renderer::bindWorld() {
    ID3D11ShaderResourceView* views[WorldViews]={grid.view.Get(),pages.view.Get()};
    for(UINT i=0;i<BrickBankCount;++i) views[2+i]=bricks[i].view.Get();
    ctx->PSSetShaderResources(0,WorldViews,views);
    ID3D11ShaderResourceView* fine[]={links.view.Get(),tiles.view.Get()};
    ctx->PSSetShaderResources(11,2,fine);
}
void Renderer::uploadBricks(const World& w,Changes* changes) {
    if(!w.tiles.empty()) {
        extend(links,w.fineLinks.data(),w.fineLinks.size()*4,4*1024*1024,changes,Changes::FineBit);
        extend(tiles,w.tiles.data(),w.tiles.size()*sizeof(FineTile),4*1024*1024,changes,Changes::TileBit);
    }
    if(w.bricks.size()>BankBricks*BrickBankCount)
        throw std::runtime_error("Planet exceeds the 2 GiB brick store");
    for(UINT i=0;i<BrickBankCount;++i) {
        const size_t first=i*BankBricks;
        if(first>=w.bricks.size()) break;
        const size_t count=std::min(BankBricks,w.bricks.size()-first);
        extend(bricks[i],w.bricks.data()+first,count*sizeof(Brick),8*1024*1024,
               changes,Changes::BrickBit+(i<<BankWordBits));
    }
}
void Renderer::extend(Array& dst,const void* src,size_t bytes,UINT reserve,Changes* changes,uint32_t base) {
    constexpr size_t limit=BankBytes;
    if(bytes>limit || bytes%4!=0)
        throw std::runtime_error("Voxel buffer exceeds D3D11 SRV limits");
    if(!dst.buffer || bytes>dst.capacity) {
        dst={};
        dst.capacity=UINT(std::min(limit,bytes+reserve));
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=dst.capacity;
        bd.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        bd.Usage=D3D11_USAGE_DEFAULT;
        check(device->CreateBuffer(&bd,nullptr,&dst.buffer),"Voxel buffer");
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        d.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
        d.Format=DXGI_FORMAT_R32_UINT;
        d.Buffer.NumElements=bd.ByteWidth/4;
        check(device->CreateShaderResourceView(dst.buffer.Get(),&d,&dst.view),"Voxel SRV");
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        u.Format=DXGI_FORMAT_R32_UINT;
        u.Buffer.NumElements=bd.ByteWidth/4;
        check(device->CreateUnorderedAccessView(dst.buffer.Get(),&u,&dst.writer),"Voxel UAV");
        changes=nullptr; // First upload to a fresh resource has no pending readers.
    }
    if(dst.size<bytes) {
        if(changes) {
            // Patching even a short tail via UpdateSubresource can serialize
            // the entire in-flight voxel buffer. Use the same scatter pass.
            for(UINT i=dst.size/4;i<bytes/4;++i) changes->words.push_back(base+i);
        } else {
            D3D11_BOX range{0,0,0,UINT(bytes),1,1};
            ctx->UpdateSubresource(dst.buffer.Get(),0,&range,src,0,0);
        }
        dst.size=UINT(bytes);
    }
}

size_t Renderer::sync(const World& w,Changes& changes) {
    mapMs=0;
    if(changes.words.empty()) return 0;
    ID3D11ShaderResourceView* off[WorldViews]{};
    ctx->PSSetShaderResources(0,WorldViews,off);
    ctx->PSSetShaderResources(11,2,off);
    extend(pages,w.pages.data(),w.pages.size()*sizeof(Page),1024*1024,&changes,Changes::PageBit);
    uploadBricks(w,&changes);
    changes.compact();
    ID3D11UnorderedAccessView* outputs[8]={grid.writer.Get(),pages.writer.Get()};
    for(UINT i=0;i<BrickBankCount;++i) outputs[2+i]=bricks[i].writer.Get();
    outputs[6]=links.writer.Get();
    outputs[7]=tiles.writer.Get();
    ctx->CSSetUnorderedAccessViews(0,8,outputs,nullptr);
    size_t count=changes.words.size();
    for(size_t begin=0;begin<count;begin+=BatchWords) {
        UINT n=UINT(std::min<size_t>(count-begin,BatchWords));
        D3D11_MAPPED_SUBRESOURCE mapped{};
        auto t=std::chrono::steady_clock::now();
        check(ctx->Map(patches.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"Map patches");
        mapMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
        auto* out=static_cast<PatchWord*>(mapped.pData);
        for(UINT i=0;i<n;++i) {
            uint32_t k=changes.words[begin+i];
            out[i]={k,w.word(k)};
        }
        UINT groups=(n+63)/64;
        for(UINT i=n;i<groups*64;i++) out[i]={UINT32_MAX,0};
        ctx->Unmap(patches.Get(),0);
        ctx->CSSetShaderResources(WorldViews,1,patchView.GetAddressOf());
        ctx->Dispatch(groups,1,1);
        ctx->CSSetShaderResources(WorldViews,1,off);
    }
    ID3D11UnorderedAccessView* none[8]{};
    ctx->CSSetUnorderedAccessViews(0,8,none,nullptr);
    bindWorld();
    changes.words.clear();
    return count;
}

// Diagnostic readback only. Never maps live resources in the interactive loop.
void Renderer::verify(const World& w) {
    auto compare=[&](Array& src,const void* expected,size_t size) {
        if(src.size!=size) throw std::runtime_error("Voxel buffer size mismatch");
        if(!size) return;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=src.size;
        bd.Usage=D3D11_USAGE_STAGING;
        bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> copy;
        check(device->CreateBuffer(&bd,nullptr,&copy),"Verify buffer");
        D3D11_BOX box{0,0,0,src.size,1,1};
        ctx->CopySubresourceRegion(copy.Get(),0,0,0,0,src.buffer.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&mapped),"Read voxel data");
        bool same=std::memcmp(expected,mapped.pData,size)==0;
        ctx->Unmap(copy.Get(),0);
        if(!same) throw std::runtime_error("CPU and GPU voxel data differ");
    };
    compare(patterns,shapes().data(),sizeof(ShapeTable));
    compare(links,w.fineLinks.data(),w.fineLinks.size()*4);
    compare(tiles,w.tiles.data(),w.tiles.size()*sizeof(FineTile));
    compare(grid,w.chunks.data(),w.chunks.size()*sizeof(uint32_t));
    compare(pages,w.pages.data(),w.pages.size()*sizeof(Page));
    for(UINT i=0;i<BrickBankCount;++i) {
        const size_t first=size_t(i)<<BankWordBits;
        if(first>=w.atlas.size()) break;
        compare(atlas[i],w.atlas.data()+first,std::min(BankBytes/4,w.atlas.size()-first)*4);
    }
    for(UINT i=0;i<BrickBankCount;++i) {
        size_t first=i*BankBricks;
        if(first>=w.bricks.size()) break;
        compare(bricks[i],w.bricks.data()+first,std::min(BankBricks,w.bricks.size()-first)*sizeof(Brick));
    }
}

void Renderer::resize(UINT w,UINT h) {
    if(w==width && h==height) return;
    if(!w || !h) return;
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    target.Reset(); scene.Reset(); backBuffer.Reset();
    width=w; height=h;
    if(swap) {
        check(swap->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0),"Resize swap chain");
        check(swap->GetBuffer(0,IID_PPV_ARGS(&backBuffer)),"Back buffer");
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width=w; d.Height=h; d.ArraySize=1; d.MipLevels=1; d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    check(device->CreateTexture2D(&d,nullptr,&scene),"Color buffer");
    check(device->CreateRenderTargetView(scene.Get(),nullptr,&target),"Color target");
    const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
}

void Renderer::draw(Frame f,unsigned sample) {
    // Progressive edge smoothing only when motion has stopped. Sample zero replaces the frame.
    static constexpr float pattern[][2]={{0,0},{-.375f,.125f},{.125f,.375f},{.375f,-.125f},
        {-.125f,-.375f},{.375f,.375f},{-.375f,-.375f},{.125f,-.125f},{-.125f,.125f}};
    sample%=std::size(pattern);
    Constants data{f.eye,1.f/width,f.front,1.f/height,f.right,HalfFovTangent,f.up,1.f/(1+sample),
                   f.sun,Sea,{pattern[sample][0],pattern[sample][1]},clock,env.cloud,
                   env.rain,env.snow,env.haze,0,PlanetCentre,0};
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(ctx->Map(constants.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"Map camera");
    std::memcpy(mapped.pData,&data,sizeof(data));
    ctx->Unmap(constants.Get(),0);
    ctx->OMSetBlendState(sample ? blend.Get() : nullptr,nullptr,0xffffffff);
    if(firstFrame) {
        // Prime both pipeline variants before accumulating the first image.
        ctx->Draw(3,0);
        ctx->OMSetBlendState(blend.Get(),nullptr,0xffffffff);
        ctx->Draw(3,0);
        ctx->OMSetBlendState(nullptr,nullptr,0xffffffff);
        ctx->Flush();
        firstFrame=false;
    }
    ctx->Draw(3,0);
}
void Renderer::present() {
    ctx->CopyResource(backBuffer.Get(),scene.Get());
    check(swap->Present(1,0),"Present");
}
ComPtr<ID3D11Texture2D> Renderer::readScene(D3D11_MAPPED_SUBRESOURCE& pixels) {
    D3D11_TEXTURE2D_DESC d{};
    scene->GetDesc(&d);
    d.Usage=D3D11_USAGE_STAGING;
    d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(device->CreateTexture2D(&d,nullptr,&staging),"Readback");
    ctx->CopyResource(staging.Get(),scene.Get());
    check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&pixels),"Read pixels");
    return staging;
}
void Renderer::capture(const fs::path& path) {
    D3D11_MAPPED_SUBRESOURCE pixels{};
    auto staging=readScene(pixels);
    try {
        savePng(path,width,height,pixels);
    } catch(...) {
        ctx->Unmap(staging.Get(),0);
        throw;
    }
    ctx->Unmap(staging.Get(),0);
}

// On an unedited world, every ray through the sea sphere must hit terrain
// or water. Leave a small margin for the stair-stepped shoreline.
void Renderer::verifyRays(Frame camera) {
    if(!coverage) {
        auto code=compile(shaderPath,"psCoverage","ps_5_0");
        check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&coverage),"Coverage PS");
    }
    ctx->PSSetShader(coverage.Get(),nullptr,0);
    draw(camera,0);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    D3D11_MAPPED_SUBRESOURCE pixels{};
    auto staging=readScene(pixels);
    size_t missed=0,checked=0;
    for(UINT y=0;y<height;++y) {
        auto row=static_cast<const uint8_t*>(pixels.pData)+size_t(y)*pixels.RowPitch;
        for(UINT x=0;x<width;++x) {
            checked+=row[4*x+1]!=0;
            missed+=row[4*x+2]!=0;
        }
    }
    ctx->Unmap(staging.Get(),0);
    if(missed || !checked) throw std::runtime_error("Coverage failure: "+std::to_string(missed)+
        " missed of "+std::to_string(checked)+" rays");
}

void Renderer::verifyFine(const World& w,Vec centre) {
    if(!fineCheck) {
        auto code=compile(shaderPath,"psFineCheck","ps_5_0");
        check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&fineCheck),
              "Fine voxel probe");
    }
    const Cell pivot=Cell::from(centre);
    ctx->PSSetShader(fineCheck.Get(),nullptr,0);
    draw({{float(pivot.x),float(pivot.y),float(pivot.z)},{float(width),0,0},{},{},{}},0);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    D3D11_MAPPED_SUBRESOURCE pixels{};
    auto staging=readScene(pixels);
    size_t errors=0;
    for(int i=0;i<32768;++i) {
        auto row=static_cast<const uint8_t*>(pixels.pData)+(i/width)*size_t(pixels.RowPitch);
        Cell q=pivot+Cell{(i&31)*2-32,((i>>5)&31)*2-32,(i>>10)*2-32};
        errors+=row[4*(i%width)+2]!=w.fineAt(q.x,q.y,q.z);
    }
    ctx->Unmap(staging.Get(),0);
    if(errors) throw std::runtime_error("Fine voxel mismatch: "+std::to_string(errors));
}

Timing Renderer::benchmark(const World& w,Camera camera,Physics* physics) {
    constexpr int frames=120;
    ComPtr<ID3D11Query> disjoint;
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    check(device->CreateQuery(&query,&disjoint),"Frequency");
    std::array<ComPtr<ID3D11Query>,frames+1> stamp;
    std::array<double,frames> cpu{},send{},mapTime{};
    query.Query=D3D11_QUERY_TIMESTAMP;
    for(auto& q:stamp) check(device->CreateQuery(&query,&q),"Timestamp");
    for(int i=0;i<16;++i) draw(camera.frame(w),0);
    ctx->Begin(disjoint.Get());
    ctx->End(stamp.front().Get());
    for(int i=1;i<=frames;i++) {
        camera.orbit(physics ? .000028f : .00025f,0);
        Frame frame=camera.frame(w);
        if(physics) {
            const auto start=std::chrono::steady_clock::now();
            if(i==7) physics->interact(Tool::Gust,frame.eye,frame.front);
            if(i==23) physics->interact(Tool::Dig,frame.eye,frame.front);
            if(i==55) physics->interact(Tool::Pour,frame.eye,frame.front);
            physics->step(frame.eye);
            const auto middle=std::chrono::steady_clock::now();
            sync(w,physics->dirty);
            mapTime[i-1]=mapMs;
            const auto end=std::chrono::steady_clock::now();
            using Ms=std::chrono::duration<double,std::milli>;
            cpu[i-1]=Ms(middle-start).count();
            send[i-1]=Ms(end-middle).count();
        }
        draw(frame,0);
        ctx->End(stamp[i].Get());
        // Offscreen frames have no Present. Submit each simulated frame so
        // the driver cannot hold a batch of CPU ticks before the GPU sees it.
        if(physics) ctx->Flush();
    }
    ctx->End(disjoint.Get());
    ctx->Flush();
    auto wait=[&](ID3D11Query* q,auto& out) {
        auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        HRESULT hr;
        while((hr=ctx->GetData(q,&out,sizeof(out),0))==S_FALSE) {
            if(std::chrono::steady_clock::now()>until) throw std::runtime_error("GPU timeout");
            Sleep(1);
        }
        check(hr,"GPU timing");
    };
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
    wait(disjoint.Get(),freq);
    if(freq.Disjoint || !freq.Frequency) throw std::runtime_error("Unstable GPU clock, retry benchmark");
    std::array<double,frames> ms;
    UINT64 last=0;
    for(int i=0;i<=frames;++i) {
        UINT64 t{};
        wait(stamp[i].Get(),t);
        if(i) ms[i-1]=double(t-last)*1000/double(freq.Frequency);
        last=t;
    }
    int peak=int(std::max_element(ms.begin(),ms.end())-ms.begin());
    std::sort(ms.begin(),ms.end());
    return {(ms[59]+ms[60])*.5,ms[113],ms.back(),peak+1,cpu[peak],send[peak],mapTime[peak]};
}
} // namespace planet
