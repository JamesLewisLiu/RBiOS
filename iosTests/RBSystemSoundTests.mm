#import "../ios/RBSystemSound.hpp"
#include "../tests/SystemSoundRig.hpp"
#import <XCTest/XCTest.h>
#include <cmath>

namespace {
using State = rb::AppleAudioState;
using AudioEvent = rb::detail::AppleAudioLifecycle::Event;

// Run the production event handler and engine queue pass separately so a
// notification can land at an exact point in a device call, without sleeping.
struct AudioRig {
    rb::AppleAudioStatus status = std::make_shared<std::atomic<State>>(State::ready);
    rb::detail::AppleAudioLifecycle lifecycle{status};
    std::string calls; // P = pause, A = activate the session, S = start the engine.
    bool activateOK = true, startOK = true;
    std::function<void()> onActivate, onPrepare, onStart;

    bool drain() {
        return lifecycle.apply([&] { calls += 'P'; },
                               [&] {
                                   calls += 'A';
                                   if (onActivate)
                                       onActivate();
                                   return activateOK;
                               },
                               [&] {
                                   if (onPrepare)
                                       onPrepare();
                               },
                               [&] {
                                   calls += 'S';
                                   if (onStart)
                                       onStart();
                                   return startOK;
                               });
    }
    bool send(AudioEvent event) {
        return !lifecycle.notify(event) || drain();
    }
};
} // namespace

@interface RBSystemSoundTests : XCTestCase
@end
@implementation RBSystemSoundTests
- (void)testOpenWaitsForActivityAndInterruptionEnd {
    AudioRig unknown;
    XCTAssertTrue(unknown.send(AudioEvent::open));
    XCTAssertTrue(unknown.status->load() == State::suspended && unknown.calls.empty());
    unknown.send(AudioEvent::initiallyActive);
    XCTAssertTrue(unknown.status->load() == State::ready && unknown.calls == "AS");

    AudioRig rig;
    rig.send(AudioEvent::inactive);
    rig.send(AudioEvent::initiallyActive); // Stale main-queue snapshot.
    XCTAssertTrue(rig.status->load() == State::suspended);
    rig.send(AudioEvent::began);
    XCTAssertTrue(rig.send(AudioEvent::open));
    XCTAssertTrue(rig.status->load() == State::suspended && rig.calls.empty());
    rig.send(AudioEvent::active);
    XCTAssertTrue(rig.status->load() == State::suspended);
    XCTAssertTrue(rig.calls.empty());
    rig.send(AudioEvent::ended);
    XCTAssertTrue(rig.status->load() == State::ready);
    rig.calls.clear();
    rig.send(AudioEvent::began);
    XCTAssertTrue(rig.calls == "P" && rig.status->load() == State::suspended);
    rig.send(AudioEvent::inactive);
    rig.send(AudioEvent::ended);
    XCTAssertTrue(rig.status->load() == State::suspended);
    XCTAssertTrue(rig.calls == "P");
    rig.calls.clear();
    rig.send(AudioEvent::active);
    rig.send(AudioEvent::active);
    rig.send(AudioEvent::ended);
    XCTAssertTrue(rig.calls == "AS" && rig.status->load() == State::ready);
}

- (void)testNoResumeRequiresLaterActivation {
    AudioRig early;
    early.send(AudioEvent::began);
    early.send(AudioEvent::endedWithoutResume);
    early.send(AudioEvent::open);
    early.send(AudioEvent::initiallyActive); // A snapshot is not a user activation.
    XCTAssertTrue(early.status->load() == State::resumeRequired && early.calls.empty());

    AudioRig rig;
    rig.send(AudioEvent::initiallyActive);
    rig.send(AudioEvent::open);
    rig.send(AudioEvent::began);
    rig.send(AudioEvent::endedWithoutResume);
    rig.send(AudioEvent::ended); // A duplicate end cannot grant permission.
    XCTAssertTrue(rig.status->load() == State::resumeRequired && rig.calls == "ASP");
    rig.send(AudioEvent::inactive);
    XCTAssertTrue(rig.status->load() == State::suspended);
    rig.calls.clear();
    rig.send(AudioEvent::active);
    XCTAssertTrue(rig.status->load() == State::ready && rig.calls == "AS");

    rig.send(AudioEvent::inactive);
    rig.send(AudioEvent::began);
    rig.send(AudioEvent::endedWithoutResume);
    XCTAssertTrue(rig.status->load() == State::suspended);
    rig.send(AudioEvent::active);
    XCTAssertTrue(rig.status->load() == State::ready);
}

