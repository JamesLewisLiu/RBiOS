#import <XCTest/XCTest.h>
#include "../ios/RBLauncherPlatform.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeRuntime.hpp"
#include <algorithm>
#include <filesystem>

@interface RBLauncherTests : XCTestCase
@end

@implementation RBLauncherTests
- (void)testOfflineLauncherThroughGameEntry {
    NSURL *base = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES]
                   URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *root = [base URLByAppendingPathComponent:@"root" isDirectory:YES];
    NSURL *backup = [base URLByAppendingPathComponent:@"backup" isDirectory:YES];
    NSFileManager *files = NSFileManager.defaultManager;
    NSError *error = nil;
    for (NSString *dir in @[@"prop/defaults", @"dev/nvram"]) {
        BOOL created = [files createDirectoryAtURL:[root URLByAppendingPathComponent:dir isDirectory:YES]
                       withIntermediateDirectories:YES attributes:nil error:&error];
        XCTAssertTrue(created, @"%@", error);
    }
    NSString *ea3 = @"<?xml version=\"1.0\" encoding=\"shift_jis\"?><ea3><network/>"
                    @"<soft><model __type=\"str\">MBR</model><dest>J</dest><spec>A</spec><rev>A</rev>"
                    @"<ext>2019121100</ext></soft><option><time __type=\"u64\">4294967296</time></option></ea3>";
    NSString *nvram = @"<ea3><pos><coin><mode_reflesia/></coin></pos>"
                      @"<option><apsmanager __type=\"u8\">0</apsmanager></option></ea3>";
    NSDictionary<NSString *,NSString *> *inputs = @{
        @"prop/ea3-config.xml":ea3,
        @"prop/defaults/ea3-config.xml":nvram,
        @"prop/defaults/eacoin.xml":@"<opt><eacoin><game><nstart/></game></eacoin></opt>",
        @"prop/app-config.xml":@"<param/>"
    };
    for (NSString *name in inputs) {
        BOOL written = [inputs[name] writeToURL:[root URLByAppendingPathComponent:name] atomically:YES
                                        encoding:NSUTF8StringEncoding error:&error];
        XCTAssertTrue(written, @"%@", error);
    }
    try {
        auto platform = rb::appleLauncherPlatform();
        auto provider = platform.makeTls();
        auto peer = provider->prepare("launcher.invalid",443);
        XCTAssertTrue(bool(peer));
        peer->cancel(); peer->cancel();
        auto image = rb::importAvsBootConfig();
        image[88] = 2;
        std::copy_n("posix=0",8,image.begin()+412);
        std::copy_n("fs",3,image.begin()+669);
        std::copy_n("./dev/nvram",12,image.begin()+686);
        rb::AvsNativeRuntime runtime;
        for (int i=0; i<2; ++i) {
            rb::AvsNativeRuntime::Context context{rb::AvsArena(0x1000000),rb::AvsArena(0x1000000),0,
                                                  root.fileSystemRepresentation, backup.fileSystemRepresentation};
            context.launcher = platform;
            const auto result = runtime.start(image,3,std::move(context));
            XCTAssertFalse(result.failed,@"%s",result.message.c_str());
            XCTAssertTrue(result.bootComplete() && result.tlsRegistered && result.gameInitRan);
            XCTAssertTrue(result.stage == rb::AvsNativeRuntime::Stage::ea3Policy);
            XCTAssertEqual(result.launcher.installedDefaults,i ? 0u : 2u);
            XCTAssertEqual(result.launcher.rebuiltFiles,0u);
            runtime.stop();
            XCTAssertFalse(runtime.report().tlsRegistered);
        }
        NSData *installed = [NSData dataWithContentsOfURL:[root URLByAppendingPathComponent:@"dev/nvram/ea3-config.xml"]];
        XCTAssertEqualObjects(installed,[nvram dataUsingEncoding:NSUTF8StringEncoding]);
    } catch (const std::exception &e) {
        XCTFail(@"Offline launcher: %s",e.what());
    }
    XCTAssertTrue([files removeItemAtURL:base error:&error],@"%@",error);
}
@end
