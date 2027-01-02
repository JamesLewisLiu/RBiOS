#include "WindowsFontDevice.hpp"
#include "OriginalProcessRig.hpp"
#include "rb/Assets.hpp"
#include "rb/Ea3Diagnostics.hpp"
#include "rb/CPU.hpp"
#include "rb/StageClock.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include "rb/AvsMountRegistry.hpp"
#include <cstring>
#include <fstream>
#include <chrono>
#include "rb/OriginalProcesses.hpp"
#include "rb/OriginalGameData.hpp"
#include "rb/OriginalBm2d.hpp"
#include "rb/MusicSheet.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace {
using namespace rb;
using Dispatch = OriginalProcesses;
using Table = OriginalProcessTable;
using Step = Dispatch::Part;
void require(bool ok, int line) {
    if (!ok)
        throw Error("Original process assertion at line " + std::to_string(line));
}
#define CHECK(x) require(bool(x), __LINE__)
auto memory(size_t n) {
    return std::make_unique<uint8_t[]>(n);
}
template <class F> void rejects(F fn) {
    try {
        fn();
    } catch (const Error &) {
        return;
    }
    CHECK(false);
}
uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
void emit(const uint8_t *p, size_t n) {
    LegacyMd5 hash;
    hash.update(p, n);
    std::cout << std::dec << n << ' ' << std::hex << std::setfill('0');
    for (auto b : hash.finish())
        std::cout << std::setw(2) << unsigned(b);
    std::cout << std::dec << '\n';
}
void labels(bool output) {
    OriginalErrorStatus status;
    const auto &image = status.image();
    const auto *p = image.data();
    CHECK(image.size() == 11192 && word(p) == 0x1029043c && word(p + 12) == 257);
    if (output)
        emit(p, image.size());
    for (uint32_t layer : {0u, 5u, UINT32_MAX}) {
        status.initialize(layer);
        if (output)
            emit(p, image.size());
        CHECK(word(p + 4) == 34 && word(p + 8) == 581 && word(p + 16) == layer);
        for (size_t i = 0; i < 10; ++i) {
            auto *label = p + 32 + i * 1116;
            CHECK(word(label) == 0x10293950 && !label[12] && label[13] == 1);
            CHECK(word(label + 16) == layer && word(label + 20) == 2 && !word(label + 24) &&
                  !word(label + 28));
            for (size_t j = 0; j < 6; ++j)
                CHECK(word(label + 1060 + 4 * j) == 0x3f800000u);
        }
        for (bool visible : {true, false, true}) {
            status.visible(visible);
            CHECK(p[12] == visible);
            for (size_t i = 0; i < 10; ++i)
                CHECK(p[32 + 1116 * i + 12] == visible);
            if (output)
                emit(p, image.size());
        }
    }
}
Table fixture(uint32_t level = 4) {
    return {{{11, 7, 0x10000}, {0, level, Table::bootFactory}, {2, 1, 0x10008}}};
}
void musicPreviewTrace(bool dump) {
    using Preview = Dispatch::PostCaution::Preview;
    for (unsigned test = 0; test < 5; ++test) {
        Preview preview;
        Preview::State state;
        std::array<uint8_t,24> owner{};
        auto set = [&](unsigned offset,uint32_t value) { std::memcpy(owner.data()+offset,&value,4); };
        set(4,UINT32_MAX);
        owner[20] = test != 4;
        unsigned tick = 0, ready = 0, bank = 0, playing = 0, requested = 0, started = 0;
        preview.busy = [&] { return tick < ready; };
        preview.request = [&](unsigned id) {
            CHECK(!playing && tick >= ready);
            bank = id+1;
            ready = tick+5;
            ++requested;
            return true;
        };
        preview.play = [&] {
            CHECK(bank && tick >= ready);
            if (test == 2 && bank == 43) return false;
            playing = bank;
            ++started;
            return true;
        };
        preview.stop = [&] { playing = 0; };
        for (; tick < (test == 3 ? 620u : 56u); ++tick) {
            auto select = [&](unsigned id) {
                if (id != word(owner.data()+4)) {
                    set(0,id+1);
                    set(8,1);
                }
            };
            if (tick == 0 || tick == 601 || tick == 17) select(42);
            if (test == 1 && (tick == 10 || tick == 12)) select(tick == 10 ? 67 : 322);
            if (test < 3 && tick == 28) select(852);
            preview.update({owner.data(),owner.size()},state);
            preview.complete(state);
            CHECK(state.playing == playing);
            if (test == 1 && tick == 13) CHECK(!started && !playing);
            if (test == 2 && tick == 13) CHECK(state.failed == 43 && !playing);
            if (test == 3 && tick == 599) CHECK(!owner[21] && word(owner.data()+4) == UINT32_MAX);
            if (dump) {
                std::cout << test << ' ' << tick;
                for (unsigned k : {0,4,8,12,16}) std::cout << ' ' << word(owner.data()+k);
                std::cout << ' ' << unsigned(owner[21]) << ' ' << state.loading << ' ' << state.playing
                          << ' ' << requested << ' ' << started << '\n';
            }
        }
        if (test == 4) CHECK(!requested && !started);
        else CHECK(playing && started && requested >= 2);
        preview.release(state);
        CHECK(!playing && !state.loading && !state.queued);
    }
    // A missing file and cancellation while the worker is active must
    // never start the previous bank, even if an old stream still exists.
    for (bool missing : {true,false}) {
        Preview preview;
        Preview::State state{};
        state.queued = 43;
        unsigned stopped = 0;
        preview.stop = [&] { ++stopped; };
        preview.busy = [] { return true; };
        preview.request = [=](unsigned) { return !missing; };
        preview.play = [] { throw Error("Stale preview started"); return false; };
        preview.complete(state);
        CHECK(state.failed == (missing ? 43u : 0u));
        CHECK(state.loading == (missing ? 0u : 43u));
        preview.release(state);
        CHECK(stopped == (missing ? 1u : 2u) && !state.loading);
    }
}
void battleFlow(AvsTasks &tasks,AvsDescriptors &descriptors,std::string_view output,
                const OriginalGameTables *module) {
    using Post = Dispatch::PostCaution;
    const bool dump = output == "--battle", dumpPanels = output == "--music-panels";
    const bool dumpInfo = output == "--music-info", dumpSelection = output == "--music-selection";
    const bool dumpEntry = output == "--music-entry", dumpGuide = output == "--music-guide";
    const bool dumpWindows = output == "--music-windows", dumpMemory = output == "--music-memory";
    for (unsigned trial = 0; trial < (dumpGuide ? 7u : 16u); ++trial) {
        const auto test = dumpGuide ? (trial == 6 ? 13u : 0u) : trial;
        const auto genre = dumpGuide && trial < 6 ? trial : 0u;
        const auto targetSong = genre ? genre*3 : 42u;
        if ((dumpMemory || dumpSelection || dumpEntry) && test != 0 && test != 1 && test != 13) continue;
        const auto expectedSort = test >= 13 ? 2u : test == 1 ? 1u : 0u;
        if ((dump || dumpPanels || dumpInfo) && test) break;
        if (dumpWindows && test > 1) break;
        const auto free = tasks.freeCount();
        Dispatch d;
        Dispatch::BootServices services{};
        Dispatch::SceneOverlays::Menu menu{};
        Dispatch::SceneOverlays overlays{};
        overlays.menu = &menu;
        services.app.overlays = &overlays;
        menu.apply = [](unsigned id) { CHECK(id == 2); };
        Post post;
        services.app.postCaution = &post;
        std::array<uint8_t,760> render{};
        post.render = {render.data(),render.size()};
        post.tasks = &tasks;
        const auto id = test == 1 ? 7u : 8u;
        unsigned starts = 0, prepares = 0, jackets = 0, finishes = 0, releases = 0;
        uint8_t *flow = nullptr, *scene = nullptr;
        std::vector<unsigned> rows;
        std::vector<std::pair<uint8_t *,unsigned>> children;
        post.beginBattle = [&](bool local) { CHECK(local == (id == 7) && ++starts == 1); };
        post.beforeBattleScene = [&](unsigned child) {
            CHECK(child == 25 && word(flow+44) == 1 && word(flow+48) == 25);
            CHECK(starts == 1 && !scene);
        };
        post.nextBattleScene = [](unsigned) -> unsigned { throw Error("Unexpected battle resume"); };
        post.endLocalBattle = [] {};
        size_t attachedBlocks = 0, attachedBytes = 0;
        post.enterMusicSelect = [&] {
            attachedBlocks = d.state().allocations;
            attachedBytes = d.state().bytes;
            CHECK(scene && word(scene) == 0x1029090c && word(scene+0x130) == 0x10293f04);
            CHECK(scene[0x81] && word(scene+0x1c8) == UINT32_MAX && scene[0x201]);
            CHECK(word(scene+0x1d4) && word(scene+0x1ec) && word(scene+0x208) == UINT32_MAX);
            for (unsigned i = 1; i <= 30; ++i) CHECK(scene[0x1a8+i] == 1);
            if (dump) {
                std::vector<uint8_t> owner(scene+44,scene+0x220);
                for (unsigned field : {0x9c,0xb0,0x1d4,0x1ec}) {
                    CHECK(word(scene+field));
                    std::fill_n(owner.data()+field-44,4,0);
                }
                emit(owner.data(),owner.size());
            }
            return Post::MusicSelectEntry{test != 1,id == 8,expectedSort};
        };
        post.prepareMusicSelect = [&] {
            CHECK(word(scene+0x204) == expectedSort && ++prepares == 1);
            CHECK(menu.ready && menu.current == 2 && menu.timerPending == (test != 1));
            CHECK(menu.countdown == (test == 1 ? -1 : 1200));
            return false;
        };
        uint32_t workerToken = 0;
        post.load = [&](unsigned row) {
            if (!workerToken) workerToken = AvsThreadLocal::currentDescriptor();
            CHECK(workerToken && workerToken == AvsThreadLocal::currentDescriptor());
            CHECK(!children.empty() && children.front().second == 0x2f3f4);
            CHECK(row == Post::musicSelect.at(rows.size()));
            rows.push_back(row);
            return test != 2 || row != 44;
        };
        post.loadSmallJackets = [&] {
            CHECK(rows.size() == 21 && ++jackets == 1);
            if (test == 3) throw Error("Jacket fixture failure");
        };
        post.finishMusicSelect = [&] {
            CHECK(jackets == 1 && ++finishes == 1);
            CHECK(!scene[0x201] && word(scene+44) == 1);
            if (dump) {
                for (const auto &[p,n] : children) {
                    std::vector<uint8_t> block(p,p+n);
                    // Normalize native references. No image or song bytes are dumped.
                    for (unsigned i = 0; i+4 <= n; i += 4) {
                        const auto token = word(p+i);
                        const auto first = word(scene+184)>>16;
                        const auto index = (token>>16)-first;
                        if (index < children.size() && (token&0xffff) < children[index].second) {
                            const uint32_t normalized = ((index+1)<<16) | (token&0xffff);
                            std::memcpy(block.data()+i,&normalized,4);
                        }
                    }
                    emit(block.data(),block.size());
                }
                for (unsigned row : rows) std::cout << "row " << row << '\n';
            }
            return test != 0;
        };
        post.bind = [&](unsigned sceneId) { CHECK(sceneId == 25 && finishes == 1); };
        std::vector<std::pair<uint8_t *,unsigned>> pool;
        bool binding = false, records = false;
        post.bindMusicPanels = [&] {
            CHECK(!binding && finishes == 1);
            binding = true;
            return Post::MusicPanelLayout{1.f,328,154,-4,774};
        };
        post.musicPanelRecords = [&](uint8_t *catalog,size_t length) {
            CHECK(!records && length == 0x2f3f4 && word(catalog) == 42);
            records = true;
            CHECK(pool.size() == 1984 && pool[0].second == 12 && pool[1].second == 12244);
            const auto *array = pool[1].first;
            CHECK(word(array) == 60);
            const auto head = (word(array+4+112)>>16)-2;
            auto block = [&](uint32_t token) {
                const auto index = (token>>16)-head;
                CHECK(index < pool.size() && (token&65535) < pool[index].second);
                return pool[index].first+(token&65535);
            };
            const auto *jacket = pool[0].first;
            for (unsigned i = 0; i < 60; ++i) {
                const auto *view = array+4+i*204;
                CHECK(word(view) == 0x1028f7dc && !view[12] && !view[13]);
                CHECK(word(view+16) == 57 && word(view+136) == 11);
                if (i == 59) CHECK(!word(view+200));
                else CHECK(block(word(view+200)) == view+204);
                const auto *button = block(word(view+28));
                CHECK(button[104] && !std::memcmp(view+76,button+16,16));
                CHECK(word(button+16) == 18 && word(button+28) == 140);
                const auto *layers = block(word(view+100));
                CHECK(word(view+104) == 6 && word(layers) == 12+8*i);
                jacket = block(word(jacket));
                CHECK(word(jacket+8) == word(view+144));
                CHECK(word(block(word(view+176))+104) == 13);
            }
            CHECK(block(word(jacket)) == pool[0].first);
            const auto *folder = block(word(catalog+4));
            CHECK(folder == pool[1982].first && word(folder) == 0x1028f640);
            CHECK(word(folder+629728) == 328 && word(folder+629732) == 154);
            for (unsigned i = 0; i < 3780; ++i) {
                const auto offset = word(folder+477792+4*i);
                CHECK(offset == 9072+i*124 && word(folder+offset) == 0x1028f7a0);
                CHECK(word(folder+offset+32) == UINT32_MAX && word(folder+offset+116) == UINT32_MAX);
            }
            if (dumpPanels) {
                for (auto &movie : Post::musicPanelMovies)
                    std::cout << movie.package << ' ' << movie.name << ' ' << movie.level << ' '
                              << movie.play << ' ' << movie.visible << '\n';
                for (size_t i = 1; i < pool.size(); ++i) {
                    auto [p,n] = pool[i];
                    std::vector<uint8_t> normalized(p,p+n);
                    for (size_t j = 0; j+4 <= n; j += 4) {
                        const auto token = word(p+j);
                        const auto index = (token>>16)-head;
                        if (index >= pool.size() || (token&65535) >= pool[index].second) continue;
                        const uint32_t v = index ? (index<<16) | (token&65535) : 0xffff0000u;
                        std::memcpy(normalized.data()+j,&v,4);
                    }
                    emit(normalized.data(),normalized.size());
                }
            }
        };
        post.buildMusicFolder = [&](AvsArenaSpan catalog,AvsArenaSpan folder) {
            CHECK(records && catalog.size == 0x2f3f4 && folder.size == 0x99c24);
            CHECK(word(catalog.data) == 42 && word(folder.data+12) == 7);
        };
        post.captionSpace = [] { return 1.f; };
        size_t infoStart = 0, friendStart = 0;
        bool recommendations = false;
        size_t recStart = 0, jumpStart = 0, sortStart = 0, genreStart = 0, shopStart = 0;
        post.bindMusicInfo = [&](bool shop) {
            if (shop) {
                CHECK(genreStart && !shopStart && children.size() == genreStart+13);
                shopStart = children.size();
                return Post::MusicInfoLayout{};
            }
            CHECK(records && !infoStart);
            infoStart = children.size();
            return Post::MusicInfoLayout{};
        };
        post.musicFriends = [&] {
            friendStart = children.size();
            CHECK(friendStart == infoStart+98);
            std::vector<Post::FriendRow> entries{{0,0,0,0,41,{}}};
            if (test == 1) {
                entries.push_back({1,2,4,10,45,{}});
                entries.push_back({2,3,4,9,49,{}});
                entries.push_back({3,3,2,11,51,{}});
            }
            return entries;
        };
        post.bindFriendCards = [] { return Post::FriendLayout{289,57,310}; };
        post.friendRecommendations = [&] {
            CHECK(!recommendations && children.size() == friendStart+244);
            recommendations = true;
            const auto first = word(scene+184)>>16;
            const auto *info = children[1].first;
            const auto *detail = children[4].first;
            const auto *friends = children[7].first;
            CHECK(word(info) == 0x1028f734 && word(info+56) == 10 && word(info+64) == 9);
            CHECK(word(detail) == 0x1028f6e4 && word(detail+48) == 8 && !detail[12]);
            CHECK(word(friends+4) == 289 && word(friends+8) == 57 && friends[85]);
            CHECK(word(friends+88) == expectedSort);
            if (test == 1) {
                const auto *sorted = children.at(friendStart).first;
                CHECK(children.at(friendStart).second == 128);
                CHECK(word(sorted) == 2 && word(sorted+32) == 1 && word(sorted+64) == 3 && !word(sorted+96));
            }
            CHECK(word(scene+180) == 3);
            if (dumpInfo) {
                for (const auto &d : Post::musicInfoMovies)
                    std::cout << d.package << ' ' << d.name << ' ' << d.level << ' '
                              << d.play << ' ' << d.visible << '\n';
                // The PE probe constructs each owner immediately before binding.
                // Place the native constructor blocks in that same comparison order.
                std::vector<size_t> sequence;
                auto append = [&](size_t start,size_t count) {
                    for (size_t i = 0; i < count; ++i) sequence.push_back(start+i);
                };
                append(1,3);
                append(infoStart,56);
                append(4,3);
                append(infoStart+56,41);
                append(7,2);
                append(friendStart,242);
                std::vector<uint32_t> ids(children.size());
                for (unsigned i = 0; i < sequence.size(); ++i) ids[sequence[i]] = i+1;
                for (auto index : sequence) {
                    const auto [p,n] = children.at(index);
                    std::vector<uint8_t> normalized(p,p+n);
                    for (unsigned field = 0; field+4 <= n; field += 4) {
                        const auto token = word(p+field);
                        const auto ref = (token>>16)-first;
                        if (ref >= ids.size() || !ids[ref] || (token&65535) > children[ref].second) continue;
                        const uint32_t v = (ids[ref]<<16) | (token&65535);
                        std::memcpy(normalized.data()+field,&v,4);
                    }
                    emit(normalized.data(),normalized.size());
                }
            }
            recStart = children.size();
            Post::Recommendations groups;
            if (test) {
                constexpr unsigned skills[] = {0,9,120,1450,10928,0,0,9764};
                for (unsigned i : {0,1,2,3,4,5,7})
                    groups[i/5].push_back({4+36*i,11+i,1+i,skills[i],int(i)-1,i == 1,{}});
            }
            return groups;
        };
        post.bindRecommendations = [&](const Post::Recommendations &groups) {
            CHECK(groups[0].size() == (test ? 5 : 0));
            CHECK(groups[1].size() == (test ? 2 : 0));
            return Post::RecommendationLayout{};
        };
        post.bindSortJump = [&] {
            jumpStart = children.size();
            CHECK(jumpStart == recStart+(test ? 80u : 57u));
        };
        post.bindSortWindow = [&] {
            sortStart = children.size();
            CHECK(sortStart == jumpStart+18);
            return test == 11 ? 0u : 0x10000008u;
        };
        post.bindGenreWindow = [&] {
            genreStart = children.size();
            CHECK(genreStart == sortStart+19);
        };
        post.bindRivalWait = [&] {
            CHECK(shopStart && children.size() == shopStart+57);
            return std::array<int32_t,4>{19,764,730,20};
        };
        auto emitWindows = [&] {
            const auto first = word(scene+184)>>16;
            auto owner = [&](unsigned field) { return (word(scene+field)>>16)-first; };
            auto atToken = [&](uint32_t token) {
                const auto &block = children.at((token>>16)-first);
                CHECK((token&65535) < block.second);
                return block.first+(token&65535);
            };
            const auto *rec = children.at(owner(248)).first;
            CHECK(word(rec+104) == 6 && word(rec+112) == 10 && word(rec+96) == (test ? 24u : 17u));
            for (unsigned i = 0; i < 2; ++i) {
                const unsigned n = test ? (i ? 2 : 5) : 0;
                const auto *list = atToken(word(rec+224+i*4));
                CHECK(word(list+24) == 5 && word(list+28) == n && list[92] == (n > 3));
                const auto *scroll = atToken(word(list+104));
                float range;
                std::memcpy(&range,scroll+1372,sizeof range);
                CHECK(range == (n == 5 ? 228.f : 0.f));
            }
            CHECK(word(scene+180) == 8);
            CHECK(word(children.at(owner(236)).first+24) == 9);
            const auto *bar = children.at(owner(216)).first;
            CHECK(word(bar+204) == 730 && !bar[84]);
            for (unsigned i = 0; i < 30; ++i) CHECK(scene[425+i]);
            CHECK(word(children.at(owner(204)).first+80) == 8);
            CHECK(word(children.at(owner(208)).first+24) == 9);
            CHECK(word(children.at(owner(228)).first+40) == 6);
            CHECK(word(children.at(owner(232)).first+44) == 1);
            if (!dumpWindows) return;
            for (const auto &m : Post::recommendationMovies)
                std::cout << m.package << ' ' << m.name << ' ' << m.level << ' ' << m.play << ' ' << m.visible << '\n';
            // Place the existing constructor blocks immediately before each
            // corresponding binding. The oracle uses isolated component roots.
            std::vector<size_t> sequence;
            auto append = [&](size_t start,size_t count) {
                for (size_t i = 0; i < count; ++i) sequence.push_back(start+i);
            };
            append(owner(248),5);
            append(recStart,jumpStart-recStart-1);
            append(owner(204),1);
            append(jumpStart,sortStart-jumpStart);
            append(owner(208),6);
            append(sortStart,genreStart-sortStart-2);
            append(owner(228),1);
            append(genreStart,8);
            append(owner(232),1);
            append(genreStart+9,shopStart+56-genreStart-9);
            append(owner(236),1);
            append(shopStart+57,5);
            append(owner(216),1);
            append(shopStart+62,1);
            std::vector<uint32_t> ids(children.size());
            for (unsigned i = 0; i < sequence.size(); ++i) ids.at(sequence[i]) = i+1;
            for (auto index : sequence) {
                const auto [p,n] = children.at(index);
                std::vector<uint8_t> normalized(p,p+n);
                for (unsigned field = 0; field+4 <= n; field += 4) {
                    const auto token = word(p+field);
                    const auto ref = (token>>16)-first;
                    if (ref >= ids.size() || !ids[ref] || (token&65535) > children[ref].second) continue;
                    const uint32_t value = (ids[ref]<<16) | (token&65535);
                    std::memcpy(normalized.data()+field,&value,4);
                }
                emit(normalized.data(),normalized.size());
            }
        };
        size_t memoryStart = 0;
        bool networkReady = false;
        const bool event = test == 13 || test == 14;
        post.musicMemory = [&](bool enabled) {
            CHECK(enabled == (test != 0));
            Post::MemoryWindow state{};
            state.local = id == 7;
            state.enabled = enabled;
            state.event = event;
            state.page = event;
            if (event) {
                for (unsigned i = 0; i < 21; ++i) {
                    auto &card = state.cards[i];
                    card.song = module ? module->composerSongs[i] : 42+i;
                    card.difficulty = module ? module->composerDifficulties[i] : i%4;
                    card.level = module ? module->catalog.at(card.song).levels.at(card.difficulty)-1 : 4;
                    card.jacket = module ? module->unlockSongs.at(card.song).jacket[0]+"s" : "fixture";
                    card.cleared = i == 0 || i == 2 || i == 13;
                }
            }
            return state;
        };
        post.bindMusicMemory = [&](const Post::MemoryWindow &state,unsigned sort) {
            CHECK(sort == expectedSort && state.event == event && !memoryStart);
            memoryStart = children.size();
            Post::MemoryLayers layers{};
            layers.list = 0x10000009;
            layers.plate = test == 15 ? 0 : 0x1000000a;
            return layers;
        };
        post.beginMusicSession = [&](bool levels) {
            CHECK(!networkReady && !levels && memoryStart);
            networkReady = true;
            const auto base = word(scene+184)>>16;
            auto index = [&](unsigned field) { return (word(scene+field)>>16)-base; };
            CHECK(word(scene+180) == (event ? 14u : 13u));
            CHECK(word(scene+352) == 1 && word(scene+324) == 795 && word(scene+332) == 450);
            for (unsigned i = 0; i < 4; ++i) {
                const auto *button = children.at(index(256+4*i)).first;
                CHECK(!button[12] && button[44] == (i < 2 || (i == 2 ? test != 0 : event)));
                CHECK(!std::strcmp(reinterpret_cast<const char *>(button+229),"touch"));
            }
            const auto *switchImage = children.at(index(276)).first;
            CHECK(!std::strcmp(reinterpret_cast<const char *>(switchImage+56),Post::friendSwitchImage(expectedSort)));
            CHECK(bool(word(scene+300)) == event);
            if (!dumpMemory) return;
            // Match the PE constructor order, normalizing just the enclosing
            // scene list endpoints and the one-based component references.
            std::vector<size_t> order{index(220),index(292),index(296),index(296)+1,index(296)+2};
            for (auto i = memoryStart; i < children.size(); ++i) order.push_back(i);
            std::vector<uint32_t> ids(children.size());
            for (unsigned i = 0; i < order.size(); ++i) ids.at(order[i]) = i+1;
            auto normalize = [&](const uint8_t *p,unsigned n) {
                std::vector<uint8_t> bytes(p,p+n);
                for (unsigned j = 0; j+4 <= n; j += 4) {
                    const auto token = word(p+j);
                    const auto ref = (token>>16)-base;
                    if (ref >= ids.size() || !ids[ref] || (token&65535) >= children[ref].second) continue;
                    const auto value = (ids[ref]<<16) | (token&65535);
                    std::memcpy(bytes.data()+j,&value,4);
                }
                return bytes;
            };
            const auto parent = normalize(scene+252,40);
            emit(parent.data(),parent.size());
            emit(scene+304,109);
            for (const auto i : order) {
                auto [p,n] = children.at(i);
                auto bytes = normalize(p,n);
                if (i == memoryStart+2) std::fill_n(bytes.data()+4,4,0);
                if (i == children.size()-4) std::fill_n(bytes.data(),4,0);
                emit(bytes.data(),bytes.size());
            }
        };
        post.initialMusicChoice = [&] {
            CHECK(networkReady && word(scene+88) == 0x100e71b0 && word(scene+500) == 1);
            return Post::MusicChoice{42,1,310,1234};
        };
        bool selected = false, timed = false, polled = false;
        post.pollMusicSession = [&](bool cancel) {
            CHECK(!cancel && timed && scene[460] == !polled);
            if (!polled) CHECK(word(scene+132) == 1 && scene[128]);
            polled = true;
            return false;
        };
        unsigned musicTicks = 0, musicCues = 0, guideTicks = 0, liveTicks = 0;
        bool confirmed = false;
        post.preview.busy = [] { return false; };
        post.preview.stop = [] {};
        post.preview.request = [&](unsigned song) {
            CHECK(song == targetSong);
            return false;
        };
        post.preview.play = [] { throw Error("Unexpected preview after refusal"); return false; };
        post.genrePose = [](bool out,unsigned age) {
            Post::GenrePose pose{};
            pose.ended = out && age >= 29;
            pose.frame = out ? 30+age : std::min(15u,age);
            for (unsigned i = 0; i < 6; ++i)
                pose.areas[i] = {1,0,0,1,float(58+226*(i%3)),float(603+96*(i/3)),{0,200,0,72}};
            return pose;
        };
        // A published status of zero belongs to the live matching path.
        post.matchingAvailable = [] { return true; };
        post.confirmMusic = [&](unsigned song,unsigned diff,unsigned reason) {
            CHECK(song == targetSong && diff == 1 && reason == 6 && !confirmed);
            confirmed = true;
            return 0x100e4e60u;
        };
        uint8_t *activeFolder = nullptr;
        post.musicEntry = [&] { return Post::MusicEntry{3,false,test != 1}; };
        post.describeMusic = [&](unsigned song,unsigned diff,bool levels) {
            CHECK(song == targetSong && diff == 1 && !levels);
            Post::SelectedMusic choice{};
            choice.song = song;
            choice.difficulty = diff;
            choice.levels = levels;
            choice.available = {true,true,false,false};
            choice.values = {7,42,0,0};
            choice.sort = 6;
            choice.category = 14;
            return choice;
        };
        post.musicBaseAnimated = [](unsigned song,unsigned difficulty) { return song == 42 && difficulty == 1; };
        post.play = [&](int32_t cue) {
            if (!musicCues) CHECK(cue == 23318);
            else CHECK(cue == 0x2000+94*80 || cue == 0x2000+93*80 || cue == 0x2000+214*80 ||
                       cue == 0x2000+219*80 || cue == 0x2000+198*80);
            ++musicCues;
        };
        post.musicGrid = [&](unsigned age) {
            CHECK(age <= 4 && age == musicTicks);
            Post::MusicGrid grid{age == 4 ? 1u : 8u+age,8,{}};
            grid.markers.fill(true);
            return grid;
        };
        post.musicJumpAreas = [](unsigned sort) {
            CHECK(sort == 6);
            std::array<Dispatch::StartArea,15> areas{};
            areas[0] = {1,0,0,1,120,676,{0,45,0,30}};
            return areas;
        };
        post.drawMusic = [&](const Post::MusicFrame &current,std::vector<BootLabel> &) {
            CHECK(current.age == musicTicks && current.effectFrame == (musicTicks+1)%80);
            if (current.genreVisible) {
                CHECK(!current.interactive && test != 1);
                if (test == 13 && guideTicks == 5) menu.countdown = 0;
                ++guideTicks;
            }
            if (current.method == 0x100e5b80 && !confirmed) {
                CHECK(current.interactive && !current.genreVisible);
                if (!liveTicks && test != 1) CHECK(menu.countdown > 4100);
                if (++liveTicks >= 3) { menu.timerEnabled = true; menu.countdown = 0; }
            }
            CHECK(current.sort == 6 && current.gridMoving == (musicTicks < 4) && current.groups[0]);
            CHECK(current.numbers[0] == int(std::min(7u,musicTicks+2)));
            CHECK(current.numbers[1] == int(std::min(42u,5+4*musicTicks)));
            CHECK(!current.friends.empty() && current.friendsBy == expectedSort);
            CHECK(current.cards.size() == (test == 13 ? 0u : 15u));
            if (!current.cards.empty() && musicTicks <= 40 && (test != 1 || musicTicks < 3)) {
                CHECK(current.cards[0].song == 15 && current.cards[0].x == -332 && current.cards[0].y == 774);
                CHECK(current.cards[3].selected && current.cards[3].x == -4);
                CHECK(current.cards[3].animatedBase && !current.cards[0].animatedBase);
                CHECK(current.cards[3].captionAge == musicTicks);
            }
            CHECK(word(render.data()+748) == (musicTicks > 40 ? 0 : 40-musicTicks));
            if (!musicTicks && dumpSelection) {
                emit(scene+120,20);
                emit(render.data()+744,16);
            }
            if (dumpGuide && current.method == 0x100e6fa0) {
                std::cout << trial << ' ' << word(scene+132) << ' ' << word(scene+120)
                          << ' ' << word(scene+124) << ' ' << unsigned(scene[128]) << ' ' << word(scene+136)
                          << ' ' << word(scene+112) << ' ' << word(scene+416) << ' ' << word(activeFolder+56)
                          << ' ' << word(activeFolder+60) << ' ' << unsigned(activeFolder[76])
                          << ' ' << word(activeFolder+40) << ' ' << word(activeFolder+68) << '\n';
            }
            if (dumpEntry && musicTicks <= 40) {
                std::cout << test << ' ' << current.age << ' ' << word(scene+120) << ' ' << word(scene+124)
                          << ' ' << unsigned(scene[128]) << ' ' << word(scene+132) << ' ' << word(scene+136)
                          << ' ' << word(render.data()+748) << ' ' << word(scene+112)
                          << ' ' << word(activeFolder+56) << ' ' << word(activeFolder+60)
                          << ' ' << unsigned(activeFolder[76]) << ' ' << word(activeFolder+40)
                          << ' ' << word(activeFolder+52) << ' ' << current.cards.size();
                for (const auto &card : current.cards)
                    std::cout << ' ' << card.view << ' ' << card.song << ' ' << card.difficulty
                              << ' ' << card.x << ' ' << card.y << ' ' << card.selected;
                std::cout << '\n';
            }
            if (test == 1 && (musicTicks == 2 || musicTicks == 13 || musicTicks == 29)) {
                const float impulse = musicTicks == 2 ? -160.f : 90.f;
                std::memcpy(activeFolder+48,&impulse,4);
            }
            ++musicTicks;
        };
        post.restoreMusicFolder = [&](AvsArenaSpan catalog,AvsArenaSpan folder) {
            CHECK(networkReady && word(catalog.data) == 42 && folder.size == 0x99c24);
            CHECK(word(scene+416) == 42 && word(scene+420) == 1);
            activeFolder = folder.data;
            folder.data[9] = 1;
            if (test != 13) {
                auto set = [&](unsigned offset,uint32_t value) { std::memcpy(folder.data+offset,&value,4); };
                set(4,0);
                set(20,42);
                set(24,1);
                set(28,18);
                set(32,0);
                set(7684,6);
                if (dumpGuide) {
                    set(7688,6);
                    for (unsigned i = 0; i < 6; ++i) {
                        set(7692+16*i,Post::genreImages[i]);
                        set(7696+16*i,i*3);
                        set(7700+16*i,i*3+3);
                        set(7704+16*i,i*328);
                    }
                }
                for (unsigned i = 0; i < 18; ++i) {
                    set(492912+4*i,9072+124*i);
                    set(9072+124*i+20,i ? i+1 : 43);
                    set(9072+124*i+24,i && !dumpGuide ? 0 : 1);
                    set(9072+124*i+32,i);
                }
            }
            folder.data[8380] = 2;
            folder.data[9071] = 17;
            Post::SelectedMusic choice{};
            choice.song = 42;
            choice.difficulty = 1;
            choice.category = test == 13 ? 36 : 14;
            choice.sort = 6;
            choice.levels = false;
            choice.available = {true,true,false,false};
            choice.values = {7,42,0,0};
            choice.extent = 328.f;
            return choice;
        };
        post.bindSelectedMusic = [&](const Post::SelectedMusic &choice) {
            CHECK(choice.song == (selected ? targetSong : 42u) && choice.difficulty == 1);
            selected = true;
            Post::SongLabels labels{};
            labels.jacket = "sample";
            labels.low = 95;
            labels.high = test ? 194 : 95;
            labels.text = {u"Title",u"Artist"};
            labels.useText[1] = test != 13;
            return labels;
        };
        post.displayTiming = [&](unsigned mode,double rate) {
            CHECK(selected && !timed && mode == 7 && rate == 140);
            timed = true;
            const auto base = word(scene+184)>>16;
            auto child = [&](const uint8_t *slot) { return children.at((word(slot)>>16)-base).first; };
            const auto *info = child(scene+188), *jump = child(scene+204);
            CHECK(word(info+20) == 42 && word(info+24) == 1 && info[212] && !info[214]);
            CHECK(word(child(info+104)+212) == 3 && word(child(info+100)+28) == Post::musicInfoFirst+(test != 0));
            CHECK(word(child(info+200)+4) == 1 && word(child(info+200)+8) == 42);
            CHECK(word(child(info+200)+12) == 4 && word(child(info+204)+4) == UINT32_MAX);
            CHECK(!child(info+(test ? 144 : 132))[12] && (!test || child(info+156)[12]));
            CHECK(child(child(info+164)+92)[12] == (test != 13));
            CHECK(!std::strcmp(reinterpret_cast<const char *>(child(scene+272)+56),
                               test == 13 ? "shibori_bt_mylist" : "shibori_bt_level_14"));
            CHECK(word(jump+160) == 6 && word(jump+164) == (test == 13 ? 36u : 14u));
            CHECK(jump[168] == 2 && jump[859] == 17 && word(jump+36) == 0x1010ff40 && jump[48]);
            if (!dumpSelection) return;
            auto key = [&](const uint8_t *p) {
                const auto *image = child(p);
                std::cout << unsigned(image[12]) << " " << reinterpret_cast<const char *>(image+56) << "\n";
            };
            key(scene+272);
            for (unsigned i = 0; i < 14; ++i) key(info+104+i*4);
            std::cout << word(info+20) << " " << word(info+24) << " " << word(child(info+100)+28)
                      << " " << word(child(info+104)+212) << "\n";
            for (unsigned i = 0; i < 4; ++i) {
                const auto *number = child(info+196+i*4);
                std::cout << unsigned(child(info+84+i*4)[12]);
                for (unsigned j = 4; j <= 16; j += 4) std::cout << " " << word(number+j);
                std::cout << "\n";
            }
            std::cout << word(jump+36) << " " << word(jump+44) << " " << unsigned(jump[48])
                      << " " << word(jump+160) << " " << word(jump+164) << "\n";
            emit(jump+168,692);
        };
        post.release = [&](unsigned sceneId) {
            CHECK(sceneId == 25 && ++releases == 1);
            // A failed worker can finish in the update that launches it.
            // Check the published token after the owner's join in either order.
            const auto token = word(scene+68);
            CHECK(bool(scene[66]) == (test != 4) && bool(token) == (test != 4));
            CHECK(token == workerToken && (!token || !descriptors.lookup(token)));
            CHECK(tasks.freeCount() == free);
            // The constructor's two proxies and both list/tree sentinels
            // are retired with the complete or partial selection graph.
            CHECK(d.state().allocations+4 == attachedBlocks && d.state().bytes+40 == attachedBytes);
        };
        test::ProcessRig::startBattle(d,id,[&](size_t n) {
            if (test == 14 && memoryStart && children.size() == memoryStart+105)
                throw Error("Composer allocation failure");
            if (test == 4 && children.size() == 11) throw Error("Selection fixture allocation failure");
            if (binding && ((test == 5 && pool.size() == 819) || (test == 6 && n == 0x99c24)))
                throw Error("Music panel allocation failure");
            if ((test == 7 && infoStart && children.size() == infoStart+48) ||
                (test == 8 && infoStart && children.size() == infoStart+80) ||
                (test == 9 && friendStart && children.size() == friendStart+130))
                throw Error("Music controls allocation failure");
            if ((test == 10 && recStart && children.size() == recStart+60) ||
                (test == 12 && shopStart && children.size() == shopStart+32))
                throw Error("Window allocation failure");
            if (shopStart && children.size() == shopStart+63) {
                CHECK(n == 12);
                emitWindows();
            }
            auto block = memory(n);
            if (binding) pool.emplace_back(block.get(),unsigned(n));
            if (n == 56 && !flow) flow = block.get();
            if (n == 0x220 && !scene) scene = block.get();
            if (n == 0x2f3f4 || !children.empty()) children.emplace_back(block.get(),unsigned(n));
            return block;
        });
        std::string boundary;
        bool waited = false;
        try {
            for (unsigned tick = 0; tick < 180; ++tick) {
                OriginalCabinetInput::Frame input{};
                if (test == 0 && (guideTicks == 4 || guideTicks == 5 || guideTicks == 19))
                    input.contacts[0] = {99,true,guideTicks != 5,false,
                        guideTicks == 5 ? 756 : 158+226*int(genre%3),639+96*int(genre/3),false};
                CHECK(d.update(services,input));
                if (scene && scene[66] && !waited) {
                    CHECK(tasks.wait(word(scene+68)) == 0);
                    waited = true;
                }
                d.draw({},{});
                BootFrame frame;
                frame.advanceTransition(post.render);
                d.finishFrame();
            }
        } catch (const Error &e) { boundary = e.what(); }
        const std::string expected = test == 2 ? "Scene package failed: 44" :
            test == 3 ? "Jacket fixture failure" : test == 4 ? "Selection fixture allocation failure" :
            test == 15 ? "Music memory primitive unavailable" : test == 14 ? "Composer allocation failure" :
            test == 13 ? "Live music matching 100E4E60 unavailable" :
            test == 11 ? "Sort window primitive unavailable" : test >= 10 ? "Window allocation failure" :
            test >= 7 ? "Music controls allocation failure" : test >= 5 ?
            "Music panel allocation failure" : "Live music matching 100E4E60 unavailable";
        if (boundary != expected) throw Error("Unexpected selection failure: "+boundary);
        CHECK(prepares == 1 && releases == 1 && tasks.freeCount() == free);
        CHECK(finishes == unsigned(test < 2 || test >= 5));
        if (test != 2 && test != 3) CHECK(waited == (test != 4));
        CHECK(records == (test < 2 || test >= 7));
        CHECK(recommendations == (test < 2 || test >= 10));
        CHECK(networkReady == (test < 2 || test == 13) && timed == networkReady && polled == timed);
        if (networkReady) {
            CHECK(scene[0x203] == (test != 0) && word(flow+44) == 2);
            CHECK(word(scene+416) == targetSong && word(scene+420) == 1);
            CHECK(confirmed && liveTicks == 3 && musicCues == (test == 1 ? 3u : 6u+(genre != 0)));
            CHECK(test == 1 ? !guideTicks : guideTicks >= (test == 13 ? 50u : 65u));
            CHECK(!scene[460] && word(scene+456) == 3 && !word(render.data()+748));
        }
        d.stop();
    }
}
void scene4(unsigned seconds, bool busy, int diagnostic = -1, unsigned route = 0, unsigned batch = 0,
            std::string_view dump = {},const OriginalGameTables *module = nullptr) {
    const bool dumpCommon = dump == "--common-panel", dumpGuest = dump == "--guest",
               dumpResume = dump == "--resume", dumpTutorial = dump == "--tutorial",
               dumpCredit = dump == "--credit", dumpCaution = dump == "--caution",
               dumpOpening = dump == "--opening", dumpUnlock = dump == "--unlock",
               dumpChildren = dump == "--tutorial-children" || dump == "--tutorial-destinations", dumpGauges = dump == "--tutorial-gauges", dumpNotes = dump == "--tutorial-notes";
    AvsDescriptors descriptors(96);
    AvsMutexes mutexes(descriptors,32);
    const auto id = reinterpret_cast<uintptr_t>(&mutexes);
    AvsThreadLocal::bind(id);
    mutexes.registerCurrentThread(id);
    struct Cleanup {
        AvsMutexes &m;
        uintptr_t id;
        ~Cleanup() { m.unregisterCurrentThread(); AvsThreadLocal::unbind(id); }
    } cleanup{mutexes,id};
    auto image = importAvsBootConfig();
    image[88] = 1;
    const auto plan = planAvsThreadBootstrap(image,3);
    AvsNativeWorkerPool workers(plan,mutexes);
    AvsTasks tasks(descriptors,workers,plan);
    const auto freeTasks = tasks.freeCount();
    if (dump == "--battle" || dump == "--music-panels" || dump == "--music-info" || dump == "--music-windows" || dump == "--music-memory" || dump == "--music-selection" || dump == "--music-entry" || dump == "--music-guide" || (!busy && diagnostic == -1 && !route && dump.empty())) {
        battleFlow(tasks,descriptors,dump,module);
        if (!dump.empty()) return;
    }
    if (busy && !dumpCommon && !dumpGuest && !dumpResume && !dumpTutorial && !dumpCredit) {
        for (unsigned failure : {0u,1u,2u,3u,4u,5u}) {
            if (dumpCaution && failure) break;
            Dispatch d;
            Dispatch::Caution c{};
            Dispatch::BootServices services{};
            Dispatch::AppSelection selection{};
            Dispatch::SceneOverlays overlays{};
            Dispatch::SceneOverlays::Menu menu{};
            menu.current = 15;
            menu.ready = menu.timerEnabled = true;
            overlays.menu = &menu;
            services.app.selection = &selection;
            services.app.overlays = &overlays;
            services.app.caution = &c;
            std::array<uint8_t,760> render{};
            c.render = {render.data(),render.size()};
            c.tasks = &tasks;
            std::vector<unsigned> order;
            menu.apply = [&](unsigned id) { CHECK(!id); order.push_back(100); };
            c.load = [&](unsigned id) { order.push_back(id); return failure != id-26; };
            c.bind = [&] { order.push_back(29); };
            c.cue = [&](unsigned index) { order.push_back(index); };
            c.release = [&] { order.push_back(99); };
            c.extraCounter = [&] { return failure != 5; };
            c.incrementCounter = [&](unsigned index) { order.push_back(index); };
            c.setDisplayMode = [&](unsigned mode) { order.push_back(mode); };
            uint8_t *state = nullptr, *scene = nullptr;
            bool loading = false;
            test::ProcessRig::startCaution(d,[&](size_t size) {
                if (loading && ((failure == 3 && size == 72) || (failure == 4 && size == 4)))
                    return std::unique_ptr<uint8_t[]>{};
                auto block = memory(size);
                if (!loading && size == 88) scene = block.get();
                if (loading && size == 72) state = block.get();
                return block;
            });
            CHECK(scene && word(scene) == 0x102920a4);
            loading = true;
            if (failure && failure < 5) {
                bool failed = false;
                try { d.update(services); } catch (const Error &) { failed = true; }
                CHECK(failed);
                d.stop();
                CHECK(order.back() == 99 && tasks.freeCount() == freeTasks);
                continue;
            }
            render[742] = 1;
            BootFrame capture;
            capture.advanceTransition(c.render);
            CHECK(capture.captureTransition && render[741] && !render[742]);
            for (unsigned tick = 0; tick < 164; ++tick) {
                OriginalCabinetInput::Frame input{};
                input.contacts[0] = {17,true,true,false,384,680,false};
                CHECK(d.update(services,input));
                CHECK(state && word(state+8) == 0x100be520);
                if (!tick) CHECK(tasks.wait(word(scene+68)) == 0);
                CHECK(word(state+0x28) == (tick == 0 ? 0u : tick <= 40 ? 1u : tick <= 162 ? 2u : 3u));
                CHECK(d.draw({},{}).labels.empty());
                BootFrame frame;
                frame.advanceTransition(c.render);
                CHECK(frame.captureTransition == (tick == 163));
                CHECK(frame.transitionAlpha == (tick < 40 ? (40-tick)*255/40 : tick == 163 ? 255u : 0u));
                if (dumpCaution)
                    std::cout << tick << ' ' << word(state+0x28) << ' ' << word(state+0x2c) << ' '
                              << unsigned(state[0x30]) << ' ' << word(state+0x38) << ' '
                              << word(render.data()+748) << ' ' << unsigned(frame.transitionAlpha) << '\n';
                d.finishFrame();
                CHECK(d.state().active == unsigned(tick < 163));
            }
            CHECK(selection.testEnabled && !menu.current && !menu.timerEnabled);
            CHECK(order == (failure == 5 ? std::vector<unsigned>{27,28,29,18,0,100,13,99} :
                                            std::vector<unsigned>{27,28,29,18,0,3,100,13,99}));
            d.stop();
            CHECK(tasks.freeCount() == freeTasks);
        }
        if (dumpCaution) return;
        for (unsigned routeId : {23u,123u,1023u,1123u,1223u,1323u,1423u,1523u,1623u,24u,27u,124u,223u,224u,227u,323u,423u,327u,427u,527u,627u,727u,827u,927u,1027u,1127u,1227u,1327u,1427u,1527u,1627u,1727u,1827u,1927u,2027u,2127u,2227u,2327u,2427u,2527u,2627u,2727u}) {
            if ((dumpChildren || dumpGauges || dumpNotes) && routeId != 27) continue;
            if ((dumpUnlock || dump == "--mode-entry") && routeId != 23) continue;
            if (dump == "--unlock-playback" && routeId != 1323) continue;
            if (dump == "--mode-info" && routeId != 1423) continue;
            if (dump == "--mode-choice" && routeId != 23 && routeId != 123 && routeId != 1023 &&
                routeId != 1123 && routeId != 1223) continue;
            if (dumpOpening && routeId != 24 && routeId != 124) continue;
            const auto sceneId = routeId%100;
            Dispatch d;
            Dispatch::PostCaution post{};
            Dispatch::BootServices services{};
            Dispatch::AppSelection selection{};
            services.app.selection = &selection;
            services.app.postCaution = &post;
            selection.route27 = sceneId == 27;
            selection.sessionFlag = sceneId == 24;
            unsigned prepared = 0, bound = 0, released = 0, selected = 0, chosen = 99, mark = 0;
            Dispatch::SceneOverlays::Menu menu{};
            Dispatch::SceneOverlays overlays{};
            overlays.menu = &menu;
            menu.apply = [&](unsigned row) { CHECK(row == (sceneId == 24 ? 24u : 1u)); };
            services.app.overlays = &overlays;
            selection.before27 = [&] { ++prepared; };
            CHECK(selection.next(22,false) == sceneId);
            std::array<uint8_t,760> render{};
            post.render = {render.data(),render.size()};
            post.tasks = &tasks;
            std::vector<unsigned> rows;
            post.load = [&](unsigned row) { rows.push_back(row); return routeId < 200 || routeId >= 300 || rows.size()!=2; };
            post.character = [] { return 86u; };
            post.networkMode = [&] { return routeId != 1123; };
            post.alternate = [] { return false; };
            post.modePhases = [] { return std::array<unsigned,4>{0,2,UINT32_MAX,86}; };
            post.hasModeInfo = [](unsigned phase) { return phase == 2 || phase == 82; };
            unsigned thumbnails = 0;
            post.smallModeInfo = [&](unsigned phase) {
                CHECK(phase == (thumbnails ? 82u : 2u));
                ++thumbnails;
                return std::string("fixture");
            };
            post.bindUnlocks = [] {};
            post.captionSpace = [&] {
                if (routeId == 323) throw Error("Caption metric failure");
                return 8.f;
            };
            post.bindMode = [&](bool normal) { CHECK(normal == (routeId != 1123)); };
            uint8_t *record = nullptr, *shade = nullptr;
            std::array<const uint8_t *,7> modeControls{};
            unsigned modeTicks = 0, modeResets = 0, modeCues = 0;
            bool preparedMode = false;
            post.bindModeOverlay = [&](const Dispatch::PostCaution::ModeIcons &icons) {
                CHECK(icons.count == 2 && icons.extraButtons == (routeId != 1123) && icons.labels[0] == "fixture");
                CHECK(icons.labels[1] == "fixture" && !icons.seen[0] && icons.seen[1]);
                return routeId == 423 ? 0u : 0x10000008u;
            };
            post.modeInfoSeen = [](unsigned id) { return id == 82; };
            std::optional<unsigned> choice;
            unsigned infoTicks = 0, infoCloses = 0;
            std::vector<unsigned> pages, infoCues;
            post.markModeInfo = [&](unsigned id) { pages.push_back(id); };
            post.hideModeInfo = [&] { ++infoCloses; };
            post.updateModeInfo = [&](const Dispatch::PostCaution::ModeInfoFrame &frame) {
                using Phase = Dispatch::PostCaution::ModeInfoFrame::Phase;
                CHECK((routeId == 1423 || routeId == 1623) && !infoCloses && !choice);
                CHECK(frame.id == (frame.slot ? 82u : 2u));
                Dispatch::PostCaution::ModeInfoResult result{};
                result.controls[0] = {1,0,0,1,264,1103,{0,240,0,90}};
                for (unsigned i = 0; i < 2; ++i)
                    result.controls[i+1] = {1,0,0,1,195.f+i*178,202,{0,200,0,100}};
                result.changed = frame.phase == Phase::changing && frame.age >= 4;
                result.ended = frame.phase == Phase::closing && frame.age == 11;
                ++infoTicks;
                return result;
            };
            post.prepareMode = [&] { preparedMode = true; };
            post.resetModeSession = [&] { CHECK(preparedMode); ++modeResets; };
            unsigned modeGrants = 0, sync = 0, confirmed = UINT32_MAX;
            post.collectUnlocks = [&] {
                CHECK(++modeGrants == 1 && modeTicks == 41);
                std::vector<Dispatch::PostCaution::Unlock> entries;
                if (routeId == 1523) entries = {{6,2,1,0,0},{13,435,8,15,0}};
                if (routeId == 1323) entries = {{6,2,1,0,0},{6,3,1,0,0},{1,1,0,0,0}};
                return entries;
            };
            unsigned rewardTicks = 0, closingTicks = 0, equipped = 0, presentations = 0, equipCues = 0;
            bool hidden = false;
            post.updateUnlock = [&](const Dispatch::PostCaution::UnlockFrame &frame) {
                CHECK(!hidden && !sync);
                Dispatch::PostCaution::UnlockResult result{};
                if (routeId == 1523) {
                    if (frame.closing) {
                        CHECK(rewardTicks == 819 && frame.age == closingTicks);
                        result.ended = ++closingTicks == 20;
                    } else if (rewardTicks < 341) {
                        CHECK(frame.movie == 1 && frame.age == rewardTicks);
                    } else {
                        CHECK(frame.movie == 6 && frame.age == rewardTicks-341);
                        result.coverEnded = frame.age == 176;
                        CHECK(frame.revealedAt == (frame.age >= 177 ? 177u : UINT32_MAX));
                    }
                    if (!frame.closing) ++rewardTicks;
                    return result;
                }
                CHECK(routeId == 1323);
                if (frame.closing) {
                    CHECK(rewardTicks == 173 && frame.age == closingTicks);
                    result.ended = ++closingTicks == 15;
                } else if (rewardTicks < 81) {
                    CHECK(frame.movie == 1 && frame.row.id == 2 && !frame.change && frame.age == rewardTicks);
                } else if (rewardTicks < 122) {
                    CHECK(frame.movie == 1 && frame.row.id == 3 && frame.change && frame.age == rewardTicks-81);
                } else {
                    CHECK(frame.movie == 3 && !frame.change && frame.age == rewardTicks-122);
                    CHECK(frame.equippedAt == (frame.age >= 41 ? 41u : UINT32_MAX));
                    result.equip = {1,0,0,1,437,699,{0,164,0,58}};
                }
                if (!frame.closing) ++rewardTicks;
                return result;
            };
            post.hideUnlock = [&] {
                CHECK(closingTicks == (routeId == 1523 ? 20u : 15u) && !hidden);
                hidden = true;
            };
            post.equipModeItem = [&](unsigned group,unsigned id) {
                CHECK(group == 1 && id == 1 && ++equipped == 1);
            };
            post.beginModeChoice = [&] { CHECK(routeId != 1323 || hidden); ++sync; return true; };
            post.submitModeChoice = [&](unsigned value) { CHECK(!choice); choice = value; };
            post.takeModeChoice = [&] { auto result = choice; choice.reset(); return result; };
            post.confirmMode = [&](unsigned value) {
                CHECK(confirmed == UINT32_MAX && word(record+0x128) == value);
                confirmed = value;
            };
            post.modeArea = [](unsigned i) {
                return Dispatch::StartArea{1,0,0,1,100.f,200.f+100*i,{0,300,0,80}};
            };
            post.updateMode = [&](unsigned tick) {
                if (tick > 40) {
                    if (dump == "--mode-choice") {
                        std::cout << routeId << ' ' << tick;
                        for (unsigned offset : {0x50,0x68,0x70,0x74,0x7c,0x80,0x128})
                            std::cout << ' ' << word(record+offset);
                        std::cout << ' ' << unsigned(record[0x78]);
                        for (const auto *button : modeControls) std::cout << ' ' << unsigned(button[12]);
                        std::cout << ' ' << word(render.data()+748) << '\n';
                    }
                    CHECK(modeTicks++ == tick);
                    return;
                }
                CHECK(modeResets == 1 && tick == modeTicks && word(render.data()+748) == 40-tick);
                CHECK(shade && !shade[12] && word(shade+0x10) == 22 && word(shade+0x40) == 0x3f800000);
                for (const auto *button : modeControls) CHECK(button && !button[12]);
                if (dump == "--mode-entry") {
                    std::cout << tick << ' ' << word(record+0x68) << ' ' << word(record+0x84)
                              << ' ' << unsigned(record[0x78]) << ' ' << word(render.data()+744)
                              << ' ' << word(render.data()+748) << ' ' << word(render.data()+752)
                              << ' ' << word(render.data()+756) << ' ' << modeCues;
                    for (const auto *button : modeControls) std::cout << ' ' << unsigned(button[12]);
                    for (unsigned off = 0x10; off < 0x44; off += 4) std::cout << ' ' << word(shade+off);
                    std::cout << ' ' << unsigned(shade[12]) << '\n';
                }
                ++modeTicks;
            };
            post.loadCharacter = [](unsigned id) { return id == 0; };
            post.displayMode = [&](unsigned mode) { CHECK(sceneId == 27 ? mode == 12 || mode == 13 || mode == 14 : mode == 6); };
            post.bind = [&](unsigned id) { bound = id; };
            post.release = [&](unsigned id) { released = id; };
            std::vector<uint32_t> primed;
            post.primeTutorialEffect = [&](uint32_t id) { primed.push_back(id); };
            post.tutorialTicks = [] { return 999u; };
            bool panelBound = false, skipChecked = false;
            const uint8_t *skipButton = nullptr, *sidePanel = nullptr;
            std::vector<std::pair<const uint8_t *,size_t>> children;
            bool readyBound = false;
            post.bindTutorialReady = [&] {
                CHECK(children.size() == 10 && !readyBound);
                const auto *labels = children[4].first;
                CHECK(children[4].second == 0x33b4 && word(labels) == 0x1028e82c);
                CHECK(word(labels+0x75c+0x78) == 0x3f800000);
                CHECK(word(labels+0x2934+0x53c) == 0x1028f424);
                CHECK(word(children[5].first+0xa0) == 98 && !children[7].first[0x6c]);
                if (dump == "--tutorial-children") {
                    for (auto [ptr,n] : children) {
                        for (size_t off = 0; off < n; off += 4)
                            std::cout << (off == 0x48 || off == 0x5c ? 0u : word(ptr+off)) << ' ';
                        std::cout << '\n';
                    }
                }
                if (routeId == 727) throw Error("Tutorial ready failure");
                readyBound = true;
            };
            unsigned phase = 0;
            post.bindTutorialDamage = [&](unsigned color) {
                CHECK(readyBound && color == unsigned(!dumpChildren) && phase == 0);
                ++phase;
            };
            post.bindTutorialCombo = [&] {
                CHECK(phase == 1 && children.size() == 12);

                CHECK(word(children[1].first+0x74) == 42);
                CHECK(!std::strcmp(reinterpret_cast<const char *>(children[10].first+0x38),dumpChildren ? "damage_eff_red" : "damage_eff_blue"));
                CHECK(!std::strcmp(reinterpret_cast<const char *>(children[11].first+0x38),dumpChildren ? "damage_eff_blue" : "damage_eff_red"));
                ++phase;
            };
            post.bindStageLines = [&](unsigned color,const FieldGeometry &) {
                CHECK(color == unsigned(!dumpChildren) && phase == 2 && word(children[2].first+0x8c) == 42);
                CHECK(word(children[2].first+0x68) == 19);
                if (routeId == 827) throw Error("Tutorial line failure");
                ++phase;
            };
            unsigned chips = 0;
            post.bindTutorialChip = [&](unsigned index,unsigned color,int x,int y) {
                CHECK(phase == 7 && color == unsigned(!dumpChildren));
                CHECK(index == (routeId == 1227 ? 2*chips : chips));
                CHECK(x == (index < 2 ? 128 : index < 4 ? 640 : 384));
                CHECK(y == (index%2 ? 431 : 871));
                CHECK(word(children[5].first+0x68) == 0x10151ef0);
                const auto *chip = children.back().first;
                CHECK(word(chip) == 0x1028e574 && word(chip+0x80) == index);
                CHECK(chip[0x8c] == !(index%2));
                ++chips;
                if ((routeId == 1127 || routeId == 1227) && index >= 4)
                    throw Error("Tutorial chip failure");
            };
            post.bindTutorialScore = [&](unsigned color) {
                CHECK(chips == 4 && color == unsigned(!dumpChildren));
                ++phase;
            };
            post.bindTutorialGauges = [&] {
                CHECK(phase == 8);
                const auto *score = children[7].first;
                CHECK(word(score+0x88) == unsigned(!dumpChildren) && word(score+0x8c) == unsigned(dumpChildren));
                CHECK(word(score+0x90) == 500 && word(score+0x94) == 750);
                const auto *rival = children.back().first;
                CHECK(!rival[12] && !std::strcmp(reinterpret_cast<const char *>(rival+0x38),
                                                 dumpChildren ? "score_rival_blue" : "score_rival_red"));
                ++phase;
                return routeId == 1327 ? 0u : 101u;
            };
            std::vector<const uint8_t *> gaugeRecords, gaugePaths;
            std::array<unsigned,10> jrColors{};
            unsigned jrSlots = 0, gaugeParts = 0;
            post.bindTutorialJR = [&](unsigned index,unsigned color) {
                CHECK(index == jrSlots && color == (unsigned(!dumpChildren)^(index/5)));
                CHECK(word(children[8].first+0x60) == 5+index);
                if (!index) {
                    const auto *clear = gaugeRecords.at(4);
                    CHECK(word(clear+0x18) == 1 && word(clear+0x14) == 43 && word(clear+0x78) == 100);
                }
                if (routeId == 1427 && index == 7) throw Error("JR slot failure");
                jrColors.at(index) = color;
                ++jrSlots;
            };
            post.bindGaugePart = [&](const std::string &name,const std::string &image) {
                CHECK(jrSlots == 10 && word(children[8].first+0x60) == 15+gaugeParts);
                if (!gaugeParts) CHECK(name == "cl_gauge_judge_just" && image == name);
                if (gaugeParts == 29) CHECK(image == "cl_gauge_ar_per_white");
                if (routeId == 1527 && gaugeParts == 26) throw Error("Gauge digit failure");
                ++gaugeParts;
            };
            unsigned sparks = 0, lanes = 0, longSprites = 0;
            post.createTutorialLongSprite = [&](unsigned kind) {
                CHECK(kind == (longSprites < 102 ? longSprites%3 : 3));
                if (routeId == 2427 && longSprites == 121) return 0u;
                return ++longSprites;
            };
            const uint8_t *objects = nullptr;
            std::vector<const uint8_t *> laneRecords;
            post.createTutorialSpark = [&] {
                CHECK(phase == 10 && sparks < 192);
                ++sparks;
                return routeId == 1827 && sparks == 111 ? 0u : sparks;
            };
            post.bindShutter = [&] {
                CHECK(gaugeParts == 30 && word(children[8].first+0x60) == 45);
                if (dumpGauges) {
                    CHECK(gaugeRecords.size() == 45 && gaugePaths.size() == 14);
                    for (unsigned i = 0; i < gaugeRecords.size(); ++i) {
                        const auto *q = gaugeRecords[i];
                        auto str = [](const uint8_t *p) { return reinterpret_cast<const char *>(p); };
                        if (i < 4) std::cout << "movie " << word(q+20) << ' ' << str(gaugePaths[i]) << ' ' << word(q+28);
                        else if (i == 4) std::cout << "clear " << word(q+24) << ' ' << str(q+28) << ' ' << word(q+20);
                        else if (i < 15) std::cout << "jr " << word(q+20) << ' ' << str(gaugePaths[i-1])
                            << (jrColors.at(i-5) ? " jr_gauge_tubu_blue" : " jr_gauge_tubu_red");
                        else std::cout << "part " << word(q+20) << ' ' << str(q+24) << ' ' << str(q+56);
                        std::cout << '\n';
                    }
                }
                ++phase;
            };
            post.bindTutorialBackground = [&](unsigned package) {
                CHECK(phase == 5 && package == 98);
                CHECK(word(children[4].first+0x68) == 0x1014c2a0);
                ++phase;
            };
            post.createTutorialLayer = [&] {
                CHECK(phase == 6 && word(children[5].first+0x98) == 2);
                CHECK(word(children[5].first+0xa8) && word(children[5].first+0xa0) == 98);
                ++phase;
                return routeId == 1027 ? 0u : 0x10000008u;
            };
            post.bindTutorialFrame = [&](const TutorialController &stage) {
                CHECK(phase == 3 && stage.framePackage == 92);
                ++phase;
            };
            post.tutorialCaptionSpace = [&] {
                const auto *frame = children[4].first;
                CHECK(phase == 4 && word(frame+0x98) == 3);
                CHECK(word(frame+0x3fc+0xc4) == 14 && word(frame+0x684+0xc4) == 609);
                CHECK(word(frame+0x684+0x98) == uint32_t(-10));
                CHECK(word(frame+0x3fc+0x98) == 37 && word(frame+0x684+0xcc) == 144);
                CHECK(word(frame+0x3fc+0xc8) == 1245 && word(frame+0x684+0xd0) == 94);
                const auto name = [&](unsigned slot) {
                    return reinterpret_cast<const char *>(frame+0x9c+slot*0xd8+0x38);
                };
                CHECK(!std::strcmp(name(0),"frame_round_06") && !std::strcmp(name(1),"frame_dif_b"));
                CHECK(!std::strcmp(name(2),dumpChildren ? "player_you_red" : "player_you_blue"));
                CHECK(!std::strcmp(name(3),dumpChildren ? "orb_red" : "orb_blue"));
                CHECK(!std::strcmp(name(4),"characard_s_000"));
                CHECK(!std::strcmp(name(5),dumpChildren ? "player_rival_blue" : "player_rival_red"));
                CHECK(!std::strcmp(name(6),dumpChildren ? "orb_blue" : "orb_red"));
                CHECK(!std::strcmp(name(7),"characard_s_008"));
                CHECK(word(frame+0x1644+0x1c) == 0x3042);
                if (routeId == 927) throw Error("Tutorial caption failure");
                ++phase;
                return 9.f;
            };
            post.bindTutorialPanel = [&] {
                CHECK(primed.size() == 9 && !panelBound);
                if (routeId == 527) throw Error("Tutorial panel failure");
                panelBound = true;
            };
            post.bindTutorialMovies = [](TutorialController &stage) {
                CHECK(stage.movies && stage.routeState[2] == 999*77);
                CHECK(stage.routeTable[29] == 14 && stage.routeTable[52] == -1);
                CHECK(stage.normalWindow[3] == 3 && stage.alternateWindow[3] == 4);
            };
            std::weak_ptr<TutorialController> controller;
            std::vector<const uint8_t *> slots;
            const uint8_t *effectQueue = nullptr;
            unsigned displayTicks = 0, polls = 0, effectTicks = 0;
            bool requestedEnd = false;
            unsigned musicStarts = 0, finishes = 0, timelineCalls = 0, stageTicks = 0;
            post.bindTutorialSession = [&](SessionOptions &options,TutorialController &) {
                options.onPresentationFrame = [&](const SessionSnapshot &snapshot) {
                    CHECK(snapshot.tick == int(stageTicks)-150);
                    ++stageTicks;
                };
            };
            post.finishTutorial = [&] { ++finishes; };
            post.displayTiming = [&](unsigned mode,double bpm) {
                CHECK(mode == (dumpChildren ? 14u : 13u) && bpm == 74.0);
            };
            post.playTutorialStream = [&] {
                CHECK(post.tutorialClock.tick == 0 && stageTicks == 150);
                ++musicStarts;
                return routeId != 2727;
            };
            post.tutorialStreamMs = [&] { return timelineCalls == 4 ? 200u : 0u; };
            post.tutorialTimeline = [&](uint32_t age,float opacity) {
                CHECK(opacity > 0 && opacity <= 1);
                if (!timelineCalls) CHECK(age == 0 && !musicStarts);
                if (timelineCalls == 4) CHECK(age == 12);
                ++timelineCalls;
                return Dispatch::PostCaution::TimelineFrame{age,4368,{1,0,0,1,484,222,{0,240,0,90}}};
            };
            post.tutorialMovieEnded = [&] { return routeId == 2627 && displayTicks == 6; };
            post.tutorialPromptsDone = [] { return true; };
            post.tutorialCompletion = [&](bool request) {
                if (request) {
                    CHECK(!requestedEnd);
                    CHECK(routeId == 2627 ? polls == 5 : timelineCalls == 22);
                    requestedEnd = true;
                } else ++polls;
                return requestedEnd;
            };
            post.updateStageEffect = [&](const Dispatch::PostCaution::StageEffectFrame &frame) {
                const auto movie = frame.movie, elapsed = frame.elapsed;
                CHECK(frame.x == 0 && frame.y == 1360 && !frame.slot);
                constexpr unsigned ids[] = {5,9,6,10};
                CHECK(movie == ids[effectTicks%4] && elapsed == effectTicks/4);
                ++effectTicks;
                return elapsed == 3;
            };
            post.updateTutorialGauges = [&](const Dispatch::PostCaution::GaugeFrame &frame) {
                if (displayTicks > 1) return 0x21fu;
                CHECK(phase == 17 && !frame.clear);
                const auto *score = children[7].first;
                CHECK(!score[0x15] && word(score+0x70) == 123 && word(score+0x74) == 456);
                CHECK(word(score+0x78) == 17 && word(score+0x84) == 4);
                CHECK(frame.jr[0] == 10 && frame.jr[1] == 7 && frame.jr[2] == 0);
                CHECK(frame.jr[5] == 10 && frame.jr[9] == 10);
                ++phase;
                return 0x21fu;
            };
            post.updateTutorialDisplay = [&](unsigned opacity,unsigned elapsed,
                                               const Dispatch::PostCaution::DangerFrame &warning) {
                CHECK(!warning.visible && !warning.pending && warning.opacity == 0);
                CHECK(displayTicks == elapsed);
                ++displayTicks;
                CHECK(opacity == std::min(100u,elapsed*2+1));
                if (elapsed) {
                    CHECK(word(children[3].first+0xa4) == std::min(100u,2*displayTicks));
                    if (elapsed >= 4) CHECK(!slots[0][20] && !word(slots[0]+0x74));
                    return;
                }
                CHECK(phase == 16 && opacity == 1);
                CHECK(word(children[0].first+0x84) == 1 && !children[0].first[0x80]);
                CHECK(word(children[3].first+0xa4) == 2 && word(children[3].first+0xa8) == 2);
                CHECK(word(children[4].first+0x75c+0x9c) == 1);
                CHECK(word(children[5].first+0x1c) == 2 && word(children[6].first+0x1c) == 2);
                ++phase;
            };
            post.startTutorialReady = [&] {
                auto stage = controller.lock();
                CHECK(stage && phase == 15 && stage->movies);
                stage->battle.displayedScore = {123,456};
                stage->players[0].combo = 17;
                stage->players[1].counts[4] = 4;
                stage->players[0].displayedJustReflec = 107;
                stage->players[1].displayedJustReflec = 500;
                CHECK(effectQueue && !word(effectQueue+16));
                unsigned ordinal = 0;
                for (unsigned movie : {5,9,6,10}) {
                    const auto *slot = slots.at(2*ordinal+ordinal%2);
                    CHECK(slot[20] && word(slot+0x68) == 1360 && word(slot+0x70) == movie);
                    CHECK(word(effectQueue+4*ordinal) != 0);
                    ++ordinal;
                    const auto &state = stage->movies->state(movie,0);
                    CHECK(state.layerPlaying && state.visible);
                }
                ++phase;
            };
            auto activationRandom = OriginalRandom::seeded(901);
            post.tutorialRandom = &activationRandom;
            post.stopTutorialStream = [&] {
                CHECK(phase == 10 && post.tutorialClock.tick == -150);
                ++phase;
            };
            unsigned passes = 0;
            post.hideTutorialLongSprites = [&] {
                CHECK(phase == 15 && passes == 1);
                phase = 11;
            };
            post.positionComboLines = [&](const Dispatch::PostCaution::ComboLines &points) {
                CHECK(phase == 13 && points[0].x == -100 && points[9].y == 0);
                ++phase;
            };
            post.activateTutorialLayers = [&](unsigned count,bool playSkip) {
                CHECK(phase == 14 && count == 4 && playSkip);
                ++passes;
                const auto *frame = children[4].first;
                CHECK(!frame[0x75c+12] && frame[0x810+12] && word(frame+0x68) == 0x1014c2a0);
                CHECK(!children[5].first[20] && children[5].first[0xa4]);
                CHECK(!children[6].first[20] && word(children[6].first+0x74) == 0x1014f930);
                CHECK(!children[7].first[21] && !children[9].first[21]);
                ++phase;
            };
            post.resetTutorialMovies = [&](unsigned first,unsigned count) {
                CHECK((phase == 11 && first == 6 && count == 1) ||
                      (phase == 12 && first == 7 && count == 2));
                ++phase;
            };
            post.tutorialController = [&](const MusicSheet &sheet) {
                CHECK(primed.size() == 9 && sheet.chart.bpm == 148);
                auto owner = std::make_shared<TutorialController>();
                if (!dumpChildren) owner->movieSettings[0] = 1;
                owner->mode = 6;
                owner->displayOption = 42;
                owner->battle.maxGauge[3] = 500;
                owner->battle.maxGauge[4] = 750;
                owner->topAssist = true;
                owner->centerTop = routeId == 1127 || routeId == 1227;
                owner->hideOpponentTop = routeId == 1227;
                owner->framePlayers[0].portrait = "characard_s_000";
                owner->framePlayers[1].portrait = "characard_s_008";
                owner->framePlayers[0].offset[1] = 37;
                owner->framePlayers[1].offset[1] = -10;
                owner->framePlayers[0].text[1] = "\x82\xa0";
                controller = owner;
                return owner;
            };
            unsigned selections = 0;
            post.tutorialSounds = [&] {
                ++selections;
                std::array<uint8_t,0x29c0> stages{};
                auto *row = stages.data()+4+5*0x6f4;
                stages[0x29bc] = 5;
                row[0] = 4;
                row[0x435] = 1;
                constexpr unsigned expected[] = {0x27d0,0x2820,0x2870,0x28c0,0x2910,0x2960,0x2b40,
                    0x2a50,0x29b0,0x2aa0,0x2af0,0x2b90,0x2be0,0x2a00,0x27d0};
                for (unsigned i = 0; i <= 14; ++i) {
                    row[0x3e8] = uint8_t(i);
                    const auto s = Dispatch::PostCaution::selectSounds(stages.data(),stages.size());
                    CHECK(s.typeFour && s.alternate && s.ids[0] == expected[i]);
                    CHECK(s.ids[1] == expected[i]+0x460 && s.ids[2] == expected[i]+0x8c0);
                    CHECK(s.ids[3] == expected[i] && s.ids[4] == 0x3ae0);
                    for (unsigned j = 5; j <= 8; ++j) CHECK(s.ids[j] == expected[i]+0xd20);
                    CHECK(s.ids[9] == 0x2500 && s.ids[10] == 0x3a40 && s.ids[11] == 0x3a90);
                }
                constexpr unsigned levels[] = {0,60,65,70,75,80,87,96,106,117,127};
                for (int percent = -1; percent <= 110; ++percent) {
                    std::memcpy(row+0x3f8,&percent,4);
                    const auto level = Dispatch::PostCaution::selectSounds(stages.data(),stages.size()).level;
                    CHECK(level == levels[percent > 100 ? 10 : percent/10]);
                }
                stages[0x29bc] = 6;
                const auto s = Dispatch::PostCaution::selectSounds(stages.data(),stages.size());
                CHECK(!s.typeFour && !s.alternate && s.ids[4] == 0x2500);
                return s;
            };
            post.prepareTutorial = [&] { ++prepared; return 41000u; };
            post.requestTutorialMusic = [&] { CHECK(prepared == 2 && bound == 27); return routeId != 327; };
            post.tutorialSheet = [&](uint32_t seed) {
                if (routeId == 427) return std::shared_ptr<MusicSheet>{};
                CHECK(seed == 41000);
                auto sheet = std::make_shared<MusicSheet>();
                sheet->chart.version = 20;
                sheet->chart.bpm = 148;
                sheet->chart.durationMs = 116757;
                return sheet;
            };
            post.openingSelect = [&] { ++selected; };
            std::vector<uint32_t> restored;
            post.setTutorialLevel = [&](uint32_t id,int16_t level) {
                CHECK(level == 0 && displayTicks == 205);
                restored.push_back(id);
            };
            unsigned readyTicks = 0, readySounds = 0;
            post.advanceReady = [&](unsigned age) {
                CHECK(age == readyTicks && displayTicks == 75+age);
                ++readyTicks;
                return Dispatch::PostCaution::ReadyFrame{age,131};
            };
            post.play = [&](int32_t cmd) {
                if (routeId == 1423 || routeId == 1623) {
                    infoCues.push_back(unsigned(cmd-0x2000)/80);
                    if (cmd == 0x2000+214*80 || cmd == 0x2000+215*80) return;
                }
                if (cmd == 0x2000+202*80) { ++presentations; return; }
                if (cmd == 0x2000+206*80) { ++equipCues; return; }
                if (cmd == 0x2000+92*80) {
                    CHECK(modeTicks == 40);
                    ++modeCues;
                    return;
                }
                if (cmd == 0x2000+131*80) {
                    CHECK(readyTicks == 11);
                    ++readySounds;
                    return;
                }
                CHECK(cmd == 0x2000+195*80 || cmd == 0x2000+217*80 || cmd == 0x2000+219*80);
            };
            post.openingArea = [](unsigned i) {
                const float x[] = {276,56,496,264};
                return Dispatch::StartArea{1,0,0,1,x[i],i == 3 ? 1074.f : 545.f,
                                          {0,i == 3 ? 240.f : 216.f,0,i == 3 ? 90.f : 530.f}};
            };
            post.highlight = [&](unsigned i) { mark = i; };
            post.choose = [&](unsigned i) { chosen = i; };
            std::vector<const uint8_t *> controls, parts;
            bool modeChecked = false, unlockChecked = false;
            const uint8_t *unlock = nullptr, *infoOwner = nullptr;
            std::vector<const uint8_t *> effects, names, captions, texts;
            const uint8_t *destinations = nullptr, *pool = nullptr;
            std::vector<const uint8_t *> notes, motions, displays, noteParts;
            const uint8_t *secondary = nullptr;
            unsigned secondaryCount = 0, reserveCount = 0;
            const auto size = sceneId == 23 ? 0x138u : sceneId == 24 ? 0xd8u : 0x50u;
            test::ProcessRig::startFollowing(d,sceneId,[&](size_t n) {
                auto block = memory(n);
                if (n == size) record = block.get();
                if (sceneId == 27 && panelBound) {
                    if (phase == 10 && n == 0x643c) {
                        CHECK(laneRecords.size() == 12);
                        for (unsigned i = 0; i < 12; ++i) {
                            const auto *lane = laneRecords[i];
                            CHECK(word(lane+0x84) == i%6 && word(lane+0x7c) == i/6);
                            CHECK(word(lane+0x64) == uint32_t(FieldGeometry{}.laneX(i%6)));
                            CHECK(word(lane+0x68) == uint32_t(FieldGeometry{}.laneY(i%6,i/6)));
                        }
                        objects = block.get();
                    }
                    if (phase == 10 && n == 0x46c) {
                        CHECK(objects && word(objects) == 0x1028df3c);
                        for (unsigned i = 0; i < 640; ++i) {
                            const auto *entry = objects+0x28+i*0x28;
                            CHECK(word(entry+28) == 3 && word(entry+32) == 3);
                        }
                        if (routeId == 2027) return std::unique_ptr<uint8_t[]>{};
                        pool = block.get();
                    }
                    if (secondary) {
                        if (n == 0x88 && ++secondaryCount == 64 && routeId == 2327)
                            return std::unique_ptr<uint8_t[]>{};
                        if (n == 0xf4) CHECK(secondary[0x264] && secondaryCount == 128);
                        if (n == 0x90 && ++reserveCount == 199 && routeId == 2527)
                            return std::unique_ptr<uint8_t[]>{};
                    } else if (pool) {
                        if (n == 0x1b4) notes.push_back(block.get());
                        if (n == 0x164) motions.push_back(block.get());
                        if (n == 0x3c) displays.push_back(block.get());
                        if (n == 0x78) {
                            if (routeId == 2127 && noteParts.size() == 637) return std::unique_ptr<uint8_t[]>{};
                            noteParts.push_back(block.get());
                        }
                        if (n == 0x26c) {
                            secondary = block.get();
                            CHECK(pool[0x464] && notes.size() == 256 && motions.size() == 256);
                            CHECK(displays.size() == 256 && noteParts.size() == 1280);
                            for (unsigned i = 0; i < 256; ++i) {
                                if (dumpNotes) {
                                    auto emit = [](const uint8_t *p,unsigned size) {
                                        for (unsigned j = 0; j < size; j += 4) std::cout << word(p+j) << ' ';
                                        std::cout << '\n';
                                    };
                                    emit(notes[i],0x1b4);
                                    emit(motions[i],0x164);
                                    emit(displays[i],0x3c);
                                    for (unsigned j = 0; j < 5; ++j) emit(noteParts[i*5+j],0x78);
                                }
                                CHECK(word(notes[i]+0x74) == 0x1015b3f0 && !notes[i][20]);
                                CHECK(word(motions[i]+0x144) == 0xc61c3f9a);
                                CHECK(word(displays[i]+0x34) && word(displays[i]+0x28));
                            }
                            if (routeId == 2227) return std::unique_ptr<uint8_t[]>{};
                        }
                    }
                    if (!pool && phase == 10 && n == 0x88) {
                        laneRecords.push_back(block.get());
                        CHECK(sparks == 192);
                        if (routeId == 1927 && lanes == 9) return std::unique_ptr<uint8_t[]>{};
                        ++lanes;
                    }
                    if (phase == 10 && n == 512*4) effectQueue = block.get();
                    if (phase == 10 && n == 0x17c) destinations = block.get();
                    if (!pool && phase == 10 && n == 0x78) {
                        if ((routeId == 1627 && slots.size() == 49) ||
                            (routeId == 1727 && slots.size() == 139)) return std::unique_ptr<uint8_t[]>{};
                        slots.push_back(block.get());
                    }
                    if (phase == 10 && n == 0x84) {
                        CHECK(slots.size() == 150 && destinations);
                        if (dump == "--tutorial-destinations")
                            for (unsigned i = 100; i < slots.size(); ++i)
                                std::cout << word(slots[i]+100) << ' ' << word(slots[i]+104) << '\n';
                        for (unsigned i = 0; i < 150; ++i) {
                            CHECK(word(slots[i]) == (i < 100 ? 0x1028e914u : 0x1028eadcu));
                            CHECK(!slots[i][20] && word(slots[i]+0x70) == UINT32_MAX);
                        }
                        CHECK(word(slots[100]+100) == 768 && !word(slots[101]+100));
                        CHECK(word(slots[118]+100) == 0 && word(slots[119]+100) == 768);
                        CHECK(word(slots[136]+100) == 672 && word(slots[137]+100) == 96);
                        for (unsigned i = 0; i < 35; ++i)
                            CHECK(bool(word(destinations+100+8*i)) == (i < 9 || (i >= 16 && i < 25) || i >= 28));
                    }
                    if (phase == 9) {
                        if (n == 0x5c || n == 0x88 || n == 0x90 || n == 0xd8) gaugeRecords.push_back(block.get());
                        else if (!gaugeRecords.empty() && gaugePaths.size() < 14 &&
                                 n != 12 && n < 32) gaugePaths.push_back(block.get());
                    }
                    if (skipButton && n >= 0x64) children.emplace_back(block.get(),n);
                    if (n == 0x1f0) skipButton = block.get();
                    if (n == 0x9c) {
                        CHECK(skipButton && word(skipButton+0xc4) == 6 && skipButton[0xe4]);
                        CHECK(!std::memcmp(skipButton+0x70,"skip_bt",8));
                        CHECK(!std::memcmp(skipButton+0xe5,"touch",6));
                        sidePanel = block.get();
                    }
                    if (n == 0xac) {
                        CHECK(sidePanel && word(sidePanel) == 0x1028e6d4);
                        CHECK(word(sidePanel+0x90) == UINT32_MAX && word(sidePanel+0x94) == UINT32_MAX);
                        CHECK(word(sidePanel+0x48) && word(sidePanel+0x5c));
                        skipChecked = true;
                        if (routeId == 627) return std::unique_ptr<uint8_t[]>{};
                    }
                }
                if (sceneId == 23 && n == 0x1f0) controls.push_back(block.get());
                if (sceneId == 23 && n == 0xd8) parts.push_back(block.get());
                // Observe live attachments before the next subscene allocation.
                if (sceneId == 23 && n == 0xd0 && !infoOwner) infoOwner = block.get();
                if (sceneId == 23 && n == 0x134) {
                    unlock = block.get();
                    CHECK(controls.size() == 12 && parts.size() == 26);
                    for (unsigned i = 0; i < 4; ++i) {
                        const auto *button = controls[8+i];
                        CHECK(word(button+0x6c) == 6 && word(button+0xc4) == 7+i);
                        CHECK(word(button+0xc0) == 60*i && button[44] == (i < 2));
                        const auto *icon = parts[18+2*i];
                        CHECK(word(icon+0x14) == 7+i);
                        CHECK(!std::strcmp(reinterpret_cast<const char *>(icon+0x38),i < 2 ? "fixture" : ""));
                        CHECK(word(parts[19+2*i]+16) == 23);
                    }
                    CHECK(word(parts[11]+0x84) == 50 && !word(parts[11]+0xa4));
                    CHECK(word(parts[11]+0xb0) == 0x3f800000);
                    CHECK(!std::memcmp(parts[10]+0x38,"characard_b_000",16));
                    CHECK(word(record+0xb4) == 18);
                    modeChecked = true;
                }
                if (unlock && n == 0x5c) effects.push_back(block.get());
                if (unlock && n == 24) names.push_back(block.get());
                if (unlock && n == 0xb4) captions.push_back(block.get());
                if (unlock && n == 0x4bc) texts.push_back(block.get());
                if (sceneId == 23 && n == 0x48 && unlock) {
                    shade = block.get();
                    std::copy_n(controls.begin()+5,7,modeControls.begin());
                    CHECK(word(unlock+0x68) == 11 && word(unlock+0x70) == 9);
                    CHECK(word(unlock+0x60) == 34 && word(unlock+0x18) == 0x100050e0);
                    CHECK(parts.size() == 46 && controls.size() == 13);
                    CHECK(word(parts[26]+0xd4) == 3 && word(parts[43]+0xd4) == 3);
                    CHECK(word(parts[36]+0xb8) == 0x80000001u);
                    CHECK(word(controls[12]+0xc4) == 10 && word(controls[12]+0x6c) == 4);
                    CHECK(!std::memcmp(controls[12]+0x70,"item_set_bt",12));
                    CHECK(effects.size() == 9 && captions.size() == 2 && texts.size() == 5);
                    if (dumpUnlock) {
                        for (auto &movie : Dispatch::PostCaution::unlockMovies)
                            std::cout << "movie " << movie.name << ' ' << movie.level << ' ' << movie.play << '\n';
                        for (size_t i = 0; i < effects.size(); ++i)
                            std::cout << "cover " << word(effects[i]+0x14) << ' ' << names.at(i) << ' '
                                      << word(effects[i]+0x1c) << '\n';
                        for (size_t i = 26; i < parts.size(); ++i)
                            std::cout << "part " << word(parts[i]+0x14) << ' ' << parts[i]+0x18
                                      << ' ' << word(parts[i]+0xb8) << ' ' << word(parts[i]+0xd4) << '\n';
                        for (auto *caption : captions)
                            std::cout << "caption " << word(caption+0x60) << ' ' << word(caption+0x64) << ' '
                                      << word(caption+0x14) << ' ' << caption+0x18 << ' ' << word(caption+0x7c) << '\n';
                        for (size_t i = 2; i < texts.size(); ++i) {
                            const auto *q = texts[i];
                            std::cout << "text " << word(q+0x45c) << ' ' << q+0x460 << ' '
                                      << word(q+16) << ' ' << word(q+20) << ' ' << word(q+24) << '\n';
                        }
                        std::cout << "button " << word(controls[12]+0x6c) << ' ' << controls[12]+0x70
                                  << ' ' << word(controls[12]+0xc4) << '\n';
                    }
                    unlockChecked = true;
                }
                return block;
            });
            CHECK(record);
            std::string boundary;
            unsigned openingTick = 0;
            try {
                for (unsigned tick = 0; tick < (routeId == 1523 ? 1100u : 425u); ++tick) {
                    OriginalCabinetInput::Frame input{};
                    if (routeId == 1323 && !hidden) {
                        if (rewardTicks == 10 || rewardTicks == 79 || rewardTicks == 120 || rewardTicks == 171)
                            input.contacts[0] = {60,true,true,false,100,200,false};
                        if (rewardTicks == 161) input.contacts[0] = {61,true,true,false,500,720,false};
                    }
                    if (sceneId == 23 && modeTicks == (routeId == 1323 ? 234u : routeId == 1523 ? 885u : 46u)) {
                        if (routeId == 1223) menu.countdown = 0;
                        else {
                            const int row = routeId == 123 ? 1 : routeId == 1023 ? 2 : (routeId == 1423 || routeId == 1623) ? 3 : 0;
                            input.contacts[0] = {11,true,true,false,150,225+100*row,false};
                        }
                    }
                    if (routeId == 1423 && infoTicks == 10)
                        input.contacts[0] = {32,true,true,false,480,250,false};
                    if (routeId == 1423 && infoTicks == 25)
                        input.contacts[0] = {33,true,true,false,370,1150,false};
                    if (routeId == 1623 && infoTicks == 8) menu.countdown = 301;
                    if ((routeId == 1423 || routeId == 1623) && modeTicks == 104)
                        input.contacts[0] = {34,true,true,false,150,225,false};
                    if (sceneId == 27 && (timelineCalls == 5 || timelineCalls == 20))
                        input.contacts[0] = {90,true,true,false,600,265,false};
                    if (sceneId == 24 && openingTick == 42)
                        input.contacts[0] = {55,true,true,routeId == 124,340,620,false};
                    if (sceneId == 24 && word(record+0x50) == 0x100b4010) {
                        const auto age = word(record+0x80);
                        if (routeId == 124) menu.countdown = 0;
                        else if (age == 1) input.contacts[0] = {56,true,true,false,100,700,false};
                        else if (age == 3) input.contacts[0] = {57,true,true,false,380,1120,false};
                    }
                    const auto beforeReward = rewardTicks+closingTicks, beforeInfo = infoTicks;
                    CHECK(d.update(services,input));
                    if (dump == "--mode-info" && beforeInfo != infoTicks) {
                        CHECK(infoOwner && word(infoOwner) == 0x1028f034);
                        std::cout << beforeInfo;
                        for (unsigned offset : {0x18,0x24,0x28,0x2c,0x34,0x38,0xc4,0xc8})
                            std::cout << ' ' << word(infoOwner+offset);
                        for (unsigned offset : {0x30,0xcc,0xcd,0xce})
                            std::cout << ' ' << unsigned(infoOwner[offset]);
                        std::cout << ' ' << pages.size() << '\n';
                    }
                    if (dump == "--unlock-playback" && beforeReward != rewardTicks+closingTicks) {
                        std::cout << beforeReward;
                        for (unsigned offset : {0x18,0x24,0x28,0x34,0x38,0x11c,0x120})
                            std::cout << ' ' << word(unlock+offset);
                        for (unsigned offset : {0x30,0x124,0x125,0x130,0x131,0x132})
                            std::cout << ' ' << unsigned(unlock[offset]);
                        std::cout << ' ' << presentations << ' ' << equipCues << '\n';
                    }
                    if (!tick) CHECK(tasks.wait(word(record+68)) == 0);
                    if (sceneId == 23 && modeTicks == 1)
                        CHECK(word(record+0x12c) == 2 && !word(record+0x124) && word(record+0x50) == 0x100bb240);
                    if (word(record+44) == 3) ++openingTick;
                    d.draw({},{});
                    BootFrame frame;
                    frame.advanceTransition(post.render);
                    if (dumpOpening && openingTick) {
                        std::cout << routeId << ' ' << openingTick-1 << " | "
                                  << word(record+0x50) << ' ' << word(record+0x68) << ' '
                                  << word(record+0x70) << ' ' << word(record+0x74) << ' '
                                  << unsigned(record[0x78]) << ' ' << word(record+0x7c) << ' '
                                  << word(record+0x80) << ' ' << word(record+0xd4) << ' '
                                  << word(render.data()+748) << ' ' << chosen << '\n';
                    }
                    d.finishFrame();
                    if (!d.state().active) break;
                }
            } catch (const Error &e) { boundary = e.what(); }
            if (sceneId == 23 && (routeId < 200 || routeId >= 1000)) {
                CHECK(modeChecked && unlockChecked && thumbnails == 2 && bound == 23);
                CHECK(modeGrants == 1 && modeCues == 1);
                CHECK(std::equal(rows.begin(),rows.end(),post.mode.begin(),post.mode.end()));
                if (routeId == 1523) CHECK(hidden && presentations == 3 && !equipped && !equipCues);
                if (routeId == 1323) CHECK(hidden && presentations == 3 && equipped == 1 && equipCues == 1);
                if (!boundary.empty()) throw Error(boundary);
                if (routeId == 1423 || routeId == 1623) {
                    CHECK(infoCloses == 1 && infoTicks > 20 && infoTicks < 50);
                    CHECK((pages == (routeId == 1423 ? std::vector<unsigned>{2,82} : std::vector<unsigned>{2})));
                    const std::vector<unsigned> expected = routeId == 1423 ?
                        std::vector<unsigned>{92,214,217,215} : std::vector<unsigned>{92,214,215};
                    CHECK(infoCues == expected);
                }
                CHECK(!d.state().active && sync == 1 && modeResets == 2);
                CHECK(confirmed == (routeId == 123 ? 2u : routeId == 1023 ? 3u : routeId == 1123 ? 1u : 0u));
            } else if (routeId == 2627) {
                CHECK(boundary.empty() && !d.state().active && finishes == 1);
                CHECK(requestedEnd && polls == 6 && controller.expired());
            } else if (routeId >= 300) {
                CHECK(boundary == (routeId == 323 ? "Caption metric failure" :
                                   routeId == 423 ? "Mode overlay creation failed" :
                                   routeId == 327 ? "Tutorial music bank unavailable" :
                                   routeId == 527 ? "Tutorial panel failure" :
                                   routeId == 627 ? "Game process allocation failed" :
                                   routeId == 727 ? "Tutorial ready failure" :
                                   routeId == 827 ? "Tutorial line failure" :
                                   routeId == 927 ? "Tutorial caption failure" :
                                   routeId == 1027 ? "Tutorial background layer unavailable" :
                                   routeId == 1827 ? "Tutorial spark creation failed" :
                                   routeId == 2727 ? "Tutorial music playback failed" :
                                   routeId == 2427 ? "Tutorial long sprite unavailable" :
                                   routeId >= 1627 ? "Game process allocation failed" :
                                   routeId == 1527 ? "Gauge digit failure" :
                                   routeId == 1427 ? "JR slot failure" :
                                   routeId == 1327 ? "Empty tutorial clear gauge" :
                                   routeId >= 1127 ? "Tutorial chip failure" : "Tutorial chart unavailable"));
                if (routeId == 2727) CHECK(musicStarts == 1 && !finishes && controller.expired());
                CHECK(!word(record+(sceneId == 27 ? 0x48 : 0x120)));
            } else if (routeId >= 200) {
                CHECK(rows.size() == 2 && boundary == "Scene package failed: "+std::to_string(rows.back()));
                CHECK(!bound && !selected);
            } else if (sceneId == 27) {
                CHECK(skipChecked && panelBound && readyBound && selections == 1);
                CHECK(sparks == 192 && lanes == 12 && slots.size() == 162);
                CHECK(longSprites == 134 && secondaryCount == 128 && reserveCount == 200);
                if (!boundary.empty()) throw Error(boundary);
                CHECK(passes == 2 && phase == 18 && chips == 4 && !d.state().active);
                CHECK(requestedEnd && finishes == 1 && musicStarts == 1 && timelineCalls == 22);
                CHECK(effectTicks == 16 && polls == 377 && displayTicks == polls);
                CHECK(readyTicks == 131 && readySounds == 1);
                CHECK(restored == std::vector<uint32_t>({0x27d0,0x2c30,0x3090,0x27d0,0x2500,0x3a40,
                      0x34f0,0x34f0,0x34f0,0x34f0,0x2500,0x3a90}));
                CHECK(controller.expired());
                CHECK(primed == std::vector<uint32_t>({0x27d0,0x2c30,0x3090,0x27d0,0x2500,
                                                      0x3a40,0x34f0,0x2500,0x3a90}));
                CHECK(post.tutorialClock.bpm == 148 && post.tutorialClock.tick == 22);
                CHECK(post.tutorialClock.end == 7005 && post.tutorialClock.timingOption == 0);
                CHECK(prepared == 2 && bound == 27);
                CHECK(std::equal(rows.begin(),rows.end(),post.tutorial.begin(),post.tutorial.end()));
            } else {
                CHECK(boundary.empty() && !d.state().active && selection.testEnabled);
                CHECK(bound == 24 && selected == 1 && chosen == (routeId == 124 ? 0u : 1u));
                CHECK(mark == chosen && selection.next(24,false) == 23);
                CHECK(openingTick == (routeId == 124 ? 347u : 50u));
                CHECK(std::equal(rows.begin(),rows.end(),post.opening.begin(),post.opening.end()));
            }
            CHECK(released == sceneId && tasks.freeCount() == freeTasks);
            d.stop();
        }
    }
    if (dumpOpening || dumpUnlock || dumpChildren || dumpGauges || dumpNotes || dump == "--mode-entry" || dump == "--mode-choice" || dump == "--unlock-playback" || dump == "--mode-info") return;
    if (busy) for (unsigned trial : {0u,908u,909u,910u,911u,912u,913u,914u,915u,916u,917u,918u,919u,55u,1u,2u,3u,4u,5u,6u,7u,8u,9u,10u,11u,12u,13u,14u,15u,16u,17u,18u,19u,20u,21u,22u,23u,32u,41u,42u,43u,44u,46u,47u,48u,66u,67u,68u,69u,70u,71u,72u,73u,87u,92u,181u,271u,272u,273u,274u,275u,282u,285u,286u,288u,294u,296u,297u,298u,299u,300u,301u,302u,313u,343u,359u,360u,361u,363u,364u,410u,517u,521u,522u,523u,528u,529u,630u,904u,905u,906u,907u}) {
        const bool resume = trial == 908 || (trial >= 911 && trial <= 913);
        if (dumpCredit && (trial < 914 || trial > 918)) continue;
        if (dumpResume && !resume) continue;
        if (dumpTutorial && trial != 0 && trial != 914 && trial != 915) continue;
        if (dumpGuest && trial != 0 && trial != 909 && trial != 910) continue;
        const unsigned fail = trial >= 908 ? 0 : trial;
        Dispatch::CardEntry card{};
        card.cardPresent = resume;
        Dispatch::BootServices bindings{};
        bindings.app.cardEntry = &card;
        Dispatch::Scene4 cardOwner{};
        cardOwner.state = fail == 9 ? 2 : 1;
        bindings.app.scene4 = &cardOwner;
        Dispatch::Logo cardLogo{};
        Dispatch::License cardLicense{};
        cardLogo.timeState = [] { return 0u; };
        cardLicense.checkA5DF0 = [] { return false; };
        bindings.app.logo = &cardLogo;
        bindings.app.license = &cardLicense;
        Dispatch::SceneOverlays overlays{};
        Dispatch::SceneOverlays::Menu menu{};
        Dispatch::SceneOverlays::Background bg{};
        std::vector<unsigned> events;
        menu.apply = [&](unsigned row) { events.push_back(row); };
        bg.release = [&] { events.push_back(10); };
        bg.load = [&](unsigned row) { events.push_back(row); };
        bg.initialize = [&](unsigned mode,bool enabled,unsigned level) {
            CHECK(!mode && enabled && level == 93);
            events.push_back(11);
        };
        bg.enable = [&](bool enabled) { CHECK(enabled); events.push_back(12); };
        if (!fail) {
            overlays.menu = &menu;
            overlays.background = &bg;
            bindings.app.overlays = &overlays;
        }
        std::array<uint8_t,760> render{};
        card.render = {render.data(),render.size()};
        card.stopIntroSound = [&] { events.push_back(13); };
        card.playIntroSound = [&] { events.push_back(14); };
        card.cueIntro = [&](unsigned slot) { events.push_back(15+slot); };
        card.timer = [&](bool value) { events.push_back(value ? 19 : 18); };
        cardLogo.checkA5FA0 = [] { return true; };
        card.guestArea = [] { return Dispatch::StartArea{1,0,0,1,264,870,{0,240,0,90}}; };
        bool ended = false;
        int status = 3;
        card.introFinished = [&] { return ended; };
        card.introOut = [&] { events.push_back(20); };
        card.summary = [&](bool signedIn) {
            CHECK(!signedIn);
            Dispatch::CardSummary s;
            s.charts = {9,10,11,12};
            s.cleared = {4,3,2,1};
            s.fullCombo = {2,1,0,0};
            s.current[0] = 1200;
            s.previous[0] = 1175;
            s.labels[0] = u"Fixture";
            s.grade = 27;
            s.skill = 12345;
            s.gauge = 65;
            return s;
        };
        card.selectGrade = [&](unsigned icon,unsigned frame) {
            CHECK(icon == 2 && frame == 3);
            events.push_back(24);
        };
        card.showSummary = [&](const Dispatch::CardSummary &s) { CHECK(s.gauge == 65); events.push_back(25); };
        card.playerCue = [&](Dispatch::CardEntry::PlayerPanel panel,bool out) {
            events.push_back((panel == Dispatch::CardEntry::PlayerPanel::tutorial ? 30 : 26)+unsigned(out));
        };
        card.prepareGuestStart = [&](uint32_t result) { CHECK(result == 45); events.push_back(32); };
        card.beginMatching = [&](bool tutorial) { CHECK(tutorial); events.push_back(33); };
        card.playerArea = [](unsigned i) { return Dispatch::StartArea{1,0,0,1,174,float(795+204*i),{0,420,0,90}}; };
        card.playersFinished = [&] { return ended; };
        card.drawPlayers = [&](std::vector<BootLabel> &,const Dispatch::CardEntry::Counters &values) {
            CHECK(values[0] <= 4 && values[1] <= 9);
            events.push_back(28);
        };
        card.prepareSummary = [&] { events.push_back(23); };
        card.beginGuest = [&] { events.push_back(21); };
        card.guestStatus = [&] { return status; };
        card.guestResult = [] { return 45u; };
        card.playCommand = [&](int32_t command) { events.push_back(unsigned(command)); };
        card.drawIntro = [&] { events.push_back(17); };
        card.hideIntro = [&] { events.push_back(22); };
        unsigned admissions = 0, polls = 0;
        card.beginCard = [&](std::string_view identifier,uint32_t type) {
            CHECK(identifier.empty() && !type);
            ++admissions;
            return trial != 911;
        };
        card.cardStatus = [&] {
            if (!polls++) return 3;
            return trial == 912 ? 9 : trial == 913 ? 1 : 4;
        };
        card.cardResult = [] {
            Dispatch::CardEntry::CardResult result;
            result.flags = {true,false,true};
            return result;
        };
        card.skippedResult = [] { return 42u; };
        Dispatch::CardFonts fonts{};
        fonts.styles[0] = {10,UINT32_MAX,19,UINT32_MAX,UINT32_MAX};
        fonts.styles[1] = {9,UINT32_MAX,18,UINT32_MAX,UINT32_MAX};
        fonts.initial = {u"J",u"K"};
        fonts.cardError = {u"X",u"Y"};
        fonts.intro[0] = {u"A",u"B"};
        fonts.intro[1] = {u"C",u"D"};
        fonts.intro[2] = {u"E",u"F"};
        for (const auto id : Dispatch::CardFonts::menuIds) {
            fonts.menu[id].pool = id != 7 && id != 40 && id != 43 && id != 44 && id != 52 && id != 56;
            fonts.menu[id].text = {std::u16string(1,char16_t(100+id)),std::u16string(1,char16_t(200+id))};
        }
        unsigned nextMovie = 5;
        card.setNewMovieParam = [&](unsigned slot,uint32_t value) {
            CHECK(slot == nextMovie && value == 0x80000001u);
            ++nextMovie;
        };
        std::vector<std::string> hidden;
        card.hideMenuObject = [&](bool second,unsigned slot,const std::string &name) {
            const std::string panels = second ? "hei" : "cdefg";
            CHECK(name[3] == panels.at(slot));
            hidden.push_back(name);
        };
        card.bindSecondMovies = [&] { CHECK(hidden.size() == 32); };
        card.region = fail == 9 ? 2 : 0;
        card.bindNameMovies = [&] {
            CHECK(hidden.size() == 50);
            if (fail == 272) throw Error("Movie failure");
        };
        unsigned matchBinds = 0;
        card.bindMatchMovies = [&](bool rival) {
            CHECK(matchBinds == unsigned(rival));
            ++matchBinds;
            if (fail == 297+unsigned(rival)) throw Error("Movie failure");
        };
        unsigned priceReads = 0, startHidden = 0;
        card.bindStartMovies = [&] { CHECK(matchBinds == 2); };
        card.price = [&](const std::string &path) {
            CHECK(path == (priceReads ? "/eacoin/nstart" : "/eacoin/start"));
            return ++priceReads == 1 ? (fail == 9 ? -15 : 1032) : 40;
        };
        card.hideStartObject = [&](unsigned slot,const std::string &name) {
            CHECK(slot >= 2 && slot <= 4 && !name.empty());
            ++startHidden;
        };
        card.bindCommonGrade = [] {};
        card.bindCommonMovies = [&] {
            CHECK(priceReads == 2 && startHidden == 13);
            if (fail == 522) throw Error("Movie failure");
        };
        card.bindIntro = [] {};
        card.bindNewMovies = [&] { if (fail == 15) throw Error("Movie failure"); };
        card.fonts = &fonts;
        card.language = fail == 9 ? 2 : 1;
        std::array<uint8_t,44> continuation{};
        continuation[4] = fail == 9;
        continuation[5] = 42;
        continuation[22] = 43;
        continuation[40] = 44;
        card.continuation = continuation.data();
        card.continuationBytes = continuation.size();
        Dispatch::AppSelection gates;
        gates.mode = fail == 9 ? 3 : 0;
        bindings.app.selection = &gates;
        card.tasks = &tasks;
        bool timed = false;
        card.timing = [&](unsigned mode,double value) { CHECK(mode == 5 && value == 140); timed = true; };
        card.milliseconds = [] { return 1234999ull; };
        card.configureCoin = [&](uint32_t seconds) { CHECK(timed && seconds == 1234); };
        std::vector<unsigned> order;
        card.load = [&](unsigned row) { order.push_back(row); return fail != 55 || row != 55; };
        card.release = [] {};
        Dispatch cardFlow;
        uint8_t *record = nullptr;
        std::vector<const uint8_t *> objects;
        std::vector<size_t> objectSizes;
        bool collecting = false;
        test::ProcessRig::startCard(cardFlow,[&](size_t n) {
            auto block = memory(n);
            if (n == 0x440) record = block.get();
            if (collecting) {
                const auto allocationFailure = fail == 522 ? 0 : fail >= 299 ? fail-5 : fail >= 273 && fail <= 296 ? fail-3 : fail <= 8 ? fail : fail >= 10 && fail <= 14 ? fail-1 : fail >= 16 && fail <= 271 && fail != 55 ? fail-2 : 0;
                if (objects.size()+1 == allocationFailure) return std::unique_ptr<uint8_t[]>{};
                objects.push_back(block.get());
                objectSizes.push_back(n);
            }
            return block;
        });
        CHECK(record && word(record) == 0x10292024 && record[121]);
        collecting = true;
        const auto baseline = cardFlow.state().allocations;
        std::string failure;
        try {
            for (unsigned pass = 0; pass < 3; ++pass) {
                CHECK(cardFlow.update(bindings));
                if (!pass) CHECK(tasks.wait(word(record+68)) == 0);
                CHECK(cardFlow.draw({},{}).labels.empty());
                cardFlow.finishFrame();
                // The worker can publish during the first update or just after it.
                // Sample the first phase-three boundary before the queued callback advances.
                if (word(record+44) == 3) break;
            }
        } catch (const Error &e) { failure = e.what(); }
        CHECK(tasks.wait(word(record+68)) == 0);
        if (fail == 55 || (fail && fail <= 8)) {
            CHECK(failure == (fail == 55 ? "Card entry package failed: 55" : "Game process allocation failed"));
            CHECK(cardFlow.state().allocations == baseline);
            for (unsigned i = 0; i < 8; ++i) CHECK(!word(record+0x104+4*i));
        } else {
            if (fail >= 10) {
                CHECK(failure == (fail == 15 || fail == 272 || (fail == 297 || fail == 298 || fail == 522) ? "Movie failure" : "Game process allocation failed"));
                if (fail >= 360) {
                    CHECK(cardFlow.state().allocations == baseline+354);
                    CHECK(!word(record+0x12c+0x5c) && !word(record+0x12c+0x84));
                } else if (fail >= 299) {
                    CHECK(!word(objects[5]+0x18));
                } else if (fail >= 273) {
                    const bool rival = fail >= 286 && fail != 297;
                    CHECK(cardFlow.state().allocations == baseline+(rival ? 282 : 269));
                    auto *panel = objects.at(rival ? 7 : 6);
                    CHECK(!word(panel+(rival ? 0x48 : 0x44)));
                    for (unsigned i = 0; i < (rival ? 6u : 8u); ++i)
                        CHECK(!word(panel+(rival ? 0x50 : 0x80c)+4*i));
                } else if (fail >= 68) {
                    CHECK(cardFlow.state().allocations == baseline+65);
                    CHECK(!word(objects[4]+0x50));
                } else if (fail >= 42) {
                    if (fail == 42) CHECK(!word(objects[2]+0xac));
                    else CHECK(hidden.size() == 32 && !objects[2][13]);
                    if (fail >= 47 && fail <= 66) CHECK(!word(objects[3]+0x934));
                    if (fail == 67) CHECK(!word(objects[3]+0x944));
                } else if (fail >= 22) {
                    CHECK(cardFlow.state().allocations == baseline+19);
                    CHECK(!word(objects[2]+0x958));
                } else if (fail >= 16) {
                    CHECK(cardFlow.state().allocations == baseline+13);
                    for (unsigned i = 0; i < 6; ++i) CHECK(!word(objects[2]+0x8c+4*i));
                } else if (fail >= 14) {
                    CHECK(cardFlow.state().allocations == baseline+12);
                    CHECK(!word(objects[2]+0x48) && !word(objects[2]+0x4c));
                } else if (fail <= 11) {
                    CHECK(cardFlow.state().allocations == baseline+8);
                    CHECK(!word(objects[0]+8) && !word(objects[0]+28));
                } else {
                    CHECK(cardFlow.state().allocations == baseline+10);
                    CHECK(!word(objects[1]+0x48) && !word(objects[1]+0x50));
                    CHECK(!word(objects[0]+16) && !word(objects[0]+36));
                }
                cardFlow.stop();
                CHECK(tasks.freeCount() == freeTasks);
                continue;
            }
            CHECK(failure.empty() && word(record+44) == 3);
            CHECK(cardOwner.flag18 && cardOwner.flag13 == !fail);
            CHECK(cardOwner.state == (fail == 9 ? 3u : 1u));
            CHECK(word(record+0x70) == 0 && word(record+0x74) == 1 && record[0x78]);
            CHECK(word(record+0x7c) == 1 && word(record+0x80) == 1);
            CHECK(word(objects[7]+0x34) == 1);
            if (!fail) {
                CHECK(events == std::vector<unsigned>({9,10,3,11,12,13}));
                CHECK(menu.current == 9 && menu.ready && menu.callback == 0x101676b0);
                CHECK(bg.package == 3 && !bg.mode && bg.enabled);
            } else CHECK(events == std::vector<unsigned>({13}));
            const auto *common = record+0x12c;
            CHECK(word(common+16) == 21 && !word(common+0x294));
            CHECK(word(common+0x88) == 23 && word(common+0x60) == 94 && word(common+0x80) == 32);
            CHECK(!common[13] && word(common+0x18) == 0x100050e0);
            CHECK(word(record+0x50) == 0x100bf940 && record[0x79]);
            CHECK(word(objects.at(899)) == 0x1028f4d4 && word(objects[899]+0x18) == 5);
            CHECK(word(objects[899]+0x64) == 1 && word(objects[900]+16) == 5);
            CHECK(word(objects[901]+8) == word(common+0x290));
            CHECK(word(objects[523]+0x94) == 0 && word(objects[524]+0x94) == uint32_t(-14));
            CHECK(word(objects[524]+0x84) == 30 && objects[524][12]);
            CHECK(word(objects[528]+0x94) == 28);
            CHECK(!objects.at(604)[12] && word(objects[603]+0x94) == 42);
            if (dumpCommon && !fail) {
                for (const auto &movie : Dispatch::CardEntry::commonMovies)
                    std::cout << "movie " << movie.name << ' ' << movie.level << ' ' << movie.play << '\n';
                for (unsigned i = 0; i < 70; ++i) {
                    const unsigned index = i < 16 ? 356+3*i : 404+2*(i-16);
                    const auto *item = objects.at(index);
                    const auto *node = objects.at(index+(i < 16 ? 2 : 1));
                    unsigned field = 0x8c;
                    while (field <= 0x1a0 && word(common+field) != word(node+8)) field += 4;
                    CHECK(field <= 0x1a0);
                    std::cout << field << ' ' << word(item+0x14) << ' ';
                    if (i < 16) std::cout << objects.at(index+1) << ' ' << word(item+0x1c);
                    else std::cout << item+0x18 << ' ' << item+0x38;
                    std::cout << '\n';
                }
                for (unsigned i = 0; i < 4; ++i) {
                    const auto *b = objects.at(512+i);
                    std::cout << 0x1b0+4*i << ' ' << word(b+0x6c) << ' ' << b+0x70 << ' '
                              << word(b+0xc4) << '\n';
                }
                for (unsigned i = 0; i < 3; ++i) {
                    const auto *text = objects[516+2*i];
                    CHECK(!word(text+28) && word(text+0x438) == 0x3f800000);
                    std::cout << "text " << text+0x460 << ' ' << word(text+0x45c) << ' '
                              << word(text+16) << ' ' << word(text+20) << ' ' << word(text+24) << '\n';
                }
                unsigned index = 522;
                for (unsigned i = 0; i < 52; ++i) {
                    if (i == 20) ++index; // Second registration list sentinel.
                    const auto *q = objects.at(index);
                    const auto width = word(q+24);
                    const auto *node = objects.at(index+width+1);
                    unsigned field = 0x1c0;
                    while (field < 0x290 && word(common+field) != word(node+8)) field += 4;
                    CHECK(field < 0x290);
                    std::cout << "number " << field << ' ' << word(q+20) << ' ' << width << ' '
                              << (0u-word(q+28)) << ' ' << word(q+16) << ' ' << q+0x25 << ' '
                              << q+0x45 << ' ' << unsigned(q[0x24]) << ' ' << word(q+0x31c)
                              << ' ' << word(q+0x32c) << ' ' << word(q+0x320) << '\n';
                    index += width+2;
                }
                const auto *grade = objects.at(index);
                std::cout << "grade " << word(grade+0x1c) << ' ' << grade+0x20 << ' '
                          << word(grade+16) << ' ' << word(grade+0x60) << '\n';
                cardFlow.stop();
                return;
            }
            CHECK(word(objects.at(354)+88) == 23);
            for (unsigned i = 0; i < 16; ++i) {
                const auto *effect = objects.at(356+3*i);
                CHECK(word(effect) == 0x10293a5c && effect[12] == (i != 7));
                CHECK(word(objects[358+3*i]+8) == word(common+0x8c+4*i));
                if (i >= 8) CHECK(word(effect+0x1c) == i);
            }
            CHECK(word(objects.at(406)+16) == 27 && objects[406][0xb4]);
            CHECK(word(objects.at(414)+16) == 23 && word(objects.at(416)+16) == 23);
            CHECK(word(objects.at(405)+8) == word(common+0xcc));
            CHECK(word(objects.at(465)+8) == word(common+0x16c));
            CHECK(word(objects.at(471)+8) == word(common+0x144));
            CHECK(word(objects.at(511)+8) == word(common+0x1a0));
            CHECK(word(objects[901]) == word(common+0x5c));
            for (unsigned i = 0; i < 4; ++i) {
                const auto *b = objects.at(512+i);
                CHECK(word(b+0x6c) == 1 && word(b+0xc4) == 2+i);
                CHECK(b[0xe4] == (i < 2));
            }
            const auto *start = objects.at(5)+0x50;
            CHECK(word(objects[5]+0x18) == 0x10147b20 && !objects[5][13]);
            CHECK(word(start+0x44) == 0x10145520 && !start[13]);
            CHECK(word(start+0x74) == 21 && word(start+0x34) == 30);
            CHECK(priceReads == 2 && startHidden == 13);
            CHECK(std::memcmp(objects.at(296),"start_bt_text",14) == 0);
            CHECK(!objects.at(316)[12]);
            CHECK(std::strcmp(reinterpret_cast<const char *>(objects.at(318)+0x38),
                              fail == 9 ? "start_paseli_as_-5" : "start_paseli_as_02") == 0);
            CHECK(objects.at(324)[12] == (fail != 9));
            CHECK(std::memcmp(objects.at(330)+0x38,"start_paseli_as_04",19) == 0);
            CHECK(!objects.at(332)[12] && !objects.at(334)[12]);
            CHECK(word(objects.at(338)+0xc4) == 21 && word(objects.at(343)+0xc4) == 11);
            CHECK(matchBinds == 2);
            CHECK(word(objects[6]+0x18) == 0x1013dd70 && !objects[6][13]);
            CHECK(word(objects[7]+0x18) == 0x1013d2f0 && objects[7][13]);
            CHECK(word(objects[6]+0x48) == 11 && word(objects[7]+0x4c) == 7);
            CHECK(word(objects[6]+0x82c) == word(objects[7]+0x258));
            CHECK(word(objects[7]+16) == 21 && !objects[7][0x68+0x2c]);
            CHECK(word(objects[7]+0x68+0xc4) == 3);
            constexpr const char *paths[] = {"bt_1p","bt_2p","bt_tuto","bt_notuto"};
            constexpr const char *effects[] = {"matching","bt_eff","kyotai_1p","kyotai_2p"};
            for (unsigned i = 0; i < 4; ++i) {
                const auto *b = objects[6]+0x4c+i*0x1f0;
                CHECK(!b[12] && word(b+0xc4) == i+3 && word(b+0x6c) == 1+i/2);
                CHECK(std::strcmp(reinterpret_cast<const char *>(b+0x70),paths[i]) == 0);
                CHECK(std::memcmp(b+0xe5,"touch",6) == 0);
                CHECK(word(objects.at(270+2*i)+0x1c) == i+7);
                CHECK(word(objects.at(278+i)+16) == 22 && objects[278+i][0xb4]);
                CHECK(std::strcmp(reinterpret_cast<const char *>(objects.at(284+2*i)),effects[i]) == 0);
            }
            CHECK(std::memcmp(objects.at(292)+0x38,"text_02",8) == 0);
            CHECK(!word(objects.at(291)+16));
            CHECK(word(objects[4]+0x18) == 0x1013f510 && !objects[4][13]);
            const auto *entry = objects.at(65);
            CHECK(word(entry) == 0x1028ecb4 && word(entry+0x18) == 0x10143170 && !entry[13]);
            CHECK(word(entry+0x39c) == (fail == 9 ? 2u : 0u));
            CHECK(word(entry+0x4c) == 7 && word(entry+0x54) == 60);
            CHECK(word(objects[68]+0x14) == 6 && word(objects[68]+0x1c) == 7);
            CHECK(std::memcmp(objects[69],"bt_eff",7) == 0);
            CHECK(objects[75][0xb4] && word(objects[75]+16) == 1);
            for (unsigned i = 0; i < 8; ++i) {
                CHECK(word(entry+0x37c+4*i) == UINT32_MAX && !objects[76+i][12]);
            }
            for (unsigned i = 0; i < 60; ++i) {
                const auto *key = objects.at(89+3*i);
                CHECK(word(objects[67]+4*i) == i+1 && word(key+0xc4) == i+1);
                CHECK(std::string(reinterpret_cast<const char *>(key+0x70)) ==
                      "as/bt_"+std::to_string(i/10)+std::to_string(i%10));
                CHECK(std::memcmp(objects[90+3*i]+0x18,"bt_base",8) == 0);
                CHECK(std::memcmp(objects[91+3*i]+0x18,"as",3) == 0);
            }
            CHECK(hidden.size() == 50 && hidden[31] == "te_g_04" && hidden.back() == "te_i_02");
            for (unsigned k = 0; k < 2; ++k) {
                const auto *panel = objects.at(2+k);
                const auto *label = objects.at(k ? 64 : 39);
                CHECK(word(panel+0x18) == (k ? 0x1013c0c0u : 0x10141130u));
                CHECK(!panel[13] && panel[0x31] && word(panel+0x14));
                CHECK(word(panel+(k ? 0x944 : 0xac)) && word(label) == 0x1029398c);
                CHECK(word(label+16) == 21 && word(label+20) == 10 && word(label+24) == 5);
                CHECK(!word(label+28) && word(label+0x438) == 0x3f800000 && label[0x4b0]);
                CHECK(word(label+0x45c) == (k ? 1u : 4u));
                CHECK(std::memcmp(label+0x460,k ? "te_h_05" : "te_f_06",8) == 0);
                for (unsigned i = 0; i < 11; ++i) {
                    const auto *key = panel+(k ? 0xa0 : 0xc4)+0xc4*i;
                    CHECK(word(key) == 0x10294354 && key[4] && key[5] && key[0x68]);
                    CHECK(word(key+0x6c) == (k ? 1u : 4u));
                    CHECK(std::memcmp(key+0x70,objects.at((k ? 45 : 20)+i)+0x18,8) == 0);
                }
            }
            CHECK(word(objects[3]+0x4c) == 6 && word(objects.at(40)+20) == 6);
            for (unsigned i = 0; i < 3; ++i) {
                CHECK(word(objects.at(41+i)+0x6c) == (i ? 2u : 1u));
                CHECK(word(objects[41+i]+0xc4) == 4+i);
            }
            CHECK(!word(objects[44]+0x60) && !objects[44][13]);
            CHECK(std::memcmp(objects[60]+0x18,"f_passb_0",10) == 0);
            for (unsigned i = 0; i < 19; ++i) CHECK(objects[45+i][12] == (i < 11));
            CHECK(word(objects[2]+0x958) && word(objects.at(19)) == 0x1028ee24);
            CHECK(objects[19][12] && !objects[19][13] && word(objects[19]+0x60) == 1);
            for (unsigned i = 0; i < 19; ++i) {
                const auto *part = objects.at(20+i);
                CHECK(word(objects[19]+0x14+4*i) && word(part) == 0x10293c64);
                CHECK(word(part+0x14) == 4 && word(part+0x84) == UINT32_MAX);
                CHECK(word(part+0x9c) == 0xbf800000 && word(part+0xb0) == 0x3f800000);
                const auto prefix = i < 11 ? "f_bt_" : i < 15 ? "f_passa_" : "f_passb_";
                const auto index = i < 11 ? i : (i-11)%4;
                CHECK(std::string(reinterpret_cast<const char *>(part+0x18)) ==
                      prefix + std::to_string(index/10) + std::to_string(index%10));
                CHECK(std::strcmp(reinterpret_cast<const char *>(part+0x38),
                                  i < 10 ? "" : i == 10 ? "f_bt_10" : "f_pass") == 0);
            }
            constexpr unsigned owners[] = {2,1,1,3,3,5};
            for (unsigned i = 0; i < 6; ++i) {
                const auto *button = objects.at(13+i);
                CHECK(word(objects[2]+0x8c+4*i) && word(button) == 0x10294414);
                CHECK(button[4] && !button[5] && button[0x68]);
                CHECK(word(button+0x6c) == owners[i] && word(button+0xc4) == 6+i);
                CHECK(std::strcmp(reinterpret_cast<const char *>(button+0x70),
                                  Dispatch::CardEntry::newMovies[5+i].name) == 0);
                CHECK(button[0xe4] && std::memcmp(button+0xe5,"touch",6) == 0);
            }
            CHECK(nextMovie == 11);
            CHECK(word(objects[2]+0x44) == word(objects[1]+0x44));
            CHECK(word(objects[2]+0x4c) == 11);
            for (unsigned i = 0; i < 11; ++i) CHECK(word(objects.at(12)+4*i) == i+1);
            CHECK(word(objects[1]+0x4c) == 3 && word(objects[1]+0x18) == 0x10144280);
            CHECK(!objects.at(11)[5] && word(objects[11]+0x6c) == 1);
            CHECK(!objects[1][13] && word(objects.at(11)+0xc4) == 3);
            for (unsigned i = 0; i < 2; ++i) {
                const auto *pool = objects.at(0)+4+i*20;
                const auto *data = objects.at(8+i);
                const unsigned count = i ? 40 : 15;
                CHECK(word(pool+16) == count && word(data) == count);
                const unsigned used = i ? 32 : 9;
                CHECK(word(pool+8) == word(pool+4)+used*0x4c0 && word(pool+12) == used);
                for (unsigned j = 0; j < count; ++j) {
                    const auto *row = data+4+0x4c0*j;
                    CHECK(word(row) == 0x102939c8 && word(row+16) == 21);
                    if (!j || j >= used) CHECK(word(row+24) == 5);
                    CHECK(word(row+20) == (i && j == 28 ? 7u : (fail == 9 ? 19u : 10u)-i));
                    if (!j) {
                        CHECK(word(row+28) == unsigned((fail == 9 ? 'B' : 'A') + i*2));
                        CHECK(word(objects[1]+0x5c+4*i) == word(pool+4));
                        CHECK(word(row+0x45c) == 1 && row[0x466] == '0'+i);
                    } else if (j >= (i ? 26u : 5u) && j < used) {
                        constexpr unsigned order[] = {0,1,4,9,2,3,5,6,7,8};
                        const unsigned field = order[i ? j-22 : j-5];
                        CHECK(word(start+0x90+4*field) == word(pool+4)+j*0x4c0);
                        CHECK(word(row+24) == (!i ? 9u : field == 5 ? 6u : 5u));
                    } else if (!i && j == 4) {
                        CHECK(word(entry+0x198) == word(pool+4)+j*0x4c0);
                        CHECK(word(row+28) == (fail == 9 ? 244u : 144u));
                        CHECK(std::memcmp(row+0x460,"text",5) == 0);
                    } else if (j >= (i ? 15u : 2u) && j < used) {
                        constexpr unsigned ids[] = {40,33,13,15,16,43,35,17,18,19,21,23,20};
                        constexpr unsigned indices[] = {1,2,3,4,6,7,8,9,10,11,12};
                        const auto field = i ? indices[j-15] : (j == 2 ? 0u : 5u);
                        CHECK(word(objects[3]+0x50+4*field) == word(pool+4)+j*0x4c0);
                        CHECK(word(row+28) == (fail == 9 ? 200u : 100u)+ids[field]);
                        CHECK(word(row+24) == (field < 6 ? 5u : field == 6 ? 1u : field == 12 ? 4u : 0u));
                    } else if (j < used) {
                        constexpr unsigned ids[] = {7,8,9,10,10,10,10,10,10,12,17,18,19,21,20};
                        constexpr unsigned layouts[] = {5,9,5,5,5,5,5,1,1,0,0,0,0,0,4};
                        const unsigned field = i ? j : 0;
                        CHECK(word(objects[2]+0x50+4*field) == word(pool+4)+j*0x4c0);
                        CHECK(word(row+28) == (fail == 9 ? 200u : 100u)+ids[field]);
                        CHECK(word(row+24) == layouts[field]);
                        CHECK(word(row+0x458) == (field == 7 ? 2u : 4u));
                        CHECK(word(row+0x45c) == (field < 3 || field == 7 ? 1u : field < 9 ? 0u : field == 9 ? 2u : 3u));
                        if (field >= 10) CHECK(row[0x466] == '0'+ids[field]-17);
                    } else CHECK(word(row+28) == (fail == 9 ? 'K' : 'J'));
                    CHECK(word(row+0x4bc) == (j < used || j+1 == count ? 0 : word(pool+4)+(j+1)*0x4c0));
                }
            }
            std::vector<size_t> expectedSizes{44,100,0x95c,0x94c,84,0x164,0x83c,0x260,4+15*0x4c0,4+40*0x4c0,12,0x1f0,44,0x1f0,0x1f0,0x1f0,0x1f0,0x1f0,0x1f0,0x64};
            expectedSizes.insert(expectedSizes.end(),19,0xd8);
            expectedSizes.insert(expectedSizes.end(),{0x4bc,24,0x1f0,0x1f0,0x1f0,0x64});
            expectedSizes.insert(expectedSizes.end(),19,0xd8);
            expectedSizes.push_back(0x4bc);
            expectedSizes.insert(expectedSizes.end(),{0x3a8,28,240,0x5c,7});
            expectedSizes.insert(expectedSizes.end(),14,0xd8);
            expectedSizes.insert(expectedSizes.end(),5,0x1f0);
            for (unsigned i = 0; i < 60; ++i)
                expectedSizes.insert(expectedSizes.end(),{0x1f0,0xd8,0xd8});
            expectedSizes.push_back(44);
            for (unsigned i = 0; i < 4; ++i) expectedSizes.insert(expectedSizes.end(),{0x5c,7});
            expectedSizes.insert(expectedSizes.end(),4,0xd8);
            expectedSizes.insert(expectedSizes.end(),{28,0x5c,9,0x5c,7,0x5c,10,0x5c,10,0xd8,0xd8});
            expectedSizes.insert(expectedSizes.end(),{12,84});
            for (unsigned i = 0; i < 3; ++i) expectedSizes.insert(expectedSizes.end(),{0x5c,14,12});
            for (unsigned i = 0; i < 17; ++i) expectedSizes.insert(expectedSizes.end(),{0xd8,12});
            expectedSizes.insert(expectedSizes.end(),6,0x1f0);
            expectedSizes.insert(expectedSizes.end(),10,12);
            expectedSizes.insert(expectedSizes.end(),{92,12});
            for (size_t n : {8,10,7,11,7,7,15,12,11,11,11,11,11,11,11,11})
                expectedSizes.insert(expectedSizes.end(),{0x5c,n,12});
            for (unsigned i = 0; i < 54; ++i) expectedSizes.insert(expectedSizes.end(),{0xd8,12});
            expectedSizes.insert(expectedSizes.end(),4,0x1f0);
            for (unsigned i = 0; i < 3; ++i) expectedSizes.insert(expectedSizes.end(),{0x4bc,12});
            for (unsigned i = 0; i < 52; ++i) {
                const unsigned width = i < 16 ? 3 : i == 16 ? 7 : i == 17 ? 5 : i < 20 ? 2 : i%4 == 3 ? 5 : 7;
                if (i == 20) expectedSizes.push_back(12);
                expectedSizes.push_back(0x384);
                expectedSizes.insert(expectedSizes.end(),width,0xe4);
                expectedSizes.push_back(12);
            }
            expectedSizes.insert(expectedSizes.end(),{0x68,20,12});
            CHECK(objectSizes == expectedSizes);
            CHECK(word(objects[0]+24) == 0x1028ec60 && word(objects[1]+88) == UINT32_MAX);
            CHECK(word(objects[2]+0xc4+10*0xc4) == 0x10294354);
            CHECK(word(objects[6]+0x4c+3*0x1f0) == 0x10294414);
            CHECK(word(objects[7]+0x68+40) == 7 && objects[7][0x68+0x1e6]);
            CHECK(record[0x94] == (fail == 9 ? 42 : 0));
            CHECK(record[0xa5] == (fail == 9 ? 43 : 0));
            CHECK(word(record+0xb8) == (fail == 9 ? 44u : 0u));
            CHECK(record[0xeb] == (fail != 9) && word(record+0xfc) == word(record+0x104));
            CHECK((word(record+0x100)&0xffff) == 0x12c);
            events.clear();
            render[748] = 3;
            CHECK(cardFlow.update(bindings));
            CHECK(word(record+0x70) == 1 && word(record+0x74) == 2 && record[0x78]);
            CHECK(word(record+0x7c) == 2 && word(record+0x80) == 1);
            CHECK(word(render.data()+748) == 40 && word(render.data()+752) == 40);
            cardFlow.draw({},{});
            cardFlow.finishFrame();
            if (fail == 9) {
                CHECK(card.bypassed && word(record+0xf4) == 42 && record[0xea]);
                CHECK(events == std::vector<unsigned>({14}));
            } else {
                if (resume) {
                    CHECK(events == std::vector<unsigned>({14,18,16,17}));
                    CHECK(word(objects[1]+0x18) == 0x10143eb0);
                    CHECK(word(objects[8]+4+28) == 'E' && word(objects[8]+4+0x45c) == 2);
                    CHECK(!std::memcmp(objects[8]+4+0x460,"te_b_00",8));
                } else CHECK(events == std::vector<unsigned>({14,15,17}));
                CHECK(objects[1][13] && word(objects[1]+0x38) == 1);
            }
            events.clear();
            render[748] = 0;
            CHECK(cardFlow.update(bindings));
            CHECK(word(record+0x70) == 2 && word(record+0x7c) == 3);
            CHECK(objectSizes == expectedSizes);
            if (fail == 9) CHECK(word(record+0x68) == 0x100bf590);
            else CHECK(objects[1][0x30] && word(objects[1]+0x2c) == 1);
            cardFlow.draw({},{});
            cardFlow.finishFrame();
            if (!fail) {
                CHECK(events == std::vector<unsigned>({17}));
                events.clear();
                overlays.enterCard();
                CHECK(events.empty());
                bg.mode = 1;
                overlays.enterCard();
                CHECK(events == std::vector<unsigned>({12}));
                if (resume) {
                    auto advance = [&](unsigned edge = 0) {
                        OriginalCabinetInput::Frame input{};
                        if (edge) input.contacts[0] = {123,true,true,edge==2,350,650,false};
                        events.clear();
                        CHECK(cardFlow.update(bindings,input));
                        if (dumpResume && !word(record+0x68)) {
                            const auto *intro = objects[1];
                            std::cout << trial << ' ' << edge << ' ' << ended << " | "
                                      << word(intro+0x28) << ' ' << word(intro+0x2c) << ' '
                                      << unsigned(intro[0x30]) << ' ' << word(intro+0x38) << ' '
                                      << unsigned(intro[0x54]) << ' ' << word(intro+0x58) << ' '
                                      << unsigned(record[0xe4]) << ' ' << unsigned(record[0xe5]) << ' '
                                      << unsigned(record[0xe6]);
                            for (auto event : events) std::cout << ' ' << event;
                            std::cout << '\n';
                        }
                        cardFlow.draw({},{});
                        cardFlow.finishFrame();
                    };
                    advance();
                    CHECK(admissions == 1 && polls == 0);
                    if (trial != 911) {
                        advance();
                        CHECK(polls == 1 && !objects[1][0x30]);
                        advance();
                        CHECK(polls == 2);
                    }
                    const bool error = trial == 911 || trial == 913;
                    const unsigned result = error ? 1 : trial == 912 ? 2 : 3;
                    CHECK(word(objects[1]+0x2c) == (error ? 3u : 2u));
                    advance();
                    CHECK(events == std::vector<unsigned>({error ? 0x2640u : 0x25f0u,17}));
                    CHECK(word(objects[1]+0x58) == result);
                    CHECK(word(objects[8]+4+28) == unsigned(error ? 'X' : 'J'));
                    CHECK(record[0xe4] == (result == 3) && !record[0xe5] && record[0xe6] == (result == 3));
                    const unsigned limit = trial == 908 ? 31 : trial == 913 ? 30 : error ? 180 : 90;
                    for (unsigned tick = 1; tick < limit; ++tick) {
                        advance(tick == 29 ? 1 : tick == 30 ? 2 : 0);
                        CHECK(!objects[1][0x30]);
                    }
                    advance(limit < 90 ? 1 : 0);
                    CHECK(word(objects[1]+0x2c) == 4 && objects[1][0x30]);
                    if (limit < 90) CHECK(cardFlow.state().lastContact == 123);
                    advance();
                    CHECK(events == std::vector<unsigned>({20,17}) && !objects[1][0x54]);
                    ended = true;
                    advance();
                    CHECK(events == std::vector<unsigned>({22,17}) && objects[1][0x54]);
                    advance();
                    CHECK(word(record+0x68) == (error ? 0x100bec40u : result == 2 ? 0x100bf8a0u : 0x100bf7e0u));
                    CHECK(admissions == 1 && objectSizes == expectedSizes);
                } else {
                    CHECK(menu.countdown == 1800);
                    auto tick = [&](bool press) {
                        OriginalCabinetInput::Frame input{};
                        if (press) input.contacts[0] = {77,true,true,false,384,915,false};
                        events.clear();
                        const auto *intro = objects[1];
                        const auto button = word(objects[11]+0x28);
                        const auto remaining = menu.countdown;
                        const bool waiting = !intro[0x54] && !word(intro+0x24);
                        CHECK(cardFlow.update(bindings,input));
                        if (dumpGuest && waiting) {
                            std::cout << trial << ' ' << button << ' ' << remaining << ' '
                                      << card.cardPresent << ' ' << ended << ' ' << status << " | "
                                      << word(intro+0x28) << ' ' << word(intro+0x2c) << ' '
                                      << unsigned(intro[0x30]) << ' ' << word(intro+0x24) << ' '
                                      << unsigned(intro[0x54]) << ' ' << word(intro+0x58) << ' '
                                      << unsigned(objects[11][12]) << ' ' << word(record+0xf0)
                                      << ' ' << word(record+0xf4);
                            for (auto event : events) std::cout << ' ' << event;
                            std::cout << '\n';
                        }
                        cardFlow.draw({},{});
                        cardFlow.finishFrame();
                    };
                    tick(true);
                    CHECK(events == std::vector<unsigned>({19,17}));
                    CHECK(word(objects[11]+0x28) == 5 && menu.countdown == 1799);
                    CHECK(cardFlow.state().lastContact == 77);
                    card.cardPresent = trial == 909 || trial == 910;
                    if (trial == 910) menu.countdown = 0;
                    tick(false);
                    if (trial == 910) {
                        CHECK(events == std::vector<unsigned>({17}));
                        CHECK(objects[1][0x54] && word(objects[1]+0x58) == 1);
                        tick(false);
                        CHECK(word(record+0x68) == 0x100bec40);
                    } else if (trial == 909) {
                        CHECK(events == std::vector<unsigned>({0x25a0,17}));
                        CHECK(word(objects[1]+0x2c) == 2);
                        tick(false);
                        CHECK(events == std::vector<unsigned>({20,18,17}));
                        ended = true;
                        tick(false);
                        CHECK(word(objects[1]+0x24) == 0x10143eb0);
                        tick(false);
                        CHECK(word(objects[1]+0x18) == 0x10143eb0);
                    } else {
                        CHECK(events == std::vector<unsigned>({21,0x6470,20,18,17}));
                        CHECK(!objects[11][12] && !menu.timerEnabled);
                        tick(false);
                        CHECK(word(objects[1]+0x28) == 3);
                        ended = true;
                        tick(false);
                        CHECK(!objects[1][0x30]);
                        status = 4;
                        tick(false);
                        CHECK(word(record+0xf0) == 45 && word(objects[1]+0x2c) == 4);
                        tick(false);
                        CHECK(card.bypassed && word(record+0xf4) == 42);
                        tick(false);
                        CHECK(word(record+0x68) == 0x100bf590);
                        tick(false);
                        CHECK(events == std::vector<unsigned>({23,24,25,26,15,28}));
                        CHECK(common[13] && word(common+0x18) == 0x10135520);
                        CHECK(word(common+0x2a4) == 9 && word(common+0x2c4) == 2);
                        CHECK(word(objects[602]+0x304) == 1200);
                        CHECK(word(objects[611]+0x304) == 25 && word(objects[611]+24) == 2);
                        CHECK(word(objects[522]+0x304) == 4 && word(objects[527]+0x304) == 9);
                        CHECK(word(objects[899]+0x60) == 27 && word(objects[899]+0x64) == 3);
                        CHECK(objects[6][13] && word(objects[6]+0x18) == 0x1013eaa0);
                        CHECK(word(record+0x50) == 0x100bf590 && word(record+0x58) == 0x100bf940);
                        CHECK(word(record+0x7c) == 1 && !record[0x12c+0x29f]);
                        for (unsigned i = 0; i < 30; ++i) tick(false);
                        CHECK(word(objects[6]+0x24) == 0x1013e9a0);
                        CHECK(word(objects[522]+0x300) == 4 && word(objects[527]+0x300) == 9);
                        CHECK(!std::memcmp(objects[523]+0x38,"result_as_f_04",15));
                        OriginalCabinetInput::Frame touch{};
                        touch.contacts[0] = {85,true,true,false,384,trial != 0 ? 840 : 1044,false};
                        CHECK(cardFlow.update(bindings,touch));
                        cardFlow.draw({},{});
                        cardFlow.finishFrame();
                        CHECK(menu.timerEnabled && menu.countdown == 899);
                        if (trial == 915) menu.countdown = 0;
                        tick(false);
                        CHECK(word(objects[6]+0x834) == (trial == 0 ? 2u : 1u));
                        CHECK(word(objects[6]+0x24) == 0x1013e880);
                        CHECK(events == std::vector<unsigned>({0x2000+195*80,28}));
                        tick(false);
                        CHECK(events == std::vector<unsigned>({27,28}) && !menu.timerEnabled);
                        tick(false);
                        CHECK(word(objects[6]+0x24) == 0x1013e7c0);
                        ended = false;
                        auto tutorialTick = [&](const OriginalCabinetInput::Frame &input = {}) {
                            const auto *players = objects.at(6);
                            const auto yes = word(players+0x4c+2*0x1f0+0x28);
                            const auto no = word(players+0x4c+3*0x1f0+0x28);
                            const auto remaining = menu.countdown;
                            events.clear();
                            CHECK(cardFlow.update(bindings,input));
                            if (dumpTutorial) {
                                std::cout << trial << ' ' << yes << ' ' << no << ' ' << remaining
                                          << ' ' << ended << " | " << word(players+0x18)
                                          << ' ' << word(players+0x24) << ' ' << word(players+0x34)
                                          << ' ' << unsigned(players[0x30]) << ' ' << unsigned(players[0x830])
                                          << ' ' << unsigned(players[0x838]) << ' ' << menu.timerEnabled
                                          << ' ' << unsigned(players[0x4c+12]);
                                for (auto e : events) std::cout << ' ' << e;
                                std::cout << '\n';
                            }
                            cardFlow.draw({},{});
                            cardFlow.finishFrame();
                        };
                        tutorialTick();
                        CHECK(events == std::vector<unsigned>({30,15,28}));
                        CHECK(menu.countdown == 900 && !menu.timerEnabled);
                        for (unsigned i = 0; i < 30; ++i) tutorialTick();
                        CHECK(word(objects[6]+0x24) == 0x1013e6c0);
                        touch.contacts[0] = {86,true,true,false,384,trial && trial != 915 && trial != 919 ? 1044 : 840,false};
                        tutorialTick(touch);
                        CHECK(menu.timerEnabled && menu.countdown == 899);
                        if (trial == 915) menu.countdown = 0;
                        tutorialTick();
                        CHECK(objects[6][0x838] == (trial == 0 || trial == 919));
                        CHECK(word(objects[6]+0x24) == 0x1013df20);
                        CHECK(events == std::vector<unsigned>({0x2000+195*80,28}));
                        tutorialTick();
                        CHECK(!menu.timerEnabled);
                        if (!trial) {
                            CHECK(events == std::vector<unsigned>({31,28}));
                            tutorialTick();
                            CHECK(!word(objects[6]+0x24));
                            ended = true;
                            tutorialTick();
                        } else CHECK(events == std::vector<unsigned>({28}));
                        CHECK(word(objects[6]+0x24) == 0x1013dd70 && !objects[6][0x830]);
                        tutorialTick();
                        CHECK(objects[6][0x830] && !word(record+0x68));
                        tick(false);
                        CHECK(word(record+0x43c) == (trial ? 1u : 2u));
                        CHECK(record[0x438] == (trial == 0 || trial == 919) && objects[6][13] == bool(trial));
                        CHECK(word(record+0x68) == (trial ? 0x100bf390u : 0x100bf410u));
                        if (trial) {
                            const bool approved = trial == 914 || trial == 916 || trial == 919;
                            card.freePlay = trial == 916;
                            card.canConsume = [&](std::string_view path) -> std::optional<bool> {
                                CHECK(path == "/coin/start");
                                events.push_back(34);
                                if (trial == 918) return std::nullopt;
                                return approved;
                            };
                            card.postCoin = [&](std::string_view path) {
                                CHECK(path == (card.freePlay ? "/coin/sfree" : "/coin/start"));
                                events.push_back(card.freePlay ? 36 : 35);
                                return true;
                            };
                            card.slotState = [&] { events.push_back(37); return trial == 917 ? 2 : -15; };
                            card.cancelSlot = [&] { events.push_back(38); };
                            const auto *startOwner = objects[5];
                            const auto *inner = startOwner+0x50;
                            auto creditTick = [&] {
                                tick(false);
                                if (!dumpCredit) return;
                                std::cout << trial << " | " << word(record+0x68) << ' '
                                          << word(startOwner+0x18) << ' ' << word(startOwner+0x24) << ' '
                                          << unsigned(startOwner[0x48]) << ' ' << word(startOwner+0x4c) << ' '
                                          << word(inner+0x44) << ' ' << word(inner+0x50) << ' '
                                          << unsigned(inner[0x38]) << ' ' << word(inner+0x3c) << ' '
                                          << word(inner+0x60) << ' ' << card.bypassed;
                                for (auto event : events) if (event != 28) std::cout << ' ' << event;
                                std::cout << '\n';
                            };
                            creditTick();
                            CHECK(startOwner[13] && word(startOwner+0x18) == 0x10147c50);
                            CHECK(!startOwner[0x48] && inner[0x38] && inner[13]);
                            CHECK(word(inner+0x44) == 0x10145360 && word(inner+0x3c) == unsigned(!approved));
                            if (approved) CHECK(events == std::vector<unsigned>({32,34,card.freePlay ? 36u : 35u,28}));
                            else if (trial == 917) CHECK(events == std::vector<unsigned>({32,34,37,38,28}));
                            else CHECK(events == std::vector<unsigned>({32,34,37,28}));
                            creditTick();
                            CHECK(startOwner[0x48] && word(startOwner+0x4c) == unsigned(!approved));
                            CHECK(word(inner+0x44) == (approved ? 0x10144bd0u : 0x10144bc0u));
                            CHECK(!word(record+0x68) && card.bypassed == approved);
                            creditTick();
                            CHECK(word(record+0x68) == (approved ? 0x100bf280u : 0x100bec40u));
                            CHECK(events == std::vector<unsigned>({28}));
                            if (approved) {
                                card.beginGuestSession = [&](uint16_t start,uint16_t extra,bool premium) {
                                    CHECK(start == 42 && !extra && !premium);
                                    events.push_back(39);
                                };
                                card.guestRegion = [&] { events.push_back(40); };
                                card.completeGuest = [&](bool tutorial) {
                                    CHECK(tutorial == (trial == 919));
                                    events.push_back(41);
                                };
                                card.postCoin = [&](std::string_view path) {
                                    CHECK(trial == 919 && path == "/coin/tutorial_online");
                                    events.push_back(45);
                                    return true;
                                };
                                card.release = [&] { events.push_back(44); };
                                tick(false);
                                if (trial == 919) CHECK(events == std::vector<unsigned>({39,40,45,41,28,44}));
                                else CHECK(events == std::vector<unsigned>({39,40,41,28,44}));
                                CHECK(!cardFlow.state().active && card.displayMode == 16);
                                CHECK(card.displayStarted == 1234999 && card.followingScene == 23);
                                CHECK(gates.route27 == (trial == 919) && !gates.sessionFlag);
                                CHECK(card.tutorialSelected == (trial == 919) && gates.next(32,false) == 22);
                                CHECK(!render[741] && render[742] && !word(render.data()+744));
                                CHECK(word(render.data()+748) == 40 && word(render.data()+752) == 40);
                            } else {
                                card.resetMatching = [&] { events.push_back(40); };
                                card.releaseSessionOwner = [&] { events.push_back(41); };
                                card.stopSessionAudio = [&] { events.push_back(42); };
                                card.cancelSession = [&] { events.push_back(43); };
                                card.release = [&] { events.push_back(44); };
                                tick(false);
                                CHECK(events == std::vector<unsigned>({40,41,42,43,28,44}));
                                CHECK(!cardFlow.state().active && !card.bypassed);
                                CHECK(!render[741] && render[742] && !word(render.data()+744));
                                CHECK(word(render.data()+748)==40 && word(render.data()+752)==40 && !word(render.data()+756));
                            }
                        } else {
                            tick(false);
                            CHECK(events == std::vector<unsigned>({33}) && word(record+0x74) == 1);
                        }
                    }
                }
            }
        }
        CHECK(order.size() == (fail == 55 ? 3u : 12u));
        CHECK(std::equal(order.begin(),order.end(),Dispatch::CardEntry::rows.begin()));
        cardFlow.stop();
        CHECK(tasks.freeCount() == freeTasks);
    }
    if (dumpGuest || dumpResume || dumpTutorial || dumpCredit) return;
    Dispatch d;
    Dispatch::Scene4 flow;
    uint8_t *titleRecord = nullptr;
    uint8_t *logoRecord = nullptr, *licenseRecord = nullptr;
    uint8_t *owner = nullptr, *network = nullptr, *sequence = nullptr;
    test::ProcessRig::startScene4(d, [&](size_t size) {
        auto block = memory(size);
        if (size == 160) licenseRecord = block.get();
        if (size == 192) titleRecord = block.get();
        if (size == 92) logoRecord = block.get();
        if (size == 56) owner = block.get();
        if (size == 0x1098) network = block.get();
        if (network && size == 20) sequence = block.get();
        return block;
    });
    CHECK(owner && word(owner) == 0x1028cf54);
    std::string calls;
    flow.reset = [&] { calls += 'R'; };
    flow.initializeData = [&] { calls += 'I'; };
    flow.sound = [&](int v, bool enabled) { CHECK(v == 10 && enabled); calls += 'S'; };
    flow.volume = 12;
    flow.state = 2;
    flow.checkA5E60 = [] { return true; };
    CHECK(flow.first() == 20);
    flow.checkA5E60 = [] { return false; };
    flow.startCoins = [] { return 1; };
    CHECK(flow.first() == 16);
    flow.eventMode = true;
    CHECK(flow.first() == 13);
    flow.eventMode = false;
    flow.startCoins = [] { return std::nullopt; };
    Dispatch::BootServices services{};
    services.app.scene4 = &flow;
    CHECK(d.update(services) && calls == "RIS" && flow.state == 3 && flow.flag18);
    CHECK(word(owner + 44) == 1 && d.draw({}, {}).labels.empty());
    d.finishFrame();
    CHECK(d.update(services) && calls == "RISS" && word(owner + 48) == 13);
    CHECK(word(owner + 44) == 2 && d.state().routed == 0);
    d.draw({}, {});
    d.finishFrame();
    CHECK(d.state().routed == 3 && d.contains(13));
    CHECK(network && sequence && word(network) == 0x1028cdb4 && network[0x1081]);
    CHECK(std::all_of(network + 0x50, network + 0x1050, [](auto b) { return !b; }));
    Dispatch::AppSelection selection;
    selection.testEnabled = true;
    services.app.selection = &selection;
    uint8_t render[760]{};
    render[748] = 1;
    unsigned steps = 0, exits = 0;
    Dispatch::NetworkUpdate update{};
    update.render = {render, sizeof(render)};
    update.milliseconds = [&] { return 1000ull * seconds + 999; };
    update.tasks = &tasks;
    update.exit = [&] { CHECK(selection.testEnabled); ++exits; };
    services.app.networkUpdate = &update;
    if (busy) selection.ownerState = 6;
    const auto tick = [&] {
        CHECK(d.update(services));
        ++steps;
        const auto labels = d.draw({}, {}).labels;
        CHECK(labels.size() == unsigned(sequence[4]));
        if (!labels.empty()) {
            CHECK(labels.front().style == 3 && labels.front().color == 0xffffffff);
            CHECK(labels.front().x == 22 && labels.front().y == 50);
            if (word(network + 0x1058) == 0x100e9290)
                CHECK(labels.front().text == "NETWORK DATA CHECK FINISHED");
            else if (busy)
                CHECK(labels.front().text == "NOW CHECKING NETWORK DATA (1/10) " +
                      std::string(word(network + 72) / 70, '.'));
        }
        d.finishFrame();
    };
    tick();
    CHECK(network[66] && tasks.freeCount() + 1 == freeTasks);
    CHECK(tasks.wait(word(network + 68)) == 0);
    CHECK(word(render+744)==1 && word(render+748)==40 && word(render+752)==40);
    CHECK(word(sequence + 8) == 4 && !sequence[4] && !selection.testEnabled);
    CHECK(word(network + 0x1050) && word(network + 0x1058) == 0x100ea100);
    CHECK(d.state().currentScene == 13 && d.state().previousScene == 4);
    if (busy) {
        while (steps < 181) tick();
        CHECK(sequence[4] && word(network + 72) >= 177);
        CHECK(!word(network + 0x1070));
    }
    tick();
    CHECK(d.contains(13) && !exits);
    if (!busy && seconds >= 7200) {
        CHECK(word(network + 0x1070) == 0x100e9dc0);
        namespace fs = std::filesystem;
        auto dir = fs::temp_directory_path() / ("rb-update-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        CHECK(fs::create_directory(dir));
        AvsMountRegistry files;
        files.registerReadOnlyDefaultFilesystem();
        CHECK(files.mount({"/",dir.string(),"fs","posix=0"}) > 0);
        CHECK(files.mount({"/dev/raw",dir.string(),"fs","posix=0"}) > 0);
        update.files = &files;
        if (diagnostic >= 0) {
            std::ofstream out(dir/"exception.txt",std::ios::binary);
            out << std::string(size_t(diagnostic),'X');
            CHECK(out.good());
        }
        if (diagnostic == -2) std::ofstream(dir/"uae") << "test";
        tick();
        CHECK(word(network + 0x1058) == 0x100e9dc0);
        if (diagnostic < 0) {
            CHECK(word(network + 0x1070) == 0x100e9c70);
            tick();
        } else {
            const std::string value(reinterpret_cast<const char *>(network + 0x50));
            CHECK(value == (diagnostic == 0 ? "no data." : diagnostic > 4096 ?
                  "data size over." : std::string(std::min(4095,diagnostic),'X')));
            CHECK(fs::file_size(dir/"exception.txt") == uintmax_t(diagnostic));
        }
        CHECK(files.unmount("/dev/raw") == 0 && files.unmount("/") == 0);
        fs::remove(dir/"uae");
        fs::remove(dir/"exception.txt");
        CHECK(fs::remove(dir));
        if (diagnostic == -1) {
            CHECK(word(network + 0x1070) == 0x100e9a30);
            unsigned starts = 0, polls = 0;
            update.alternateRoute = route == 1 || route == 3;
            if (route) {
                update.begin98D00 = [&] { CHECK(route == 2 || route >= 4); ++starts; return true; };
                update.begin97FE0 = [&] { CHECK(update.alternateRoute); ++starts; return route == 3; };
                update.status9F1B0 = [&] { return ++polls == 1 ? 3 : route == 2 ? 2 : route >= 4 ? 4 : 0; };
                update.pendingAFFF0 = [&] { return polls == 2; };
            }
            std::array<uint8_t,0x280> record{};
            record[0x27f] = route != 6;
            record[0x257] = 'A';
            record[0x27c] = 8;
            record[0x27d] = 9;
            record[0x27e] = 17;
            update.resultOwner = [&] { return AvsArenaSpan{record.data(),record.size()}; };
            update.setShopName = [&](std::string_view name) { CHECK(name == "A"); calls += 'N'; };
            update.applyMinutes = [&](unsigned minutes) { CHECK(minutes == 557); calls += 'M'; };
            update.disabledResult = [&] { calls += 'X'; };
            tick();
            if (update.alternateRoute) {
                CHECK(!starts && word(network + 0x1070) == 0x100e9920);
                tick();
            }
            CHECK(starts == unsigned(route != 0) && !polls);
            if (route >= 2) {
                tick();
                CHECK(polls == 1 && !word(network + 0x1070));
                if (route == 2) {
                    tick();
                    CHECK(polls == 2 && !word(network + 0x1070));
                }
                tick();
                CHECK(polls == (route == 2 ? 3u : 2u) && starts == 1);
                if (route >= 4) {
                    CHECK(update.alternateRoute && update.lastUpdateSeconds == 0);
                    if (route == 6) {
                        CHECK(calls == "RISSX");
                        tick();
                        CHECK(word(network + 0x1070) == 0x100e9920);
                        tick();
                    } else {
                        CHECK(calls == "RISSNM" && word(network + 0x1070) == 0x100e97f0);
                        if (route == 5) {
                            update.begin9A260 = update.begin9A0D0 = [] { return true; };
                            unsigned reads = 0;
                            update.followupStatus = [&] { return ++reads % 2 ? 3 : 4; };
                            tick();
                            tick();
                            CHECK(!update.lastUpdateSeconds);
                            tick();
                            CHECK(update.lastUpdateSeconds == seconds && !update.completed9A0D0);
                            tick();
                            tick();
                            tick();
                            CHECK(update.completed9A0D0 && reads == 4);
                            tick();
                            CHECK(word(network + 0x1070) == 0x100e9470);
                            unsigned resets = 0, finished = 0, requests = 0, final = 0;
                            update.cursor = batch == 4 ? 945 : 940;
                            update.batchSize = batch ? 3 : 0;
                            update.reset81010 = [&] { ++resets; };
                            update.finish811F0 = [&] { ++finished; };
                            update.begin99E70 = [&](uint16_t first, uint16_t last) {
                                CHECK(first == (requests ? 943 : 940));
                                CHECK(last == (requests ? 944 : 942));
                                ++requests;
                                return batch != 1;
                            };
                            update.followupStatus = [&] { return ++reads % 2 ? 3 : batch == 2 ? 1 : 4; };
                            update.requestFinal = batch >= 3;
                            update.begin98290 = [&] { ++final; return batch == 3; };
                            update.status9F1B0 = [&] { return ++polls == 3 ? 3 : 4; };
                            tick();
                            if (batch >= 1 && batch <= 3) {
                                CHECK(resets == 1 && requests == 1 && update.cursor == 940);
                                if (batch != 1) {
                                    tick();
                                    CHECK(update.cursor == 940 && reads == 5);
                                    tick();
                                }
                                if (batch == 3) {
                                    CHECK(update.cursor == 943);
                                    for (int i = 0; i < 5; ++i) tick();
                                    CHECK(requests == 2 && resets == 1 && finished == 1 && update.cursor == 945);
                                } else CHECK(!finished && update.cursor == 940);
                            } else CHECK(!requests && !resets && !finished);
                            if (batch == 0 || batch >= 3) {
                                CHECK(word(network + 0x1070) == 0x100e9350);
                                tick();
                                if (batch >= 3) {
                                    tick();
                                    CHECK(final == 1);
                                    if (batch == 3) {
                                        tick();
                                        CHECK(polls == 3 && !word(network + 0x1070));
                                        tick();
                                        CHECK(polls == 4);
                                    }
                                }
                            }
                        } else tick();
                    }
                }
            }
        }
        CHECK(word(network + 0x1070) == 0x100e9290 && !exits);
        tick();
        CHECK(!d.contains(13) && exits == 1 && selection.testEnabled);
    } else {
        CHECK(word(network + 0x1070) == 0x100e9290);
        tick();
        CHECK(!d.contains(13) && d.contains(4) && exits == 1 && selection.testEnabled);
    }
    CHECK(tasks.freeCount() == freeTasks);
    Dispatch::Logo logo{};
    logo.tasks = &tasks;
    logo.region = route % 4;
    logo.variant = route;
    unsigned bound = 0, frames = 0;
    std::string events;
    logo.load = [](unsigned id) { return id == 48; };
    logo.bind = [&](unsigned i, std::string_view name, unsigned layer) {
        CHECK(i == bound++ && layer == 17);
        if (i == 3) CHECK(name == (route == 3 ? "konami_50" : "konami"));
    };
    logo.prepare = [&] { events += 'P'; };
    logo.checkA5FA0 = logo.checkA5EF0 = logo.checkA5FF0 = [] { return false; };
    bool timedExit = false;
    logo.timeState = [&] { return timedExit ? 3u : 0u; };
    logo.advanceServices = [&] { ++frames; };
    selection.mode = logo.region;
    selection.cabinet248 = batch == 1 ? 1 : 0;
    unsigned cues = 0;
    logo.cueMovie = [&](unsigned layer, bool play) {
        CHECK(layer == 3 && play == (cues == 1));
        ++cues;
    };
    logo.fade = [&](unsigned mode, unsigned duration) {
        CHECK(duration == (word(logoRecord+72)/3 == 1 ? 20u : 30u));
        events += mode == 2 ? 'I' : 'O';
    };
    logo.visible = [&](unsigned index, bool on) {
        const auto region = logo.region == 3 ? 1u : logo.region;
        const unsigned expected[] = {region,3,4+region,7,8+region};
        CHECK(index == expected[word(logoRecord+72)/3]);
        events += on ? '+' : '-';
    };
    logo.finishWarning = [&] { events += 'W'; };
    logo.exit = [&] { events += 'X'; };
    const auto logoTick = [&] {
        CHECK(d.update(services));
        CHECK(d.draw({}, {}).labels.empty());
        d.finishFrame();
    };
    services.app.logo = &logo;
    logoTick();
    CHECK(d.contains(14) && !bound && logoRecord && word(logoRecord) == 0x10291da4);
    CHECK((word(logoRecord + 80) & 65535) == 72);
    logoTick();
    CHECK(bound == 11 && events == "P" && tasks.wait(word(logoRecord + 68)) == 0);
    for (unsigned i = 0; i < 3 && word(logoRecord+44) != 3; ++i) logoTick();
    CHECK(word(logoRecord+44) == 3 && !word(logoRecord+72));
    for (unsigned n = 1; n <= 240; ++n) {
        timedExit = n == 240 && busy;
        logoTick();
        if (timedExit) {
            CHECK(!d.contains(14) && d.contains(4) && events == "PI+OW-X");
            CHECK(tasks.freeCount() == freeTasks && selection.testEnabled);
            break;
        }
        CHECK(word(logoRecord+72) == (n < 30 ? 0u : n < 210 ? 1u : n < 240 ? 2u : 3u));
        CHECK(events == (n <= 210 ? "PI+" : n < 240 ? "PI+O" : "PI+OW-"));
    }
    CHECK(frames >= 242);
    if (!busy) {
        for (unsigned i = 1; i <= 240; ++i) {
            logoTick();
            CHECK(cues == (i < 20 ? 1u : 2u));
            if (i < 240) CHECK(word(logoRecord+72) == (i < 20 ? 3u : i < 220 ? 4u : 5u));
        }
        const bool skip = selection.mode == 3 && selection.cabinet248 != 1;
        for (unsigned start : {9u,6u,12u}) {
            if (skip && start == 9) continue;
            CHECK(word(logoRecord+72) == start);
            for (unsigned i = 0; i < 30; ++i) logoTick();
            const unsigned hold = route == 0 ? 180 : 31;
            for (unsigned i = 1; i <= hold; ++i) {
                CHECK(word(logoRecord+72) == start + 1);
                OriginalCabinetInput::Frame input{};
                if (route && i >= 29)
                    input.contacts[0] = {91,true,true,i == 30,200,300,false};
                CHECK(d.update(services,input));
                d.draw({}, {});
                d.finishFrame();
            }
            CHECK(word(logoRecord+72) == start + 2);
            if (route) CHECK(d.state().lastContact == 91);
            for (unsigned i = 0; i < 30; ++i) logoTick();
        }
        CHECK(!d.contains(14) && d.contains(4) && events.back() == 'X');
        CHECK(tasks.freeCount() == freeTasks && selection.testEnabled);
    }
    Dispatch::License license{};
    if (!busy) {
        license.load = [] { return Dispatch::License::Pages{{{384,71,0xffffffff,"A",true,6}},
                                                            {{384,71,0xffffffff,"B",true,6}}}; };
        license.checkA5DF0 = [] { return true; };
        services.app.license = &license;
        std::string fades;
        logo.fade = [&](unsigned mode,unsigned duration) {
            CHECK(duration == 15);
            fades += char('0'+mode);
        };
        logoTick();
        CHECK(d.contains(15) && licenseRecord && word(licenseRecord) == 0x10291d24);
        bool second = false;
        for (unsigned i = 1; i <= 186; ++i) {
            CHECK(d.update(services));
            if (i == 1) CHECK(tasks.wait(word(licenseRecord+68)) == 0);
            const auto labels = d.draw({},{}).labels;
            if (!labels.empty()) {
                CHECK(labels[0].text == (i >= 93 ? "B" : "A"));
                second |= labels[0].text == "B";
            }
            d.finishFrame();
            CHECK(d.contains(15) == (i < 186));
        }
        CHECK(second && fades == "2321" && d.contains(4));
        Dispatch::Title title{};
        title.tasks = &tasks;
        std::vector<unsigned> loads;
        title.load = [&](unsigned row) { loads.push_back(row); return true; };
        unsigned bindings = 0;
        title.bind = [&](unsigned i, std::string_view, unsigned level, bool play) {
            CHECK(i == bindings++ && level == (i == 0 ? 21u : i == 1 ? 19u : 18u));
            CHECK(play == (i >= 2));
        };
        title.release = [] {};
        services.app.title = &title;
        logoTick();
        CHECK(d.contains(16) && titleRecord && word(titleRecord) == 0x10291ea4);
        logoTick();
        CHECK(tasks.wait(word(titleRecord+68)) == 0);
        CHECK(loads == std::vector<unsigned>({49,50}));
        for (unsigned i = 0; i < 2 && !bindings; ++i) logoTick();
        CHECK(bindings == 5 && word(titleRecord+80) == 0x100c5c00 && titleRecord[121]);
        unsigned played = 0, skipped = 0, stops = 0, draws = 0;
        bool credit = false;
        std::vector<unsigned> sounds;
        title.render = {render,sizeof(render)};
        title.play = [&] { ++played; };
        title.skip = [&] { ++skipped; };
        title.atBgm = title.coinActive = title.fadeDone = [] { return false; };
        title.atSkip = [&] { return skipped != 0; };
        title.startArea = [] {
            return Dispatch::Title::StartArea{1,0,0,1,179,1023,{0,412,0,88}};
        };
        const unsigned w = route % 4;
        OriginalRandom random{{0,1,2,w}};
        title.random = &random;
        title.stopSound = [&] { ++stops; };
        title.timing = [](unsigned mode,double v) { CHECK((mode == 0 && v == 70) || (mode == 16 && v == 750)); };
        title.updateObjects = [] {};
        title.drawObjects = [&] { ++draws; };
        title.sound = [&](unsigned id) { sounds.push_back(id); };
        flow.startCoins = [&] { return int(credit); };
        OriginalCabinetInput::Frame press{};
        press.contacts[0] = {55,true,true,true,100,100,false};
        CHECK(d.update(services,press) && played == 1 && !skipped);
        d.draw({}, {});
        d.finishFrame();
        press.contacts[0].claimed = false;
        CHECK(d.update(services,press) && skipped == 1 && !stops);
        d.draw({}, {});
        d.finishFrame();
        logoTick();
        CHECK(word(titleRecord+80) == 0x100c5b10 && draws == 3);
        CHECK(sounds == std::vector<unsigned>({87,189}));
        credit = true;
        logoTick();
        CHECK(!stops && !word(titleRecord+104));
        press.contacts[0] = {42,true,true,false,179,1067,false};
        CHECK(d.update(services,press) && !word(titleRecord+104));
        d.draw({}, {});
        d.finishFrame();
        press.contacts[0].x = 385;
        CHECK(d.update(services,press) && d.state().lastContact == 42);
        d.draw({}, {});
        d.finishFrame();
        CHECK(!stops && word(titleRecord+104) == 0x100c5a60);
        for (unsigned i = 0; i < 61; ++i) logoTick();
        CHECK(d.contains(16) && stops == 1);
        CHECK(sounds == std::vector<unsigned>({87,189,190,88+w}));
        const std::array<uint32_t,4> expectedWords{1,2,w,w};
        CHECK(random.words == expectedWords);
        logoTick();
        CHECK(!d.contains(16) && d.contains(4));
        flow.sound = [](int, bool enabled) { CHECK(!enabled); };
        logoTick();
        CHECK(!d.contains(4) && !d.state().active);
        d.stop();
    }
    d.stop();
    CHECK(tasks.freeCount() == freeTasks);
    const uint32_t expected[] = {16,14,15,16,17,18,13,19,13,Table::end,16};
    for (unsigned i = 0; i < std::size(expected); ++i)
        CHECK(flow.next(12+i) == expected[i]);
}
void cardPanelSelectors() {
    Dispatch::CardSummary panel{};
    CHECK(panel.classKey().empty() && panel.portraitKey() == "characard_s_000");
    panel.character = 85;
    panel.playerClass = 10;
    CHECK(panel.portraitKey() == "characard_s_085" && panel.classKey() == "class_10");
    panel.missingCharacter = true;
    panel.wear = {1,12,3,24};
    CHECK(panel.portraitKey() == "characard_s_999");
    CHECK((panel.wearKeys() == std::array<std::string,5>{"head_01","top_12","under_03","arm_r_24","arm_l_24"}));
    for (unsigned i = 0; i < 72; ++i) {
        panel.grade = i;
        const auto [icon,frame] = panel.gradeSelection();
        CHECK((icon == (i >= 60 ? 0u : i/12)) && frame == i%12);
    }
}
void titleButtonEvents() {
    CHECK(Dispatch::CardEntry::guestCost(0,0,2,1) == 66);
    CHECK(Dispatch::CardEntry::guestCost(0,0,4,2) == 198);
    CHECK(Dispatch::CardEntry::guestCost(0,0,12,9) == 10000);
    CHECK(!Dispatch::CardEntry::guestCost(1,0,0,0));
    CHECK(!Dispatch::CardEntry::guestCost(0,1,0,0));
    using Button = Dispatch::Title::StartButton;
    using State = Button::State;
    Dispatch::Title::StartArea area{1,0,0,1,179,1023,{0,412,0,88}};
    CabinetControls::Contacts points{};
    Button button;
    auto tick = [&](int x, bool down, State expected) {
        points[0] = {42,x != 0,down,false,x,1067,false};
        button.update(area,points);
        CHECK(button.state == expected);
        CHECK(button.ready() == (expected == State::pressed || expected == State::doublePressed));
    };
    tick(385,true,State::pressed);
    tick(390,false,State::moved);
    tick(591,false,State::outside);
    CHECK(!button.captured);
    tick(385,true,State::doublePressed);
    tick(0,false,State::idle);
    tick(385,true,State::pressed);
    tick(385,false,State::held);
    tick(179,false,State::outside);
    tick(385,false,State::idle);
    for (unsigned interval : {30u,31u}) {
        button = {};
        tick(385,true,State::pressed);
        for (unsigned i = 1; i < interval; ++i) tick(0,false,State::idle);
        tick(385,true,interval == 30 ? State::doublePressed : State::pressed);
    }
    points[0].pressed = false;
    points[0].claimed = true;
    button.update(area,points);
    CHECK(button.state == State::cancelled && !button.ready() && !button.captured);
    button.update({},points);
    CHECK(!button.captured && !button.ready() && button.age == -1);
}
void photoWindow(bool trace) {
    using Window = Dispatch::PhotoWindow;
    std::array<uint8_t,Window::size> image{};
    Window window({image.data(),image.size()});
    window.initialize();
    Window::Inputs inputs{true,true,true,0,2};
    OriginalBootText text{};
    text.photoMessages = {"saving1","saving2","saving3","done"};
    if (trace) {
        unsigned action,flags;
        while (std::cin >> action >> flags >> inputs.region >> inputs.remaining) {
            inputs.enabled = flags&1;
            inputs.allowShare = flags&2;
            inputs.signedIn = flags&4;
            switch (action) {
            case 0: break;
            case 1: window.enterResult(inputs); break;
            case 2: window.press(); break;
            case 3: window.beginSave(); break;
            case 4: window.finishSave(false); break;
            case 5: window.finishSave(true); break;
            case 6: window.leaveResult(); break;
            default: throw Error("Unknown window input");
            }
            const auto cue = window.advance(inputs);
            std::vector<BootLabel> labels;
            window.draw(text,labels);
            std::cout << cue << ' ' << window.available() << ' ' << window.captureRequested();
            for (unsigned off = 136; off < 196; off+=4) std::cout << ' ' << word(image.data()+off);
            std::cout << ' ' << labels.size() << '\n';
        }
        return;
    }
    CHECK(!window.available() && !window.advance(inputs));
    inputs.signedIn = false;
    window.enterResult(inputs);
    window.press();
    CHECK(!window.advance(inputs) && !window.captureRequested() && !window.available());
    inputs.signedIn = true;
    window.enterResult(inputs);
    CHECK(!window.advance(inputs) && !window.advance(inputs) && window.available());
    window.press();
    CHECK(!window.advance(inputs) && window.captureRequested());
    window.press();
    CHECK(!window.advance(inputs) && !window.captureRequested());
    window.beginSave();
    for (unsigned frame = 0; frame <= 600; ++frame) {
        CHECK(!window.advance(inputs));
        std::vector<BootLabel> labels;
        window.draw(text,labels);
        CHECK(labels.size()==1 && labels.front().text==text.photoMessages[(frame/20)%3]);
        CHECK(labels.front().x==990 && labels.front().y==1262 && labels.front().style==6);
    }
    CHECK(!window.advance(inputs) && word(image.data()+136)==0x10166080);
    window.beginSave();
    CHECK(!window.advance(inputs));
    window.finishSave(true);
    CHECK(window.advance(inputs) == 19);
    for (unsigned i = 0; i < 120; ++i) CHECK(!window.advance(inputs));
    CHECK(!window.advance(inputs) && word(image.data()+136)==0x10166080);
    window.leaveResult();
    CHECK(!window.advance(inputs) && !window.available() && !window.advance(inputs));
    CHECK(word(image.data()+136)==0x10165e40 && !word(image.data()+180));
}
void operatingHours(bool trace) {
    Dispatch::Application runtime;
    runtime.configured = true;
    unsigned slot = 0, service = 0, sounds = 0;
    uint32_t now = 0, offset = 0, ratio = 0;
    runtime.ratio = [&] { return ratio; };
    runtime.refreshClock = [&] { runtime.shop.sample(now,offset); };
    runtime.coinSound = [&] { ++sounds; };
    runtime.event = [&](std::string_view path) {
        if (path == "/coin/slot1") ++slot;
        else if (path == "/coin/service") ++service;
        else CHECK(path == "/coin/reset");
    };
    uint8_t coin[40]{};
    coin[4] = coin[37] = 1;
    if (trace) {
        uint32_t start,minutes,on,testing,frames;
        while (std::cin >> start >> offset >> minutes >> on >> testing >> ratio >> frames) {
            runtime.resetCoin(coin);
            runtime.shop.configure(start,offset,minutes,on==1);
            runtime.shop.testing = testing != 0;
            runtime.gate(coin,true);
            slot = service = sounds = 0;
            for (unsigned tick = 0; tick < frames; ++tick) {
                unsigned pulse,press;
                CHECK(std::cin >> now >> pulse >> press);
                runtime.sampleCoin(coin,pulse,press);
                std::cout << runtime.shop.deadline << ' ' << runtime.shop.state << ' '
                          << runtime.coinBlocked << ' ' << slot << ' ' << service << ' ' << sounds
                          << ' ' << unsigned(coin[12]) << ' ' << unsigned(coin[38]) << ' ' << unsigned(coin[36]);
                for (unsigned k : {8,20,24,28,32}) std::cout << ' ' << word(coin+k);
                std::cout << '\n';
            }
        }
        return;
    }
    auto &shop = runtime.shop;
    shop.configure(86399,0,30,true);
    CHECK(shop.deadline == 88200 && !shop.state);
    CHECK(shop.sample(86400,0) == 1800 && shop.state == 1);
    CHECK(shop.sample(87600,0) == 600 && shop.state == 2);
    CHECK(shop.sample(88200,0) == 0 && shop.state == 3);
    shop.configure(0,32400,540,true);
    CHECK(shop.state == 3);
    shop.configure(0,32400,540,false);
    CHECK(!shop.state);
    ratio = 4;
    runtime.resetCoin(coin);
    runtime.gate(coin,true);
    runtime.sampleCoin(coin,true,true);
    CHECK(slot == 1 && !service && sounds == 1 && word(coin+32) == 1);
    runtime.sampleCoin(coin,false,false);
    CHECK(service == 1 && sounds == 2 && !word(coin+32) && word(coin+28) == 3);
    runtime.gate(coin,false);
    runtime.sampleCoin(coin,true,true);
    CHECK(slot == 1 && service == 1 && sounds == 2 && !coin[36]);
}
void creditDisplay(bool trace) {
    Dispatch::Application runtime;
    unsigned eventMode = 0, freePlay = 0, conversion = 0, reads = 0;
    int32_t credits = 0, coins = 0;
    runtime.creditSettings = [&] { return std::array<bool,2>{eventMode==1,freePlay==1}; };
    runtime.ratio = [&] { return conversion; };
    runtime.slotBalance = [&] { ++reads; return std::array<int32_t,2>{credits,coins}; };
    auto checkLine = [&]() {
        std::vector<BootLabel> lines;
        reads = 0;
        runtime.drawCredits(lines);
        CHECK(lines.size() <= 1);
        if (lines.empty()) return std::string("-");
        const auto &line = lines.front();
        CHECK(line.cabinetLayer && line.rightAligned && line.x == 754 && line.y == 1340);
        CHECK(line.style == 5 && line.color == 0xffffffffu);
        return line.text;
    };
    if (trace) {
        while (std::cin >> runtime.creditMode >> eventMode >> freePlay >> conversion >> credits >> coins) {
            const auto line = checkLine();
            std::cout << reads << ' ' << line << '\n';
        }
        return;
    }
    CHECK(checkLine() == "-" && reads == 0);
    runtime.creditMode = 0;
    CHECK(checkLine() == "CREDIT: 0" && reads == 1);
    credits = 121;
    coins = 2;
    conversion = 5;
    CHECK(checkLine() == "CREDIT: 99   COIN: 2 / 3");
    freePlay = 1;
    CHECK(checkLine() == "FREE PLAY" && reads == 0);
    eventMode = 1;
    CHECK(checkLine() == "EVENT MODE" && reads == 0);
}
void appSelection() {
    Dispatch::SceneOverlays::Menu timer;
    timer.configureTimer(40,true,false);
    CHECK(timer.countdown == 2400 && !timer.timerEnabled && !timer.advanceTimer());
    timer.timerEnabled = true;
    unsigned cues = 0;
    for (unsigned i = 0; i < 2420; ++i) cues += timer.advanceTimer();
    CHECK(cues == 10 && !timer.countdown);
    timer.timerPending = true;
    timer.countdown = 1200;
    timer.configureTimer(70,true,false);
    CHECK(timer.countdown == 1200);
    timer.configureTimer(70,true,true);
    CHECK(timer.countdown == 5940 && timer.displayedSeconds() == 99);
    creditDisplay(false);
    operatingHours(false);
    photoWindow(false);
    using Prompt = Dispatch::Title::Prompt;
    CHECK(Prompt::select(1,1,10).layer == 2);
    CHECK(Prompt::price(1,3,0,1,false,false)==3);
    CHECK(Prompt::price(3,4,0,1,false,false)==3);
    CHECK(Prompt::price(9,12,1,4,false,false)==86);
    CHECK(!Prompt::price(4,1,0,0,true,false));
    CHECK(!Prompt::price(4,1,0,0,false,true));
    using Indicators = Dispatch::Title::Indicators;
    const auto offline = Indicators::select(true,0,0,true,false,false,2);
    CHECK(offline.phone && offline.epass && offline.free && offline.payment == 2);
    const auto closing = Indicators::select(true,0,1,true,false,false,0);
    CHECK(closing.phone && !closing.epass && closing.free && !closing.payment);
    const auto hidden = Indicators::select(false,0,0,true,false,false,0);
    CHECK(!hidden.phone && !hidden.epass && !hidden.free && hidden.payment==2);
    const auto event = Indicators::select(true,1,0,true,true,false,0);
    CHECK(!event.phone && event.epass && !event.free && event.payment==1);
    CHECK(!Prompt::select(1,2,1).layer && !Prompt::select(0,3,9).layer);
    CHECK(!Prompt::select(0,1,1).layer);
    CHECK(Prompt::select(-1,0,0).cost == 1 && Prompt::select(0,0,9).layer == 4);
    CHECK(Prompt::select(0,0,10).layer == 3 && Prompt::select(0,0,100).cost == 99);
    Dispatch::AppSelection notice;
    unsigned reads = 0;
    int32_t code = 2;
    notice.gameStatus = [&] { ++reads; return code; };
    CHECK(notice.attractNotice(0) && !notice.attractNotice(2));
    code = 0;
    CHECK(notice.attractNotice(1));
    for (int32_t status : {-1,1,3}) {
        code = status;
        CHECK(!notice.attractNotice(0));
    }
    CHECK(reads == 6);
    notice.ownerState = 3;
    CHECK(notice.attractNotice(0) && !notice.attractNotice(2));
    notice.ownerState = 0;
    notice.ownerCode = 2014;
    CHECK(notice.attractNotice(2));
    notice.ownerCode = 2015;
    CHECK(notice.serviceNotice() && !notice.attractNotice(2));
    notice.route12 = true;
    CHECK(!notice.serviceNotice());
    notice.route12 = false;
    notice.mode = 3;
    CHECK(!notice.attractNotice(3) && reads == 6);
    Dispatch::AppSelection first;
    first.enable28 = true;
    CHECK(first.first() == 4);
    first.ownerState = 6;
    CHECK(first.first() == 28);
    first.mode = 3;
    CHECK(first.first() == 4);
    first.cabinet248 = 1;
    CHECK(first.first() == 28);
    first.route12 = first.startupTest = first.testRequested = true;
    CHECK(first.first() == 12 && first.startupTest && first.testRequested);
    first.route12 = false;
    CHECK(first.first() == 3 && !first.startupTest && !first.testRequested);
    CHECK(first.first() == 28);
    Dispatch::AppSelection s;
    s.testRequested = true;
    CHECK(s.next(1,false) == 4 && s.testRequested);
    s.testEnabled = true;
    CHECK(s.next(22,false) == 3 && !s.testRequested);
    s.afterTest = [&] { s.route12 = true; };
    CHECK(s.next(3,true) == 12);
    s.afterTest = [&] { s.route12 = false; };
    s.checkAF000 = [] { return false; };
    CHECK(s.next(3,true) == 4);
    s.checkAF000 = s.checkA08F0 = [] { return true; };
    CHECK(s.next(3,true) == 28 && s.next(3,false) == 4);
    CHECK(s.next(7,false) == 31 && s.next(22,false) == 23);
    s.sessionFlag = true;
    s.sessionCount = -1;
    CHECK(s.next(10,false) == 30 && s.next(22,false) == 24);
    s.sessionCount = 2;
    CHECK(s.next(22,false) == 23);
    s.route27 = true;
    s.before27 = [&] { s.route27 = false; };
    CHECK(s.next(22,false) == 27 && !s.route27);
    CHECK(s.next(32,false) == 22 && s.next(33,false) == 33 && s.next(0,false) == 5);
}
void appAdmission(bool multi = false, unsigned group = 0, int top = 0, bool nearLine = false) {
    std::vector<std::string> aux;
    Dispatch d;
    std::vector<size_t> sizes;
    std::vector<const uint8_t *> records;
    test::ProcessRig::startApp(d, [&](size_t n) {
        sizes.push_back(n);
        auto block = memory(n);
        records.push_back(block.get());
        return block;
    });
    CHECK(d.contains(2) && d.state().active == 1);
    CHECK(sizes.size() >= 2 && sizes[sizes.size()-2] == 64 && sizes.back() == 20);
    const auto *parent = records[records.size()-2];
    sizes.clear();

    records.clear();
    Dispatch::BootServices services{};
    std::string calls;
    services.app.calibration = {100,200,20,40,30,60,10,20};
    services.app.prepare = [&] { calls += 'P'; };
    services.app.configure = [&] { calls += 'C'; };
    services.app.auxiliaryInit = [&](uint32_t id, uint8_t *, size_t bytes) {
        CHECK((id == 71 || id == 73) ? bytes == 40 : bytes == 128);
        aux.push_back("i" + std::to_string(id));
    };
    services.app.auxiliaryUpdate = [&](uint32_t id, uint8_t *, size_t) {
        aux.push_back("u" + std::to_string(id));
    };
    services.app.auxiliaryDraw = [&](uint32_t id, uint8_t *, size_t) {
        aux.push_back("d" + std::to_string(id));
    };
    services.app.auxiliaryExit = [&](uint32_t id, uint8_t *, size_t) {
        aux.push_back("x" + std::to_string(id));
    };
    services.startUpdate = [] {};
    services.resetDeadline = [](unsigned) {};
    services.createPrimitives = [] { return std::array<uint32_t, 2>{11, 12}; };
    services.startDevice = [] { return true; };
    services.collectDevice = [] { return OriginalDeviceBoot::State{}; };
    CHECK(d.update(services) && calls == "PC" && d.state().currentScene == 2);
    CHECK(sizes == std::vector<size_t>({0x438,0x3c4,0x3a4,0xa60,4,40,20,40,8,72}));
    const auto *touch = records[0];
    const auto *library = records[3];
    const auto *adapter = records[2];
    CHECK(word(library) && word(records[4]) == UINT32_MAX);
    CHECK(word(library+0xa50) == 1360 && word(library+0xa54) == 768);
    const auto *lastSlot = records[1] + 4 + 14*64;
    CHECK(word(touch+164) == 0x40800000 && word(touch+168) == 0xc1a00000);
    CHECK(word(touch+172) == 0x40800000 && word(touch+176) == 0xc2200000);
    CHECK(word(touch+180) == 100 && word(touch+208) == 20);
    CHECK(word(touch+212) && word(touch+216) && word(records[2]) == 0x10293ee8);
    CHECK(!lastSlot[0] && word(lastSlot+4) == UINT32_MAX && word(lastSlot+32) == 255);
    CHECK(word(lastSlot+40) == 1 && word(lastSlot+60) == 0xbf800000);
    CHECK(records[5][4] && records[5][37] && !records[5][12]);
    const auto *switches = records[6];
    CHECK(word(switches) == 0x102944e4 && switches[4]);
    CHECK(records[7][21] && records[7][28] && records[8][4]);
    CHECK(records[9][12] && !word(records[9]+8) && word(records[9]+64) == 1);

    CHECK(d.draw({}, {}).labels.empty());
    d.finishFrame();
    for (unsigned id = 70; id <= 74; ++id) CHECK(d.contains(id));
    CHECK(records.back()[89] == 1);
    struct Fade final : Dispatch::FadeLayer {
        std::vector<std::string> &events;
        explicit Fade(std::vector<std::string> &e) : events(e) {}
        ~Fade() override { events.push_back("x72"); }
        bool active = false;
        void bindMovie(unsigned, unsigned, std::string_view, int32_t) override {}
        void createLayer(unsigned, unsigned) override { active = true; }
        bool ready() const override { return active; }
        void play(unsigned, float) override {}
        void attribute(unsigned, unsigned, bool) override {}
        void begin() override {}
        void end() override {}
    };
    services.createFade = [&] { return std::make_unique<Fade>(aux); };
    OriginalCabinetInput::Frame input{};
    if (multi) {
        services.app.multiTouch = true;
        const auto *a = records[1]+4, *b = a+64;
        const auto tick = [&](int x, int y) {
            input.contacts[0] = {21,true,true,false,x,200,false};
            input.contacts[1] = {22,true,true,false,y,200,false};
            CHECK(d.update(services,input));
            auto effects = d.draw({}, {}).effects;
            d.finishFrame();
            return effects;
        };
        if (group) {
            for (unsigned i = 0; i < group; ++i)
                input.contacts[i] = {i+1,true,true,false,int32_t(100+i*20),200,false};
            input.contacts[1].x = 100;
            input.contacts[1].y = group == 3 ? 240 : 239;
            CHECK(d.update(services,input));
            CHECK(!a[56] && b[56] == (group > 3));
            const auto effects = d.draw({}, {}).effects;
            CHECK(std::count_if(effects.begin(), effects.end(), [](auto &e) { return e.active; })
                  == int(std::min(10u, group - unsigned(group > 3))));
            CHECK(word(touch+160) == group % 10);
            const auto *last = touch + 16*(group % 10);
            CHECK(word(last+12) == group-1 && !word(last+8));
            if (group > 10) CHECK(word(touch+28) == 10 && word(touch+12) == 9);
            d.stop();
            return;
        }
        // The application setup above maps x to 4x-20 and y to 4y-40.
        // 100613C0 retains the first raw value before 10061BB0 projects both.
        input.contacts[0] = {21,true,true,false,30,60,false,true};
        input.contacts[1] = {22,true,true,false,80,60,false,true};
        CHECK(d.update(services,input));
        CHECK(word(touch+0x310) == 30 && word(touch+0x314) == 60);
        CHECK(word(a+24) == 100 && word(b+24) == 300 && word(a+28) == 200 && word(b+28) == 200);
        auto ripples = d.draw({},{}).effects;
        d.finishFrame();
        CHECK(ripples[0].active && ripples[0].x == 100 && ripples[0].alpha == 0.f);
        CHECK(ripples[1].tracking && ripples[1].scale == 0.3f);
        CHECK(word(touch+160) == 2 && word(touch+16) == 100 && word(touch+32) == 300);
        CHECK(word(touch+0x428) == 70 && word(a+32) == 1 && word(b+32) == 1);
        const auto firstId = word(a+4), secondId = word(b+4);
        CHECK(firstId == 0 && secondId == 1);
        Dispatch::AppSelection selection;
        selection.startupTest = true;
        services.app.selection = &selection;
        services.app.enter = [](uint32_t child) { CHECK(child == 3); };
        OriginalTestBindings bindings{};
        uint8_t render[760]{};
        bindings.render = {render, sizeof(render)};
        bindings.main = []() -> std::unique_ptr<OriginalTestMain> { throw Error("Unexpected menu"); };
        bindings.resetData = bindings.resetNetwork = [] {};
        bindings.ticks = [] { return 1u; };
        bindings.gates = [] { return OriginalTestMain::Gates{}; };
        bindings.transferActive = [] { return false; };
        d.bindTest(std::move(bindings));
        ripples = tick(320,119);
        CHECK(ripples[0].x == 119 && ripples[1].x == 320 && !ripples[2].active);
        CHECK(ripples[0].scale == 0.5f && ripples[0].alpha == 0.2f);
        CHECK(word(touch+160) == 2 && word(touch+24) == 1);
        CHECK(word(a+4) == firstId && word(a+24) == 119 && !a[52]);
        CHECK(word(b+4) == secondId && word(b+24) == 320 && b[52]);
        if (nearLine) {
            // The fixture calibrates y to 4y-40. Point zero is on the
            // lower line. Point one is marked but still tracks the old
            // slot at (320,200). Points two and four cannot start presses.
            services.app.field.lowerLine = 140;
            services.app.field.middleLower = 400;
            input.contacts = {};
            input.contacts[0] = {30,true,true,false,160,45,false,true};
            input.contacts[1] = {31,true,true,false,85,60,false,true};
            input.contacts[2] = {32,true,true,false,105,60,false,true};
            input.contacts[3] = {33,true,true,false,125,110,false,true};
            input.contacts[4] = {34,true,true,false,135,130,false,true};
            CHECK(d.update(services,input));
            CHECK(word(touch+0xdc) == 5 && word(touch+0x314) == 45);
            CHECK(word(a+32) == 4 && word(b+4) == secondId && word(b+32) == 2);
            CHECK(word(b+24) == 320 && word(b+28) == 200 && word(b+44) == 1);
            CHECK(word(touch+160) == 4);
            const auto *c = b+64, *e = c+64;
            CHECK(word(c+4) == 2 && word(c+24) == 620 && word(c+28) == 140);
            CHECK(word(e+4) == 3 && word(e+24) == 480 && word(e+28) == 400);
            CHECK(!e[64] && !c[56] && !e[56]);
            ripples = d.draw({},{}).effects;
            CHECK(ripples[1].tracking && ripples[2].x == 620 && ripples[3].x == 480);
            CHECK(!ripples[4].active);
            d.finishFrame();
            CHECK(d.update(services,{}));
            CHECK(!a[0] && word(b+32) == 4 && word(c+32) == 4 && word(e+32) == 4);
            d.draw({},{});
            d.finishFrame();
            d.stop();
            return;
        }
        if (top) {
            services.app.field.top = top;
            input.contacts[2] = {23,true,true,false,321,400,false};
            input.contacts[3] = {24,true,true,false,600,400,false};
            ripples = tick(189,320);
            CHECK(b[128+56] == (top == 200));
            CHECK(ripples[4].active == (top == 199));
            services.app.effectsEnabled = false;
            CHECK(d.update(services, {}));
            for (const auto &effect : d.draw({}, {}).effects) CHECK(!effect.active);
            d.stop();
            return;
        }
        ripples = tick(189,320);
        CHECK(ripples[0].tracking && ripples[2].x == 189 && ripples[2].active);
        CHECK(word(touch+160) == 3 && word(touch+48) == 189 && word(touch+60) == 2);
        CHECK(word(a+32) == 4 && word(b+44) == 1 && word(b+64+24) == 189);
        CHECK(word(a+48) == 3 && word(b+36) == 2 && word(b+64+4) == 2);
        CHECK(d.update(services, {}));
        CHECK(!a[0] && word(a+4) == UINT32_MAX && word(b+32) == 4);
        ripples = d.draw({}, {}).effects;
        CHECK(!ripples[0].tracking && ripples[0].active && ripples[0].alpha == 0.6f);
        d.stop();
        return;
    }
    input.contacts[0] = {11,true,true,false,9,30,false};
    input.contacts[1] = {12,true,true,false,10,1359,false};
    input.contacts.back() = {77,true,true,true,100,200,false};
    input.driver.pressed = 9;
    input.driver.held = 3;
    input.driver.repeated = 4;
    CHECK(d.update(services, input));
    CHECK(word(library+0x6b0) == 3 && word(adapter+4) == 3);
    CHECK(!records[1][4] && records[1][68] && word(records[1]+72) == 12);
    CHECK(word(adapter+8) == 1330 && word(adapter+12) == 9);
    CHECK(word(touch+0xdc) == 1 && word(touch+0x1f4) == 0);
    CHECK(word(touch+0xe0) == 10 && word(touch+0xe4) == 1359);
    CHECK(!word(touch+0xe8) && !word(touch+0xec));
    CHECK(!lastSlot[0] && !lastSlot[56]);
    CHECK(word(switches + 8) == 0x4000 && word(switches + 12) == 0xc000);
    CHECK(word(switches + 16) == 0x1000000);
    CHECK(aux == std::vector<std::string>({"i71","u71","i73","u73","i74","u74"}));
    CHECK(d.draw({}, {}).labels.empty());
    CHECK(aux.size() == 10 && aux[6] == "d70" && aux[7] == "d71" &&
          aux[8] == "d73" && aux[9] == "d74");
    d.finishFrame();
    Dispatch::AppSelection selection;
    selection.startupTest = true;
    services.app.selection = &selection;
    uint8_t render[760]{};
    OriginalTestBindings bindings{};
    bindings.main = []() -> std::unique_ptr<OriginalTestMain> { throw Error("Unexpected TEST menu"); };
    bindings.resetData = [&] { calls += 'D'; };
    bindings.resetNetwork = [&] { calls += 'N'; };
    bindings.ticks = [] { return 10u; };
    bindings.gates = [] { return OriginalTestMain::Gates{}; };
    bindings.transferActive = [] { return false; };
    bindings.render = {render, sizeof(render)};
    d.bindTest(std::move(bindings));
    services.app.enter = [&](uint32_t id) { CHECK(id == 3 || id == Table::end); calls += 'E'; };
    input.driver = {};
    input.contacts[1] = {12,true,true,false,80,60,false,true};
    input.contacts.back().x = 11;
    input.contacts.back().y = 1358;
    CHECK(d.update(services, input));
    CHECK(calls == "PCE");
    CHECK(word(touch+0x310) == 80 && word(touch+0xe0) == 11);
    CHECK(word(touch+0x1f4) == 1 && word(touch+0x1f8) == 10);
    CHECK(lastSlot[0] && word(lastSlot+4) == 77 && lastSlot[56]);
    CHECK(!word(switches + 8) && !word(switches + 12) && !word(switches + 16));
    d.draw({}, {});
    d.finishFrame();
    CHECK(d.contains(3));
    input.contacts[1] = {12,true,true,false,10,1358,false};
    input.contacts.back().x = 12;
    CHECK(d.update(services, input));
    CHECK(word(touch+0xe0) == 10 && word(touch+0x1f8) == 11);
    CHECK(!lastSlot[0] && !lastSlot[56] && word(lastSlot+4) == UINT32_MAX);
    CHECK(!test::ProcessRig::returnProcess(d,2) && !test::ProcessRig::returnProcess(d,70));
    selection.testEnabled = selection.testRequested = true;
    CHECK(test::ProcessRig::returnProcess(d,3));
    d.draw({}, {});
    d.finishFrame();
    CHECK(!d.contains(3) && d.contains(2));
    CHECK(d.update(services) && calls == "PCEDNE" && !selection.testRequested && word(parent + 48) == 3 && word(parent + 52) == 3 && word(parent + 56) == 3);
    d.draw({}, {});
    d.finishFrame();
    CHECK(!word(adapter+4) && !word(touch+0xdc) && !word(touch+0xe0));
    CHECK(d.contains(3) && d.update(services));
    CHECK(d.state().testActive && calls == "PCEDNEDN");
    CHECK(test::ProcessRig::returnProcess(d,3, Table::end));
    d.draw({}, {});
    d.finishFrame();
    CHECK(!d.contains(3) && d.contains(2));
    CHECK(d.update(services));
    CHECK(d.contains(2) && !d.contains(3) && !d.state().testActive && calls == "PCEDNEDNE");
    d.draw({}, {});
    d.finishFrame();
    CHECK(!d.contains(2) && !d.state().active);
    CHECK(!d.contains(70) && !d.contains(71) && !d.contains(72) &&
          !d.contains(73) && !d.contains(74));
    CHECK(aux.size() >= 20);
    const auto end = aux.end();
    CHECK(*(end - 5) == "x74" && *(end - 4) == "x73" && *(end - 3) == "x72" &&
          *(end - 2) == "x71" && *(end - 1) == "x70");
    d.stop();
    CHECK(!d.state().allocations);
}
void fadePasses() {
    struct Layer final : Dispatch::FadeLayer {
        unsigned bound = 0, reset = 0, draws = 0;
        bool active = false;
        void bindMovie(unsigned i, unsigned package, std::string_view name, int32_t priority) override {
            CHECK(i == bound++ && package == 2 && name == "switch_00" && priority == -2147483647);
        }
        void createLayer(unsigned layer, unsigned option) override {
            CHECK(bound == 11 && layer == 10 && option == 3);
            active = true;
        }
        bool ready() const override { return active; }
        void play(unsigned i, float t) override { CHECK(active && i == reset && t == 0); }
        void attribute(unsigned i, unsigned key, bool value) override {
            CHECK(i == reset++ && key == 1 && !value);
        }
        void begin() override { CHECK(reset == 11); }
        void end() override { ++draws; }
    };
    Dispatch d;
    test::ProcessRig::startFade(d, memory);
    Layer *layer = nullptr;
    Dispatch::BootServices services{};
    services.createFade = [&] {
        auto p = std::make_unique<Layer>();
        layer = p.get();
        return p;
    };
    for (unsigned pass = 1; pass <= 2; ++pass) {
        CHECK(d.update(services));
        d.draw({}, {});
        d.finishFrame();
        CHECK(layer && layer->draws == pass && layer->reset == 11 && d.contains(72));
    }
    d.stop();
    CHECK(!d.state().allocations);
}
void cold(const Table &table, bool output) {
    Dispatch d;
    CHECK(!d.contains(0));
    rejects([&] { d.bootScene(); });
    unsigned steps = 0;
    d.start(table, memory, [&](auto step) { CHECK(unsigned(step) == steps++); });
    const auto &s = d.state();
    CHECK(steps == 9 && s.errorReady && s.errorVisible && s.tableValid && s.admitted);
    CHECK(s.allocations == 39 && s.bytes == 3620 && s.layers == 8 && s.slots == 128 &&
          s.messages == 32 && s.mailboxes == 2);
    CHECK(s.active == 1 && s.bootLayer == 4 && !s.bootSlot && s.bootFlags == 3);
    CHECK(d.contains(0) && !d.contains(1) && !d.contains(Table::end));
    const auto scene = d.bootScene(), seq = d.sequence();
    CHECK(scene.size == 776 && word(scene.data) == 0x10290824 && word(scene.data + 20) == 1);
    CHECK(word(scene.data + 24) == word(scene.data + 36) && !word(scene.data + 44));
    CHECK(seq.size == 20 && word(seq.data) == 0x5345514d && seq.data[4] == 1 &&
          word(seq.data + 16) == Table::end);
    if (output) {
        CHECK(s.registrations == 74);
        static_assert(sizeof(Table::Row) == 12);
        emit(reinterpret_cast<const uint8_t *>(table.rows.data()), table.rows.size() * 12);
        for (uint32_t i = 0; i < s.allocations; ++i)
            emit(d.block(i).data, d.block(i).size);
    }
    rejects([&] { d.start(table, memory); });
    d.stop();
    d.stop();
    CHECK(!d.contains(0) && !s.admitted && !s.allocations && !s.errorReady);
    rejects([&] { d.sequence(); });
}
void frames(const Table &table, const OriginalBootText &text, bool output) {
    Dispatch d;
    d.start(table, memory);
    std::string order;
    Dispatch::BootServices services{[&] { order += 'U'; },
                                    [&](unsigned n) { order += std::to_string(n); },
                                    [&] {
                                        order += 'P';
                                        return std::array<uint32_t, 2>{0x10000001, 0x10000002};
                                    }};
    OriginalEntryIdentity identity;
    identity.apply(
        {'M', 'B', 'R', 'J', 'A', 'A', '2', '0', '1', '9', '1', '2', '1', '1', '0', '0'});
    rejects([&] { d.draw(text, identity); });
    for (uint32_t frame = 1; frame <= 6; ++frame) {
        const bool ready = d.update(services);
        const auto &state = d.state();
        CHECK(order == "U34P" && state.progressTicks == frame && ready == (frame <= 5));
        CHECK(state.callbackBound && state.allocations == 40 && state.bytes == 3692);
        CHECK(state.sceneUpdates == std::min(5u, frame) && state.stepTicks == (ready ? frame : 0));
        CHECK(state.step == unsigned(!ready) && state.deviceTaskRequested == !ready);
        if (ready) {
            rejects([&] { d.update(services); });
            rejects([&] { d.finishFrame(); });
            auto labels = d.draw(text, identity).labels;
            CHECK(labels.size() == 30 && labels[0].text == "MBR:J:A:A:2019121100" &&
                  labels[1].text == text.title);
            CHECK(labels[2].x == 56 && labels[2].y == 85 && labels[29].x == 339 &&
                  labels[29].y == 211);
            CHECK(labels[29].text.empty() && state.sceneDraws == frame);
            if (output) {
                Bytes packet;
                for (const auto &line : labels) {
                    for (uint32_t value : {uint32_t(line.x), uint32_t(line.y), line.color,
                                           uint32_t(line.text.size())}) {
                        for (uint32_t shift = 0; shift < 32; shift += 8)
                            packet.push_back(uint8_t(value >> shift));
                    }
                    packet.insert(packet.end(), line.text.begin(), line.text.end());
                }
                emit(packet.data(), packet.size());
            }
            rejects([&] { d.draw(text, identity); });
            d.finishFrame();
        }
        if (output) {
            for (unsigned k : {2, 17, 28, 37, 38, 39})
                emit(d.block(k).data, d.block(k).size);
            emit(reinterpret_cast<const uint8_t *>(d.checks().data()), sizeof(d.checks()));
        }
    }
    rejects([&] { d.update(services); });
    rejects([&] { d.draw(text, identity); });
    d.stop();
    CHECK(!d.state().callbackBound && !d.state().deviceTaskRequested);
}
void emitDraw(const std::vector<BootLabel> &labels, const BootPanel &sprite) {
    Bytes stream;
    auto add = [&](uint32_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            stream.push_back(uint8_t(value >> shift));
    };
    for (const auto &line : labels) {
        add(line.x);
        add(line.y);
        add(line.color);
        add(uint32_t(line.text.size()));
        stream.insert(stream.end(), line.text.begin(), line.text.end());
    }
    if (!sprite.image.empty()) {
        add(sprite.x);
        add(sprite.y);
        add(sprite.level);
        add(uint32_t(sprite.image.size()));
        stream.insert(stream.end(), sprite.image.begin(), sprite.image.end());
    }
    emit(stream.data(), stream.size());
}
void deviceFrames(const Table &table, const OriginalBootText &text, bool output,
                  unsigned finishAt = 7, bool refused = false, bool successful = false, bool permitTest = false) {
    Dispatch d;
    d.start(table, memory);
    auto fonts = output ? test::windowsFonts() : nullptr;
    auto decode = [&](std::string_view s) {
        return fonts ? fonts->decode932(s) : std::u16string(s.begin(), s.end());
    };
    uint32_t tick = 0, requests = 0, errors = 0;
    Dispatch::BootServices services{[] {}, [](unsigned) {},
                                    [] { return std::array<uint32_t, 2>{0x10000001, 0x10000002}; }};
    services.startDevice = [&] {
        ++requests;
        return !refused;
    };
    services.collectDevice = [&] {
        OriginalDeviceBoot::State s;
        if (refused) {
            s.admission = -1;
            return s;
        }
        s.admission = 122;
        if (tick < finishAt) {
            s.running = true;
            s.task = 122;
            if (tick > 6)
                s.status = 2;
        } else {
            s.phase = 26;
            s.joined = true;
            if (successful) return s;
            s.workerError = true;
            s.status = s.detail = 3;
        }
        return s;
    };
    services.showUsbError = [&](auto &status) {
        ++errors;
        status.usbError(text.usb, false, decode);
    };
    OriginalEntryIdentity identity;
    identity.apply(
        {'M', 'B', 'R', 'J', 'A', 'A', '2', '0', '1', '9', '1', '2', '1', '1', '0', '0'});
    Dispatch::AppSelection selection;
    OriginalControlTable controls{};
    if (permitTest) controls.errors[1].test = 1;
    services.controlTable = &controls;
    services.app.selection = &selection;
    const unsigned firstError = refused ? 7 : finishAt + 65;
    for (tick = 1; tick <= firstError + 2; ++tick) {
        CHECK(d.update(services));
        const auto lines = d.draw(text, identity).labels;
        CHECK(d.contains(0) && !d.contains(2));
        d.finishFrame();
        if (successful && tick == firstError - 1) {
            CHECK(d.contains(2) && !d.contains(0) && !selection.startupTest && !errors);
            CHECK(d.state().routed == 3 && !d.state().callbackBound);
            break;
        }
        const auto &s = d.state();
        CHECK(s.sceneDraws == tick && s.sceneUpdates == tick && s.progressTicks == tick);
        CHECK(s.errorHandler == (tick >= firstError) && s.waitingForInput == (tick > firstError));
        CHECK(requests == unsigned(tick >= 6));
        const bool panel = !refused && tick >= firstError;
        CHECK(s.errorNumber == unsigned(panel) && errors == unsigned(panel));
        CHECK(lines.size() == (panel ? 33u : 30u));
        if (panel) {
            CHECK(s.handlerTicks == tick - firstError + 1 && s.dialogDraws == s.handlerTicks);
            CHECK(lines[30].text == text.usb.title[0] && lines[31].text == text.usb.number &&
                  lines[32].text == text.usb.description[0]);
            CHECK(d.panel().x == 34 && d.panel().y == 581 && d.panel().level == 1 &&
                  d.panel().image == text.usb.sprite);
        } else
            CHECK(d.panel().image.empty());
        if (output && tick >= 6) {
            emitDraw(lines, d.panel());
            emit(d.block(39).data + 4, 68);
            emit(reinterpret_cast<const uint8_t *>(d.checks().data()), sizeof(d.checks()));
            emit(d.errors().image().data(), d.errors().image().size());
        }
    }
    if (!output && !successful && !refused) {
        services.pressed = 0x4000;
        CHECK(d.update(services));
        CHECK(selection.startupTest == permitTest && d.state().testRequested == permitTest);
        CHECK(d.contains(0) && !d.contains(2));
        d.draw(text, identity);
        d.finishFrame();
        CHECK(d.contains(2) == permitTest && d.contains(0) != permitTest);
    }
    if (output) {
        OriginalErrorStatus alternate;
        alternate.initialize(0);
        alternate.visible(true);
        alternate.usbError(text.usb, true, decode);
        std::vector<BootLabel> lines;
        const auto panel = alternate.draw(text.usb, lines);
        emitDraw(lines, panel);
        emit(alternate.image().data(), alternate.image().size());
    }
    d.stop();
    CHECK(!d.state().deviceTaskRequested && !d.checks()[0].status && d.panel().image.empty());
}
OriginalBootText bootErrorFixture() {
    OriginalBootText text{};
    text.captions[4] = "IC CARD";
    text.captions[5] = "TOWER LED";
    text.status[3] = "ERROR";
    auto dialog = [](OriginalBootText::ServiceDialog &item, const char *prefix) {
        item.base.sprite = "error_line1";
        item.base.title = {"Title", "Alternate title"};
        item.base.description = {"Description", "Alternate description"};
        item.base.number = prefix;
        item.base.offsets = {{{81,6}, {81,34}, {9,61}}};
        item.footerOffsets = {{{0,188}, {0,188}}};
    };
    dialog(text.device[0], "5-1504-");
    dialog(text.device[1], "5-1505-");
    dialog(text.device[2], "5-1506-");
    dialog(text.service[0], "5-2000-");
    text.service[0].footer[0] = {"Test", "Alternate test"};
    text.service[0].footer[1] = {"Service", "Alternate service"};
    dialog(text.service[11], "5-2014-");
    text.service[11].footer[0] = text.service[0].footer[0];
    return text;
}
void bootErrors(const Table &table, const OriginalBootText &text) {
    using Route = OriginalControlTable::Route;
    struct Case {
        unsigned id, row, code;
        const char *number;
        bool alternate;
        unsigned region, pressed;
        Route route;
    };
    constexpr Case cases[] = {
        {2, 4, 2014, "5-1504-0000", false, 3, 0xc000, Route::none},
        {3, 0, 2000, "", false, 3, 0xc000, Route::none},
        {4, 5, 2000, "5-1505-0000", true, 3, 0xc000, Route::none},
        {5, 6, 2000, "5-1506-0000", true, 3, 0xc000, Route::none},
        {6, 0, 0, "", false, 3, 0xc000, Route::none},
        {6, 0, 2001, "", true, 3, 0xc000, Route::none},
        {6, 7, 2000, "5-2000--007", false, 0, 0x8000, Route::none},
        {6, 7, 2000, "5-2000--007", true, 3, 0x8000, Route::service},
        {6, 7, 2000, "5-2000--007", true, 3, 0xc000, Route::test},
        {6, 18, 2014, "5-2014--007", true, 3, 0x8000, Route::none},
    };
    OriginalControlTable controls{};
    controls.errors[7] = {1,2};
    controls.errors[18] = {1,0};
    for (const auto &c : cases) {
        Dispatch d;
        d.start(table, memory);
        Dispatch::AppSelection selection;
        Dispatch::BootServices services{[] {}, [](unsigned) {},
                                        [] { return std::array<uint32_t,2>{1,2}; }};
        services.startDevice = [] { return true; };
        services.controlTable = &controls;
        services.app.selection = &selection;
        services.regionSetting = c.region;
        services.bootErrorAlternate = c.alternate;
        unsigned tick = 0, decoded = 0;
        services.bootErrorDecode = [&](std::string_view value) {
            ++decoded;
            return std::u16string(value.begin(),value.end());
        };
        services.collectDevice = [&] {
            OriginalDeviceBoot::State s{};
            s.joined = s.workerError = tick >= 7;
            s.backupStatus = c.id == 2 ? 3 : 1;
            s.gameDataStatus = c.id == 3 ? 3 : 6;
            s.cardStatus = c.id == 4 ? 3 : 4;
            s.lampStatus = c.id == 5 ? 3 : 2;
            s.networkStatus = 3; // Earlier failed checks take precedence.
            s.backupDetail = -22;
            s.gameDataDetail = 33;
            s.cardDetail = -44;
            s.lampDetail = 55;
            s.networkDetail = -7;
            s.networkCode = c.code;
            s.cardPanel = c.id == 4;
            s.lampPreview = c.id == 5;
            return s;
        };
        for (tick = 1; tick <= 73; ++tick) {
            services.pressed = tick >= 72 ? c.pressed : 0;
            CHECK(d.update(services));
            const auto &state = d.state();
            CHECK(state.errorNumber == (tick >= 72 ? c.row : 0));
            CHECK(d.bootScene().data[684+12] == (tick >= 72 && c.id == 6 && c.code == 2014));
            auto draw = d.draw(text, {});
            const auto &lines = draw.labels;
            CHECK(lines.size() >= 30);
            if (tick == 7) {
                const auto &checks = d.checks();
                CHECK(checks[2].detail == -22 && checks[3].detail == 33 && checks[4].detail == -44 &&
                      checks[5].detail == 55 && checks[6].detail == -7);
                CHECK(checks[c.id].status == 3 && lines[4+4*c.id].text == "ERROR");
                CHECK(lines[18].text == (c.id == 4 ? "iPad CARD INPUT" : "IC CARD"));
                CHECK(lines[22].text == (c.id == 5 ? "iPad LAMP PREVIEW" : "TOWER LED"));
            }
            if (tick < 72 || !c.row) {
                CHECK(lines.size() == 30 && draw.dialog.image.empty() && !decoded && !state.dialogDraws);
            } else {
                const auto &item = c.row < 7 ? text.device[c.row-4] : text.service[c.row-7];
                const bool service = c.row == 7 && c.region == 3;
                CHECK(lines.size() == 33u + (c.row >= 7) + service);
                CHECK(draw.dialog.image == "error_line1" && draw.dialog.x == 34 && draw.dialog.y == 581 &&
                      draw.dialog.level == 1 && draw.dialog.alpha == 255);
                CHECK(lines[30].x == 115 && lines[30].y == 587 && lines[30].text == item.base.title[c.alternate]);
                CHECK(lines[31].x == 115 && lines[31].y == 615 && lines[31].text == c.number);
                CHECK(lines[32].x == 43 && lines[32].y == 642 && lines[32].text == item.base.description[c.alternate]);
                if (c.row >= 7)
                    CHECK(lines[33].x == 34 && lines[33].y == 769 && lines[33].text == item.footer[0][c.alternate]);
                if (service)
                    CHECK(lines[34].x == 34 && lines[34].y == 791 && lines[34].text == item.footer[1][c.alternate]);
                CHECK(word(d.errors().image().data()+24) == c.row && state.dialogDraws == tick-71);
                CHECK(decoded == (c.row == 7 ? 5u : c.row == 18 ? 4u : 3u));
            }
            CHECK(state.errorRoute == (tick == 73 ? c.route : Route::none));
            CHECK(state.waitingForInput == (tick == 73 && c.route == Route::none));
            CHECK(selection.startupTest == (tick == 73 && c.route == Route::test));
            d.finishFrame();
        }
        CHECK(d.contains(2) == (c.route != Route::none));
    }
}
void failures() {
    for (uint32_t i = 0; i < 39; ++i) {
        Dispatch d;
        unsigned n = 0;
        rejects([&] {
            d.start(fixture(), [&](size_t bytes) { return n++ == i ? nullptr : memory(bytes); });
        });
        CHECK(n == i + 1 && !d.state().active && !d.state().allocations);
    }
    for (unsigned i = 0; i < 9; ++i) {
        Dispatch d;
        rejects([&] {
            d.start(fixture(), memory, [i](Step part) {
                if (unsigned(part) == i)
                    throw Error("Cancel process startup");
            });
        });
        CHECK(!d.state().active && !d.state().allocations && !d.state().errorVisible);
    }
    for (unsigned i = 0; i < 4; ++i) {
        Dispatch d;
        auto bad = fixture();
        if (i == 0)
            bad.rows[0].id = 0;
        if (i == 1)
            bad.rows[0].factory = 0;
        if (i == 2)
            bad.rows[0].level = 9;
        if (i == 3)
            bad.rows[1].id = 1;
        d.start(bad, memory);
        CHECK(!d.state().tableValid && !d.state().admitted && d.state().allocations == 37);
    }
    CHECK(fixture(8).valid() && !fixture(9).valid());
    Dispatch layer;
    rejects([&] { layer.start(fixture(8), memory); });
    Dispatch unknown;
    auto table = fixture();
    table.rows[1].factory += 4;
    rejects([&] { unknown.start(table, memory); });
    rejects([&] { Table::read(Bytes(256)); });
}
void clockChecks() {
    OriginalFrameClock clock;
    rejects([&] { clock.sample(1); });
    rejects([&] { clock.reset(1ull << 32); });
    clock.reset(1000000000);
    clock.arm(UINT32_MAX - 3);
    CHECK(clock.deadline == 12);
    clock.sample(0xfffffff0u);
    clock.sample(0x100000010ull);
    CHECK(clock.index == 2 && clock.seconds[1] == 32. / 1e9);
    for (uint64_t i = 0; i < 28; ++i)
        clock.sample(clock.previous + 1000 + i);
    CHECK(clock.index == 0 && clock.samples == 30 && clock.seconds[29] == 1027. / 1e9);
    clock.sample(clock.previous + 99);
    CHECK(clock.seconds[0] == 99. / 1e9 && clock.seconds[1] == 32. / 1e9);
    clock.reset(9000);
    CHECK(!clock.index && !clock.previous && !clock.samples && !clock.deadline);
}
void batch() {
    std::string cmd;
    while (std::cin >> cmd) {
        uint32_t n;
        if (cmd == "table") {
            CHECK(std::cin >> n && n <= 1024);
            Table t;
            for (uint32_t i = 0; i < n; ++i) {
                Table::Row row;
                CHECK(std::cin >> row.id >> row.level >> row.factory);
                t.rows.push_back(row);
            }
            std::cout << int(t.valid()) << '\n';
        } else if (cmd == "counter") {
            uint64_t frequency, tick;
            uint32_t initial;
            CHECK(std::cin >> frequency >> initial >> n && n <= 500);
            OriginalFrameClock clock;
            clock.reset(frequency);
            clock.arm(initial);
            for (uint32_t i = 0; i < n; ++i) {
                CHECK(std::cin >> tick);
                clock.sample(tick);
            }
            std::cout << clock.deadline << ' ' << clock.previous << ' ' << clock.index << ' '
                      << std::setprecision(17);
            for (auto v : clock.seconds)
                std::cout << v << ' ';
            std::cout << '\n';
        } else
            throw Error("Unknown process test command");
    }
}
} // namespace
int main(int argc, char **argv) {
    try {
        if (argc == 1) {
            musicPreviewTrace(false);
            using Post = Dispatch::PostCaution;
            {
                Post retire;
                OriginalStageController stage;
                unsigned stops = 0, cues = 0;
                retire.stopTutorialStream = [&] { ++stops; };
                retire.play = [&](int id) { CHECK(stops == 1 && id == 26352); ++cues; };
                for (unsigned i = 0; i <= 120; ++i) {
                    CHECK(retire.stepRetirement(i,stage) == (i == 120));
                    CHECK(stops == 1 && cues == 1 && stage.players[0].retired && stage.players[1].retired);
                }
            }
            StageClockCorrection correction;
            CHECK(correction.decide(2,-1,100,0,1600,-51) == std::make_pair(true,false));
            CHECK(!correction.advanceClock() && correction.advanceClock());
            CHECK(correction.decide(2,-1,100,0,0,-51) == std::make_pair(false,false));
            for (unsigned i = 0; i < 21; ++i)
                CHECK(!correction.decide(2,-1,100,0,1700,11).second);
            CHECK(correction.decide(2,-1,100,0,1700,11).second);
            CHECK(correction.decide(2,4,100,0,1700,90) == std::make_pair(false,false));
            int32_t counter = 1;
            CHECK(StageClockCorrection::measure(0,0,33,counter) == 0 && counter == 1);
            CHECK(StageClockCorrection::measure(1,0,33,counter) == 26 && !counter);
            CHECK(StageClockCorrection::measure(2,1,33,counter) == 16);
            using Warning = Post::DangerFrame;
            BattleScore score;
            score.gauge[0] = 3000.01f;
            score.maxGauge[0] = 10000;
            CHECK(!Warning::sample(Warning::idle,1,1,score).pending);
            score.gauge[0] = 3000;
            CHECK(Warning::sample(Warning::idle,2,1,score).pending == Warning::fadeIn);
            CHECK(!Warning::sample(Warning::idle,2,0,score).pending);
            CHECK(!Warning::sample(Warning::idle,2,5,score).pending);
            CHECK(Warning::sample(Warning::fadeIn,10,1,score).opacity == .5f);
            score.gauge[0] += 1;
            CHECK(!Warning::sample(Warning::fadeIn,19,1,score).pending);
            CHECK(Warning::sample(Warning::fadeIn,20,1,score).pending == Warning::fadeOut);
            CHECK(Warning::sample(Warning::fadeOut,20,1,score).pending == Warning::idle);
            Post::ComboPanel panel;
            auto random = OriginalRandom::seeded(37);
            auto expected = random;
            std::vector<int32_t> cues;
            const auto play = [&](int32_t id) { cues.push_back(id); };
            panel.award(0,0,false);
            CHECK(!panel.active && !panel.playing);
            panel.award(1,1,true);
            CHECK(panel.playing == ((31u << 14)|2) && panel.waiting == 2);
            for (unsigned i = 0; i < 25; ++i) panel.advance(0,random,play);
            CHECK(cues.empty() && panel.age == 25 && random.words == expected.words);
            panel.award(0,0x13,false);
            CHECK(panel.age == 0 && panel.active && !panel.finished);
            CHECK(panel.kind[0] == 1 && panel.kind[1] == 0);
            for (unsigned i = 0; i < 20; ++i) panel.advance(0,random,play);
            CHECK(cues.empty());
            panel.advance(0,random,play);
            CHECK(cues == std::vector<int32_t>({18752,17072+int((expected.next() & 0x7fffffffu)%3)*80}));
            CHECK(random.words == expected.words);
            const auto black = panel.elapsed[8];
            panel.award(1,3,false);
            CHECK(panel.elapsed[8] == black && panel.age == 21);
            for (unsigned i = 21; i < 169; ++i) panel.advance(UINT32_MAX,random,play);
            CHECK(panel.active && !panel.finished);
            panel.advance(UINT32_MAX,random,play);
            CHECK(!panel.active && panel.finished && panel.age == 170);
            Post::StageEnd state{901,900,900,100,100,false,true,false,false,false};
            CHECK(!state.ready());
            state.comboDone = true;
            CHECK(state.ready());
            state.waitForPeer = true;
            CHECK(!state.ready());
            state.tick = 1560;
            CHECK(state.ready());
        }
        if (argc == 2) {
            if (std::string_view(argv[1]) == "--stage-drift") {
                uint32_t stream;
                int32_t tick, timing, counter;
                while (std::cin >> tick >> timing >> stream >> counter) {
                    const auto drift = StageClockCorrection::measure(tick,timing,stream,counter);
                    std::cout << drift << ' ' << counter << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--stage-retirement") {
                unsigned age;
                while (std::cin >> age) {
                    Dispatch::PostCaution post;
                    OriginalStageController stage;
                    int stopped = 0, cue = 0;
                    post.stopTutorialStream = [&] {
                        CHECK(stage.players[0].retired && stage.players[1].retired);
                        ++stopped;
                    };
                    post.play = [&](int id) { CHECK(stopped == 1 && !cue); cue = id; };
                    post.tutorialClock.tick = 1500;
                    const auto done = post.stepRetirement(age,stage);
                    post.tutorialClock.increment();
                    std::cout << stage.players[0].retired << ' ' << stage.players[1].retired << ' '
                              << done << ' ' << stopped << ' ' << cue << ' ' << post.tutorialClock.tick << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--stage-clock") {
                StageClockCorrection state;
                int32_t phase, pending, tick, timing, drift;
                uint32_t stream;
                while (std::cin >> phase >> pending >> tick >> timing >> stream >> drift
                       >> state.lastDrift >> state.delay >> state.positive >> state.negative >> state.hold) {
                    const auto decisions = state.decide(phase,pending,tick,timing,stream,drift);
                    if (phase == 2) {
                        if (decisions.second && state.advanceClock()) ++tick;
                        if (state.advanceClock()) ++tick;
                    }
                    std::cout << decisions.first << ' ' << decisions.second << ' ' << state.lastDrift
                              << ' ' << state.delay << ' ' << state.positive << ' ' << state.negative
                              << ' ' << state.hold << ' ' << tick << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--stage-danger") {
                using Warning = Dispatch::PostCaution::DangerFrame;
                unsigned count, mode;
                while (std::cin >> count >> mode) {
                    uint32_t callback = Warning::idle, age = 0;
                    BattleScore score;
                    for (unsigned i = 0; i < count; ++i) {
                        for (unsigned k = 0; k < 4; ++k) std::cin >> score.gauge[k];
                        for (unsigned k = 0; k < 4; ++k) std::cin >> score.maxGauge[k];
                        if (!std::cin) throw Error("Truncated stage warning trace");
                        const auto frame = Warning::sample(callback,age,mode,score);
                        uint32_t alpha;
                        std::memcpy(&alpha,&frame.opacity,4);
                        std::cout << callback << ' ' << age << ' ' << frame.pending << ' '
                                  << frame.visible << ' ' << alpha << '\n';
                        ++age;
                        if (frame.pending) {
                            callback = frame.pending;
                            age = 0;
                        }
                    }
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--award-order") {
                unsigned kind, announced, local;
                OriginalRandom random;
                while (std::cin >> kind >> announced >> local >> random.words[0] >> random.words[1]
                                >> random.words[2] >> random.words[3]) {
                    Dispatch::PostCaution::ComboPanel combo;
                    combo.award(!local,kind ? 17 : 1,false);
                    combo.age = 20;
                    combo.announced = announced != 0;
                    int32_t voice = 0;
                    combo.advance(0,random,[&](int32_t id) { if (id != 18752) voice = id; });
                    ReflecTrail trail;
                    trail.following = true;
                    trail.color = trail.phase = 1;
                    trail.x = 128;
                    trail.y = 1100;
                    trail.advance(random);
                    const auto &p = trail.particles.front();
                    std::cout << voice << ' ' << p.texture << ' ' << p.x << ' ' << p.y;
                    for (auto w : random.words) std::cout << ' ' << w;
                    std::cout << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--stage-end") {
                Dispatch::PostCaution::StageEnd s{};
                while (std::cin >> s.tick >> s.minimum >> s.duration >> s.launched >> s.objects >>
                       s.retired >> s.comboActive >> s.comboDone >> s.waitForPeer >> s.peerDone)
                    std::cout << s.ready() << '\n';
                return 0;
            }
            if (std::string_view(argv[1]) == "--stage-combo") {
                unsigned frames, limited;
                OriginalRandom random;
                while (std::cin >> frames >> limited >> random.words[0] >> random.words[1] >>
                       random.words[2] >> random.words[3]) {
                    Dispatch::PostCaution::ComboPanel panel;
                    for (unsigned i = 0; i < frames; ++i) {
                        int local, rival;
                        uint32_t ended;
                        if (!(std::cin >> local >> rival >> ended)) throw Error("Incomplete combo trace");
                        panel.award(0,local,limited);
                        panel.award(1,rival,limited);
                        std::vector<int32_t> cues;
                        panel.advance(ended,random,[&](int32_t id) { cues.push_back(id); });
                        std::cout << panel.active << ' ' << panel.finished << ' ' << panel.announced
                                  << ' ' << panel.kind[0] << ' ' << panel.kind[1] << ' ' << panel.waiting
                                  << ' ' << panel.age << ' ' << panel.playing;
                        for (auto w : random.words) std::cout << ' ' << w;
                        for (auto id : cues) std::cout << ' ' << id;
                        std::cout << '\n';
                    }
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--panel-grade") {
                Dispatch::CardSummary panel{};
                while (std::cin >> panel.grade) {
                    const auto [icon,frame] = panel.gradeSelection();
                    std::cout << icon << ' ' << frame << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--credit-display") {
                creditDisplay(true);
                return 0;
            }
            if (std::string_view(argv[1]) == "--title-fade") {
                unsigned mode,duration,age;
                while (std::cin >> mode >> duration >> age) {
                    const auto opacity = Dispatch::FadeLayer::opacity(mode,duration,age);
                    uint32_t bits;
                    std::memcpy(&bits,&opacity,4);
                    std::cout << bits << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--title-price") {
                unsigned index,conversion,event,free;
                int32_t credits,coins;
                while (std::cin >> index >> conversion >> credits >> coins >> event >> free)
                    std::cout << Dispatch::Title::Prompt::price(index,conversion,credits,coins,event,free) << '\n';
                return 0;
            }
            if (std::string_view(argv[1]) == "--photo-window") {
                photoWindow(true);
                return 0;
            }
            if (std::string_view(argv[1]) == "--operating-hours") {
                operatingHours(true);
                return 0;
            }
            if (std::string_view(argv[1]) == "--attract") {
                Ea3ServiceStatus::State state{};
                unsigned events,aps,flags,mode,region,route,owner,code,event,free;
                int coins;
                while (std::cin >> events >> aps >> flags >> state.boot.phase >> state.boot.code
                       >> state.live.phase >> mode >> region >> route >> owner >> code >> event >> free >> coins) {
                    Ea3ServiceStatus::Snapshot snapshot{};
                    snapshot.machines[size_t(Ea3PrimaryClient::Kind::events)].present = events;
                    snapshot.machines[size_t(Ea3PrimaryClient::Kind::aps)].present = aps;
                    snapshot.eventFlag344 = flags & 1;
                    snapshot.eventFlag345 = flags & 2;
                    Dispatch::AppSelection s;
                    s.mode = mode;
                    s.route12 = route;
                    s.ownerState = owner;
                    s.ownerCode = code;
                    const auto status = Ea3ServiceStatus::gameStatus(state,snapshot);
                    unsigned polls = 0, queries = 0;
                    s.gameStatus = [&] { ++polls; return status; };
                    Dispatch::Scene4 flow{};
                    flow.eventMode = event == 1;
                    flow.freePlay = free == 1;
                    flow.checkA5E60 = [&] { return s.attractNotice(region); };
                    flow.startCoins = [&]() -> std::optional<int32_t> {
                        ++queries;
                        if (coins < 0) return std::nullopt;
                        return coins;
                    };
                    const auto notice = s.serviceNotice();
                    const auto target = flow.first();
                    std::cout << status << ' ' << notice << ' ' << target << ' ' << polls << ' ' << queries << '\n';
                }
                return 0;
            }
            if (std::string_view(argv[1]) == "--music-previews") {
                musicPreviewTrace(true);
                return 0;
            }
            if (std::string_view(argv[1]) == "--tutorial-effects") {
                auto emit = [](const auto &rows) {
                    for (const auto &d : rows)
                        std::cout << d.package << ' ' << d.name << ' ' << d.level << ' ' << d.visible << '\n';
                };
                emit(Dispatch::PostCaution::damageLayers);
                emit(Dispatch::PostCaution::comboLayers);
                return 0;
            }
            for (std::string_view option : {"--opening","--caution","--credit","--tutorial",
                                            "--resume","--guest","--common-panel","--unlock","--unlock-playback","--battle","--music-panels","--music-info","--music-windows","--music-selection","--music-entry","--music-guide","--mode-entry","--mode-info","--mode-choice","--tutorial-destinations","--tutorial-children","--tutorial-gauges","--tutorial-notes"}) {
                if (option != argv[1]) continue;
                scene4(7200,true,-1,0,0,option);
                return 0;
            }
        }
        if (argc == 3 && std::string(argv[1]) == "--music-memory") {
            const auto module = OriginalGameTables::read(readFile(argv[2]));
            scene4(7200,true,-1,0,0,"--music-memory",&module);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--inspect") {
            labels(true);
            cold(Table::read(readFile(argv[2])), true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--frames") {
            const auto data = readFile(argv[2]);
            frames(Table::read(data), OriginalBootText::read(data), true);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--device") {
            const auto data = readFile(argv[2]);
            const auto table = Table::read(data);
            const auto text = OriginalBootText::read(data);
            deviceFrames(table, text, true);
            const auto present = [](const auto &item) { return !item.base.sprite.empty(); };
            if (std::all_of(text.device.begin(), text.device.end(), present) && present(text.service[0])) {
                CHECK(text.device[0].base.title[1] == "BACKUP DATA ERROR");
                CHECK(text.device[1].base.title[1] == "IC CARD UNIT ERROR");
                CHECK(text.device[2].base.title[1] == "TOWER LED ERROR");
                bootErrors(table, text);
            }
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--batch") {
            batch();
            return 0;
        }
        CHECK(argc == 1);
        labels(false);
        cold(fixture(), false);
        frames(fixture(), {}, false);
        OriginalBootText t;
        t.usb.title = {"A", "B"};
        t.usb.number = "N";
        t.usb.description = {"D", "E"};
        t.usb.sprite = "tile";
        for (auto joined : {7u, 8u, 14u, 75u})
            deviceFrames(fixture(), t, false, joined);
        deviceFrames(fixture(), t, false, 0, true);
        Table bootToApp{{{0,4,Table::bootFactory},{2,4,0x10001380}}};
        bootErrors(bootToApp, bootErrorFixture());
        deviceFrames(bootToApp, t, false, 7, false, true);
        deviceFrames(bootToApp, t, false, 7, false, false, true);
        failures();
        scene4(7199, false);
        for (int n : {-2,-1,0,1,4096,4097}) scene4(7200, false, n);
        for (unsigned route : {1u,2u,3u,4u,5u,6u}) scene4(7200, false, -1, route);
        for (unsigned batch = 1; batch <= 4; ++batch) scene4(7200, false, -1, 5, batch);
        scene4(7200, true);
        cardPanelSelectors();
        titleButtonEvents();
        appSelection();
        appAdmission();
        appAdmission(true);
        appAdmission(true,0,199);
        appAdmission(true,0,200);
        appAdmission(true,0,0,true);
        for (unsigned n : {2u,3u,4u,15u}) appAdmission(true,n);
        fadePasses();
        clockChecks();
        std::cout << "PASS error labels, process registration, boot scene, allocation rollback and "
                     "clock history\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
