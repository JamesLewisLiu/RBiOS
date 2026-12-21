#pragma once
#include <cstdint>
#include <memory>

namespace rb {
class AvsMountRegistry;
class AvsTasks;
class Ea3Packages;

// CBootScene's package watcher. The game task and the EA3 package workers
// have separate owners and separate shutdown points.
class OriginalUpdate {
  public:
    struct State {
        uint32_t task = 0, step = 0, attempts = 0, progressPercent = 0;
        bool removalDeclined = false, directoryOpened = false, enabled = false, waiting = false;
        bool failed = false, transferRequested = false;
    };
    OriginalUpdate(AvsMountRegistry &, AvsTasks &, Ea3Packages &);
    ~OriginalUpdate();
    OriginalUpdate(const OriginalUpdate &) = delete;
    OriginalUpdate &operator=(const OriginalUpdate &) = delete;
    State state() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
