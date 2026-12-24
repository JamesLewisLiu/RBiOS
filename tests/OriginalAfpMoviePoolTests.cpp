#include "rb/OriginalAfpMoviePool.hpp"
#include <iostream>
using namespace rb;
int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--table") {
            for (const auto &d : OriginalAfpMoviePool::descriptors())
                std::cout << d.poolIndex << ' ' << d.capacity << ' ' << d.package << ' ' << d.layer
                          << ' ' << d.creationOption << ' ' << d.movieName << ' '
                          << d.alternativeMovieName << ' ' << d.absolutePriority << '\n';
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--resolved") {
            for (const auto &options : {std::array<uint32_t,4>{0,1,0,0},
                                        std::array<uint32_t,4>{1,0,1,2}}) {
                for (unsigned i = 0; i < 37; ++i) {
                    const auto d = OriginalAfpMoviePool::resolve(i,options);
                    std::cout << d.capacity << ' ' << d.package << ' ' << d.movieName << ' '
                              << d.layer << ' ' << d.creationOption << '\n';
                }
            }
            return 0;
        }
        unsigned checks = 0;
        auto check = [&](bool good) {
            if (!good)
                throw Error("AFP pool test");
            ++checks;
        };
        OriginalAfpMoviePool pools;
        const std::array<uint32_t,4> settings{0,1,1,2};
        check(OriginalAfpMoviePool::resolve(5,settings).package == 102);
        check(OriginalAfpMoviePool::resolve(9,settings).package == 101);
        check(std::string(OriginalAfpMoviePool::resolve(13,settings).movieName) == "exp_kabe_red");
        check(std::string(OriginalAfpMoviePool::resolve(14,settings).movieName) == "exp_kabe_blue");
        for (const auto &d : OriginalAfpMoviePool::descriptors()) {
            for (uint32_t i = 0; i < d.capacity; ++i)
                check(pools.acquire(d.poolIndex) == i);
            check(!pools.acquire(d.poolIndex));
            auto &s = pools.state(d.poolIndex, 0);
            s.label = "on";
            s.labelTick = -39;
            s.layerPlaying = true;
            s.visible = true;
            pools.release(d.poolIndex, 0);
            check(!s.visible && s.layerPlaying && s.labelTick == -39);
            pools.release(d.poolIndex, d.capacity - 1);
            check(pools.acquire(d.poolIndex) == d.capacity - 1);
            check(pools.acquire(d.poolIndex) == 0);
            check(&pools.state(d.poolIndex, 0) == &s && s.label == "on" && s.labelTick == -39);
        }
        bool bad = false;
        try {
            pools.release(23, 64);
        } catch (const Error &) {
            bad = true;
        }
        check(bad);
        bad = false;
        try {
            pools.acquire(37);
        } catch (const Error &) {
            bad = true;
        }
        check(bad);
        std::cout << "PASS OriginalAfpMoviePool " << checks << " checks\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
