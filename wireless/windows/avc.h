#pragma once
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <d3d11.h>
#include <d3d10.h>
#include <wrl/client.h>
#include <algorithm>
#include "../../frame.h"
#pragma comment(lib,"mfplat.lib")
#pragma comment(lib,"mfuuid.lib")
#pragma comment(lib,"wmcodecdspuuid.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"d3d11.lib")
namespace linkwifi {
using Microsoft::WRL::ComPtr;
struct AvcDecoder {
    ComPtr<IMFTransform> decoder;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<ID3D11Device> device;
    UINT width=0,height=0,rows=0,stride=0;
    LONGLONG time=0;
    bool started=false,gpu=false;
    std::vector<BYTE> pixels;
    ~AvcDecoder(){
        decoder.Reset();manager.Reset();device.Reset();
        if(started)MFShutdown();
    }
    static void check(HRESULT hr){if(FAILED(hr))throw hr;}
    void outputType(){
        for(DWORD i=0;;i++){
            ComPtr<IMFMediaType> type;
            check(decoder->GetOutputAvailableType(0,i,&type));
            GUID id{};check(type->GetGUID(MF_MT_SUBTYPE,&id));
            if(id!=MFVideoFormat_NV12)continue;
            check(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&stride,&rows));
            if(stride<width || rows<height || stride>2048 || rows>1152)throw E_INVALIDARG;
            check(decoder->SetOutputType(0,type.Get(),0));
            return;
        }
    }
    void open(UINT w,UINT h){
        if(!w || !h || (w|h)&1 || w>1920 || h>1080)throw E_INVALIDARG;
        width=w;height=h;
        check(MFStartup(MF_VERSION,MFSTARTUP_LITE));started=true;
        check(CoCreateInstance(CLSID_CMSH264DecoderMFT,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&decoder)));
        ComPtr<IMFAttributes> attrs;
        check(decoder->GetAttributes(&attrs));
        attrs->SetUINT32(MF_LOW_LATENCY,TRUE);
        ComPtr<ID3D11DeviceContext> ctx;
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx));
        ComPtr<ID3D10Multithread> mt;
        check(ctx.As(&mt));mt->SetMultithreadProtected(TRUE);
        UINT token=0;
        check(MFCreateDXGIDeviceManager(&token,&manager));
        check(manager->ResetDevice(device.Get(),token));
        check(decoder->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,(ULONG_PTR)manager.Get()));
        ComPtr<IMFMediaType> type;check(MFCreateMediaType(&type));
        check(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
        check(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264));
        check(MFSetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,w,h));
        check(MFSetAttributeRatio(type.Get(),MF_MT_FRAME_RATE,30,1));
        check(type->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive));
        check(decoder->SetInputType(0,type.Get(),0));outputType();
        check(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0));
        check(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0));
    }
    void convert(IMFSample* sample,int rotation,Frame& frame){
        ComPtr<IMFMediaBuffer> buffer;check(sample->GetBufferByIndex(0,&buffer));
        ComPtr<IMFDXGIBuffer> surface;gpu=SUCCEEDED(buffer.As(&surface));
        ComPtr<IMF2DBuffer> plane;check(buffer.As(&plane));
        DWORD length=0;check(plane->GetContiguousLength(&length));
        if(length<stride*rows*3/2 || length>2048*1152*2)throw E_INVALIDARG;
        pixels.resize(length);check(plane->ContiguousCopyTo(pixels.data(),length));
        int w=width,h=height;
        frame.width=rotation%2?h:w;frame.height=rotation%2?w:h;
        frame.pixels.resize(size_t(w)*h);
        auto clip=[](int v){return unsigned(std::clamp((v+128)>>8,0,255));};
        for(int y=0;y<h;y++){
            auto uv=pixels.data()+stride*(rows+y/2);
            auto luma=pixels.data()+stride*y;
            int pos=rotation==1?h-1-y:rotation==2?w*(h-y)-1:rotation==3?h*(w-1)+y:y*w;
            int step=rotation==1?h:rotation==2?-1:rotation==3?-h:1;
            for(int x=0;x<w;x++,pos+=step){
                int c=298*(int(luma[x])-16),u=int(uv[x&~1])-128,v=int(uv[x|1])-128;
                frame.pixels[pos]=0xff000000u|(clip(c+459*v)<<16)|(clip(c-55*u-136*v)<<8)|clip(c+541*u);
            }
        }
    }
    bool feed(const BYTE* data,DWORD size,int rotation,Frame& frame){
        ComPtr<IMFSample> in;check(MFCreateSample(&in));
        ComPtr<IMFMediaBuffer> buffer;check(MFCreateMemoryBuffer(size,&buffer));
        BYTE* ptr=nullptr;check(buffer->Lock(&ptr,nullptr,nullptr));
        memcpy(ptr,data,size);check(buffer->Unlock());check(buffer->SetCurrentLength(size));
        check(in->AddBuffer(buffer.Get()));check(in->SetSampleTime(time));check(in->SetSampleDuration(333333));time+=333333;
        check(decoder->ProcessInput(0,in.Get(),0));
        bool got=false;
        for(int i=0;i<8;i++){
            MFT_OUTPUT_DATA_BUFFER out{};DWORD status=0;
            HRESULT hr=decoder->ProcessOutput(0,1,&out,&status);
            ComPtr<IMFSample> sample;sample.Attach(out.pSample);
            if(out.pEvents)out.pEvents->Release();
            if(hr==MF_E_TRANSFORM_STREAM_CHANGE){outputType();continue;}
            if(hr==MF_E_TRANSFORM_NEED_MORE_INPUT)return got;
            check(hr);if(!sample)throw E_FAIL;
            convert(sample.Get(),rotation,frame);got=true;
        }
        throw E_FAIL;
    }
};
}
