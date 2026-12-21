#pragma once
#include "rb/OriginalTestFlow.hpp"

namespace rb::test {
// A lower-level dispatcher fixture, not linked to any app entry point. Start
// with process 3 as an isolated root, just like the instruction oracle.
struct ProcessRig {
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
