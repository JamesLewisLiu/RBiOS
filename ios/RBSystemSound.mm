#import "RBSystemSound.hpp"
#import <UIKit/UIKit.h>
#include <algorithm>

namespace rb::detail {
static_assert(std::atomic<AppleAudioState>::is_always_lock_free);

bool renderAppleAudio(OriginalSoundSource &source, const AppleAudioStatus &status, float *left,
                      float *right, uint32_t frames) noexcept {
    // Cover pulls until pause takes effect without consuming samples.
    if (status && status->load() != AppleAudioState::ready) {
        std::fill_n(left, frames, 0.f);
        std::fill_n(right, frames, 0.f);
        return false;
    }
    return source.render(left, right, frames);
}

bool AppleAudioLifecycle::notify(Event event) {
    std::lock_guard<std::mutex> lock(gate_);
    if (closed_)
        return false;
    const bool wasAllowed = open_ && active_ && !interrupted_ && !needsActivation_;
    switch (event) {
    case Event::initiallyActive:
    case Event::initiallyInactive:
        if (observedActivity_)
            return false;
        observedActivity_ = true;
        active_ = event == Event::initiallyActive;
        break;
    case Event::active:
        observedActivity_ = true;
        if (active_ && !needsActivation_)
            return false;
        active_ = true;
        needsActivation_ = false;
        break;
    case Event::inactive:
        observedActivity_ = true;
        active_ = false;
        break;
    case Event::began:
        interrupted_ = true;
        break;
    case Event::ended:
    case Event::endedWithoutResume:
        if (!interrupted_)
            return false;
        interrupted_ = false;
        if (event == Event::endedWithoutResume)
            needsActivation_ = true;
        break;
    case Event::open:
        if (open_)
            return false;
        open_ = true;
        break;
    case Event::close:
        closed_ = true;
        // Keep an actionable failure available to the launcher after teardown.
        if (open_ && status_->load() == AppleAudioState::ready)
            status_->store(AppleAudioState::suspended);
        return false;
    }
    const bool available = active_ && !interrupted_;
    startPending_ = open_ && available && !needsActivation_;
    if (wasAllowed && !startPending_)
        pausePending_ = true;
    if (available && needsActivation_)
        status_->store(AppleAudioState::resumeRequired);
    else if (open_ || !available)
        status_->store(AppleAudioState::suspended);
    else
        status_->store(AppleAudioState::ready);
    return event == Event::open || pausePending_ || startPending_;
}

bool AppleAudioLifecycle::apply(const std::function<void()> &pause,
                                const std::function<bool()> &activate,
                                const std::function<void()> &prepare,
                                const std::function<bool()> &start) {
    std::unique_lock<std::mutex> lock(gate_);
    if (closed_)
        return false;
    // Never call the device under the notification lock. Even a rapid
    // suspend/resume pair must pause before the next start.
    if (std::exchange(pausePending_, false)) {
        lock.unlock();
        pause();
        lock.lock();
    }
    if (closed_ || pausePending_ || !std::exchange(startPending_, false))
        return !closed_;
    const auto current = [this] {
        std::lock_guard<std::mutex> lock(gate_);
        return !closed_ && !pausePending_;
    };
    lock.unlock();
    bool ok = false;
    if (activate() && current()) {
        prepare();
        ok = current() && start();
    }
    // A new suspension invalidates any result, including a late failure.
    lock.lock();
    if (closed_ || pausePending_)
        return !closed_;
    status_->store(ok ? AppleAudioState::ready : AppleAudioState::restartFailed);
    return ok;
}
} // namespace rb::detail

using Lifecycle = rb::detail::AppleAudioLifecycle;
using AudioEvent = Lifecycle::Event;

static bool startEngine(AVAudioEngine *engine) {
    NSError *error = nil;
    return [engine startAndReturnError:&error];
}

// AVAudioSession is process-wide. Serialize its ownership with the engine
// calls so an old run cannot deactivate a newer one during overlapping cleanup.
static dispatch_queue_t audioQueue() {
    static dispatch_queue_t queue =
        dispatch_queue_create("org.rbios.game.audio", DISPATCH_QUEUE_SERIAL);
    return queue;
}
static unsigned sessionOwners = 0; // Accessed only on audioQueue().

