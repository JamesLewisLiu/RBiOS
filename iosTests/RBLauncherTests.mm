#import <XCTest/XCTest.h>
#import <QuartzCore/CAMetalLayer.h>
#import "../ios/RBBridge.h"
#include "../ios/RBLauncherPlatform.hpp"
#include "../tests/ResidentFixture.hpp"
#include "../tests/SoundFixture.hpp"
#include "../tests/WordFilterFixture.hpp"
#include "../tests/FontFixture.hpp"
#include "../tests/TestMainRig.hpp"
#include "../ios/RBGameFonts.hpp"
#include "../ios/RBSystemSound.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeRuntime.hpp"
#include "rb/Ea3Bookkeeping.hpp"
#include <algorithm>
#include <chrono>
#include <thread>
#include <sstream>
#include <string_view>

@interface RBLauncherTests : XCTestCase
@end

@implementation RBLauncherTests
- (void)testOriginalWordFilter {
    try {
        rb::OriginalWordFilter words;
        const auto removals = rb::test::WordFilterFixture::removals();
        auto data = rb::test::WordFilterFixture::file();
        XCTAssertTrue(words.loadBytes(data, removals));
        XCTAssertTrue(words.matches("R" + removals.front() + "aNk"));
        XCTAssertFalse(words.matches("ranks"));
        XCTAssertTrue(words.matches("SAMPLE123"));
        XCTAssertTrue(words.matches("start2"));
        XCTAssertTrue(words.matches("theend"));
        XCTAssertFalse(words.matches("endpoint"));
        XCTAssertTrue(words.normalize("\x82\x50\x82\x60\x83\x40") == "1a\x82\x9f");
        data.back() ^= 1;
        XCTAssertFalse(words.loadBytes(data, removals));
        XCTAssertTrue(words.state().result == rb::OriginalWordFilter::Result::checksum);
        XCTAssertEqual(words.state().counts[6],29u);
    } catch (const std::exception &error) {
        XCTFail(@"Original word filter: %s",error.what());
    }
}
- (void)testAppleTlsPeerPreparation {
    try {
        auto provider = rb::appleLauncherPlatform().makeTls();
        auto peer = provider->prepare("launcher.invalid",443);
        XCTAssertTrue(bool(peer));
        peer->cancel(); peer->cancel();
    } catch (const std::exception &e) {
        XCTFail(@"Offline TLS peer: %s",e.what());
    }
}

- (void)testGameDisplayWaitsForAudioAndCancelsWhileSuspended {
    using State = rb::AppleAudioState;
    XCTestExpectation *done = [self expectationWithDescription:@"Recover the same native input lease"];
    auto status = std::make_shared<std::atomic<State>>(State::ready);
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    dispatch_async(dispatch_queue_create("rb.tests.display.activity", DISPATCH_QUEUE_SERIAL), ^{
        @autoreleasepool {
            __block UIWindow *window = nil;
            __block RBOriginalDisplay *host = nil;
            __block unsigned attachments = 0;
            dispatch_sync(dispatch_get_main_queue(), ^{
                window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
                window.rootViewController = [UIViewController new];
                window.hidden = NO;
                UIView *view = window.rootViewController.view;
                host = [[RBOriginalDisplay alloc] initWithFrame:view.bounds];
                host.onCabinetAttach = ^(RBCabinetControls *controls) {
                    XCTAssertTrue(controls.active && NSThread.isMainThread);
                    ++attachments;
                };
                [view addSubview:host];
                [view layoutIfNeeded];
            });
            try {
                auto gpu = rb::appleGameDisplay(host,cancel,{},status);
                const auto port = gpu->controls();
                port->enableNativeInput();
                const auto setup = rb::OriginalDeviceSetup::prepare(true,0);
                if (!gpu->openWindow(rb::OriginalWindow::forMode(0)) || !gpu->openGraphics() ||
                    !gpu->createDevice(setup,rb::OriginalDeviceSetup::attempts[0]))
                    throw rb::Error("Cannot create game surface");
                gpu->clearAndPresent(setup);
                gpu->createTargets(setup);
                gpu->bindApplication();
                XCTAssertTrue(gpu->pollGameEvents());
                XCTAssertTrue(port->set(rb::CabinetControls::Key::test,true));
                XCTAssertTrue(port->beginContact(1,300,640));
                XCTAssertEqual(port->sample().keys,1u);
                __block int suspensions = 0;
                dispatch_sync(dispatch_get_main_queue(), ^{
                    __weak RBOriginalDisplay *display = host;
                    XCTAssertTrue([host.cabinetControls.inputSummary containsString:@"TEST at poll 1"]);
                    host.onCabinetDetach = ^{
                        ++suspensions;
                        XCTAssertFalse(display.cabinetControls.active);
                        XCTAssertFalse([display.cabinetControls sendKey:RBCabinetKeyService down:YES]);
                        XCTAssertFalse(port->nativeState().attached);
                        // Enqueue resume behind the poll that observed suspension.
                        if (suspensions == 1)
                            dispatch_async(dispatch_get_main_queue(), ^{ status->store(State::ready); });
                    };
                });
                status->store(State::suspended);
                XCTAssertTrue(gpu->pollGameEvents());
                XCTAssertTrue(port->nativeState().attached);
                const auto first = port->sample();
                XCTAssertEqual(first.keys,0u);
                XCTAssertFalse(first.contacts[0].active);
                for (auto failure : {State::restartFailed,State::resumeRequired}) {
                    status->store(failure);
                    try {
                        gpu->pollGameEvents();
                        XCTFail(@"Audio failure should leave an actionable diagnostic");
                    } catch (const rb::Error &error) {
                        XCTAssertTrue(std::string(error.what()).find("Retry") != std::string::npos);
                    }
                    status->store(State::ready);
                    XCTAssertTrue(gpu->pollGameEvents());
                }
                dispatch_sync(dispatch_get_main_queue(), ^{
                    XCTAssertEqual(suspensions,3);
                    XCTAssertEqual(attachments,4u);
                    XCTAssertTrue([host.cabinetControls sendKey:RBCabinetKeyTest down:YES]);
                    XCTAssertTrue([host.cabinetControls sendKey:RBCabinetKeyService down:YES]);
                    XCTAssertEqual(port->sample().keys,3u);
                    XCTAssertTrue([host.cabinetControls sendKey:RBCabinetKeyTest down:NO]);
                    XCTAssertEqual(port->sample().keys,2u);
                    XCTAssertTrue([host.cabinetControls sendKey:RBCabinetKeyService down:NO]);
                    XCTAssertEqual(port->sample().keys,0u);
                    host.onCabinetDetach = ^{ cancel->store(true); };
                });
                status->store(State::suspended);
                try {
                    gpu->pollGameEvents();
                    XCTFail(@"Suspended display must accept shutdown");
                } catch (const rb::Error &) {
                    XCTAssertTrue(cancel->load());
                }
                gpu->close();
                XCTAssertFalse(port->active());
            } catch (const std::exception &error) {
                XCTFail(@"Display activity: %s",error.what());
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                host.onCabinetDetach = nil;
                window.hidden = YES;
                [done fulfill];
            });
        }
    });
    [self waitForExpectationsWithTimeout:20 handler:nil];
    cancel->store(true);
}

