#pragma once
#import <AVFoundation/AVFoundation.h>
#include "rb/OriginalSystemSound.hpp"

namespace rb {
// The app owns a live engine. Adapter tests can supply an engine already
// configured for offline manual rendering; that path never opens a session.
std::shared_ptr<OriginalSoundOutput> appleGameAudio(AVAudioEngine *manualEngine = nil);
} // namespace rb
