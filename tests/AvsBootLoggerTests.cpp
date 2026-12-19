#include "rb/AvsBootLogger.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <iostream>
#include <stdexcept>
using namespace rb;
namespace {
void check(bool ok,int line) {
    if (!ok) throw std::runtime_error("AVS logger regression at line " + std::to_string(line));
}
#define CHECK(x) check(bool(x),__LINE__)
Property logNode(std::string level) {
    Property log;
    log.name = "log";
    auto &n = log.children.emplace_back();
    n.name = "level"; n.type = 11;
    n.value.assign(level.begin(),level.end()); n.value.push_back(0);
    return log;
}
void option(Property &p, const std::string &key, uint32_t value, uint8_t type = 7) {
    auto &n = p.children.emplace_back();
    n.name = key; n.type = type;
    for (int i = type == 7 ? 3 : type == 5 ? 1 : 0; i >= 0; --i)
        n.value.push_back(uint8_t(value >> (8*i)));
}
struct Owner {
    AvsDescriptors descriptors{128};
    AvsMutexes mutexes{descriptors,32};
    Owner() {
        auto id = reinterpret_cast<uintptr_t>(this);
        AvsThreadLocal::bind(id); mutexes.registerCurrentThread(id);
    }
    ~Owner() {
        mutexes.unregisterCurrentThread(); AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
    }
};
void exercise() {
    const char *names[] = {"DISABLE","fatal","Warning","info","misc","ALL"};
    for (uint32_t i = 0; i < 6; ++i) {
        auto p = logNode(names[i]);
        AvsEarlyLog early(&p);
        CHECK(early.level() == i);
        early.write(i+1,"filtered");
        CHECK(early.bytes().empty());
        early.write(i,std::string(8300,'x'));
        CHECK(early.bytes().size() == 8192);
    }
    auto bad = logNode("verbose");
    bool invalid = false;
    try { AvsEarlyLog early(&bad); } catch (const Error &) { invalid = true; }
    CHECK(invalid);
    auto log = logNode("info");
    const auto defaults = AvsBootLogger::Settings::read(&log);
    CHECK(defaults.bufferBytes == 4096 && defaults.outputDelay == 10 && defaults.hookCount == 8);
    CHECK(defaults.baseName == "/dev/raw/log/" && defaults.retryTime == 1000 && defaults.retryCount == 3);
    Owner owner;
    auto &d = owner.descriptors; auto &m = owner.mutexes;
    auto image = importAvsBootConfig(); image[88] = 2;
    const auto plan = planAvsThreadBootstrap(image,3);
    AvsNativeWorkerPool workers(plan,m);
    AvsTasks tasks(d,workers,plan);
    AvsSynchronizationPools pools(d,image);
    AvsArena arena(0x200000);
    AvsBlockHeap heap(d,m,arena.tail(),AvsBlockHeap::Kind::privateHeap);
    uint32_t now = 0;
    auto freeConditions = pools.conditionState().freeCount();
    const auto available = m.available();
    const auto freeTasks = tasks.freeCount();
    for (unsigned bytes : {0,32,4096,8191}) {
        AvsAlarms alarms(d,4,2,[&] {return now;});
        auto p = log;
        option(p,"sz_buf",bytes); option(p,"output_delay",bytes == 32 ? 0 : 1500,5);
        const auto config = AvsBootLogger::Settings::read(&p);
        CHECK(config.bufferBytes == (bytes == 8191 ? 4096 : bytes));
        CHECK(config.outputDelay == (bytes == 32 ? 0 : 1000));
        AvsEarlyLog early(&p);early.write(3,"early");early.write(4,"filtered");
        {
            AvsBootLogger service(&p,early,d,m,pools,tasks,alarms,heap,plan.semaphoreLimit);
            const auto h = service.handles();
            CHECK(h.task && h.serviceMutex && h.condition && h.outputMutex);
            CHECK(bool(h.delayAlarm) == bool(bytes) && bool(h.bufferCondition) == bool(bytes));
            CHECK(pools.conditionState().freeCount() == freeConditions - (bytes ? 2 : 1));
            CHECK(tasks.freeCount() == freeTasks - 1);
            service.write(4,"denied");
            service.write(2,"-warning");
            if (config.outputDelay && bytes) { now += 1000; CHECK(alarms.poll() == 1); }
            CHECK(service.flush() == "early-warning");
            const std::string data(9000,'a');
            service.write(3,data);
            CHECK(service.flush() == data.substr(data.size()-8192));
        }
        alarms.poll();
        CHECK(!heap.usage().usedBytes && pools.conditionState().freeCount() == freeConditions);
        CHECK(m.available() == available && tasks.freeCount() == freeTasks && !alarms.state().used);
    }
    AvsAlarms alarms(d,4,2,[&] {return now;});
    for (auto name : {"enable_file", "enable_netlog", "enable_netsci", "enable_console"}) {
        auto p = log; option(p,name,std::string(name) == "enable_console" ? 0 : 1,52);
        bool rejected = false;
        try {AvsBootLogger unsupported(&p,AvsEarlyLog(&p),d,m,pools,tasks,alarms,heap,plan.semaphoreLimit);}
        catch (const Error &) {rejected = true;}
        CHECK(rejected && m.available() == available && tasks.freeCount() == freeTasks);
        CHECK(!heap.usage().usedBytes && pools.conditionState().freeCount() == freeConditions);
    }
}
} // namespace
int main() { try {
    exercise();
    std::cout << "PASS AVS log thresholds, finite buffer, delayed flush, dispatch, unwind and teardown\n";
} catch (const std::exception &e) {std::cerr << e.what() << '\n';return 1;} }
