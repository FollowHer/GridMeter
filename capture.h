#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include "sample.inc"
using Microsoft::WRL::ComPtr;
double ms(){
    static const double rate=[](){LARGE_INTEGER f;QueryPerformanceFrequency(&f);return 1000./f.QuadPart;}();
    LARGE_INTEGER t; QueryPerformanceCounter(&t); return rate*t.QuadPart;
}
struct Downsample{
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Texture2D> sampled,staging,src;
    ComPtr<ID3D11UnorderedAccessView> uav;
    ComPtr<ID3D11Buffer> constants;
    bool disabled=false;
    int width=0,height=0;
    HRESULT run(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3D11Texture2D* tex,UINT x,UINT y,int w,int h){
        HRESULT hr;
        D3D11_TEXTURE2D_DESC in{};tex->GetDesc(&in);
        if(!shader||width!=w/4||height!=h/4){
            width=w/4;height=h/4;
            hr=dev->CreateComputeShader(shaderData,sizeof(shaderData),nullptr,shader.ReleaseAndGetAddressOf());
            if(FAILED(hr))return hr;
            D3D11_TEXTURE2D_DESC out{};
            out.Width=width;out.Height=height;out.Format=DXGI_FORMAT_R32_UINT;
            out.MipLevels=out.ArraySize=out.SampleDesc.Count=1;
            out.Usage=D3D11_USAGE_DEFAULT;out.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
            hr=dev->CreateTexture2D(&out,nullptr,sampled.ReleaseAndGetAddressOf());if(FAILED(hr))return hr;
            hr=dev->CreateUnorderedAccessView(sampled.Get(),nullptr,uav.ReleaseAndGetAddressOf());if(FAILED(hr))return hr;
            out.Usage=D3D11_USAGE_STAGING;out.BindFlags=0;out.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            hr=dev->CreateTexture2D(&out,nullptr,staging.ReleaseAndGetAddressOf());if(FAILED(hr))return hr;
            D3D11_BUFFER_DESC bd{};bd.ByteWidth=16;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            hr=dev->CreateBuffer(&bd,nullptr,constants.ReleaseAndGetAddressOf());if(FAILED(hr))return hr;
            src.Reset();
        }
        if(!(in.BindFlags&D3D11_BIND_SHADER_RESOURCE)){
            if(!src){
                in.BindFlags=D3D11_BIND_SHADER_RESOURCE;in.MiscFlags=0;in.Usage=D3D11_USAGE_DEFAULT;
                in.Width=w;in.Height=h;in.CPUAccessFlags=0;
                hr=dev->CreateTexture2D(&in,nullptr,&src);if(FAILED(hr))return hr;
            }
            D3D11_BOX box{x,y,0,x+UINT(w),y+UINT(h),1};
            ctx->CopySubresourceRegion(src.Get(),0,0,0,0,tex,0,&box);
            tex=src.Get();x=y=0;
        }
        ComPtr<ID3D11ShaderResourceView> srv;
        hr=dev->CreateShaderResourceView(tex,nullptr,&srv);if(FAILED(hr))return hr;
        UINT params[]={x,y,UINT(width),UINT(height)};
        ctx->UpdateSubresource(constants.Get(),0,nullptr,params,0,0);
        ctx->CSSetShader(shader.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,constants.GetAddressOf());
        ctx->CSSetShaderResources(0,1,srv.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
        ctx->Dispatch((width+15)/16,(height+15)/16,1);
        ID3D11ShaderResourceView* none=nullptr;
        ID3D11UnorderedAccessView* empty=nullptr;
        ctx->CSSetShaderResources(0,1,&none);
        ctx->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
        ctx->CopyResource(staging.Get(),sampled.Get());
        return S_OK;
    }
};
struct Grab {
    Downsample gpu;
    bool reduced=false;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<ID3D11Texture2D> copy;
    RECT bounds{};
    int w=0,h=0;
    LONGLONG lastPresent=0;
    HRESULT open(HMONITOR monitor){
        ComPtr<IDXGIFactory1> factory;
        HRESULT hr=CreateDXGIFactory1(IID_PPV_ARGS(&factory));if(FAILED(hr))return hr;
        for(UINT i=0;;i++){
            ComPtr<IDXGIAdapter1> adapter;
            hr=factory->EnumAdapters1(i,&adapter);if(FAILED(hr))return hr;
            for(UINT j=0;;j++){
                ComPtr<IDXGIOutput> out;
                hr=adapter->EnumOutputs(j,&out);if(FAILED(hr))break;
                DXGI_OUTPUT_DESC info{};if(FAILED(out->GetDesc(&info))||info.Monitor!=monitor)continue;
                if(info.Rotation!=DXGI_MODE_ROTATION_IDENTITY)return DXGI_ERROR_UNSUPPORTED;
                bounds=info.DesktopCoordinates;
                hr=D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,
                    D3D11_SDK_VERSION,&dev,nullptr,&ctx);if(FAILED(hr))return hr;
                ComPtr<IDXGIOutput1> output;
                hr=out.As(&output);if(FAILED(hr))return hr;
                return output->DuplicateOutput(dev.Get(),&dup);
            }
        }
    }
    template<class Fn>HRESULT read(RECT r,Fn fn){
        if(!dup||r.left<bounds.left||r.right>bounds.right||r.top<bounds.top||
            r.bottom>bounds.bottom||r.left>=r.right||r.top>=r.bottom)return E_INVALIDARG;
        DXGI_OUTDUPL_FRAME_INFO info{};ComPtr<IDXGIResource> res;
        HRESULT hr=dup->AcquireNextFrame(4,&info,&res);
        if(hr==DXGI_ERROR_WAIT_TIMEOUT)return S_FALSE;
        if(FAILED(hr))return hr;
        struct Release{IDXGIOutputDuplication* d;~Release(){d->ReleaseFrame();}} frame{dup.Get()};
        if(info.LastPresentTime.QuadPart<=lastPresent)return S_FALSE;
        lastPresent=info.LastPresentTime.QuadPart;
        ComPtr<ID3D11Texture2D> tex;
        hr=res.As(&tex);if(FAILED(hr))return hr;
        UINT x=r.left-bounds.left,y=r.top-bounds.top;
        int width=r.right-r.left,height=r.bottom-r.top;
        reduced=false;
        if(!gpu.disabled&&height>=1280&&width%4==0&&height%4==0){
            hr=gpu.run(dev.Get(),ctx.Get(),tex.Get(),x,y,width,height);
            if(SUCCEEDED(hr)){
                D3D11_MAPPED_SUBRESOURCE data{};
                hr=ctx->Map(gpu.staging.Get(),0,D3D11_MAP_READ,0,&data);
                if(SUCCEEDED(hr)){
                    reduced=true;
                    fn((const unsigned char*)data.pData,gpu.width,gpu.height,int(data.RowPitch));
                    ctx->Unmap(gpu.staging.Get(),0);return S_OK;
                }
            }
            gpu.disabled=true;
        }
        if(!copy||w!=r.right-r.left||h!=r.bottom-r.top){
            copy.Reset();w=r.right-r.left;h=r.bottom-r.top;
            D3D11_TEXTURE2D_DESC desc{};desc.Width=w;desc.Height=h;
            desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.Usage=D3D11_USAGE_STAGING;
            desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            hr=dev->CreateTexture2D(&desc,nullptr,&copy);if(FAILED(hr))return hr;
        }
        D3D11_BOX box{x,y,0,x+UINT(w),y+UINT(h),1};
        ctx->CopySubresourceRegion(copy.Get(),0,0,0,0,tex.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE map{};
        hr=ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&map);if(FAILED(hr))return hr;
        fn((const unsigned char*)map.pData,w,h,int(map.RowPitch));
        ctx->Unmap(copy.Get(),0);return S_OK;
    }
};
