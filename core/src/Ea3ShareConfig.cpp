#include "rb/Assets.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/AvsPropertyStat.hpp"
#include "rb/Ea3Share.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rb {
namespace {
// 10053D00. Only the tail starting at 10053D90 may be replaced by a part.
constexpr AvsConfigField fields[] = {{9, 0, 8, "max_size", 100000000, nullptr},
                                     {5, 8, 2, "nr_files", 10, nullptr},
                                     {5, 10, 2, "nr_open", 4, nullptr},
                                     {5, 12, 2, "nr_worker", 3, nullptr},
                                     {5, 96, 2, "circle/nr_node", 20, nullptr},
                                     {5, 98, 2, "circle/port", 5854, nullptr},
                                     {10, 102, 64, "circle/filter", 0, ""},
                                     {50, 101, 1, "circle/remove_oldest", 0, nullptr},
                                     {7, 92, 4, "circle/expire_limit", 4000, nullptr},
                                     {10, 14, 64, "pool_dir", 0, "/dev/raw/fscache"},
                                     {50, 83, 1, "cache_full_check", 0, nullptr},
                                     {50, 82, 1, "verbose", 0, nullptr},
                                     {50, 84, 1, "use_previous_cache", 1, nullptr},
                                     {50, 87, 1, "auto_download", 0, nullptr},
                                     {50, 88, 1, "nouse_rest_cache", 0, nullptr},
                                     {50, 85, 1, "fast_start", 0, nullptr},
                                     {50, 86, 1, "fluctuate_period", 1, nullptr},
                                     {5, 204, 2, "log_mask", 3, nullptr},
                                     {3, 100, 1, "circle/iface", 0, nullptr},
                                     {7, 168, 4, "pkglist/period", 1800, nullptr},
                                     {7, 172, 4, "pkglist/min_force", 60, nullptr},
                                     {5, 176, 2, "pkglist/nr_desc", 2, nullptr},
                                     {5, 178, 2, "pkglist/nr_entry", 0, nullptr},
                                     {7, 180, 4, "server/retry_time_server", 30, nullptr},
                                     {7, 184, 4, "server/retry_time_direct", 600, nullptr},
                                     {7, 188, 4, "server/max_bps_server", 262144, nullptr},
                                     {7, 196, 4, "server/max_bps_direct", 102400, nullptr}};
constexpr AvsConfigField debugFields[] = {{5, 0, 2, "port", 5854, nullptr},
                                          {5, 2, 2, "proxy_port", 5703, nullptr},
                                          {50, 4, 1, "enable_server", 1, nullptr}};
constexpr uint32_t rates[] = {8000,    64000,   187500,  375000,  750000,
                              1500000, 3000000, 6000000, 12000000};
// 1002ABF0: the first open measures the property. The second consumes the
// selected file again, with the original 1000B700 minimum workspace check.
std::optional<PropertyDocument> readTree(AvsBlockHeap &heap, const Ea3ShareConfig::Loader &load,
                                         std::string_view path, AvsBlockHeap::Lease &work,
                                         uint32_t &required) {
    if (!load)
        throw Error("Missing EA3 share property reader");
    try {
        {
            const auto input = load(path);
            if (!input)
                return {};
            required = packedPropertyStat(input->root).arenaBytes;
        }
        work = AvsBlockHeap::Lease(static_cast<uint8_t *>(heap.allocatePrivate(int32_t(required))),
                                   AvsBlockHeap::Free{&heap});
        if (!work || required < 848)
            return {};
        auto doc = load(path);
        if (doc && doc->root.name == "share" &&
            packedPropertyStat(doc->root).minimumBytes <= required)
            return doc;
    } catch (const Error &) {
        // A reader failure returns a null property; invalid *map* fields are fatal below.
    }
    return {};
}
} // namespace
uint16_t Ea3ShareConfig::word(size_t at) const {
    if (at > image.size() - 2)
        throw Error("Invalid EA3 share word");
    return uint16_t(image[at] | (uint16_t(image[at + 1]) << 8));
}
uint32_t Ea3ShareConfig::dword(size_t at) const {
    return word(at) | (uint32_t(word(at + 2)) << 16);
}
std::string Ea3ShareConfig::directory() const {
    auto first = image.begin() + 14, end = first + 64;
    auto last = std::find(first, end, 0);
    if (last == end)
        throw Error("Unterminated EA3 cache directory");
    return std::string(first, last);
}
Ea3ShareConfig Ea3ShareConfig::load(AvsBlockHeap &heap, const Loader &load, std::string_view path,
                                    std::string_view software, const Property *debug, bool product,
                                    std::optional<uint8_t> lineClass) {
    if (software.size() < 10 || software.size() >= 24 || software.find('\0') != software.npos)
        throw Error("Missing or invalid EA3 share software code");
    Ea3ShareConfig result;
    auto &image = result.image;
    const auto put = [&](size_t at, uint32_t value, unsigned width = 4) {
        for (unsigned i = 0; i < width; ++i)
            image[at + i] = uint8_t(value >> (8 * i));
    };
    {
        AvsBlockHeap::Lease work;
        auto doc = readTree(heap, load, path, work, result.workspace);
        result.loaded = bool(doc);
        const auto *root = doc ? &doc->root : nullptr;
        for (const auto &field : fields)
            importAvsConfigField(root, field, image.data(), image.size());
        std::string part = "part/";
        for (unsigned index : {0, 1, 2, 4, 6, 8})
            part += software[index];
        if (const auto *overlay = root ? referAvsProperty(*root, part).node : nullptr) {
            result.overlay = true;
            for (size_t i = 9; i < std::size(fields); ++i) {
                const auto &field = fields[i];
                if (referAvsProperty(*overlay, field.path).node)
                    importAvsConfigField(overlay, field, image.data(), image.size());
            }
        }
        image[202] = 1;
        put(200, 5703, 2);
    }
    std::copy_n(software.begin(), 3, image.begin() + 78);
    if (!image[102]) {
        std::copy_n(software.begin(), 10, image.begin() + 102);
        image[112] = '-';
        image[113] = 0;
    }
    if (product) {
        image[82] = 0;
        put(204, 0, 2);
    } else if (debug) {
        if (debug->name != "fscache")
            throw Error("Invalid EA3 cache debug node");
        std::array<uint8_t, 5> scratch{};
        try {
            for (const auto &field : debugFields)
                importAvsConfigField(debug, field, scratch.data(), scratch.size());
            std::copy_n(scratch.begin(), 2, image.begin() + 98);
            std::copy_n(scratch.begin() + 2, 3, image.begin() + 200);
        } catch (const Error &) {
            result.badDebug = true;
        }
    }
    for (unsigned i = 0; i < 8; ++i)
        image[206 + i] = image[82] && (result.word(204) & (1u << i));
    image[203] = 1;
    // 10029220: facility selector 5 is unavailable until the first reply.
    const auto rate = rates[std::min<unsigned>(8, lineClass.value_or(2))] >> 2;
    const auto requested = result.dword(196);
    put(192, product ? std::min(rate, requested) : requested);
    if (product && result.dword(188) >= 10000000)
        put(188, 10000000);
    if (!result.word(178))
        put(178, result.word(8), 2);
    return result;
}
Ea3ShareSchedule Ea3ShareSchedule::initial(const Ea3ShareConfig &cfg, std::string_view system,
                                           uint32_t now, const Clock &clock) {
    if (system.size() >= 32 || system.find('\0') != system.npos)
        throw Error("Invalid EA3 share system field");
    // 100289C0 includes all three terminators. This local timing seed is not
    // a login credential and is never recorded in the startup trace.
    LegacyMd5 tag;
    constexpr uint8_t label[] = "ea3-share";
    tag.update(label, sizeof(label));
    tag.update(cfg.image.data() + 78, 4);
    tag.update(reinterpret_cast<const uint8_t *>(system.data()), system.size());
    const uint8_t zero = 0;
    tag.update(&zero, 1);
    const auto digest = tag.finish();
    Ea3ShareSchedule schedule;
    for (size_t i = 0; i < digest.size(); i += 2)
        schedule.coefficient ^= uint16_t(digest[i] | (uint16_t(digest[i + 1]) << 8));
    if (cfg.image[85])
        return schedule;
    // 10030BB4 uses the original period for the reset, but clamps the
    // fractional increment. CVTSD2SI rounds to nearest, ties to even.
    const auto period = cfg.dword(184);
    if (now > 2u * period) {
        if (!period)
            throw Error("EA3 cache retry period is zero");
        schedule.nextAccess = now - uint32_t(clock(3) % period);
    }
    const uint32_t limit = std::min(period, 10800u);
    const float fraction = float(schedule.coefficient) * 0.000013733119f + 0.1f;
    if (cfg.image[86])
        schedule.coefficient = uint16_t(schedule.coefficient + 4096);
    const auto delay = uint32_t(std::nearbyint(float(limit) * fraction));
    schedule.nextAccess += std::min(limit, std::max(3u, delay));
    return schedule;
}
// 10029480 and the 10053C40 map. Apply fields in order: a later bad
// value does not undo fields that the original callbacks already consumed.
bool Ea3ShareConfig::applyService(std::string_view path,bool product,uint32_t &generation,
                                  const std::function<void()> &decline) {
    const auto put=[&](size_t at,uint64_t value,unsigned width=4) {
        for (unsigned i=0;i<width;++i) image[at+i]=uint8_t(value>>(8*i));
    };
    if (!path.empty() && path.front()=='/') path.remove_prefix(1);
    if (!path.empty() && path.front()=='?') path.remove_prefix(1);
    constexpr std::string_view names[]={"discard_cache","period","auto_download","nouse_rest_cache",
        "max_size","min_force","retry_time_server","retry_time_direct","max_bps_server","max_bps_direct"};
    while (!path.empty()) {
        const auto split=path.find('&');
        const auto item=path.substr(0,split);
        path=split==path.npos ? std::string_view{} : path.substr(split+1);
        if (item.empty()) continue;
        const auto eq=item.find('=');
        const auto key=item.substr(0,eq);
        if (std::find(std::begin(names),std::end(names),key)==std::end(names)) continue;
        if (eq==item.npos) return false;
        auto text=item.substr(eq+1);
        bool negative=!text.empty() && text.front()=='-';
        if (negative || (!text.empty() && text.front()=='+')) text.remove_prefix(1);
        unsigned radix=10;
        if (text.substr(0,2)=="0x" || text.substr(0,2)=="0X") {radix=16;text.remove_prefix(2);}
        else if (!text.empty() && text.front()=='0') radix=8;
        uint64_t value=0;
        for (char c:text) {
            const unsigned digit=c>='0'&&c<='9'?unsigned(c-'0'):c>='A'&&c<='F'?unsigned(c-'A'+10):
                                 c>='a'&&c<='f'?unsigned(c-'a'+10):16u;
            if(digit>=radix)return false;
            value=value*radix+digit;
        }
        if (negative) value=uint64_t(0)-value;
        const auto n=uint32_t(value);
        if (key=="discard_cache") {
            if (n!=generation) {if (decline) decline();generation=n;}
        } else if (key=="period") put(168,n);
        else if (key=="auto_download") image[87]=n!=0;
        else if (key=="nouse_rest_cache") image[88]=n!=0;
        else if (key=="max_size") put(0,value,8);
        else if (key=="min_force") put(172,n);
        else if (key=="retry_time_server") put(180,n);
        else if (key=="retry_time_direct") put(184,n);
        else if (key=="max_bps_server") put(188,product?std::min(n,10000000u):n);
        else if (key=="max_bps_direct") {
            put(196,n);image[203]=0;
            put(192,product?std::min(n,rates[2]):n); // no facility class in the offline profile
        }
    }
    return true;
}
} // namespace rb
