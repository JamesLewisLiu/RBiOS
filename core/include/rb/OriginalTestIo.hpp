#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
// 39 owns the selection across nested visits. Input and output use the
// absent-driver branch. Lamp requests never certify a physical response.
class OriginalTestIo {
  public:
    static constexpr uint32_t menu = 39, input = 40, lamp = 41, output = 43;
    struct Factory {
        uint32_t id, address, size, tag;
    };
    static const Factory *lookup(uint32_t id);
    explicit OriginalTestIo(const OriginalTestMain &main)
        : content_(main.ioContent()), controls_(main.controls()) {}
    void initialize(uint32_t id, uint8_t *record, OriginalProcesses::State &);
    OriginalTestDecision update(uint32_t id, uint8_t *record, const OriginalCabinetInput::Frame &,
                                bool resume, OriginalProcesses::State &);
    void draw(uint32_t id, const uint8_t *record, OriginalProcesses::Draw &) const;
    void exit(uint32_t id, OriginalProcesses::State &);

  private:
    uint8_t mask(uint32_t id) const;
    const OriginalTestContent::Io &content_;
    const OriginalControlTable &controls_;
    OriginalCabinetInput::TestButtons buttons_;
    bool resumed_ = false;
};
} // namespace rb
