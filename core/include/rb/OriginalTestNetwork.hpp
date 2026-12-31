#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
struct OriginalTestNetworkContent {
    std::string title, resumed, unset, saving, unchanged, reboot, question, yes, no, slash;
    std::array<OriginalTestEntry, 8> rows{};
    std::array<std::string, 2> values;
    std::array<std::string, 55> areas;
    std::array<std::string, 4> help, promptHelp;
    uint8_t mask = 0, promptMask = 0;
};

class OriginalTestNetwork {
  public:
    static constexpr uint32_t id = 48, factory = 0x10002f70, tag = 0x10291304;
    static constexpr uint32_t sceneSize = 200, callbackSize = 72;
    using Record = std::array<uint8_t, 32>;
    struct Services {
        // Cabinet +248. Publish the edit only after the local replacement succeeds.
        std::function<bool(const Record &)> save = {};
        // Local status and refresh request for an unavailable NETWORK CHECK.
        std::function<std::string()> discovery = {};
        std::function<void()> refresh = {};
        uint32_t regionSetting = 3;          // 102AEDC8, distinct from the area index
        std::function<uint32_t()> area = {}; // Same facility lookup as currentArea
        // Bind only with an installed scene 50 or 49, respectively.
        std::array<char, 25> *shopName = nullptr;
        bool networkCheck = false;
    };
    static OriginalTestNetworkContent read(const Bytes &module);
    OriginalTestNetwork(const OriginalTestNetworkContent &, const OriginalControlTable &,
                        AvsArenaSpan cabinet, Services &);
    OriginalTestNetwork(const OriginalTestNetwork &) = delete;
    OriginalTestNetwork &operator=(const OriginalTestNetwork &) = delete;
    void initialize(uint8_t *scene, uint8_t *callback);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, bool resume);
    void draw(OriginalProcesses::Draw &) const;
    void exit();
    bool saveFailed() const {
        return saveFailed_;
    }

  private:
    using Masks = OriginalCabinetInput::Masks;
    void advance(uint32_t step);
    void navigate(uint32_t delta);
    uint32_t flags(unsigned row) const;
    OriginalTestDecision menu(Masks);
    OriginalTestDecision finish(bool direct, Masks);
    void save();
    const OriginalTestNetworkContent &content_;
    const OriginalControlTable &controls_;
    uint8_t *cabinet_ = nullptr, *scene_ = nullptr, *callback_ = nullptr;
    Services &services_;
    OriginalCabinetInput::TestButtons buttons_;
    enum class Notice { none, shop, check, saving, unchanged, reboot } notice_ = Notice::none;
    bool resumed_ = false, prompt_ = false, saveFailed_ = false, refreshFailed_ = false;
};
} // namespace rb
