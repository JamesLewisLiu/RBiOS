#pragma once
#import <Metal/Metal.h>
#include <array>
#include <cstdint>

namespace rb {
// Original BM2D transformed geometry is distinct from the pretransformed
// screen quads in OriginalScreen.metal. Floats are scalar-packed on both sides.
struct BmVertex {
    float x, y, z;
    uint32_t color;
    float u, v;
};
struct BmUniforms {
    float transform[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    float multiply[4] = {1, 1, 1, 1};
    float add[4] = {};
    float effect[4] = {};
};
static_assert(sizeof(BmVertex) == 24 && sizeof(BmUniforms) == 112);
class AppleBm2d {
  public:
    enum class Effect { tint, composite, gray, sepia, raster, alphaBlur, hue, count };
    explicit AppleBm2d(id<MTLDevice>);
    AppleBm2d(const AppleBm2d &) = delete;
    AppleBm2d &operator=(const AppleBm2d &) = delete;
    uint32_t count() const;
    bool uploadSheet(uint32_t key, uint32_t width, uint32_t height, const uint8_t *bgra);
    id<MTLTexture> sheet(uint32_t key) const;
    void releaseSheet(uint32_t key) noexcept;
    bool colorWrite() const {
        return writeMask_ == MTLColorWriteMaskAll;
    }
    void encode(id<MTLRenderCommandEncoder>, Effect, id<MTLBuffer>, const BmUniforms &,
                id<MTLTexture> source, id<MTLTexture> background) const;

  private:
    id<MTLRenderPipelineState> pipelines_[static_cast<unsigned>(Effect::count)]{};
    id<MTLTexture> white_;
    NSMutableDictionary<NSNumber *, id<MTLTexture>> *sheets_;
    MTLColorWriteMask writeMask_ = MTLColorWriteMaskNone;
};
} // namespace rb
