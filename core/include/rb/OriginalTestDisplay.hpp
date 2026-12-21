#pragma once
#include "rb/OriginalTestMenu.hpp"
#include <functional>

namespace rb {
struct BootLabel;
struct BootPanel;
struct TestGeometry {
    // The untextured XYZRHW records are 20 bytes, not font/sprite vertices.
    struct Vertex {
        float x, y, z, rhw;
        uint32_t color;
    };
    std::vector<Vertex> triangles, lines;
};
static_assert(sizeof(TestGeometry::Vertex) == 20);
class OriginalTestDisplay {
  public:
    static constexpr uint32_t touchPanel = 42, screen = 44, color = 45;
    using Layers = std::function<void(uint32_t)>;
    OriginalTestDisplay(uint32_t, const OriginalTestContent &, Layers);
    ~OriginalTestDisplay();
    OriginalTestDisplay(const OriginalTestDisplay &) = delete;
    OriginalTestDisplay &operator=(const OriginalTestDisplay &) = delete;
    void initialize();
    bool update(const OriginalCabinetInput::Frame &, uint32_t &lastContact);
    void draw(std::vector<BootLabel> &, std::vector<BootPanel> &, TestGeometry &) const;
    void draw(const OriginalCabinetInput::Frame &, std::vector<BootLabel> &, std::vector<BootPanel> &, TestGeometry &) const;
    uint32_t trackedContact() const { return tracked_; }
    void exit();

  private:
    uint32_t tracked_ = UINT32_MAX;
    uint32_t id_;
    const OriginalTestContent &content_;
    Layers layers_;
    bool active_ = false;
};
} // namespace rb
