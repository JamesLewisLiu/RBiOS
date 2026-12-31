#pragma once
#include "rb/OriginalTestMain.hpp"
#include <optional>

namespace rb {
struct OriginalTestSystemInfoContent {
    std::string title;
    std::array<std::string, 2> help;
    std::array<std::string, 7> rows;
};

class OriginalTestSystemInfo {
  public:
    static constexpr uint32_t id = 65, factory = 0x100030e0, tag = 0x1028d3ac;
    static constexpr uint32_t sceneSize = 128, callbackSize = 0;
    struct Services {
        // Public startup text only. Use /env/profile/soft_id_code for the
        // model:dest:spec:rev:ext build string. Each field accepts up to
        // 31 printable ASCII bytes. Leave unknown values empty.
        std::string softIdCode{}, bootstrapVersion{}, avs2Version{};
    };
    static OriginalTestSystemInfoContent read(const Bytes &module);
    OriginalTestSystemInfo(const OriginalTestSystemInfoContent &, const OriginalControlTable &,
                           AvsArenaSpan cabinet, Services &);
    OriginalTestSystemInfo(const OriginalTestSystemInfo &) = delete;
    OriginalTestSystemInfo &operator=(const OriginalTestSystemInfo &) = delete;
    void initialize(uint8_t *scene, uint8_t *callback);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, bool resume);
    // Copy to the dispatcher lastContact only on a panel-triggered exit.
    std::optional<uint32_t> exitContact() const {
        return exitContact_;
    }
    void draw(OriginalProcesses::Draw &) const;
    void exit();

  private:
    const OriginalTestSystemInfoContent &content_;
    const OriginalControlTable &controls_;
    const Services &services_;
    OriginalCabinetInput::TestButtons buttons_;
    std::optional<uint32_t> exitContact_;
    uint8_t *scene_ = nullptr;
};
} // namespace rb
