#include "Renderer.h"
#include <wincodec.h>

namespace planet {
void savePng(const fs::path& path,UINT width,UINT height,D3D11_MAPPED_SUBRESOURCE pixels) {
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory)),"WIC");
    ComPtr<IWICStream> stream;
    check(factory->CreateStream(&stream),"CreateStream");
    check(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE),"Output path");
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder),"PNG encoder");
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Initialize PNG");
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame,nullptr),"Create frame");
    check(frame->Initialize(nullptr),"Initialize frame");
    check(frame->SetSize(width,height),"Frame size");
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format),"BGRA format");
    if(format!=GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("BGRA unavailable");
    check(frame->WritePixels(height,pixels.RowPitch,height*pixels.RowPitch,
            static_cast<BYTE*>(pixels.pData)),"Write pixels");
    check(frame->Commit(),"Write frame");
    check(encoder->Commit(),"Write file");
}
} // namespace planet
