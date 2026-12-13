Texture2D<float4> image : register(t0);
RWTexture2D<uint> sampled : register(u0);
cbuffer Zone : register(b0) { uint2 origin; uint2 size; };
[numthreads(16,16,1)]
void main(uint3 thread : SV_DispatchThreadID) {
    if(any(thread.xy>=size))return;
    uint bits=0;
    [unroll] for(uint i=0;i<16;i++){
        int3 rgb=(int3)round(255.0*image.Load(int3(origin+thread.xy*4+uint2(i%4,i/4),0)).rgb);
        int chroma=min(rgb.g,rgb.b)-rgb.r;
        if(chroma>50 && abs(rgb.g-rgb.b)*4<=chroma) bits|=1u<<i;
    }
    sampled[thread.xy]=bits;
}
