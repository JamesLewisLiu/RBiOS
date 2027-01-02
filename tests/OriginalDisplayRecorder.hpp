#pragma once
#include "rb/OriginalGameMain.hpp"
#include <atomic>
#include <map>

namespace rb::test {
// Records graphics calls for isolated comparisons. Never part of an app target.
struct DisplayRecorder final : OriginalDisplay {
    using Device = OriginalDeviceSetup;
    static void require(bool value) {
        if (!value)
            throw Error("Unexpected display setup in test");
    }
    int branch;
    unsigned calls = 0, closes = 0;
    std::string order;
    Device data;
    explicit DisplayRecorder(int branch) : branch(branch) {}
    bool openWindow(const OriginalWindow &) override {
        order += 'W';
        return branch != 0;
    }
    bool openGraphics() override {
        order += 'G';
        return branch != 1;
    }
    bool createDevice(const Device &setup, Device::Request request) override {
        require(calls < 3 && request.flags == Device::attempts[calls].flags &&
                request.type == Device::attempts[calls].type);
        order += 'D';
        data = setup;
        ++calls;
        return int(calls) == branch - 2 || branch >= 6;
    }
    void clearAndPresent(const Device &d) override {
        require(d.clearColor == 0xff000000 && d.presentation[0] == 768 &&
                d.presentation[1] == 1360 && d.presentation[10] == 75);
        order += 'P';
        if (branch == 6)
            throw Error("Presentation failed");
    }
    void createTargets(const Device &d) override {
        order += 'T';
        require(d.white[1].x == 767.5f && d.white[3].y == 1359.5f);
        if (branch == 7)
            throw Error("Target creation failed");
    }
    void bindApplication() override {
        order += 'B';
    }
    bool bmBound = false;
    unsigned polls = 0, frames = 0;
    unsigned panels = 0;
    uint32_t firstVertices = 0, panelSheet = 0;
    std::array<FontVertex, 6> panel{};
    bool closeAtPoll = false;
    std::atomic<bool> failFrame{false}, followScenes{false};
    unsigned postBootFrames = 0, postBootSprites = 0;
    std::vector<FontVertex> lastFrame;
    bool pollGameEvents() override {
        require(bmBound && order == "WGDPTB" && polls == frames);
        ++polls;
        return !closeAtPoll;
    }
    void presentGameFrame(const BootFrame &frame) override {
        const auto &vertices = frame.glyphs;
        const bool following=followScenes.load();
        require(bmBound && polls == frames + 1 && (following || !vertices.empty()) && vertices.size() % 6 == 0);
        require(sheets.count(OriginalFonts::textureId) == 1);
        if (failFrame)
            throw Error("Boot display failed");
        if (!frames)
            firstVertices = uint32_t(vertices.size());
        if (frames && frames < 5)
            require(vertices.size() == lastFrame.size() &&
                    !std::memcmp(vertices.data(), lastFrame.data(),
                                 vertices.size() * sizeof(FontVertex)));
        if (following) {
            for (const auto &sprite : frame.sprites) require(sheets.count(sprite.sheet)==1);
            ++postBootFrames;
            postBootSprites+=unsigned(frame.sprites.size());
        } else if (!frame.sprites.empty()) {
            require(frame.sprites.size() == 1);
            const auto &item = frame.sprites[0];
            require(frames >= 5 && sheets.count(item.sheet) == 1 &&
                    item.sheet != OriginalFonts::textureId);
            require(item.vertices[0].x == 33.5f && item.vertices[0].y == 580.5f);
            if (panels)
                require(panelSheet == item.sheet &&
                        !std::memcmp(panel.data(), item.vertices.data(), sizeof(panel)));
            panel = item.vertices;
            panelSheet = item.sheet;
            ++panels;
        } else
            require(!panels);
        lastFrame = vertices;
        ++frames;
    }
    std::map<uint32_t, Bytes> sheets;
    uint32_t uploaded = 0, released = 0;
    bool bmUploadSheet(uint32_t id, uint32_t w, uint32_t h, const uint8_t *src) override {
        require(bmBound && w && h && src && !sheets.count(id));
        sheets.emplace(id, Bytes(src, src + size_t(w) * h * 4));
        ++uploaded;
        return true;
    }
    bool bmUpdateSheet(uint32_t id, uint32_t w, uint32_t h, const uint8_t *src) override {
        auto found = sheets.find(id);
        require(bmBound && src && found != sheets.end() && found->second.size() == size_t(w)*h*4);
        std::memcpy(found->second.data(), src, found->second.size());
        return true;
    }
    void bmReleaseSheet(uint32_t id) noexcept override {
        released += uint32_t(sheets.erase(id));
    }
    std::array<uint32_t, 2> bmViewport() const override {
        require(order == "WGDPTB");
        return {data.presentation[0], data.presentation[1]};
    }
    uint32_t bmInstallEffects() override {
        require(!bmBound);
        bmBound = true;
        return 7;
    }
    bool bmColorWrite() const override {
        return bmBound;
    }
    void bmReleaseEffects() noexcept override {
        bmBound = false;
    }
    void close() noexcept override {
        ++closes;
        order += 'X';
    }
};
} // namespace rb::test
