#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
#include "gpu_submit.h"
static EVRCompositorError submit(EVREye eye,const Texture_t* tex,const VRTextureBounds_t* bounds){
    static std::mutex render;
    std::lock_guard<std::mutex> lock(render);
    static unsigned calls=0;
    if(++calls<=4)note("submit type",tex?tex->eType:-1);
    if(!tex||!tex->handle||tex->eType!=TextureType_DirectX||(unsigned)eye>1)return VRCompositorError_InvalidTexture;
    static DWORD retry=0;
    if(!writer.ptr && (int32_t)(GetTickCount()-retry)<0){Sleep(5);return VRCompositorError_DoNotHaveFocus;}
    auto box=(QuestMailbox*)writer.open(L"ppqt-stereo",sizeof(QuestMailbox),true);
    if(!box){retry=GetTickCount()+300;return VRCompositorError_DoNotHaveFocus;}
    ComPtr<ID3D11Texture2D> texture;
    if(FAILED(static_cast<IUnknown*>(tex->handle)->QueryInterface(IID_PPV_ARGS(&texture))))return VRCompositorError_InvalidTexture;
    D3D11_TEXTURE2D_DESC desc;texture->GetDesc(&desc);
    static bool logged=false;
    if(!logged){note("width",desc.Width);note("height",desc.Height);note("format",desc.Format);note("layers",desc.ArraySize);logged=true;}
    bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM||desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB||desc.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS;
    bool rgba=desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM||desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||desc.Format==DXGI_FORMAT_R8G8B8A8_TYPELESS;
    if(!rgba&&!bgra)return VRCompositorError_TextureUsesUnsupportedFormat;
    ComPtr<ID3D11Device> dev; texture->GetDevice(&dev);
    ComPtr<ID3D11DeviceContext> ctx;dev->GetImmediateContext(&ctx);
    if(gpuSubmit(box,dev.Get(),ctx.Get(),texture.Get(),desc,eye,bounds))return VRCompositorError_None;
    UINT sub=D3D11CalcSubresource(0,desc.ArraySize>1?(UINT)eye:0,desc.MipLevels);
    DXGI_FORMAT fmt=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    bool msaa=desc.SampleDesc.Count>1;
    desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.SampleDesc.Quality=0;
    desc.BindFlags=desc.MiscFlags=0;desc.Format=fmt;
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    // Queue both GPU copies before the first blocking Map.
    static ComPtr<ID3D11Texture2D> stages[2];
    static VRTextureBounds_t regions[2];
    static unsigned mask=0;
    static DroidDeckXrTracking framePose;
    if(mask & (1u<<eye))mask=0;
    if(!mask){
        std::lock_guard<std::mutex> poseGuard(poseLock);
        framePose=renderPose.active?renderPose:tracking;
    }
    auto &stage=stages[eye];
    D3D11_TEXTURE2D_DESC old{};if(stage)stage->GetDesc(&old);
    ComPtr<ID3D11Device> previous;if(stage)stage->GetDevice(&previous);
    if(previous.Get()!=dev.Get()||old.Width!=desc.Width||old.Height!=desc.Height||old.Format!=fmt){
        if(FAILED(dev->CreateTexture2D(&desc,nullptr,stage.ReleaseAndGetAddressOf())))return VRCompositorError_InvalidTexture;
    }
    if(msaa){
        ComPtr<ID3D11Texture2D> resolved;
        desc.Usage=D3D11_USAGE_DEFAULT;desc.CPUAccessFlags=0;
        if(FAILED(dev->CreateTexture2D(&desc,nullptr,&resolved)))return VRCompositorError_InvalidTexture;
        ctx->ResolveSubresource(resolved.Get(),0,texture.Get(),sub,fmt);
        ctx->CopyResource(stage.Get(),resolved.Get());
    }else ctx->CopySubresourceRegion(stage.Get(),0,0,0,0,texture.Get(),sub,nullptr);
    regions[eye]=bounds?*bounds:VRTextureBounds_t{0,0,1,1};
    mask|=1u<<eye;
    if(mask!=3)return VRCompositorError_None;
    mask=0;
    static uint32_t pixels[QuestBytes/4];
    for(unsigned side=0;side<2;side++){
        auto &readback=stages[side];
        ComPtr<ID3D11Device> owner;
        readback->GetDevice(&owner);
        if(owner.Get()!=dev.Get())return VRCompositorError_TextureIsOnWrongDevice;
        readback->GetDesc(&desc);
        bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM;
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map)))return VRCompositorError_InvalidTexture;
        auto uv=regions[side];

        auto index=[](float a,float b,unsigned p,unsigned size){
            float v=a+(b-a)*((p+.5f)/QuestEye);
            return (unsigned)(std::clamp(std::isfinite(v)?v:0.f,0.f,.999999f)*size);
        };
        unsigned xs[QuestEye];for(unsigned x=0;x<QuestEye;x++)xs[x]=index(uv.uMin,uv.uMax,x,desc.Width);
        for(unsigned y=0;y<QuestEye;y++){
            auto row=(uint32_t*)((char*)map.pData+index(uv.vMin,uv.vMax,y,desc.Height)*map.RowPitch);
            auto dst=pixels+QuestEye*(2*y+side);
            if(!bgra && desc.Width==QuestEye && uv.uMin==0 && uv.uMax==1){
                memcpy(dst,row,QuestEye*4);
                continue;
            }
            for(unsigned x=0;x<QuestEye;x++){
                unsigned c=row[xs[x]];
                dst[x]=bgra?((c&0xff00ff00)|((c&255)<<16)|((c>>16)&255)):c;
            }
        }
        ctx->Unmap(readback.Get(),0);
    }
    {
        if(framePose.active)tracking=framePose;
        if(!tracking.active)sample();
        if(!tracking.active)return VRCompositorError_DoNotHaveFocus;
        static uint64_t id=0;
        DroidDeckXrFrameHeader h{DROIDDECK_XR_FRAME_MAGIC,1,QuestEye*2,QuestEye,++id,tracking.sampled_ns,QuestBytes,DROIDDECK_XR_COLOR_SRGB_RGBA8};
        for(int i=0;i<2;i++){
            auto m=matrix(tracking.eyes[i].pose);auto p=projection(i,.05f,1000.f);
            memcpy(h.eye_pose[i],m.m,sizeof m.m);memcpy(h.projection[i],p.m,sizeof p.m);
        }
        auto seq=__atomic_load_n(&box->seq,__ATOMIC_RELAXED)|1u;
        __atomic_store_n(&box->seq,seq,__ATOMIC_SEQ_CST);
        box->header=h;memcpy(box->rgba,pixels,QuestBytes);
        __atomic_store_n(&box->seq,seq+1,__ATOMIC_RELEASE);
        if(id<=2||id%600==0)note("stereo pair",(int)id);
    }
    return VRCompositorError_None;
}
