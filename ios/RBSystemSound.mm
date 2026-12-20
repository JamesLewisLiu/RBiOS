#import "RBSystemSound.hpp"
#import <UIKit/UIKit.h>

// AVAudioSession is not the cabinet's WinMM speaker control. No hardware
// volume changes and no microphone or recording session are requested.
@interface RBGameAudioSession : NSObject
- (BOOL)start:(AVAudioEngine *)engine;
- (void)close;
@end
@implementation RBGameAudioSession {
    AVAudioEngine *_engine;
    BOOL _inactive;
    BOOL _interrupted;
    BOOL _ownsSession;
}
- (BOOL)start:(AVAudioEngine *)engine {
    @synchronized(self) {
        _engine = engine;
        AVAudioSession *session = AVAudioSession.sharedInstance;
        NSError *error = nil;
        if (![session setCategory:AVAudioSessionCategoryPlayback
                             mode:AVAudioSessionModeDefault
                          options:0
                            error:&error] ||
            ![session setActive:YES error:&error])
            return NO;
        _ownsSession = YES;
        NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
        [center addObserver:self
                   selector:@selector(pause:)
                       name:UIApplicationWillResignActiveNotification
                     object:nil];
        [center addObserver:self
                   selector:@selector(resume:)
                       name:UIApplicationDidBecomeActiveNotification
                     object:nil];
        [center addObserver:self
                   selector:@selector(interruption:)
                       name:AVAudioSessionInterruptionNotification
                     object:session];
        return YES;
    }
}
- (void)pause:(NSNotification *)notification {
    @synchronized(self) {
        _inactive = YES;
        [_engine pause];
    }
}
- (void)resume:(NSNotification *)notification {
    @synchronized(self) {
        _inactive = NO;
        [self restart];
    }
}
- (void)interruption:(NSNotification *)notification {
    @synchronized(self) {
        _interrupted = [notification.userInfo[AVAudioSessionInterruptionTypeKey]
                           unsignedIntegerValue] == AVAudioSessionInterruptionTypeBegan;
        if (_interrupted)
            [_engine pause];
        else if ([notification.userInfo[AVAudioSessionInterruptionOptionKey] unsignedIntegerValue] &
                 AVAudioSessionInterruptionOptionShouldResume)
            [self restart];
    }
}
- (void)restart {
    if (!_engine || _engine.running || _inactive || _interrupted)
        return;
    NSError *error = nil;
    if (![AVAudioSession.sharedInstance setActive:YES error:&error] ||
        ![_engine startAndReturnError:&error])
        NSLog(@"System audio restart failed: %ld", (long)error.code);
}
- (void)close {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    @synchronized(self) {
        [_engine stop];
        _engine = nil;
        if (_ownsSession) {
            [AVAudioSession.sharedInstance
                  setActive:NO
                withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation
                      error:nil];
            _ownsSession = NO;
        }
    }
}
@end

namespace rb {
namespace {
class AppleGameAudio final : public OriginalSoundOutput {
    AVAudioEngine *engine_;
    AVAudioSourceNode *node_;
    RBGameAudioSession *session_;
    bool manual_;

  public:
    explicit AppleGameAudio(AVAudioEngine *engine) : engine_(engine), manual_(engine != nil) {}
    ~AppleGameAudio() override {
        close();
    }
    bool open(std::shared_ptr<OriginalSoundSource> source) override {
        @autoreleasepool {
            if (!source || node_)
                return false;
            if (manual_) {
                if (![engine_ isInManualRenderingMode] || engine_.running)
                    return false;
            } else {
                engine_ = [AVAudioEngine new];
                session_ = [RBGameAudioSession new];
                if (![session_ start:engine_])
                    return false;
            }
            AVAudioFormat *format =
                [[AVAudioFormat alloc] initStandardFormatWithSampleRate:OriginalSoundSource::rate
                                                               channels:2];
            // The source owns only immutable samples and atomics. It never
            // holds an Objective-C device or a borrowed game-owner pointer.
            node_ = [[AVAudioSourceNode alloc]
                initWithFormat:format
                   renderBlock:^OSStatus(BOOL *silence, const AudioTimeStamp *time,
                                         AVAudioFrameCount frames, AudioBufferList *out) {
                     if (!out || out->mNumberBuffers != 2)
                         return -50;
                     for (unsigned i = 0; i < 2; ++i) {
                         const auto &b = out->mBuffers[i];
                         if (!b.mData || b.mNumberChannels != 1 ||
                             b.mDataByteSize < frames * sizeof(float))
                             return -50;
                     }
                     const bool active =
                         source->render(static_cast<float *>(out->mBuffers[0].mData),
                                        static_cast<float *>(out->mBuffers[1].mData), frames);
                     *silence = active ? NO : YES;
                     return 0;
                   }];
            if (!node_)
                return false;
            [engine_ attachNode:node_];
            [engine_ connect:node_ to:engine_.mainMixerNode format:format];
            [engine_ prepare];
            NSError *error = nil;
            return [engine_ startAndReturnError:&error];
        }
    }
    void close() noexcept override {
        @autoreleasepool {
            if (session_)
                [session_ close];
            else if (node_)
                [engine_ stop];
            if (node_)
                [engine_ detachNode:node_];
            node_ = nil;
            session_ = nil;
            engine_ = nil;
        }
    }
};
} // namespace
std::shared_ptr<OriginalSoundOutput> appleGameAudio(AVAudioEngine *manualEngine) {
    return std::make_shared<AppleGameAudio>(manualEngine);
}
} // namespace rb
