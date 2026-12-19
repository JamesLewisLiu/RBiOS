#pragma once
#include "rb/OriginalLauncher.hpp"
namespace rb {
// Native Apple TLS construction and XML tokenization. Neither operation starts
// network I/O. The same adapters are exercised in the simulator tests.
LauncherPlatform appleLauncherPlatform();
}
