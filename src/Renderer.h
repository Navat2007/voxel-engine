#pragma once
#include "Camera.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace planet {
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
inline void check(HRESULT result,const char* operation) {
    if(FAILED(result)) {
        char code[20]{};
        std::snprintf(code,sizeof(code)," (0x%08X)",unsigned(result));
        throw std::runtime_error(std::string(operation)+code);
    }
}
void savePng(const fs::path& path,UINT width,UINT height,D3D11_MAPPED_SUBRESOURCE pixels);

class Physics;
struct Timing { double median,p95,maximum; int peakFrame; double peakCpuMs,peakSyncMs,peakMapMs; };
class Renderer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11Texture2D> scene, backBuffer;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps,coverage,fineCheck;
    fs::path shaderPath;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11Buffer> constants;
    struct Array {
        ComPtr<ID3D11Buffer> buffer;
        ComPtr<ID3D11ShaderResourceView> view;
        ComPtr<ID3D11UnorderedAccessView> writer;
        UINT size{},capacity{};
    };
    static constexpr UINT BrickBankCount=4, WorldViews=2+BrickBankCount;
    Array grid,pages,links,tiles,patterns;
    std::array<Array,BrickBankCount> bricks,atlas;
    ComPtr<ID3D11ComputeShader> scatter;
    ComPtr<ID3D11Buffer> patches;
    ComPtr<ID3D11ShaderResourceView> patchView;
    UINT width{}, height{};
    std::wstring gpu;
    Weather env{};
    float clock{};
    double mapMs{};
    bool firstFrame=true;
    void extend(Array& dst,const void* src,size_t bytes,UINT reserve,
                Changes* changes=nullptr,uint32_t base=0);
    void bindWorld();
    void uploadBricks(const World& world,Changes* changes=nullptr);
    ComPtr<ID3D11Texture2D> readScene(D3D11_MAPPED_SUBRESOURCE& pixels);
public:
    Renderer(HWND hwnd,const World& world,const fs::path& shader);
    const std::wstring& adapter() const { return gpu; }
    void environment(Weather w,float seconds) { env=w; clock=seconds; }
    void resize(UINT w,UINT h);
    void draw(Frame camera,unsigned sample);
    size_t sync(const World& world,Changes& changes);
    void verify(const World& world);
    void verifyRays(Frame camera);
    void verifyFine(const World& world,Vec centre);
    void present();
    void capture(const fs::path& path);
    Timing benchmark(const World& world,Camera camera,Physics* physics=nullptr);
};
} // namespace planet