- (void)testMainTestOwnerOnMetal {
    [self exerciseTestDisplay:NO soundOptions:NO];
}

- (void)testTestFlowOnMetal {
    [self exerciseTestDisplay:YES soundOptions:NO];
}

- (void)testSoundOptionsOnMetal {
    [self exerciseTestDisplay:YES soundOptions:YES];
}

- (void)exerciseTestDisplay:(BOOL)flow soundOptions:(BOOL)soundOptions {
    // Isolate either the page or a TEST parent and its dispatcher. Neither
    // fixture changes startup or delivers a successful USB result.
    XCTestExpectation *done=[self expectationWithDescription:@"Main TEST service and rendering fixture"];
    dispatch_async(dispatch_queue_create("rb.tests.test-owner",DISPATCH_QUEUE_SERIAL), ^{
        @autoreleasepool {
            __block UIWindow *previous=nil;
            __block UIWindow *window=nil;
            __block RBOriginalDisplay *display=nil;
            dispatch_sync(dispatch_get_main_queue(), ^{
                for(UIWindow *candidate in UIApplication.sharedApplication.windows)
                    if(candidate.isKeyWindow)previous=candidate;
                window=[[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
                window.rootViewController=[UIViewController new];
                [window makeKeyAndVisible];
                UIView *host=window.rootViewController.view;
                display=[[RBOriginalDisplay alloc] initWithFrame:host.bounds];
                [host addSubview:display];
                [host layoutIfNeeded];
            });
            try {
                unsigned passes=0;
                auto gpu=rb::appleGameDisplay(display,std::make_shared<std::atomic<bool>>(false),
                    [&](const uint32_t *pixels){
                        const unsigned frameIndex=passes%49;
                        const unsigned tick=frameIndex>=21?frameIndex-12:frameIndex;
                        // The nested I/O sequence runs before the display checks.
                        const unsigned phase=tick>=20?tick-17:tick;
                        if(flow && !soundOptions && (tick<2 || tick==36)) {
                            if(!std::all_of(pixels,pixels+768*1360,[](uint32_t pixel){return pixel==0xff000000u;}))
                                throw rb::Error("Unexpected content in a TEST parent clear pass");
                            ++passes;
                            return;
                        }
                        auto hasInk=[&](int left,int top,int width,bool red){
                            for(int y=top;y<top+18;++y)for(int x=left;x<left+width;++x){
                                const auto p=pixels[y*768+x];
                                if((p&0xff0000u) && (red?!(p&0xffffu):bool(p&0xffu)))return true;
                            }
                            return false;
                        };
                        if (soundOptions) {
                            const unsigned item=passes%7;
                            const int row=item<5 ? int(item) : passes<7 ? 7 : 8;
                            const unsigned masks[]={15,3,3,15,15,19,19};
                            const unsigned enabled=passes==13 ? 28u : masks[item];
                            if (!hasInk(364,16,40,false) || !hasInk(70,70+18*row,32,true) ||
                                !hasInk(364,1218,40,false))
                                throw rb::Error("SOUND OPTIONS title, instruction or selection missing");
                            for (unsigned i=0;i<5;++i) {
                                const auto pixel=pixels[700*768+120+i*64];
                                if ((enabled&(1u<<i)) ? pixel!=0xff030201u : bool(pixel&0xffffffu))
                                    throw rb::Error("SOUND OPTIONS control mask mismatch");
                            }
                            if (passes==6 && !hasInk(364,1190,40,true))
                                throw rb::Error("Missing sound save notice");
                            if (passes==13 && (!hasInk(364,1176,40,false) || !hasInk(400,1194,32,true)))
                                throw rb::Error("Missing sound discard prompt or default choice");
                            ++passes;
                            return;
                        }
                        if(flow && frameIndex>=9 && frameIndex<=20) {
                            if(frameIndex>=11 && frameIndex<=17){
                                // The first navigation pulse is applied on the next update.
                                const int mode=frameIndex<=12?0:frameIndex<=14?1:2;
                                if(!hasInk(364,34,40,false) || !hasInk(70,70+18*mode,32,true))
                                    throw rb::Error("LAMP CHECK mode timing mismatch");
                                for(int j=0;j<15;++j){
                                    const bool enabled=mode==0 || j==0;
                                    if(!hasInk(444+45*(j%3),142+18*(j/3),32,enabled))
                                        throw rb::Error("LAMP CHECK requested indicator mismatch");
                                }
                            } else if(!hasInk(70,frameIndex>=19?70:88,32,true)) {
                                throw rb::Error("LAMP CHECK parent selection mismatch");
                            }
                            ++passes;
                            return;
                        }
                        if(flow && tick>=3 && tick<=19) {
                            const bool input=tick==6 || tick==7;
                            const bool output=tick>=13 && tick<=15;
                            const unsigned mask=input?0u:output?28u:19u;
                            if(!hasInk(364,16,40,false) || !hasInk(364,1218,40,false))
                                throw rb::Error("Missing I/O header or help");
                            if(input || output) {
                                const int y=output?88:70;
                                if(!hasInk(364,34,40,false) || !hasInk(70,y,32,false) ||
                                   !hasInk(460,y,32,false) || hasInk(460,y,32,true))
                                    throw rb::Error("I/O unavailable-driver row mismatch");
                            } else {
                                const int row=tick==9 || tick==10 || tick==17 || tick==18?5:
                                              tick==11 || tick==12 || tick==16?3:0;
                                if(!hasInk(70,70+row*18,32,true))
                                    throw rb::Error("I/O navigation or return selection mismatch");
                            }
                            for(unsigned i=0;i<5;++i) {
                                const auto pixel=pixels[700*768+120+i*64];
                                if((mask&(1u<<i))?pixel!=0xff030201u:bool(pixel&0xffffffu))
                                    throw rb::Error("I/O button visibility mismatch");
                            }
                            ++passes;
                            return;
                        }
                        if(flow && (phase==5 || phase==6 || phase==10 || phase==11)) {
                            if(!hasInk(364,16,40,false) || !hasInk(364,1218,40,false) ||
                               !hasInk(364,1236,40,false) || pixels[700*768+120]!=0xff000000u)
                                throw rb::Error("Display check text or hidden buttons differ");
                            if(phase<10){
                                if(pixels[0]!=0xff030201u || pixels[12*768+284]!=0xff000000u)
                                    throw rb::Error("SCREEN CHECK bitmap or panel missing");
                            } else {
                                constexpr uint32_t rgb[]={0x10000,0x10100,0x100,0x101,1,0x10001,0x10101};
                                for(unsigned row=0;row<7;++row)for(unsigned col=0;col<32;++col) {
                                    const uint32_t expected=0xff000000u | ((col*255/32)*rgb[row]);
                                    if(pixels[(96+22*row)*768+183+12*col]!=expected)
                                        throw rb::Error("COLOR CHECK ramp sample mismatch");
                                }
                                if(pixels[240*768+351]!=0xffffffffu || !hasInk(92,85,32,false) ||
                                   !hasInk(175,299,40,false) || !hasInk(178,244,36,false))
                                    throw rb::Error("COLOR CHECK labels, strip or line markers missing");
                            }
                            ++passes;
                            return;
                        }
                        constexpr int rowAt[]={0,0,0,1,1,0,0,1,2,2,0,0,2,1,1,0,0,17,17,0};
                        const int selectedY=flow?70+18*rowAt[phase]:(passes%4==0?70:88);
                        if(!hasInk(364,16,40,false) || !hasInk(364,1218,40,false) ||
                           !hasInk(70,selectedY,32,true))
                            throw rb::Error("Main TEST text layout or selection color did not reach Metal");
                        for(unsigned i=0;i<5;++i){
                            const uint32_t sample=pixels[700*768+120+i*64];
                            if((i==0 || i==1 || i==4)?sample!=0xff030201u:bool(sample&0xffffffu))
                                throw rb::Error("Unexpected main TEST sprite visibility");
                        }
                        ++passes;
                    });
                const auto setup=rb::OriginalDeviceSetup::prepare(true,0);
                if(!gpu->openWindow(rb::OriginalWindow::forMode(0)) || !gpu->openGraphics() ||
                   !gpu->createDevice(setup,rb::OriginalDeviceSetup::attempts[0]))throw rb::Error("TEST display unavailable");
                gpu->clearAndPresent(setup);gpu->createTargets(setup);gpu->bindApplication();
                const auto path=std::filesystem::path(NSTemporaryDirectory().fileSystemRepresentation)/NSUUID.UUID.UUIDString.UTF8String;
                const auto result=rb::test::TestMainRig::temporary(path,*gpu,rb::appleGameFonts(),
                    [&](const rb::BootFrame &frame){
                        // The inspector reads the scene target before the final screen blend.
                        // Exercise capture and reuse without changing the TEST pixel assertions.
                        auto submitted=frame;
                        submitted.captureTransition=passes==0;
                        submitted.transitionAlpha=passes==1 ? 128 : 0;
                        gpu->retainFrameSheets(submitted);
                        gpu->presentGameFrame(submitted);
                    },flow,soundOptions);
                XCTAssertEqual(result.frames,soundOptions?14u:flow?98u:8u);
                XCTAssertEqual(result.emptyFrames,flow && !soundOptions ? 6u : 0u);
                XCTAssertEqual(result.buttons,soundOptions?44u:flow?244u:24u);
                XCTAssertEqual(passes,result.frames);
                gpu->close();
            } catch(const std::exception &e){XCTFail(@"Isolated TEST display: %s",e.what());}
            dispatch_sync(dispatch_get_main_queue(), ^{
                XCTAssertFalse(display.applicationBound);
                window.hidden=YES;
                [previous makeKeyAndVisible];
            });
            [done fulfill];
        }
    });
    [self waitForExpectationsWithTimeout:120 handler:nil];
}

- (void)testOfflineLauncherThroughGameEntry {
    // Match OriginalBootViewController: never block the main run loop on
    // initialization, XML callbacks, the native worker handshake or teardown.
    XCTestExpectation *done = [self expectationWithDescription:@"Offline startup and restart"];
    dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,
                                                                         QOS_CLASS_USER_INITIATED,0);
    dispatch_async(dispatch_queue_create("rb.tests.original-startup",attr), ^{
        @autoreleasepool {
            [self exerciseLauncher];
            [done fulfill];
        }
    });
    [self waitForExpectationsWithTimeout:420 handler:nil];
}

- (void)exerciseLauncher {
    NSURL *base = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES]
                   URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *root = [base URLByAppendingPathComponent:@"root" isDirectory:YES];
    NSURL *backup = [base URLByAppendingPathComponent:@"backup" isDirectory:YES];
    NSFileManager *files = NSFileManager.defaultManager;
    NSError *error = nil;
    for (NSString *dir in @[@"prop/defaults", @"dev/nvram", @"dev/raw", @"dev/vfs/drive_e/up"]) {
        BOOL created = [files createDirectoryAtURL:[root URLByAppendingPathComponent:dir isDirectory:YES]
                       withIntermediateDirectories:YES attributes:nil error:&error];
        XCTAssertTrue(created, @"%@", error);
    }
    NSString *ea3 = @"<?xml version=\"1.0\" encoding=\"shift_jis\"?><ea3><network>"
                    @"<sz_xrpc_buf __type=\"u32\">102400</sz_xrpc_buf></network><id><pcbid>00</pcbid></id>"
                    @"<service><cardmng __type=\"u8\">1</cardmng><package __type=\"u8\">1</package></service>"
                    @"<client><nr_clients __type=\"u32\">2</nr_clients><nr_coinslot __type=\"u32\">3</nr_coinslot></client>"
                    @"<pos><coin><freeplay_ref>/coin/free</freeplay_ref><start>"
                    @"<type>consume</type><event>sample</event><player_ref>/coin/player</player_ref>"
                    @"<credit_ref>/coin/start</credit_ref></start></coin>"
                    @"<eacoin><start><type>consume</type><event>fixture.ec</event>"
                    @"<player_ref>/opt/eacoin/slot1/player</player_ref><price_ref>/opt/eacoin/game/nstart</price_ref>"
                    @"</start></eacoin></pos><eacoin><enable __type=\"u8\">1</enable>"
                    @"<control_ref>/opt/eacoin/enable</control_ref><nr_vslot __type=\"u32\">1</nr_vslot></eacoin>"
                    @"<soft><model __type=\"str\">MBR</model><dest>J</dest><spec>A</spec><rev>A</rev>"
                    @"<ext>2019121100</ext></soft><option><time __type=\"u64\">4294967296</time></option></ea3>";
    NSString *nvram = @"<ea3><pos><coin><mode_reflesia/></coin></pos>"
                      @"<option><apsmanager __type=\"u8\">0</apsmanager></option></ea3>";
    NSString *params = @"<addr __type=\"ip4\">192.0.2.1</addr><short_interval __type=\"u32\">1000</short_interval>"
                       @"<long_interval __type=\"u32\">5000</long_interval>";
    NSString *keepalive = [NSString stringWithFormat:@"<keepalive><server>%@</server><center>%@</center><router>%@</router></keepalive>",params,params,params];
    NSDictionary<NSString *,NSString *> *inputs = @{
        @"dev/nvram/keepalive.xml":keepalive,
        @"dev/nvram/coin.xml":@"<coin><free __type=\"u8\">0</free><player __type=\"u8\">1</player><start __type=\"u8\">1</start></coin>",
        @"share-config.xml":@"<share><nr_files __type=\"u16\">7</nr_files><nr_open __type=\"u16\">2</nr_open>"
            @"<fast_start __type=\"bool\">1</fast_start><pool_dir>/dev/raw/fscache</pool_dir></share>",
        @"prop/ea3-config.xml":ea3,
        @"prop/defaults/ea3-config.xml":nvram,
        @"prop/defaults/eacoin.xml":@"<opt><eacoin><enable __type=\"u8\">1</enable><slot1><player __type=\"u8\">1</player></slot1>"
            @"<game><nstart __type=\"u16\">150</nstart></game></eacoin></opt>",
        @"prop/app-config.xml":@"<param/>"
    };
    for (NSString *name in inputs) {
        BOOL written = [inputs[name] writeToURL:[root URLByAppendingPathComponent:name] atomically:YES
                                        encoding:NSUTF8StringEncoding error:&error];
        XCTAssertTrue(written, @"%@", error);
    }
    __block UIWindow *previousWindow = nil;
    __block UIWindow *window = nil;
    __block RBOriginalDisplay *display = nil;
    dispatch_sync(dispatch_get_main_queue(), ^{
        for (UIWindow *candidate in UIApplication.sharedApplication.windows)
            if (candidate.isKeyWindow) previousWindow = candidate;
        window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
        window.rootViewController = [UIViewController new];
        [window makeKeyAndVisible];
        [window layoutIfNeeded];
        UIView *host = window.rootViewController.view;
        display = [[RBOriginalDisplay alloc] initWithFrame:host.bounds];
        [host addSubview:display];
        [host layoutIfNeeded];
    });
    try {
        rb::test::ResidentFixture::install(root.fileSystemRepresentation);
        rb::test::SoundFixture::install(root.fileSystemRepresentation);
        rb::test::WordFilterFixture::install(root.fileSystemRepresentation);
        rb::test::FontFixture::install(root.fileSystemRepresentation);
        const auto bank = rb::Ea3BookkeepingData{}.document(2).encode();
        NSData *originalBank = [NSData dataWithBytes:bank.data() length:bank.size()];
        NSURL *bankURL = [root URLByAppendingPathComponent:@"dev/nvram/bookkeep2.xml"];
        XCTAssertTrue([originalBank writeToURL:bankURL atomically:YES]);
        auto platform = rb::appleLauncherPlatform();
        auto image = rb::importAvsBootConfig();
        image[88] = 2;
        image[1997] = 1; // Match the cabinet protocol registration mask.
        std::copy_n("posix=0",8,image.begin()+412);
        std::copy_n("fs",3,image.begin()+669);
        std::copy_n("./dev/nvram",12,image.begin()+686);
        // The optional raw mount is skipped when its device field is empty.
        std::copy_n("./dev/raw",10,image.begin()+1217);
        rb::AvsNativeRuntime runtime;
        for (int i=0; i<2; ++i) {
            if(i) {
                // Change one binary setting between starts. The new prices must
                // replace the live file without replacing the first backup.
                rb::PropertyDocument setting;
                setting.root.name="cabinet";
                auto &tax=setting.root.children.emplace_back();
                tax.name="tax"; tax.type=10; tax.value={2,0,0,0,0,0,0,0};
                const auto raw=setting.encode();
                NSData *record=[NSData dataWithBytes:raw.data() length:raw.size()];
                XCTAssertTrue([record writeToURL:[root URLByAppendingPathComponent:@"dev/nvram/rb_tax.xml"] atomically:YES]);
            }
            rb::AvsNativeRuntime::Context context{rb::AvsArena(0x1000000),rb::AvsArena(0x1000000),0,
                                                  root.fileSystemRepresentation, backup.fileSystemRepresentation};
            context.launcher = platform;
            if (i) {
                // The configured game pair is still loopback-only. Exercise
                // the real socket lifetime with an independent AVS snapshot.
                context.readGameInterface = [] {
                    rb::AvsInterfaceTable table;
                    table.count = 1;
                    table.records[0] = {1,0,0,0,0,0,0,0,192,0,2,17,192,0,2,255,255,255,255,0};
                    return table;
                };
            }
            dispatch_sync(dispatch_get_main_queue(), ^{ display.displayFraction = i ? 0.5 : 1.0; });
            std::atomic<unsigned> inspected{0}, panels{0};
            __block unsigned firstFrames=0;
            dispatch_sync(dispatch_get_main_queue(), ^{ display.onFirstGameFrame=^{ ++firstFrames; }; });
            context.game.display = rb::appleGameDisplay(display,std::make_shared<std::atomic<bool>>(false),
                [&](const uint32_t *pixels) {
                    // Read back the actual BM2D render target, not the CPU atlas.
                    const auto lit=[&](unsigned x,unsigned y) {
                        for (unsigned dy=0;dy<20;++dy)
                            for (unsigned dx=0;dx<32;++dx)
                                if (pixels[(y+dy)*768+x+dx]&0xffffffu) return true;
                        return false;
                    };
                    // The synthetic atlas contains A and B, but not the native iPad caption.
                    if (!lit(49,57) || !lit(56,i ? 106 : 85) || !lit(276,211) || lit(500,900))
                        throw rb::Error("Unexpected glyph pixels on the Metal target");
                    if (lit(115,587)) {
                        // Generated 2x2 BGRA bitmap from the mounted resident,
                        // plus all three CTxt children in the error panel.
                        if (!lit(115,615) || !lit(43,642) || pixels[581*768+34]!=0xff030201u ||
                            pixels[582*768+35]!=0xff0c0b0au || !lit(276,85))
                            throw rb::Error("Boot error sprite or labels missing on the Metal target");
                        ++panels;
                    }
                    ++inspected;
                });
            if (i) context.game.display->controls()->enableNativeInput();
            AVAudioEngine *audio = [AVAudioEngine new];
            AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:44100 channels:2];
            NSError *audioError = nil;
            XCTAssertTrue([audio enableManualRenderingMode:AVAudioEngineManualRenderingModeOffline
                                                    format:format maximumFrameCount:512 error:&audioError], @"%@", audioError);
            context.sound = rb::appleGameAudio(audio);
            context.fonts = rb::appleGameFonts();
            // Generated tables exercise initialization without bundling the original module.
            context.gameTables = [] {
                rb::OriginalGameTables tables;
                tables.itemCounts.fill(2);
                rb::test::ResidentFixture::tables(tables);
                tables.sounds = rb::test::SoundFixture::table();
                tables.wordRemovals = rb::test::WordFilterFixture::removals();
                tables.fonts = rb::test::FontFixture::table();
                tables.bootText = rb::test::FontFixture::labels();
                rb::test::TestMainRig::populate(tables);
                tables.catalog[41] = {41,3,{1,2,3,4},false,1,41};
                return tables;
            };
            using Clock = std::chrono::steady_clock;
            const auto start = Clock::now();
            std::ostringstream timing,late,dispatch;
            bool ranking=false,process=false;
            const auto mark = [&](const char *label) {
                // Keep the full sequence below the test log line limit.
                std::string_view name(label);
                constexpr std::string_view core("libavs-win32.dll:");
                if (name.substr(0,core.size())==core) name.remove_prefix(core.size());
                (process?dispatch:ranking?late:timing) << ' ' << name << '=' << std::chrono::duration_cast<std::chrono::milliseconds>(
                    Clock::now()-start).count();
            };
            const auto result = runtime.start(image,3,std::move(context),[&](auto stage) {
                if(stage==rb::AvsNativeRuntime::Stage::gameHitChart)ranking=true;
                if(stage==rb::AvsNativeRuntime::Stage::gameErrorStatus)process=true;
                mark(rb::AvsNativeRuntime::address(stage));
            });
            ranking=process=false;
            mark("ready");
            XCTAssertFalse(result.failed,@"%s",result.message.c_str());
            XCTAssertTrue(result.bootComplete() && result.tlsRegistered && result.gameInitRan);
            XCTAssertTrue(result.stage == rb::AvsNativeRuntime::Stage::gameDeviceWait, @"%s", result.message.c_str());
            const auto &frames=result.game.frames;
            XCTAssertGreaterThanOrEqual(inspected.load(),frames.presented);
            XCTAssertGreaterThanOrEqual(panels.load(),2u);
            XCTAssertEqual(frames.polls,frames.presented);
            XCTAssertGreaterThanOrEqual(frames.presented,72u);
            XCTAssertEqual(frames.soundTicks,frames.presented);
            XCTAssertEqual(frames.labels,33u);
            XCTAssertGreaterThanOrEqual(frames.vertices,210u);
            XCTAssertTrue(frames.update.task && frames.update.enabled && frames.update.directoryOpened);
            XCTAssertTrue(frames.update.removalDeclined && frames.update.waiting && !frames.update.failed);
            XCTAssertEqual(frames.update.step,3u);
            const auto &proc=result.game.processes;
            XCTAssertTrue(proc.errorReady && proc.errorVisible && proc.tableValid && proc.admitted);
            XCTAssertEqual(proc.active,1u);
            XCTAssertEqual(proc.slots,128u);
            XCTAssertEqual(proc.messages,32u);
            XCTAssertEqual(proc.allocations,40u);
            XCTAssertEqual(proc.bytes,3692u);
            XCTAssertTrue(proc.deviceTaskRequested && proc.callbackBound);
            XCTAssertEqual(proc.step,1u);
            XCTAssertTrue(proc.errorHandler && proc.waitingForInput && proc.device.joined && proc.device.workerError);
            XCTAssertFalse(proc.device.running || proc.device.task || proc.device.failed);
            XCTAssertTrue(proc.device.factoryChecked && proc.device.factoryMount<0 && !proc.device.factoryMarker);
            XCTAssertEqual(proc.device.deviceResult,-1);
            XCTAssertEqual(proc.device.openAttempts,i ? 0u : 2u);
            XCTAssertEqual(proc.device.nativeReady,i != 0);
            if (i) {
                XCTAssertGreaterThan(proc.device.inputSamples,0u);
                XCTAssertEqual(proc.device.settleTicks,11u);
                XCTAssertEqual(proc.device.securityResult,50);
                XCTAssertEqual(proc.device.securityStatus,3);
            }
            XCTAssertEqual(proc.device.phase,26u);
            XCTAssertEqual(proc.device.status,i ? 1 : 3);
            XCTAssertEqual(proc.device.detail,i ? 0 : 3);
            XCTAssertEqual(proc.errorNumber,i ? 2u : 1u);
            XCTAssertEqual(proc.dialogDraws,2u);
            XCTAssertEqual(proc.stepTicks,1u);
            XCTAssertEqual(proc.progressTicks,frames.presented);
            XCTAssertEqual(proc.sceneUpdates,frames.presented);
            XCTAssertEqual(proc.sceneDraws,frames.presented);
            XCTAssertEqual(proc.bootLayer,4u);
            XCTAssertEqual(proc.bootSlot,0u);
            XCTAssertEqual(proc.bootFlags,3u);
            XCTAssertEqual(result.game.frameClock.samples,frames.presented);
            XCTAssertEqual(result.game.frameClock.index,frames.presented%30);
            XCTAssertTrue(result.game.cabinetIo == rb::OriginalGameMain::CabinetIo::unavailable);
            const auto &fonts = result.game.fonts;
            XCTAssertTrue(fonts.loaded && fonts.uploaded, @"Font failure: %u", unsigned(fonts.failure));
            XCTAssertEqual(fonts.fileCount,4u);
            XCTAssertEqual(fonts.faceCount,4u);
            XCTAssertEqual(fonts.styleCount,15u);
            XCTAssertEqual(fonts.regionalCalls,267u);
            XCTAssertEqual(fonts.regionalFailures,0u);
            XCTAssertEqual(fonts.glyphs,37u);
            XCTAssertEqual(fonts.rectangles,36u);
            XCTAssertEqual(fonts.missing,0u);
            XCTAssertTrue(result.game.filter.ready());
            XCTAssertEqual(result.game.filter.bytes,75u);
            XCTAssertTrue((result.game.filter.counts==std::array<uint32_t,7>{2,1,1,1,1,1,29}));
            const auto &sound=result.game.sound;
            XCTAssertTrue(audio.running && sound.device && sound.taskRunning && sound.task);
            XCTAssertFalse(sound.cabinetMixer);
            XCTAssertTrue(sound.headerReady && sound.returned && sound.reset);
            XCTAssertEqual(sound.loaded,234u);
            XCTAssertEqual(sound.effects,468u);
            XCTAssertEqual(sound.controlRows,234u);
            XCTAssertEqual(sound.pcm,233u);
            XCTAssertEqual(sound.adpcm,1u);
            XCTAssertEqual(sound.decodedFrames,8475ull);
            const auto &resident=result.game.resident;
            XCTAssertTrue(resident.listReady && resident.firstGroup && resident.secondGroup && !resident.error);
            XCTAssertEqual(resident.tasks,3u);
            XCTAssertEqual(resident.joined,3u);
            XCTAssertEqual(resident.reused,1u);
            XCTAssertEqual(resident.mounts,2u);
            XCTAssertEqual(resident.unmounts,2u);
            XCTAssertEqual(resident.sheets,2u);
            XCTAssertEqual(resident.sheetBytes,32u);
            XCTAssertEqual(resident.images,2u);
            XCTAssertEqual(resident.streams,1u);
            XCTAssertEqual(resident.rootFrames,1u);
            const auto &bm=result.game.graphics;
            XCTAssertTrue(bm.initialized && bm.reset && bm.colorWrite);
            XCTAssertTrue(bm.allocatorMutex && bm.resourceMutex && bm.allocatorMutex!=bm.resourceMutex);
            XCTAssertEqual(bm.afp.used,50656u);
            XCTAssertEqual(bm.advances,frames.presented);
            XCTAssertEqual(bm.submissions,frames.presented);
            XCTAssertTrue(bm.dialogImage && bm.dialogSheet);
            XCTAssertEqual(bm.dialogLayer,0x10030002u);
            XCTAssertEqual(bm.dialogWidth,2u);
            XCTAssertEqual(bm.dialogHeight,2u);
            XCTAssertEqual(bm.primitiveBytes,286720u);
            XCTAssertEqual(bm.progressLayers[0],0x10010000u);
            XCTAssertEqual(bm.progressLayers[1],0x10020001u);
            XCTAssertEqual(bm.utility.used,98816u);
            XCTAssertEqual(bm.streams,2048u);
            XCTAssertEqual(bm.width,768u);
            XCTAssertEqual(bm.height,1360u);
            XCTAssertEqual(bm.effects,7u);
            XCTAssertEqual(bm.renderCapacity,4096u);
            XCTAssertEqual(bm.slots,101u);
            XCTAssertEqual(bm.sprites,8192u);
            XCTAssertEqual(bm.layers,2048u);
            XCTAssertEqual(bm.drawBuffers,2u);
            XCTAssertEqual(result.game.data.owners,33u);
            XCTAssertEqual(result.game.data.initialized,33u);
            XCTAssertEqual(result.game.data.allocations,89u);
            XCTAssertEqual(result.game.data.bytes,7569276u);
            XCTAssertEqual(result.game.data.itemCount,30u);
            XCTAssertEqual(result.game.data.availableCharts,3u);
            XCTAssertEqual(result.game.data.hitChartRows,3u);
            XCTAssertEqual(result.game.data.auxiliaries,4u);
            XCTAssertTrue(result.game.networkAllocated && result.game.data.shopBound);
            const auto &gameNet=result.game.network;
            XCTAssertTrue(gameNet.attempted && gameNet.endpointAllocated);
            XCTAssertFalse(gameNet.forwardingReady);
            XCTAssertEqual(gameNet.serviceState,5u);
            if (i) {
                XCTAssertTrue(gameNet.initialized && gameNet.pairReady);
                XCTAssertGreaterThan(gameNet.udp,0);
                XCTAssertGreaterThan(gameNet.tcp,0);
                XCTAssertTrue(gameNet.pairFailure==rb::OriginalGameNetwork::Failure::none);
                XCTAssertTrue(gameNet.heartbeatWithheld);
                XCTAssertEqual(gameNet.heartbeatAttempts,0u);
            } else {
                XCTAssertFalse(gameNet.initialized || gameNet.pairReady || gameNet.udp || gameNet.tcp);
                XCTAssertTrue(gameNet.pairFailure==rb::OriginalGameNetwork::Failure::localAddress);
                XCTAssertEqual(gameNet.heartbeatAttempts,1u);
                XCTAssertEqual(gameNet.heartbeatResult,int32_t(0x80080009u));
            }
            XCTAssertEqual(gameNet.offlineTicks,frames.presented);
            XCTAssertEqual(gameNet.receiveLists,4u);
            XCTAssertEqual(gameNet.streamBindings,12u);
            XCTAssertEqual(gameNet.datagramBindings,8u);
            XCTAssertEqual(gameNet.connectionSlots,16u);
            XCTAssertEqual(gameNet.allocations,69u);
            XCTAssertEqual(gameNet.bytes,21624u);
            XCTAssertTrue(result.handles.gameDrive && result.handles.gameRamfs);
            XCTAssertEqual(result.registeredFilesystems,7u);
            XCTAssertEqual(result.mountedFilesystems,4u);
            XCTAssertFalse(result.game.data.locationRead);
            const auto &cabinet=result.game.data.cabinet;
            XCTAssertEqual(cabinet.loaded,i ? 16u : 0u);
            XCTAssertEqual(cabinet.invalid,0u);
            XCTAssertTrue(cabinet.writeAttempted && cabinet.written && cabinet.reloadResult==0);
            XCTAssertTrue(cabinet.playLogWriteDeclined && !cabinet.playLogLoaded);
            XCTAssertEqual(cabinet.prices.start,i ? 240u : 247u);
            XCTAssertEqual(cabinet.prices.normal,i ? 200u : 206u);
            const auto encoded=cabinet.prices.xml();
            NSData *expected=[NSData dataWithBytes:encoded.data() length:encoded.size()];
            NSString *path=@"dev/nvram/eacoin.xml";
            XCTAssertEqualObjects([NSData dataWithContentsOfURL:[root URLByAppendingPathComponent:path]],expected);
            NSData *first=[inputs[@"prop/defaults/eacoin.xml"] dataUsingEncoding:NSUTF8StringEncoding];
            XCTAssertEqualObjects([NSData dataWithContentsOfURL:[backup URLByAppendingPathComponent:path]],first);
            XCTAssertFalse([files fileExistsAtPath:[root URLByAppendingPathComponent:@"dev/nvram/rb_clog.xml"].path]);
            XCTAssertTrue(result.game.constructed && result.game.timerActive && result.game.allocatorPublished);
            XCTAssertTrue(result.game.seeded && !result.game.region && result.game.windowOpen);
            XCTAssertTrue(result.game.deviceReady && result.game.presented && result.game.targetsReady);
            XCTAssertTrue(result.game.applicationBound && result.game.allocatorBound && result.game.pathsReady);
            XCTAssertTrue(result.game.initializationComplete && result.game.loopEntered);
            XCTAssertTrue(result.game.mainTestBound);
            XCTAssertFalse(result.game.processes.testRequested);
            XCTAssertFalse(result.game.processes.testActive);
            XCTAssertEqual(result.game.processes.testUpdates,0u);
            XCTAssertEqual(result.game.processes.routed,0u);
            XCTAssertEqual(result.game.processes.currentScene,0u);
            XCTAssertFalse([files fileExistsAtPath:[root URLByAppendingPathComponent:@"dev/nvram/rb_book.xml"].path]);
            XCTAssertFalse(result.game.returnCode.has_value());
            XCTAssertEqual(result.game.deviceAttempts,1u);
            XCTAssertTrue(Clock::now()-start >= std::chrono::milliseconds(3000));
            __block RBCabinetControls *controls=nil;
            dispatch_sync(dispatch_get_main_queue(), ^{
                XCTAssertTrue(display.applicationBound);
                controls=display.cabinetControls;
                XCTAssertTrue(controls.active && !controls.cardRequested);
                XCTAssertFalse([controls insertCard:@"invalid"]);
                XCTAssertTrue([controls sendKey:RBCabinetKeyTest down:YES]);
                XCTAssertTrue([controls sendKey:RBCabinetKeyService down:YES]);
                XCTAssertTrue([controls sendKey:RBCabinetKeyCoin down:YES]);
                XCTAssertTrue([controls sendKey:RBCabinetKeyUp down:YES]);
                XCTAssertTrue([controls sendKey:RBCabinetKeyEnter down:YES]);
                XCTAssertEqual(firstFrames,1u);
                XCTAssertTrue(CGSizeEqualToSize(display.gameDrawableSize,CGSizeMake(768,1360)));
                XCTAssertEqual(display.requestedFramesPerSecond,MIN(120,window.screen.maximumFramesPerSecond));
                const auto rect=[RBBridge displayRectIn:display.safeAreaLayoutGuide.layoutFrame fraction:display.displayFraction];
                XCTAssertTrue(CGRectEqualToRect(display.subviews.firstObject.frame,rect));
                UIView *metal=display.subviews.firstObject.subviews.firstObject;
                XCTAssertTrue([metal.layer isKindOfClass:CAMetalLayer.class]);
                const double previous=display.displayFraction;
                for (double fraction : {0.5,0.75,1.0,previous}) {
                    display.displayFraction=fraction;
                    [display layoutIfNeeded];
                    [metal layoutIfNeeded];
                    XCTAssertTrue(CGSizeEqualToSize(((CAMetalLayer *)metal.layer).drawableSize,CGSizeMake(768,1360)));
                    XCTAssertEqualWithAccuracy(metal.frame.size.width,metal.superview.bounds.size.width,0.01);
                    XCTAssertEqualWithAccuracy(metal.frame.size.height,metal.superview.bounds.size.height,0.01);
                }
            });
            const auto inputDeadline=Clock::now()+std::chrono::seconds(5);
            while(runtime.report().game.frames.input.panelHeld!=0x8f && !runtime.report().failed && Clock::now()<inputDeadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            const auto snapshot=runtime.report();
            const auto &input=snapshot.game.frames.input;
            XCTAssertEqual(input.ticks,snapshot.game.frames.presented);
            XCTAssertEqual(input.panelHeld,0x8fu);
            XCTAssertEqual(input.driver.stock,1u);
            XCTAssertEqual(input.cabinet.held,0xc000u);
            XCTAssertEqual(input.touch.held,17u);
            XCTAssertTrue(snapshot.game.processes.errorRoute==rb::OriginalControlTable::Route::none);
            XCTAssertTrue(snapshot.game.processes.waitingForInput && snapshot.game.processes.errorNumber==(i ? 2u : 1u));
            dispatch_sync(dispatch_get_main_queue(), ^{ [controls releaseAll]; });
            const auto releaseDeadline=Clock::now()+std::chrono::seconds(5);
            while(runtime.report().game.frames.input.panelHeld && Clock::now()<releaseDeadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            XCTAssertFalse(runtime.report().game.frames.input.panelHeld);
            XCTAssertTrue(runtime.report().game.processes.waitingForInput);
            XCTAssertTrue(result.shareConfigLoaded);
            XCTAssertEqual(result.shareFinalizers,9u);
            XCTAssertTrue(result.packageWaiting);
            XCTAssertEqual(result.packageUnavailableWorkers,0u);
            XCTAssertNotEqual(result.handles.packageListTask,0u);
            XCTAssertNotEqual(result.handles.packageDownloadTask,0u);
            XCTAssertNotEqual(result.handles.packageListPool,0u);
            XCTAssertNotEqual(result.handles.packageFilePool,0u);
            XCTAssertTrue(result.shareListening && result.shareInterfaceUnavailable);
            XCTAssertEqual(result.shareCircleWorkBytes,24360u);
            XCTAssertNotEqual(result.handles.shareListenerTask,0u);
            XCTAssertNotEqual(result.handles.shareSocket,0u);
            XCTAssertNotEqual(result.handles.shareAllowMutex,0u);
            XCTAssertNotEqual(result.handles.shareCommMutex,0u);
            XCTAssertEqual(result.shareEntryCapacity,7u);
            XCTAssertEqual(result.shareCommandCapacity,2u);
            XCTAssertEqual(result.shareWriteFailures,1u);
            XCTAssertNotEqual(result.handles.shareAlarm,0u);
            XCTAssertNotEqual(result.handles.shareTask,0u);
            XCTAssertTrue(result.ea3ConfigReady && result.ea3TimeReady);
            XCTAssertTrue(result.launcher.usedOfflineCabinetDefaults);
            XCTAssertEqual(result.ea3Finalizers,18u);
            XCTAssertTrue(result.ea3BootReturned);
            XCTAssertNotEqual(result.handles.primaryEventTask,0u);
            XCTAssertEqual(result.primaryDispatches,3u);
            XCTAssertEqual(result.primaryGroup,1u);
            XCTAssertEqual(result.serviceAdmission.value_or(0),-7);
            XCTAssertEqual(result.ea3Watchers,2u);
            XCTAssertEqual(result.secondaryClients,2u);
            XCTAssertTrue(result.diagnosticsWaiting);
            XCTAssertNotEqual(result.handles.diagnosticsIcmp,0u);
            XCTAssertNotEqual(result.handles.diagnosticsUdp,0u);
            XCTAssertNotEqual(result.handles.diagnosticsTask,0u);
            XCTAssertNotEqual(result.handles.statusServer,0u);
            XCTAssertNotEqual(result.handles.statusTask,0u);
            XCTAssertEqual(result.statusPending,-1);
            XCTAssertEqual(result.serviceBootPhase,1u);
            XCTAssertEqual(result.serviceBootCode,2002u);
            XCTAssertTrue(result.eacoinEnabled && result.eacoinOptions && result.eacoinTracking && result.eacoinWaiting);
            XCTAssertEqual(result.eacoinSlots,2u);
            XCTAssertEqual(result.eacoinRules,1u);
            XCTAssertEqual(result.eacoinNames,1u);
            XCTAssertNotEqual(result.handles.eacoinMutex,0u);
            XCTAssertNotEqual(result.handles.eacoinEvent,0u);
            XCTAssertNotEqual(result.handles.eacoinTask,0u);
            XCTAssertNotEqual(result.handles.bookkeepingTask,0u);
            XCTAssertEqual(result.bookkeepingLoaded,4u);
            XCTAssertEqual(result.bookkeepingInvalid,0u);
            XCTAssertNotEqual(result.handles.posMutex,0u);
            XCTAssertEqual(result.posRules,1u);
            XCTAssertEqual(result.posNames,1u);
            XCTAssertNotEqual(result.handles.clientWorker,0u);
            XCTAssertNotEqual(result.handles.clientRpcMutex,0u);
            XCTAssertNotEqual(result.handles.clientEventMutex,0u);
            XCTAssertEqual(result.clientMachines,6u);
            XCTAssertEqual(result.clientBufferBytes,102400u);
            XCTAssertEqual(result.clientOperationMask,0x7ffffffbu);
            XCTAssertTrue(result.keepaliveRestored);
            XCTAssertEqual(result.keepalivePeers,3u);
            XCTAssertNotEqual(result.handles.sessionTask,0u);
            XCTAssertNotEqual(result.handles.sessionWake,0u);
            XCTAssertNotEqual(result.handles.sessionCompletion,0u);
            XCTAssertNotEqual(result.handles.facilityMutex,0u);
            XCTAssertNotEqual(result.handles.serviceListTask,0u);
            XCTAssertNotEqual(result.handles.serviceListAlarm,0u);
            XCTAssertNotEqual(result.handles.messageMutex,0u);
            XCTAssertEqual(result.serviceListCount,1u);
            XCTAssertEqual(result.serviceRetryMs,10000u);
            XCTAssertEqual(result.ea3Routes,31u);
            XCTAssertNotEqual(result.handles.xrpcMutex,0u);
            XCTAssertEqual(result.ea3Modules,12u);
            XCTAssertEqual(result.ea3Methods,34u);
            XCTAssertEqual(result.launcher.installedDefaults,i ? 0u : 2u);
            XCTAssertEqual(result.launcher.rebuiltFiles,0u);
            const auto deadline = Clock::now()+std::chrono::seconds(4);
            while (!runtime.report().serviceBootPhase && Clock::now()<deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            XCTAssertEqual(runtime.report().serviceBootPhase,1u);
            XCTAssertEqual(runtime.report().serviceBootCode,2002u);
            mark("offline-status");
            const auto end=Clock::now()+std::chrono::seconds(5);
            while (runtime.report().game.processes.dialogDraws<4 && !runtime.report().failed && Clock::now()<end)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            XCTAssertGreaterThanOrEqual(runtime.report().game.processes.dialogDraws,4u);
            XCTAssertGreaterThanOrEqual(panels.load(),4u);
            XCTAssertEqual(runtime.report().game.graphics.afp.allocations,bm.afp.allocations);
            runtime.stop();
            dispatch_sync(dispatch_get_main_queue(), ^{
                XCTAssertFalse(display.applicationBound);
                XCTAssertNil(display.cabinetControls);
                XCTAssertFalse(controls.active || controls.cardRequested);
                XCTAssertFalse([controls sendKey:RBCabinetKeyTest down:YES]);
                XCTAssertEqual(display.subviews.count,0u);
            });
            XCTAssertFalse(runtime.report().game.graphics.initialized || runtime.report().game.graphics.allocatorMutex || runtime.report().game.graphics.resourceMutex);
            XCTAssertFalse(runtime.report().game.resident.listReady);
            XCTAssertFalse(audio.running || runtime.report().game.sound.device || runtime.report().game.sound.task);
            XCTAssertFalse(runtime.report().game.filter.ready());
            XCTAssertFalse(runtime.report().game.fonts.entered || runtime.report().game.fonts.atlas);
            XCTAssertFalse(runtime.report().game.loopEntered || runtime.report().game.initializationComplete);
            XCTAssertFalse(runtime.report().game.mainTestBound);
            XCTAssertEqual(runtime.report().game.processes.active,0u);
            XCTAssertEqual(runtime.report().game.frames.update.task,0u);
            XCTAssertEqual(runtime.report().game.frames.presented,0u);
            XCTAssertEqual(runtime.report().game.frames.input.ticks,0u);
            XCTAssertFalse(runtime.report().game.processes.device.task || runtime.report().game.processes.errorHandler);
            XCTAssertEqual(runtime.report().game.filter.counts[6],0u);
            XCTAssertTrue(runtime.report().game.resident.streamIds.empty());
            XCTAssertFalse(runtime.report().game.network.attempted || runtime.report().game.network.allocations);
            XCTAssertFalse(runtime.report().game.networkAllocated || runtime.report().handles.gameRamfs || runtime.report().handles.gameDrive);
            XCTAssertEqual(runtime.report().game.data.allocations,0u);
            XCTAssertEqual(runtime.report().game.data.owners,0u);
            XCTAssertFalse(runtime.report().game.timerActive || runtime.report().game.allocatorPublished);
            XCTAssertFalse(runtime.report().game.windowOpen || runtime.report().game.deviceReady);
            mark("joined");
            NSLog(@"RBiOS process run %d milestones (ms):%s",i+1,dispatch.str().c_str());
            NSLog(@"RBiOS late data run %d milestones (ms):%s",i+1,late.str().c_str());
            NSLog(@"RBiOS launcher run %d milestones (ms):%s",i+1,timing.str().c_str());
            XCTAssertFalse(runtime.report().tlsRegistered);
            XCTAssertEqual(runtime.report().handles.xrpcMutex,0u);
            XCTAssertEqual(runtime.report().handles.clientWorker,0u);
            XCTAssertEqual(runtime.report().handles.posMutex,0u);
            XCTAssertEqual(runtime.report().handles.statusTask,0u);
            XCTAssertEqual(runtime.report().handles.diagnosticsTask,0u);
            XCTAssertEqual(runtime.report().handles.diagnosticsIcmp,0u);
            XCTAssertEqual(runtime.report().handles.diagnosticsUdp,0u);
            XCTAssertEqual(runtime.report().statusPending,-1);
            XCTAssertEqual(runtime.report().secondaryClients,0u);
            XCTAssertFalse(runtime.report().ea3BootReturned);
            XCTAssertEqual(runtime.report().handles.primaryEventTask,0u);
            XCTAssertEqual(runtime.report().ea3Watchers,0u);
            XCTAssertEqual(runtime.report().handles.eacoinTask,0u);
            XCTAssertEqual(runtime.report().handles.eacoinEvent,0u);
            XCTAssertFalse(runtime.report().eacoinEnabled || runtime.report().eacoinWaiting);
            XCTAssertEqual(runtime.report().handles.packageListTask,0u);
            XCTAssertEqual(runtime.report().handles.packageDownloadTask,0u);
            XCTAssertFalse(runtime.report().packageWaiting);
            XCTAssertEqual(runtime.report().handles.shareTask,0u);
            XCTAssertEqual(runtime.report().handles.shareAlarm,0u);
            XCTAssertEqual(runtime.report().shareFinalizers,0u);
            XCTAssertFalse(runtime.report().shareListening);
            XCTAssertEqual(runtime.report().handles.shareListenerTask,0u);
            XCTAssertEqual(runtime.report().handles.shareSocket,0u);
            XCTAssertEqual(runtime.report().handles.bookkeepingTask,0u);
            XCTAssertEqual(runtime.report().bookkeepingWriteFailures & 3u,3u);
            XCTAssertEqualObjects([NSData dataWithContentsOfURL:bankURL],originalBank);
            XCTAssertFalse([files fileExistsAtPath:[root URLByAppendingPathComponent:@"dev/nvram/bookkeep0.xml"].path]);
            XCTAssertEqual(runtime.report().clientMachines,0u);
            XCTAssertEqual(runtime.report().handles.sessionTask,0u);
            XCTAssertEqual(runtime.report().handles.facilityMutex,0u);
            XCTAssertEqual(runtime.report().handles.serviceListTask,0u);
            XCTAssertEqual(runtime.report().handles.messageMutex,0u);
            XCTAssertEqual(runtime.report().ea3Modules,0u);
        }
        NSData *installed = [NSData dataWithContentsOfURL:[root URLByAppendingPathComponent:@"dev/nvram/ea3-config.xml"]];
        XCTAssertEqualObjects(installed,[nvram dataUsingEncoding:NSUTF8StringEncoding]);
    } catch (const std::exception &e) {
        XCTFail(@"Offline launcher: %s",e.what());
    }
    dispatch_sync(dispatch_get_main_queue(), ^{
        [display removeFromSuperview];
        window.hidden = YES;
        [previousWindow makeKeyWindow];
        display = nil; window = nil; previousWindow = nil;
    });
    XCTAssertTrue([files removeItemAtURL:base error:&error],@"%@",error);
}
@end
