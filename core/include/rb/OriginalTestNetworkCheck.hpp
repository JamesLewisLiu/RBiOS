#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
struct OriginalTestNetworkCheckContent {
    std::string title, subtitle, participation, noMac, noNtp;
    std::array<std::string,2> help;
    std::array<std::string,4> headings, states;
    std::array<std::string,3> links;
    std::array<std::string,17> rows;
};

// Scene 49. A service-list HTTP reply is independent of both the three
// keepalive counters and EA3 ordinal 15.
class OriginalTestNetworkCheck {
  public:
    static constexpr uint32_t id = 49, factory = 0x10002fe0, tag = 0x10291284;
    static constexpr uint32_t sceneSize = 548, callbackSize = 72;
    struct Peer {
        uint32_t status = 0, sent = 0, received = 0;
    };
    using Peers = std::array<std::optional<Peer>,3>;
    struct Adapter {
        // AVS byte order, selectors 0, 3, 4, 5, 8 and 9 respectively.
        std::array<uint32_t,6> addresses{};
        std::optional<std::array<uint8_t,6>> mac;
        std::string domain;
    };
    struct Services {
        uint32_t regionSetting = 0;
        std::function<uint32_t()> seconds;
        std::function<int32_t()> participation;
        std::function<Adapter()> adapter;
        std::function<Peers()> peers;
        std::function<void()> refresh;
    };
    static OriginalTestNetworkCheckContent read(const Bytes &);
    OriginalTestNetworkCheck(const OriginalTestNetworkCheckContent &, Services &);
    void initialize(uint8_t *scene, uint8_t *callback);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &);
    void draw(OriginalProcesses::Draw &) const;
    std::optional<uint32_t> exitContact() const { return contact_; }
    void exit();

  private:
    void samplePeers();
    void updateFields();
    const OriginalTestNetworkCheckContent &content_;
    Services &services_;
    uint8_t *scene_ = nullptr, *callback_ = nullptr;
    std::optional<uint32_t> contact_;
    Peers previous_{};
    std::array<Peer,3> totals_{};
    uint32_t sampled_ = 0, animated_ = 0, arrow_ = 0;
};
} // namespace rb
