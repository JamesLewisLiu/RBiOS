#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
// 39 owns the selection across nested visits. The two checks below use
// the original absent-driver path, never the panel as a hardware result.
class OriginalTestIo {
  public:
    static constexpr uint32_t menu = 39, input = 40, output = 43;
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
    const OriginalTestContent::Io &content_;
    const OriginalControlTable &controls_;
    bool resumed_ = false;
};
} // namespace rb