- (void)testActivationAndEngineFailures {
    for (bool activationFails : {true, false}) {
        AudioRig rig;
        rig.send(AudioEvent::initiallyActive);
        rig.send(AudioEvent::open);
        rig.send(AudioEvent::inactive);
        rig.calls.clear();
        rig.activateOK = !activationFails;
        rig.startOK = false;
        XCTAssertFalse(rig.send(AudioEvent::active));
        XCTAssertTrue(rig.calls == (activationFails ? "A" : "AS"));
        XCTAssertTrue(rig.status->load() == State::restartFailed);
        rig.send(AudioEvent::close);
        rig.send(AudioEvent::active);
        XCTAssertTrue(rig.status->load() == State::restartFailed);
    }
    AudioRig cold;
    cold.send(AudioEvent::initiallyActive);
    cold.startOK = false;
    XCTAssertFalse(cold.send(AudioEvent::open));
    XCTAssertTrue(cold.status->load() == State::restartFailed);
}

- (void)testSuspensionDuringStartInvalidatesItsResult {
    AudioRig rig;
    rig.send(AudioEvent::initiallyActive);
    rig.onActivate = [&] { rig.lifecycle.notify(AudioEvent::inactive); };
    XCTAssertTrue(rig.send(AudioEvent::open));
    XCTAssertTrue(rig.calls == "A" && rig.status->load() == State::suspended);
    rig.onActivate = {};
    rig.onStart = [&] { rig.lifecycle.notify(AudioEvent::began); };
    rig.startOK = false;
    XCTAssertTrue(rig.send(AudioEvent::active));
    XCTAssertTrue(rig.calls == "APAS" && rig.status->load() == State::suspended);
    rig.onStart = {};
    rig.startOK = true;
    rig.send(AudioEvent::ended);
    XCTAssertTrue(rig.calls == "APASPAS" && rig.status->load() == State::ready);
}

- (void)testInterruptionDuringGraphPreparationSkipsStart {
    AudioRig rig;
    rig.send(AudioEvent::initiallyActive);
    rig.onPrepare = [&] { rig.lifecycle.notify(AudioEvent::began); };
    XCTAssertTrue(rig.send(AudioEvent::open));
    XCTAssertTrue(rig.calls == "A" && rig.status->load() == State::suspended);
    rig.onPrepare = {};
    rig.send(AudioEvent::endedWithoutResume);
    XCTAssertTrue(rig.status->load() == State::resumeRequired);
    rig.send(AudioEvent::active);
    XCTAssertTrue(rig.calls == "APAS" && rig.status->load() == State::ready);
}

- (void)testRapidResignAndActivateDuringSuccessfulStart {
    AudioRig rig;
    rig.send(AudioEvent::initiallyActive);
    rig.onStart = [&] {
        rig.lifecycle.notify(AudioEvent::inactive);
        rig.lifecycle.notify(AudioEvent::active);
    };
    XCTAssertTrue(rig.send(AudioEvent::open));
    XCTAssertTrue(rig.status->load() == State::suspended);
    rig.onStart = {};
    XCTAssertTrue(rig.drain());
    XCTAssertTrue(rig.drain()); // The second queued notification has no work left.
    XCTAssertTrue(rig.status->load() == State::ready && rig.calls == "ASPAS");
}

- (void)testCloseWinsAgainstQueuedAndInFlightRestarts {
    AudioRig next;
    next.send(AudioEvent::initiallyActive);
    next.send(AudioEvent::open);
    for (bool queued : {true, false}) {
        AudioRig old;
        old.send(AudioEvent::initiallyInactive);
        old.send(AudioEvent::open);
        old.lifecycle.notify(AudioEvent::active);
        if (queued)
            old.send(AudioEvent::close);
        else
            old.onStart = [&] { old.send(AudioEvent::close); };
        XCTAssertFalse(old.drain());
        old.send(AudioEvent::inactive);
        old.send(AudioEvent::active);
        old.send(AudioEvent::close);
        XCTAssertTrue(old.calls == (queued ? "" : "AS"));
        XCTAssertTrue(old.status->load() == State::suspended);
        XCTAssertTrue(next.calls == "AS" && next.status->load() == State::ready);
    }
}