// AVAudioSession is not the cabinet's WinMM speaker control. No hardware
// volume changes and no microphone or recording session are requested.
@interface RBGameAudioSession : NSObject
- (instancetype)initWithStatus:(rb::AppleAudioStatus)status;
- (void)notify:(AudioEvent)event;
- (BOOL)open:(AVAudioEngine *)engine prepare:(const std::function<void()> &)prepare;
- (void)close;
@end
@implementation RBGameAudioSession {
    AVAudioEngine *_engine;
    std::unique_ptr<Lifecycle> _lifecycle;
    std::function<void()> _prepare;
    BOOL _ownsSession;
}
- (instancetype)initWithStatus:(rb::AppleAudioStatus)status {
    if ((self = [super init])) {
        _lifecycle = std::make_unique<Lifecycle>(std::move(status));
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
                     object:AVAudioSession.sharedInstance];
        // The launcher may be joined by the main thread. Never wait for UIKit.
        // Observe from construction so changes during bank startup are retained.
        __weak RBGameAudioSession *weakSelf = self;
        dispatch_async(dispatch_get_main_queue(), ^{
          const bool active =
              UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
          [weakSelf notify:active ? AudioEvent::initiallyActive : AudioEvent::initiallyInactive];
        });
    }
    return self;
}
- (BOOL)activate {
    AVAudioSession *session = AVAudioSession.sharedInstance;
    NSError *error = nil;
    if ((!sessionOwners && ![session setCategory:AVAudioSessionCategoryPlayback
                                            mode:AVAudioSessionModeDefault
                                         options:0
                                           error:&error]) ||
        ![session setActive:YES error:&error])
        return NO;
    if (!_ownsSession) {
        ++sessionOwners;
        _ownsSession = YES;
    }
    return YES;
}
- (BOOL)apply {
    AVAudioEngine *engine = _engine;
    return _lifecycle->apply([engine] { [engine pause]; }, [self] { return [self activate]; },
                             _prepare, [engine] { return startEngine(engine); });
}
- (BOOL)open:(AVAudioEngine *)engine prepare:(const std::function<void()> &)prepare {
    __block BOOL ok = NO;
    dispatch_sync(audioQueue(), ^{
      self->_engine = engine;
      self->_prepare = prepare;
      ok = self->_lifecycle->notify(AudioEvent::open) && [self apply];
    });
    return ok;
}
- (void)notify:(AudioEvent)event {
    if (_lifecycle->notify(event))
        dispatch_async(audioQueue(), ^{
          [self apply];
        });
}
- (void)pause:(NSNotification *)notification {
    [self notify:AudioEvent::inactive];
}
- (void)resume:(NSNotification *)notification {
    [self notify:AudioEvent::active];
}
- (void)interruption:(NSNotification *)notification {
    NSNumber *type = notification.userInfo[AVAudioSessionInterruptionTypeKey];
    if (!type)
        return;
    if (type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan)
        [self notify:AudioEvent::began];
    else if (type.unsignedIntegerValue == AVAudioSessionInterruptionTypeEnded) {
        const auto options =
            [notification.userInfo[AVAudioSessionInterruptionOptionKey] unsignedIntegerValue];
        [self notify:options & AVAudioSessionInterruptionOptionShouldResume
                         ? AudioEvent::ended
                         : AudioEvent::endedWithoutResume];
    }
}
- (void)close {
    _lifecycle->notify(AudioEvent::close);
    [NSNotificationCenter.defaultCenter removeObserver:self];
    // Drain in-flight starts before the owner detaches its node. The private
    // queue never waits for the game thread or the main queue.
    dispatch_sync(audioQueue(), ^{
      [self->_engine stop];
      self->_prepare = {};
      self->_engine = nil;
      if (self->_ownsSession && --sessionOwners == 0) {
          [AVAudioSession.sharedInstance
                setActive:NO
              withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation
                    error:nil];
      }
      self->_ownsSession = NO;
    });
}
@end

namespace rb {
namespace {
class AppleGameAudio final : public OriginalSoundOutput {
    std::mutex owner_;
    AVAudioEngine *engine_;
    AVAudioSourceNode *node_;
    RBGameAudioSession *session_;
    AppleAudioStatus status_;

  public:
    AppleGameAudio(AVAudioEngine *engine, AppleAudioStatus status) : engine_(engine) {
        if (!engine) {
            status_ = status
                          ? std::move(status)
                          : std::make_shared<std::atomic<AppleAudioState>>(AppleAudioState::ready);
            session_ = [[RBGameAudioSession alloc] initWithStatus:status_];
        }
    }
    ~AppleGameAudio() override {
        close();
    }
    bool open(std::shared_ptr<OriginalSoundSource> source) override {
        @autoreleasepool {
            std::lock_guard<std::mutex> lock(owner_);
            if (!source || node_)
                return false;
            if (session_)
                engine_ = [AVAudioEngine new];
            else if (![engine_ isInManualRenderingMode] || engine_.running)
                return false;
            AVAudioFormat *format =
                [[AVAudioFormat alloc] initStandardFormatWithSampleRate:OriginalSoundSource::rate
                                                               channels:2];
            // The source owns only immutable samples and atomics. It never
            // holds an Objective-C device or a borrowed game-owner pointer.
            const auto status = status_;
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
                     auto *left = static_cast<float *>(out->mBuffers[0].mData);
                     auto *right = static_cast<float *>(out->mBuffers[1].mData);
                     const bool active =
                         detail::renderAppleAudio(*source, status, left, right, frames);
                     *silence = active ? NO : YES;
                     return 0;
                   }];
            if (!node_)
                return false;
            // Resolve the hardware graph only after a successful activation.
            // Capture the graph, never the output owner, for a deferred start.
            const auto prepare = [engine = engine_, node = node_, format]() {
                if (!node.engine) {
                    [engine attachNode:node];
                    [engine connect:node to:engine.mainMixerNode format:format];
                }
                [engine prepare];
            };
            if (session_)
                return [session_ open:engine_ prepare:prepare];
            prepare();
            return startEngine(engine_);
        }
    }
    void close() noexcept override {
        @autoreleasepool {
            std::lock_guard<std::mutex> lock(owner_);
            if (session_)
                [session_ close];
            else if (node_)
                [engine_ stop];
            if (node_.engine)
                [engine_ detachNode:node_];
            node_ = nil;
            session_ = nil;
            engine_ = nil;
        }
    }
};
} // namespace
std::shared_ptr<OriginalSoundOutput> appleGameAudio(AVAudioEngine *manualEngine,
                                                    AppleAudioStatus status) {
    return std::make_shared<AppleGameAudio>(manualEngine, std::move(status));
}
} // namespace rb
