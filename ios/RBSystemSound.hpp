#pragma once
#include "rb/OriginalSystemSound.hpp"
#import <AVFoundation/AVFoundation.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace rb {
enum class AppleAudioState { ready, suspended, restartFailed, resumeRequired };
using AppleAudioStatus = std::shared_ptr<std::atomic<AppleAudioState>>;

// Give each live run its own status initialized to ready. Only ready may advance.
// A supplied manual engine bypasses the live session and ignores status.
std::shared_ptr<OriginalSoundOutput> appleGameAudio(AVAudioEngine *manualEngine = nil,
                                                    AppleAudioStatus status = {});

namespace detail {
bool renderAppleAudio(OriginalSoundSource &source, const AppleAudioStatus &status, float *left,
                      float *right, uint32_t frames) noexcept;

// Notifications can arrive while AVFoundation is starting. Only the serial
// engine queue calls apply(), but events must also gate the next render pull.
class AppleAudioLifecycle {
  public:
    enum class Event {
        initiallyActive,
        initiallyInactive,
        active,
        inactive,
        began,
        ended,
        endedWithoutResume,
        open,
        close
    };
    explicit AppleAudioLifecycle(AppleAudioStatus status) : status_(std::move(status)) {}
    // True requests an engine queue pass. A deferred start counts as a
    // successful open, with the display waiting on suspended.
    bool notify(Event event);
    bool apply(const std::function<void()> &pause, const std::function<bool()> &activate,
               const std::function<void()> &prepare, const std::function<bool()> &start);

  private:
    AppleAudioStatus status_;
    std::mutex gate_;
    bool observedActivity_ = false, active_ = false, interrupted_ = false, needsActivation_ = false;
    bool open_ = false, closed_ = false, pausePending_ = false, startPending_ = false;
};
} // namespace detail
} // namespace rb
