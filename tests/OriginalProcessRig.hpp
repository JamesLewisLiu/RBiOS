#pragma once
#include "rb/OriginalTestFlow.hpp"

namespace rb::test {
// A lower-level dispatcher fixture, not linked to any app entry point. Start
// with process 3 as an isolated root, just like the instruction oracle.
struct ProcessRig {
    static void startBattle(OriginalProcesses &d,unsigned id,OriginalProcesses::Allocate allocate) {
        d.prepare({{{0,4,OriginalProcessTable::bootFactory},{7,4,0x10001600},
                    {8,4,0x10001680},{25,4,0x100019e0},{26,4,0x10001bd0},
                    {35,4,0x10002050},{37,4,0x10002130}}},std::move(allocate),{});
        if (!d.admit(id,{})) throw Error("Missing battle flow");
    }
    static void startGuestApplication(OriginalProcesses &d,OriginalProcesses::Allocate allocate) {
        d.prepare({{{0,4,OriginalProcessTable::bootFactory},{2,4,0x10001380},
                    {4,4,0x10001580},{8,4,0x10001680},{13,4,0x10001310},
                    {14,4,0x10001a50},{15,4,0x10001af0},{16,4,0x10003240},
                    {20,4,0x100034d0},{22,4,0x100032b0},{23,4,0x10001900},{32,4,0x10001f00},
                    {3,4,OriginalProcessTable::testFlowFactory},{38,4,OriginalProcessTable::mainTestFactory},
                    {25,4,0x100019e0},{26,4,0x10001bd0},{31,4,0x10001e90},
                    {35,4,0x10002050},{37,4,0x10002130},{70,6,0x100035d0},
                    {71,6,0x100036d0},{72,6,0x10003610},{73,6,0x10003650},
                    {74,7,0x10003690}}},std::move(allocate),{});
        if (!d.admit(2,{})) throw Error("Missing guest application parent");
    }
    static void startFollowing(OriginalProcesses &d,unsigned id,OriginalProcesses::Allocate allocate) {
        d.prepare({{{0,4,OriginalProcessTable::bootFactory},{23,4,0x10001900},
                    {24,4,0x10001970},{27,4,0x10001c40}}},std::move(allocate),{});
        if (!d.admit(id,{})) throw Error("Missing post-caution scene");
    }
    static void startCaution(OriginalProcesses &d, OriginalProcesses::Allocate allocate) {
        d.prepare({{{0,4,OriginalProcessTable::bootFactory},{22,4,0x100032b0}}},std::move(allocate),{});
        if (!d.admit(22,{})) throw Error("Missing caution scene");
    }
    static void startCard(OriginalProcesses &d, OriginalProcesses::Allocate allocate) {
        d.prepare({{{0,4,OriginalProcessTable::bootFactory},{32,4,0x10001f00}}},std::move(allocate),{});
        if (!d.admit(32,{})) throw Error("Missing card entry");
    }
    static void startScene4(OriginalProcesses &d, OriginalProcesses::Allocate allocate) {
        d.prepare({{{0, 4, OriginalProcessTable::bootFactory}, {4, 4, 0x10001580}, {13, 4, 0x10001310}, {14, 4, 0x10001a50}, {15, 4, 0x10001af0}, {16, 4, 0x10003240}}},
                  std::move(allocate), {});
        if (!d.admit(4, {})) throw Error("Missing scene 4");
    }
    static void startApp(OriginalProcesses &d, OriginalProcesses::Allocate allocate) {
        d.prepare({{{0, 4, OriginalProcessTable::bootFactory}, {2, 4, 0x10001380},
                    {3, 4, OriginalProcessTable::testFlowFactory},
                    {70, 6, 0x100035d0}, {71, 6, 0x100036d0}, {72, 6, 0x10003610},
                    {73, 6, 0x10003650}, {74, 7, 0x10003690}}}, std::move(allocate), {});
        if (!d.admit(2, {})) throw Error("Missing app main flow owner");
    }
    static void startFade(OriginalProcesses &d, OriginalProcesses::Allocate allocate) {
        d.prepare({{{0, 4, OriginalProcessTable::bootFactory}, {72, 6, 0x10003610}}}, std::move(allocate), {});
        if (!d.admit(72, {})) throw Error("Missing fade owner");
    }
    static void start(
        OriginalProcesses &processes, const OriginalProcessTable &table,
        OriginalTestBindings bindings, OriginalProcesses::Allocate allocate = [](size_t n) {
            return std::make_unique<uint8_t[]>(n);
        }) {
        processes.prepare(table, std::move(allocate), {});
        processes.bindTest(std::move(bindings));
        if (!processes.admit(OriginalTestFlow::id, {}))
            throw Error("TEST fixture parent not registered");
    }
};
} // namespace rb::test
