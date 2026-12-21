#include <metal_stdlib>
using namespace metal;

// 28-byte D3D9 XYZRHW records. The source vertices already include the
// half-pixel subtraction; restore the sample center before clip conversion.
struct RBScreenVertex {
    float x, y, z, rhw;
    uint color;
    float u, v;
};
struct RBScreenOutput {
    float4 position [[position]];
    float2 uv;
    float4 color;
};
vertex RBScreenOutput rbOriginalVertex(uint index [[vertex_id]],
                                        const device RBScreenVertex *vertices [[buffer(0)]]) {
    const RBScreenVertex input = vertices[index];
    float2 pos = (float2(input.x, input.y) + 0.5f) / float2(768.0f, 1360.0f);
    float w = 1.0f / input.rhw;
    RBScreenOutput output;
    output.position = float4(pos.x * 2.0f - 1.0f, 1.0f - pos.y * 2.0f, input.z, 1.0f) * w;
    output.uv = float2(input.u, input.v);
    output.color = float4((input.color >> 16) & 255u, (input.color >> 8) & 255u,
                          input.color & 255u, input.color >> 24) / 255.0f;
    return output;
}
fragment float4 rbOriginalFragment(RBScreenOutput input [[stage_in]], texture2d<float> source [[texture(0)]]) {
    constexpr sampler sampleState(coord::normalized, address::clamp_to_edge, filter::linear);
    return source.sample(sampleState, input.uv) * input.color;
}

// BM2D's font texture uses point filtering. Do not replace the linear
// sampler on the separate presentation quad with this sampler.
fragment float4 rbOriginalGlyphFragment(RBScreenOutput input [[stage_in]], texture2d<float> atlas [[texture(0)]]) {
    constexpr sampler point(coord::normalized, address::clamp_to_edge, filter::nearest);
    return atlas.sample(point, input.uv) * input.color;
}

// BM2D 100291A0 / 10029640 use untextured 20-byte records with integer
// screen coordinates. There is no sprite half-pixel offset to restore.
struct RBSolidVertex {
    float x, y, z, rhw;
    uint color;
};
struct RBSolidOutput {
    float4 position [[position]];
    float4 color;
};
vertex RBSolidOutput rbOriginalSolidVertex(uint index [[vertex_id]],
                                          const device RBSolidVertex *data [[buffer(0)]]) {
    const RBSolidVertex v=data[index];
    RBSolidOutput out;
    out.position=float4(v.x/384.0f-1.0f,1.0f-v.y/680.0f,v.z,1.0f)/v.rhw;
    out.color=float4((v.color>>16)&255u,(v.color>>8)&255u,v.color&255u,v.color>>24)/255.0f;
    return out;
}
fragment float4 rbOriginalSolidFragment(RBSolidOutput input [[stage_in]]) { return input.color; }