- (void)testSuspendedPullSilencesBothChannelsAndHoldsClock {
    rb::OriginalSoundSource source;
    AudioRig rig;
    rig.send(AudioEvent::initiallyActive);
    rig.send(AudioEvent::open);
    float left[2] = {1, 2}, right[2] = {3, 4};
    rig.lifecycle.notify(AudioEvent::began); // Engine pause is still queued.
    XCTAssertFalse(rb::detail::renderAppleAudio(source, rig.status, left, right, 2));
    XCTAssertTrue(!left[0] && !left[1] && !right[0] && !right[1]);
    XCTAssertEqual(source.samplePosition(), 0ull);
    rig.send(AudioEvent::ended);
    XCTAssertTrue(rig.calls == "ASPAS");
    rb::detail::renderAppleAudio(source, rig.status, left, right, 2);
    XCTAssertEqual(source.samplePosition(), 2ull);
}

- (void)testOfflineSoundBankAndStereoRender {
    NSURL *root = [[NSURL fileURLWithPath:NSTemporaryDirectory()
                              isDirectory:YES] URLByAppendingPathComponent:NSUUID.UUID.UUIDString
                                                               isDirectory:YES];
    try {
        const std::filesystem::path path(root.fileSystemRepresentation);
        rb::test::SoundFixture::install(path);
        rb::test::SystemSoundRig rig(path);
        AVAudioEngine *engine = [AVAudioEngine new];
        AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100
                                                                               channels:2];
        NSError *error = nil;
        XCTAssertTrue([engine enableManualRenderingMode:AVAudioEngineManualRenderingModeOffline
                                                 format:format
                                      maximumFrameCount:512
                                                  error:&error],
                      @"%@", error);
        rb::OriginalSystemSound sound;
        auto live = std::make_shared<std::atomic<State>>(State::suspended);
        sound.start(rb::test::SoundFixture::table(), rig.files.registry(), rig.tasks,
                    rb::appleGameAudio(engine, live));
        XCTAssertTrue(live->load() == State::suspended);
        XCTAssertTrue(engine.running && sound.state().taskRunning);
        XCTAssertEqual(sound.state().loaded, 234u);
        auto buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:512];
        const auto pull = [&]() {
            NSError *renderError = nil;
            AVAudioEngineManualRenderingStatus status = [engine renderOffline:512
                                                                     toBuffer:buffer
                                                                        error:&renderError];
            XCTAssertEqual(status, AVAudioEngineManualRenderingStatusSuccess, @"%@", renderError);
            XCTAssertEqual(buffer.frameLength, 512u);
        };
        pull();
        XCTAssertEqual(buffer.floatChannelData[0][0], 0.f);
        // Trigger a 150 ms effect through the actual id/variation dispatcher.
        XCTAssertEqual(sound.play(8192 + 4 * 80), 234);
        const auto expected = 0.25f * std::pow(10.f, sound.effect(4).attenuation / 2000.f);
        pull();
        XCTAssertEqualWithAccuracy(buffer.floatChannelData[0][127], expected, 0.00001f);
        XCTAssertEqualWithAccuracy(buffer.floatChannelData[1][127], -expected, 0.00001f);
        XCTAssertEqual(sound.setEffectVolume(4, 0), 0);
        pull();
        XCTAssertEqualWithAccuracy(buffer.floatChannelData[0][127], 0.f, 0.00001f);
        XCTAssertEqualWithAccuracy(buffer.floatChannelData[1][127], 0.f, 0.00001f);
        XCTAssertEqual(engine.manualRenderingSampleTime, 1536ll);
        sound.stop();
        XCTAssertTrue(live->load() == State::suspended);
        XCTAssertFalse(engine.running || sound.state().taskRunning);
        XCTAssertEqual(rig.tasks.freeCount(), 4u);
    } catch (const std::exception &e) {
        XCTFail(@"AVAudioEngine system bank: %s", e.what());
    }
    [NSFileManager.defaultManager removeItemAtURL:root error:nil];
}
@end
