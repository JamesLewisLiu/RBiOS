#pragma once
#include "rb/OriginalLauncher.hpp"
#include "rb/OriginalGameMain.hpp"
#include <atomic>
#ifdef __OBJC__
#include "RBSystemSound.hpp"
@class RBOriginalDisplay;
#endif
namespace rb {
// Native Apple TLS construction and XML tokenization. Neither operation starts
// network I/O. The same adapters are exercised in the simulator tests.
LauncherPlatform appleLauncherPlatform();
#ifdef __OBJC__
std::shared_ptr<OriginalDisplay> appleGameDisplay(RBOriginalDisplay *display,
                                                 std::shared_ptr<std::atomic<bool>> cancelled,
                                                 std::function<void(const uint32_t *)> inspectTarget={},
                                                 AppleAudioStatus audio={});
#endif
}
