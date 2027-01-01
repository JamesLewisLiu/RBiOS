#pragma once
#include "rb/OriginalTestMain.hpp"

namespace rb {
struct OriginalTestShopNameContent {
    std::string title, subtitle, invalidName, underline, down, up;
    std::array<std::string, 3> help;
    std::array<std::string, 15> rows;
    // Two bytes per CP932 cell. The last two pages are alphanumerics and symbols.
    std::array<std::string, 52> pages;
    uint8_t mask = 0;
};

class OriginalTestShopName {
  public:
    static constexpr uint32_t id = 50, factory = 0x10003070, tag = 0x10291484;
    static constexpr uint32_t sceneSize = 1000, callbackSize = 72;
    static OriginalTestShopNameContent read(const Bytes &module);
    OriginalTestShopName(const OriginalTestShopNameContent &, const OriginalControlTable &,
                         std::array<char, 25> &name);
    OriginalTestShopName(const OriginalTestShopName &) = delete;
    OriginalTestShopName &operator=(const OriginalTestShopName &) = delete;
    // The dispatcher owns scene +996 and callback +0. Scene 48 owns the edit buffer.
    void initialize(uint8_t *scene, uint8_t *callback);
    OriginalTestDecision update(const OriginalCabinetInput::Frame &, bool resume);
    void draw(OriginalProcesses::Draw &) const;
    void exit();

  private:
    void loadPage();
    void queue(uint32_t handler);
    bool select(OriginalCabinetInput::Masks);
    void pick(OriginalCabinetInput::Masks);
    void insert(const char *pair);
    void erase();
    const OriginalTestShopNameContent &content_;
    const OriginalControlTable &controls_;
    std::array<char, 25> &name_;
    OriginalCabinetInput::TestButtons buttons_;
    uint8_t *scene_ = nullptr, *callback_ = nullptr;
};
} // namespace rb
