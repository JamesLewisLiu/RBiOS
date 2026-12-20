#include <metal_stdlib>
using namespace metal;

struct BmInput {
    float x, y, z;
    uint color;
    float u, v;
};
struct BmOutput {
    float4 position [[position]];
    float4 color;
    float2 uv;
};
struct BmParams {
    float4 rows[4];
    float4 multiply;
    float4 add;
    float4 effect;
};
constexpr sampler bmSample(coord::normalized, address::clamp_to_edge, filter::linear);
vertex BmOutput rbBmVertex(uint id [[vertex_id]],const device BmInput *vertices [[buffer(0)]],
                          constant BmParams &params [[buffer(1)]]) {
    const BmInput v=vertices[id];
    const float4 p=float4(v.x,v.y,v.z,1.0f);
    BmOutput out;
    out.position=float4(dot(p,params.rows[0]),dot(p,params.rows[1]),dot(p,params.rows[2]),dot(p,params.rows[3]));
    out.color=float4((v.color>>16)&255u,(v.color>>8)&255u,v.color&255u,v.color>>24)*params.multiply/255.0f;
    out.uv=float2(v.u,v.v);
    return out;
}
fragment float4 rbBmTint(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],constant BmParams &p [[buffer(0)]]) {
    return src.sample(bmSample,in.uv)*in.color+p.add;
}
fragment float4 rbBmComposite(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],
                              texture2d<float> back [[texture(1)]],constant BmParams &p [[buffer(0)]]) {
    const float4 front=src.sample(bmSample,in.uv)*in.color+p.add;
    return float4(mix(back.sample(bmSample,in.uv).rgb,front.rgb,front.a),front.a);
}
static float rbBmLuma(float3 c){return dot(c,float3(0.299f,0.587f,0.114f));}
fragment float4 rbBmGray(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],constant BmParams &p [[buffer(0)]]) {
    const float4 c=src.sample(bmSample,in.uv);
    return float4(float3(rbBmLuma(c.rgb)),c.a)*in.color+p.add;
}
fragment float4 rbBmSepia(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],constant BmParams &p [[buffer(0)]]) {
    const float4 c=src.sample(bmSample,in.uv);
    // YCbCr chroma is fixed at -0.2 and 0.1 in the cabinet shader.
    float3 rgb=rbBmLuma(c.rgb)+float3(0.1402f,0.068828f-0.071414f,-0.3544f);
    return float4(rgb,c.a)*in.color+p.add;
}
fragment float4 rbBmRaster(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],constant BmParams &p [[buffer(0)]]) {
    float x=in.uv.x+sin((in.uv.y+p.effect.x)*p.effect.y)*p.effect.z;
    if(x<0.0f)x+=float(int(1.0f+p.effect.z));
    if(x>0.5f)x-=0.5f*float(int(x/0.5f));
    return src.sample(bmSample,float2(x,in.uv.y))*in.color+p.add;
}
fragment float4 rbBmAlphaBlur(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],constant BmParams &p [[buffer(0)]]) {
    const float2 dx=float2(p.effect.x,0), dy=float2(0,p.effect.y), uv=in.uv;
    const float4 c=src.sample(bmSample,uv);
    // The original repeats the upper-left diagonal instead of sampling -dx.
    float a=c.a+src.sample(bmSample,uv+dx).a+src.sample(bmSample,uv-dx+dy).a;
    a+=src.sample(bmSample,uv+dy).a+src.sample(bmSample,uv-dy).a;
    a+=src.sample(bmSample,uv+dx+dy).a+src.sample(bmSample,uv-dx+dy).a;
    a+=src.sample(bmSample,uv+dx-dy).a+src.sample(bmSample,uv-dx-dy).a;
    return float4(c.rgb*in.color.rgb+p.add.rgb,a/9.0f);
}
static float hueChannel(float h,float lo,float hi){
    if(h<1.0f/6.0f)return lo+(hi-lo)*h*6.0f;
    if(h<0.5f)return hi;
    if(h<2.0f/3.0f)return lo+(hi-lo)*(0.6666f-h)*6.0f;
    return h<1.0f?lo:0.0f;
}
fragment float4 rbBmHue(BmOutput in [[stage_in]],texture2d<float> src [[texture(0)]],constant BmParams &p [[buffer(0)]]) {
    // Despite its source name, this conversion uses HLS lightness.
    const float4 c=src.sample(bmSample,in.uv);
    const float hi=max(c.r,max(c.g,c.b)),lo=min(c.r,min(c.g,c.b));
    const float delta=hi-lo;
    float light=(hi+lo)*0.5f,h=0,s=0;
    if(abs(delta)>=0.0039f){
        s=delta/(light<=0.5f ? hi+lo : 2.0f-hi-lo);
        if(hi-c.r<0.0039f)h=(c.g-c.b)/delta;
        else if(hi-c.g<0.0039f)h=2.0f+(c.b-c.r)/delta;
        else h=4.0f+(c.r-c.g)/delta;
        h/=6.0f;
        if(h<0)h+=1.0f;
    }
    h+=p.effect.x;if(h>=1.0f)h-=1.0f;
    s=saturate(s+p.effect.y);light=saturate(light+p.effect.z);
    float3 rgb=float3(light);
    if(s>=1.0f/256.0f){
        const float y=light<=0.5f?light*(1.0f+s):light*(1.0f-s)+s;
        const float b=2.0f*light-y;
        float red=h+0.3333f,blue=h-0.3333f;
        if(red>1.0f)red-=1.0f;if(blue<0)blue+=1.0f;
        rgb=float3(hueChannel(red,b,y),hueChannel(h,b,y),hueChannel(blue,b,y));
    }
    return float4(rgb,c.a)*in.color+p.add;
}
