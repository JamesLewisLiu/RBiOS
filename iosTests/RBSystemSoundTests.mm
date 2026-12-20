#import "../ios/RBSystemSound.hpp"
#include "../tests/SystemSoundRig.hpp"
#import <XCTest/XCTest.h>
#include <cmath>

@interface RBSystemSoundTests : XCTestCase
@end
@implementation RBSystemSoundTests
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
        sound.start(rb::test::SoundFixture::table(), rig.files.registry(), rig.tasks,
                    rb::appleGameAudio(engine));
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
        XCTAssertFalse(engine.running || sound.state().taskRunning);
        XCTAssertEqual(rig.tasks.freeCount(), 4u);
    } catch (const std::exception &e) {
        XCTFail(@"AVAudioEngine system bank: %s", e.what());
    }
    [NSFileManager.defaultManager removeItemAtURL:root error:nil];
}
@end
