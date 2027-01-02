#include "rb/OriginalProcesses.hpp"
#include "rb/StageContinuousSound.hpp"
#include "rb/Assets.hpp"
#include "rb/OriginalGameData.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/Motion.hpp"
#include "rb/MusicSheet.hpp"
#include "rb/StageSound.hpp"
#include "rb/StageClock.hpp"
#include "rb/AvsTasks.hpp"
#include <atomic>
#include "rb/AvsMountRegistry.hpp"
#include "rb/OriginalTestFlow.hpp"
#include "rb/OriginalTestIo.hpp"
#include "rb/TouchInput.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>
#include <deque>
#include <iterator>

namespace rb {
namespace {
constexpr auto emptyId = OriginalProcessTable::end;
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, 4);
    return value;
}
void white(uint8_t *p) {
    for (unsigned i = 0; i < 4; ++i)
        put(p + 4 * i, 0x3f800000);
}
void component(uint8_t *p, uint32_t tag) {
    put(p, tag);
    p[12] = 1;
    p[13] = 1;
}
} // namespace
OriginalBootText OriginalBootText::read(const Bytes &module) {
    // 100EAA80 reads the active software fields, not the DLL's default date.
    // Only format the one supported title placeholder. Never pass a table
    // string to a platform printf implementation.
    const auto text = [&](uint32_t va) {
        if (va < 0x10000000)
            throw Error("Invalid boot label address");
        return cstring(module, gameTableOffset(module, va - 0x10000000, 128), 128);
    };
    const auto number = [&](uint32_t rva) {
        return Reader(module, gameTableOffset(module, rva, 4)).u32();
    };
    const auto format = text(0x1026fa7c);
    if (format.rfind("%s", 0) != 0 || format.find('%', 2) != std::string::npos ||
        text(0x101a9498) != "%s:%s:%s:%s:%s")
        throw Error("Unsupported game boot text format");
    OriginalBootText out;
    out.title = text(0x1026fa6c) + format.substr(2);
    out.separator = text(0x1026fab0);
    const auto strings = [&](auto &dest, uint32_t rva) {
        for (uint32_t n = 0; n < dest.size(); ++n)
            dest[n] = text(number(rva + n * 4));
    };
    strings(out.captions, 0x3764bc);
    strings(out.status, 0x3764d8);
    strings(out.animation, 0x3758d4);
    // 100F4E90 selects row 1 in the 32-byte CErrorStatus table. Both
    // languages, the numbered format and background key belong to the PE.
    auto &usb = out.usb;
    for (uint32_t i = 0; i < 2; ++i) {
        usb.title[i] = text(number(0x272d88 + 4 * i));
        usb.description[i] = text(number(0x272d94 + 4 * i));
    }
    const auto code = text(number(0x272d90));
    const auto digits = code.find('%');
    if (digits == std::string::npos || code.substr(digits) != "%04d" || number(0x272d9c) ||
        number(0x272da0) || number(0x272da4))
        throw Error("Unsupported USB error layout");
    // 100F4E90 passes zero as the second argument to 100F4CF0.
    usb.number = code.substr(0, digits) + "0000";
    usb.sprite = text(0x10272d5c);
    if (usb.sprite.empty())
        throw Error("Missing USB error sprite name");
    for (uint32_t i = 0; i < 3; ++i)
        for (uint32_t j = 0; j < 2; ++j) {
            const int32_t offset = int32_t(number(0x273128 + i * 8 + j * 4));
            if (offset < -1360 || offset > 1360)
                throw Error("Invalid error label placement");
            usb.offsets[i][j] = offset;
        }
    // 100F4E80 selects row two using the same layout as 100F4E90.
    if (number(0x272da8)) {
        auto &security = out.security;
        security = usb;
        for (unsigned i = 0; i < 2; ++i) {
            security.title[i] = text(number(0x272da8+4*i));
            security.description[i] = text(number(0x272db4+4*i));
        }
        auto pattern = text(number(0x272db0));
        const auto marker = pattern.find('%');
        if (marker == std::string::npos || pattern.substr(marker) != "%04d")
            throw Error("Unsupported security error layout");
        security.number = pattern.substr(0,marker)+"0000";
    }
    const auto readDialogs = [&](auto &dialogs, unsigned first) {
        const auto message = [&](uint32_t address) {
            if (address < 0x10000000) throw Error("Invalid service text address");
            return cstring(module,gameTableOffset(module,address-0x10000000,512),512);
        };
        for (unsigned index = 0; index < dialogs.size(); ++index) {
            const auto row = first+index;
            const auto rva = 0x272d68+32*row;
            // Small boot fixtures can omit any of the three device rows.
            if (row < 7 && !number(rva)) continue;
            auto &item = dialogs[index];
            const auto layout = number(rva+20);
            if (layout != unsigned(row == 25)) throw Error("Invalid service notice layout");
            const auto position = 0x273128+80*layout;
            item.base.sprite = layout ? text(0x10238458) : usb.sprite;
            for (unsigned lang = 0; lang < 2; ++lang) {
                item.base.title[lang] = message(number(rva+4*lang));
                item.base.description[lang] = message(number(rva+12+4*lang));
                for (unsigned j = 0; j < 2; ++j) {
                    const auto id = number(rva+24+4*j);
                    if (id > 3 || (row < 7 && id)) throw Error("Invalid notice footer index");
                    if (id) item.footer[j][lang] = message(number(0x3677e4+16*lang+4*id));
                }
            }
            for (unsigned axis = 0; axis < 2; ++axis) {
                for (unsigned i = 0; i < 3; ++i)
                    item.base.offsets[i][axis] = int32_t(number(position+8*i+4*axis));
                for (unsigned i = 0; i < 2; ++i)
                    item.footerOffsets[i][axis] = int32_t(number(position+8*(8+i)+4*axis));
            }
            if (!layout) {
                const auto pattern = text(number(rva+8));
                const auto marker = pattern.find('%');
                if (marker == std::string::npos || pattern.substr(marker) != "%04d")
                    throw Error(row < 7 ? "Invalid device error format" : "Invalid network error format");
                item.base.number = pattern.substr(0,marker);
            }
        }
    };
    readDialogs(out.device,4);
    if (number(0x273088)) readDialogs(out.service,7);
    out.volumeIds = {number(0x2aedfc), number(0x2aee00), number(0x2aee04), number(0x2aedf0)};
    if (number(0x272da8)) {
        constexpr unsigned messages[] = {0x10286380,0x1028638c,0x10286398,0x102863a8};
        for (unsigned i = 0; i < std::size(messages); ++i)
            out.photoMessages[i] = text(messages[i]);
    }
    const auto curve = gameTableOffset(module,0x2aee08,out.volumeCurve.size());
    std::copy_n(module.data()+curve,out.volumeCurve.size(),out.volumeCurve.begin());
    return out;
}
OriginalProcessTable OriginalProcessTable::read(const Bytes &module) {
    // 1036C438 holds 74 twelve-byte registrations and a terminating id.
    // Do not sort by id: the actual scan order is not monotonic.
    Reader r(module, gameTableOffset(module, 0x36c438, 74 * 12 + 4));
    OriginalProcessTable table;
    for (unsigned i = 0; i < 74; ++i) {
        const auto id = r.u32(), level = r.u32(), factory = r.u32();
        table.rows.push_back({id, level, factory});
    }
    if (r.u32() != end)
        throw Error("Unterminated game process table");
    return table;
}
OriginalProcesses::NetworkUpdate::Result OriginalProcesses::NetworkUpdate::Result::read(AvsArenaSpan owner) {
    if (!owner.data || owner.size < 0x280) throw Error("Short network result owner");
    const auto *p = owner.data;
    Result result{p[0x27f], {}, p[0x27c], p[0x27d], p[0x27e]};
    const auto *name = p + 0x257;
    const auto *end = std::find(name, name + 25, 0);
    if (end == name + 25) throw Error("Unterminated network shop name");
    std::memcpy(result.name.data(), name, size_t(end - name));
    return result;
}

OriginalProcesses::License::Pages OriginalProcesses::License::read(
    AvsNativeFilesystem &files, const OriginalGameTables &tables,
    const std::function<uint32_t(uint32_t)> &category, bool extra) {
    auto &registry = files.registry();
    if (files.mount({"/license","/data/others/license.ifs","imagefs",""}) <= 0)
        throw Error("License mount failed");
    struct Record { int32_t key; uint32_t id, fallback; std::string text; };
    std::vector<Record> rows;
    try {
        for (const auto &song : tables.catalog) {
            if (rows.size() == 136) break;
            if (song.licenseStem.empty()) continue;
            if (song.licenseStem.find_first_of("/\\:") != std::string::npos)
                throw Error("Invalid license filename");
            std::unique_ptr<AvsMountedFile> file;
            if (registry.open("/license/"+song.licenseStem+"_lc.txt",file,1,0644)) continue;
            std::array<char,513> bytes{};
            const auto n = file->read(bytes.data(),513);
            if (n < 0 || n > 512) throw Error("Invalid license record length");
            rows.push_back({song.sortKey,song.id,song.category,std::string(bytes.data())});
        }
    } catch (...) { registry.unmount("/license"); throw; }
    if (registry.unmount("/license") < 0) throw Error("License unmount failed");
    std::stable_sort(rows.begin(),rows.end(),[](const auto &a,const auto &b){return a.key < b.key;});
    Pages pages(1);
    int line = 0;
    for (const auto &row : rows) {
        const auto value = category(row.id < 945 ? row.id : 0);
        if (!(value == 5 ? row.fallback : value)) continue;
        size_t start = 0;
        do {
            const auto end = row.text.find('\n',start);
            auto text = row.text.substr(start,end-start);
            text.erase(std::remove(text.begin(),text.end(),'\r'),text.end());
            if (!text.empty()) pages.back().push_back({384,71+12*line,0xff000000,text,true,6});
            ++line;
            if (end == std::string::npos) break;
            start = end+1;
        } while (true);
        if (line > 80) { pages.emplace_back(); line = 0; }
    }
    if (extra) {
        int y = 119 + 12*line;
        for (const auto *text : {"(C) EXIT TUNES INC.","(C) INTERNET Co., Ltd.",
                                 "(C)\x8f\xe3\x8a\x43\x83\x41\x83\x8a\x83\x58\x8c\xb6\x9e\xd9\x92\x63"}) {
            pages.back().push_back({384,y,0xff000000,text,true,6});
            y += 24;
        }
    }
    return pages;
}

std::optional<uint32_t> OriginalProcesses::StartArea::press(
    const CabinetControls::Contacts &contacts) const {
    const double determinant = double(a)*d - double(b)*c;
    if (!std::isfinite(determinant) || !determinant) return {};
    std::optional<uint32_t> result;
    double best = std::numeric_limits<double>::infinity();
    const double cx = (bounds[0]+bounds[1])*0.5, cy = (bounds[2]+bounds[3])*0.5;
    for (const auto &point : contacts) {
        if (!point.active || !point.pressed || point.claimed) continue;
        const double dx = double(point.x)-tx, dy = double(point.y)-ty;
        const double x = (d*dx-c*dy)/determinant, y = (a*dy-b*dx)/determinant;
        // 10061CB0 excludes all four edges and prefers the closest press.
        if (!(bounds[0] < x && x < bounds[1] && bounds[2] < y && y < bounds[3])) continue;
        const double distance = std::hypot(dx-a*cx-c*cy, dy-b*cx-d*cy);
        if (distance < best) {
            best = distance;
            result = point.id;
        }
    }
    return result;
}

void OriginalProcesses::Title::StartButton::update(
    const StartArea &area, const CabinetControls::Contacts &contacts) {
    // 1005EB60 clears the event independently of the captured contact.
    state = State::idle;
    if (age >= 0 && ++age > 30) age = -1;
    if (!(area.bounds[0] < area.bounds[1] && area.bounds[2] < area.bounds[3])) {
        captured.reset();
        age = -1;
        return;
    }
    // 1005EE10, default press mode. A held point cannot re-enter after
    // leaving the button without a new down edge.
    if (captured) {
        for (const auto &point : contacts) {
            if (!point.active || point.id != *captured || point.pressed) continue;
            if (point.claimed) {
                captured.reset();
                state = State::cancelled;
            } else if (point.x == x && point.y == y) {
                state = State::held;
            } else {
                x = point.x;
                y = point.y;
                CabinetControls::Contacts moved{};
                moved[0] = point;
                moved[0].pressed = true;
                if (area.press(moved)) state = State::moved;
                else {
                    state = State::outside;
                    captured.reset();
                }
            }
            return;
        }
        captured.reset();
    }
    captured = area.press(contacts);
    if (!captured) return;
    for (const auto &point : contacts) {
        if (point.active && point.id == *captured) {
            x = point.x;
            y = point.y;
            break;
        }
    }
    state = age < 0 ? State::pressed : State::doublePressed;
    age = age < 0 ? 0 : -1;
}

OriginalProcesses::Title::Prompt OriginalProcesses::Title::Prompt::select(
    int32_t credits, uint32_t timeState, int32_t cost) {
    // 100C53A0 checks the credit branch before suppressing timed prompts.
    if (credits > 0 && timeState != 2 && timeState != 3) return {2,0};
    if (timeState >= 1 && timeState <= 3) return {};
    const auto value = unsigned(std::clamp(cost,1,99));
    return {value < 10 ? 4u : 3u,value};
}

OriginalProcesses::Title::Indicators OriginalProcesses::Title::Indicators::select(
        bool allowed,unsigned region,unsigned closing,bool freeFirst,
        bool eventMode,bool freePlay,int32_t wallet) {
    // 100C57C0, 100C5720 and 100C5680. The icon and strip gates differ.
    Indicators value;
    if (!allowed || closing == 2 || closing == 3) return value;
    value.epass = closing == 0;
    value.phone = region == 0;
    value.free = freeFirst && !eventMode && !freePlay;
    if (!wallet) value.payment = eventMode || freePlay ? 1 : 0;
    else if (wallet == 1) value.payment = 1;
    return value;
}
float OriginalProcesses::FadeLayer::opacity(unsigned mode,unsigned duration,unsigned age) {
    if (mode > 7 || !duration) return 0.f;
    const auto ratio = double(std::min(age,duration))/duration;
    return float((mode&1) ? ratio : 1.-ratio);
}
int32_t OriginalProcesses::Title::Prompt::price(unsigned startIndex,unsigned conversion,
        int32_t credits,int32_t coins,bool eventMode,bool freePlay) {
    // 100AFDC0(0). Convert the missing credits before subtracting partial coins.
    const int64_t missing = (startIndex <= 9 ? 1+startIndex : 1)-int64_t(credits);
    if (eventMode || freePlay || missing <= 0) return 0;
    const int64_t perGroup = conversion == 1 ? 2 : conversion == 2 || conversion == 4 ? 3 : 1;
    const int64_t cost = conversion == 3 || conversion == 4 ? 2 :
                         conversion >= 5 && conversion <= 12 ? conversion-2 : 1;
    return int32_t(std::clamp<int64_t>(cost*((missing+perGroup-1)/perGroup)-coins,INT32_MIN,INT32_MAX));
}
uint32_t OriginalProcesses::CardFonts::style(unsigned pool, uint32_t language) const {
    const auto &row = styles.at(pool);
    const auto value = row[language < row.size() ? language : 0];
    return value == UINT32_MAX ? row.front() : value;
}

namespace {
std::string panelSuffix(unsigned value,unsigned width = 2) {
    auto text = std::to_string(value);
    if (text.size() < width) text.insert(0,width-text.size(),'0');
    return text;
}
} // namespace
std::string OriginalProcesses::CardSummary::portraitKey() const {
    return "characard_s_"+panelSuffix(missingCharacter ? 999 : character,3);
}
std::string OriginalProcesses::CardSummary::classKey() const {
    return playerClass == -1 ? std::string{} : "class_"+panelSuffix(unsigned(playerClass));
}
std::array<std::string,5> OriginalProcesses::CardSummary::wearKeys() const {
    // 101309E0 uses the fourth equipment selection for both arm layers.
    return {"head_"+panelSuffix(wear[0]),"top_"+panelSuffix(wear[1]),
            "under_"+panelSuffix(wear[2]),"arm_r_"+panelSuffix(wear[3]),"arm_l_"+panelSuffix(wear[3])};
}
std::array<uint32_t,2> OriginalProcesses::CardSummary::gradeSelection() const {
    // 10129660 retains the remainder even when the movie falls back to slot zero.
    return {grade < 60 ? grade/12 : 0,grade%12};
}
uint32_t OriginalProcesses::CardEntry::guestCost(uint32_t eventMode,uint16_t freePlay,
                                                  uint32_t ratio,uint32_t multiplier) {
    // 100AFC30(0) truncates after multiplying the cabinet ratio by 100.
    if (eventMode == 1 || freePlay == 1) return 0;
    constexpr uint32_t rates[] = {100,50,33,200,66,300,400,500,600,700,800,900,1000};
    return ratio < std::size(rates) ? rates[ratio]*(multiplier <= 9 ? multiplier+1 : 1) : 0;
}

unsigned OriginalProcesses::PostCaution::unlockMovie(const Unlock &row) {
    // 1012D7B0 dispatches on group, with a second character layout selected by the flag.
    constexpr unsigned movies[] = {0,3,3,3,3,3,1,4,5,5,5,5,5,6,7};
    if (row.group == 6 && (row.flags & 255)) return 2;
    return row.group < std::size(movies) ? movies[row.group] : 4;
}

OriginalProcesses::PostCaution::SoundSelection
OriginalProcesses::PostCaution::selectSounds(const uint8_t *stages,size_t length) {
    // 10163DE0 reads the active stage again after the music worker completes.
    if (!stages || length < 0x29c0) throw Error("Missing stage sound data");
    const auto index = word(stages+0x29bc);
    const auto *row = stages+4+0x6f4*(index <= 5 ? index : 0);
    const auto option = word(row+0x3e8);
    // 10163960 uses four tables (100B08B0 through 100B0700) spaced by 14 banks.
    constexpr unsigned order[] = {0,1,2,3,4,5,11,8,6,9,10,12,13,7};
    const uint32_t first = 0x27d0 + 80*order[option <= 13 ? option : 0];
    const uint32_t second = first+0x460, third = second+0x460, fourth = third+0x460;
    // 10163993 tests only the low byte written by SETNE at 10163E52.
    const auto damage = uint8_t(word(row+0x434) != 0);
    constexpr uint32_t levels[] = {0,60,65,70,75,80,87,96,106,117,127};
    const auto percent = std::clamp(int32_t(word(row+0x3f8)),0,100);
    return {uint8_t(word(row)==4),damage,
            {first,second,third,first,damage ? 0x3ae0u : 0x2500u,
             fourth,fourth,fourth,fourth,0x2500,0x3a40,0x3a90},levels[percent/10]};
}

FieldGeometry OriginalProcesses::PostCaution::StageRequest::geometry() const {
    // 100A4A60 scales the original 100A4C90 distances before 1014F640
    // binds the line graphics. Only the lane shift saturates at speed 10.
    if (speed > 20) throw Error("Invalid stage speed");
    FieldGeometry field{};
    const double scale = double(speed)*double(.1f);
    field.bottomOffset = int((field.y(0)-field.y(4))*scale);
    field.topOffset = int((field.y(4)-field.y(5))*scale);
    field.laneOffset = std::min(140,int(speed)*14);
    return field;
}

OriginalProcesses::PostCaution::DangerFrame OriginalProcesses::PostCaution::DangerFrame::sample(
    uint32_t method, uint32_t age, uint32_t mode, const BattleScore &score) {
    DangerFrame result;
    const auto low = [&] {
        return double(score.selectedGauge(mode)) <= double(score.selectedGauge(mode,true)) * double(.3f);
    };
    // 10006D60 stores the fraction as float before interpolating the opacity.
    const auto fraction = std::min(1.f,float(double(age)/20.));
    switch (method) {
    case idle:
        if (mode && low()) result.pending = fadeIn;
        break;
    case fadeIn:
        result.visible = true;
        result.opacity = fraction;
        if (fraction == 1.f && !low()) result.pending = fadeOut;
        break;
    case fadeOut:
        result.visible = true;
        result.opacity = 1.f-fraction;
        if (result.opacity == 0.f) result.pending = idle;
        break;
    default:
        throw Error("Unknown stage warning callback");
    }
    return result;
}

void OriginalProcesses::PostCaution::ComboPanel::award(unsigned side, int32_t medal, bool limitRival) {
    // 1015F6E0 dispatches the award only for a completed full combo.
    if (side > 1 || !(medal & 1)) return;
    kind[side] = (medal & 0x10) != 0;
    const unsigned text = 4*unsigned(kind[side])+side;
    auto start = [&](unsigned index) {
        elapsed[index] = 0;
        playing |= 1u << index;
    };
    if (!side || !limitRival) {
        start(text+2);
        waiting |= 1u << (text+2);
        if (!(playing & (1u << 8))) start(8);
    }
    start(text);
    waiting |= 1u << text;
    for (unsigned i = 0; i < 5; ++i) start(9+5*side+i);
    if (!side) age = 0;
    active = true;
    finished = false;
}
void OriginalProcesses::PostCaution::ComboPanel::advance(
    uint32_t ended, OriginalRandom &random, const std::function<void(int32_t)> &play) {
    if (!active) return;
    if (kind[0] >= 0 && age == 20) {
        if (!play) throw Error("Missing stage combo sound service");
        play(0x2000+132*80);
        if (!announced) {
            // 100A6950 and 100A68F0 read adjacent three-entry tables.
            const unsigned variant = (random.next() & 0x7fffffffu)%3;
            play((kind[0] ? 17072 : 16832)+int32_t(variant)*80);
            announced = true;
        }
    }
    ++age;
    playing &= ~ended;
    for (unsigned i = 0; i < elapsed.size(); ++i)
        if (playing & (1u << i)) ++elapsed[i];
    // The original scan stops at the first movie that is still playing.
    for (unsigned i = 0; i < elapsed.size(); ++i) {
        const unsigned bit = 1u << i;
        if (!(waiting & bit)) continue;
        if (playing & bit) return;
        waiting &= ~bit;
    }
    if (age >= 170) {
        active = false;
        finished = true;
    }
}
bool OriginalProcesses::PostCaution::stepRetirement(uint32_t age,OriginalStageController &stage) const {
    if (!age) {
        for (auto &player : stage.players) player.retired = true;
        stopTutorialStream();
        play(0x2000+227*80); // sys_failed_close, variation zero
    }
    return age >= 120;
}
bool OriginalProcesses::PostCaution::StageEnd::ready() const {
    if (retired) return true;
    if (tick < minimum) return false;
    if (int64_t(tick) >= int64_t(duration)+660) return true;
    return launched >= objects && (comboDone || !comboActive) && (!waitForPeer || peerDone);
}

OriginalProcesses::PostCaution::ComboLines
OriginalProcesses::PostCaution::comboLines(const MusicSheet &sheet,const FieldGeometry &field) {
    // 1014A130 updates the running maximum while walking backwards.
    ComboLines points;
    points.fill({-100,0});
    for (int side = 0; side < 2; ++side) {
        int64_t latest = -1;
        unsigned used = 0;
        for (auto it = sheet.objects.rbegin(); it != sheet.objects.rend() && used < 5; ++it) {
            if (it->side != side) continue;
            const auto end = int64_t(it->start)+it->travel+it->longDuration(sheet.chart);
            latest = std::max(latest,end);
            if (latest-end <= 1)
                points[5*side+used++] = field.destination(-1,uint32_t(it->routeDestination),!side);
        }
    }
    return points;
}

std::shared_ptr<MusicSheet> OriginalProcesses::PostCaution::readTutorial(
    AvsMountRegistry &registry,uint32_t seed) {
    StageRequest request{};
    request.chartPath = "/data/sound/ply2/rb6_tutorial_b.ply";
    request.stamp = seed;
    request.round = 6;
    return readStageSheet(registry,request);
}
std::shared_ptr<MusicSheet> OriginalProcesses::PostCaution::readStageSheet(
    AvsMountRegistry &registry,const StageRequest &request) {
    std::unique_ptr<AvsMountedFile> file;
    if (registry.open(request.chartPath,file,1,0644) < 0 || !file)
        throw Error("Missing stage chart: "+request.chartPath);
    AvsFileStat stat{};
    if (!file->stat(stat) || stat.size < 44 || stat.size > INT32_MAX)
        throw Error("Invalid stage chart size");
    Bytes bytes(size_t(stat.size));
    if (file->read(bytes.data(),uint32_t(bytes.size())) != int32_t(bytes.size()))
        throw Error("Incomplete stage chart");
    if (file->close() < 0) throw Error("Stage chart close failed");
    SheetOptions options{};
    options.seed = request.stamp;
    options.localChartSide = int32_t(request.side);
    options.difficulty = int32_t(request.difficulty);
    options.unequalSidesAllowed = request.round == 6; // 1014A054
    auto sheet = std::make_shared<MusicSheet>(MusicSheet::load(Chart::parse(bytes),options));
    sheet->prepare();
    return sheet;
}
void OriginalProcesses::SceneOverlays::Menu::configureTimer(unsigned seconds,bool beep,bool eventMode) {
    if (seconds > 99) throw Error("Menu countdown exceeds two digits");
    warning = beep;
    timerEnabled = false;
    if (!timerPending || countdown < 0) countdown = int32_t(60*seconds);
    if (eventMode) countdown = 99*60;
}
unsigned OriginalProcesses::SceneOverlays::Menu::displayedSeconds() const {
    return unsigned(std::clamp(countdown/60,0,99));
}
bool OriginalProcesses::SceneOverlays::Menu::advanceTimer() {
    if (!timerEnabled || countdown <= 0) return false;
    --countdown;
    return warning && countdown >= 60 && countdown <= 600 && countdown%60 == 0;
}
void OriginalProcesses::SceneOverlays::hide() {
    // 101666A0 removes the current bar without playing its out sequence.
    if (background && background->mode != 5) {
        background->mode = 5;
        background->enabled = false;
        if (background->enable) background->enable(false);
    }
    if (menu) {
        menu->timerEnabled = menu->timerPending = false;
        menu->current = menu->requested = menu->ticks = 0;
        menu->callback = 0x101676b0;
        menu->ready = true;
        if (menu->managed) menu->apply(0);
    }
}
void OriginalProcesses::SceneOverlays::enterCard() {
    // 100BFBDA: the two owners are independently nullable.
    if (menu) {
        auto &m = *menu;
        m.requested = 9;
        if (m.current != 9) {
            m.ready = false;
            m.countdown = 30*60; // 10286508 row 9 and 1013A1E0.
            m.timerEnabled = m.timerPending = false;
            if (m.current) {
                m.callback = 0x10167d80;
                m.ticks = 0;
            }
        }
        // 10167BB0 commits a pending menu immediately after 10167E10.
        if (!m.ready) {
            if (!m.apply) throw Error("Menu graphics 10167970 unavailable");
            m.apply(9);
            m.current = 9;
            m.ready = true;
            m.callback = 0x101676b0;
            m.ticks = 0;
        }
    }
    selectBackground();
}
void OriginalProcesses::SceneOverlays::selectBackground() {
    if (!background || !background->mode) return;
    auto &bg = *background;
    bg.mode = 0;
    bg.enabled = true;
    if (bg.package != 3) {
        if (!bg.release || !bg.load || !bg.initialize)
            throw Error("Card background graphics unavailable");
        bg.release();
        if (bg.package != 3) {
            bg.load(3);
            bg.package = 3;
        }
        bg.initialize(0,true,bg.level);
    }
    if (!bg.enable) throw Error("Card background visibility unavailable");
    bg.enable(true);
}
OriginalProcesses::PhotoWindow::PhotoWindow(AvsArenaSpan block) : image(block.data) {
    if (!image || block.size != size) throw Error("Invalid photo window owner");
}
void OriginalProcesses::PhotoWindow::initialize() {
    // 101662D0 -> 10165FB0. Preserve the inherited list and vector owners.
    put(image,0x1028d6dc);
    image[12] = image[13] = 1;
    put(image+16,11);
    std::memset(image+136,0,60);
    put(image+136,0x10165e40);
    image[161] = 1;
    put(image+192,0x102772ea);
}
void OriginalProcesses::PhotoWindow::schedule(uint32_t method) {
    put(image+148,method);
    put(image+156,0);
    image[160] = 1;
}
void OriginalProcesses::PhotoWindow::enterResult(const Inputs &inputs) {
    if (!inputs.eligible()) return;
    put(image+180,uint32_t(inputs.remaining));
    image[185] = 1;
    schedule(0x10166110);
}
void OriginalProcesses::PhotoWindow::leaveResult() {
    if (word(image+136) != 0x10165e40) schedule(0x10165f00);
}
bool OriginalProcesses::PhotoWindow::available() const {
    return image[185] && int32_t(word(image+180)) > 0;
}
void OriginalProcesses::PhotoWindow::press() {
    if (available()) image[187] = 1;
}
void OriginalProcesses::PhotoWindow::beginSave() {
    if (word(image+136) == 0x10166080) schedule(0x10165dd0);
}
void OriginalProcesses::PhotoWindow::finishSave(bool success) {
    if (word(image+136) == 0x10165dd0) schedule(success ? 0x101661d0 : 0x10166080);
}
unsigned OriginalProcesses::PhotoWindow::advance(const Inputs &inputs) {
    // 10165EE0, 10008D60. An input edge is consumed once regardless of
    // whether a pending method change or the cooldown prevented capture.
    image[188] = 0;
    auto *cb = image+132;
    if (word(cb+16)) {
        put(cb+8,word(cb+4));
        put(cb+4,word(cb+16));
        put(cb+16,0);
        put(cb+32,0);
        put(cb+40,0);
    }
    if (cb[28]) {
        put(cb+20,word(cb+24));
        put(cb+36,0);
        put(cb+44,0);
        cb[28] = 0;
    }
    const auto age = word(cb+32);
    unsigned cue = 0;
    switch (word(cb+4)) {
    case 0x10165e40:
        if (!age) put(image+180,0);
        break;
    case 0x10166110:
        if (!age) image[185] = 1;
        schedule(0x10166080);
        break;
    case 0x10166080:
        image[186] = 0;
        if (!inputs.allowShare) image[185] = 0;
        if (int32_t(word(cb+40)) > 0) put(cb+40,word(cb+40)-1);
        else if (image[187]) {
            if (available()) image[188] = 1;
            else cue = 211;
            put(cb+40,30);
        }
        break;
    case 0x10165dd0:
        put(image+192,0x10286380+12*((age/20)%3));
        if (age >= 600) finishSave(false);
        break;
    case 0x101661d0:
        if (!age) {
            put(image+192,0x102863a8);
            cue = 19;
        }
        if (age >= 120) schedule(0x10166080);
        break;
    case 0x10165f00:
        image[185] = 0;
        schedule(0x10165e40);
        break;
    default: throw Error("Unknown photo window method");
    }
    put(cb+32,age+1);
    put(cb+36,word(cb+36)+1);
    image[187] = 0;
    return cue;
}
void OriginalProcesses::PhotoWindow::draw(const OriginalBootText &text,std::vector<BootLabel> &out) const {
    // 10166270 passes literal coordinates to 100767B0.
    const auto method = word(image+136);
    if (method != 0x10165dd0 && method != 0x101661d0) return;
    const auto key = word(image+192);
    const auto index = key == 0x102863a8 ? 3u : (key-0x10286380)/12;
    const auto &message = text.photoMessages.at(index);
    if (message.empty()) throw Error("Missing photo window message");
    BootLabel label{990,1262,0xff000000u,message,false,6};
    label.cabinetLayer = true;
    out.push_back(std::move(label));
}

void OriginalProcesses::ClosingWatch::configure(uint32_t seconds,uint32_t offset,
                                                uint32_t minutes,bool on) {
    // 100A6EE0 adds a day only for a negative difference. The target
    // equals "now" when the configured minute starts exactly now.
    const uint32_t local = seconds+offset;
    const uint32_t delta = minutes*60u-local%86400u;
    deadline = local+delta+(int32_t(delta) < 0 ? 86400u : 0u);
    enabled = on;
    active = true;
    sample(seconds,offset);
}
int32_t OriginalProcesses::ClosingWatch::sample(uint32_t seconds,uint32_t offset) {
    const auto remaining = int32_t(deadline-seconds-offset);
    state = !enabled || remaining > 1800 ? 0 : remaining > 600 ? 1 : remaining > 0 ? 2 : 3;
    return remaining;
}
std::string OriginalProcesses::Application::creditText(bool eventMode,bool freePlay,
        unsigned conversion,int32_t credits,int32_t coins) {
    if (eventMode) return "EVENT MODE";
    if (freePlay) return "FREE PLAY";
    const auto denominator = conversion == 3 || conversion == 4 ? 2u :
                             conversion >= 5 && conversion <= 12 ? conversion-2 : 1u;
    auto text = "CREDIT: "+std::to_string(std::clamp(credits,0,99));
    if (denominator > 1) text += "   COIN: "+std::to_string(coins)+" / "+std::to_string(denominator);
    return text;
}
void OriginalProcesses::Application::drawCredits(std::vector<BootLabel> &labels) const {
    // 10168560 -> 101683C0. The offline EACOIN provider has no
    // ready worker. Ordinal 68 returns 2 and 10168200 emits no line.
    if (creditMode == 2) return;
    if (!creditSettings || !slotBalance || !ratio) throw Error("Missing credit display services");
    const auto settings = creditSettings();
    const auto values = settings[0] || settings[1] ? std::array<int32_t,2>{} : slotBalance();
    if (!settings[0] && !settings[1] && creditMode > 1) return;
    auto line = creditText(settings[0],settings[1],ratio(),values[0],values[1]);
    BootLabel label{754,1340,0xffffffffu,std::move(line),false,5};
    label.rightAligned = label.cabinetLayer = true;
    labels.push_back(std::move(label));
}
void OriginalProcesses::Application::resetCoin(uint8_t *coin) {
    // 1005CF00 zeroes the stock baseline and pending sound count.
    put(coin+8,0);
    std::memset(coin+16,0,20);
    event("/coin/reset");
}
void OriginalProcesses::Application::gate(uint8_t *coin,bool allow) {
    const bool open = allow && (shop.state != 2 && shop.state != 3);
    coin[12] = coin[38] = uint8_t(open);
    coinBlocked = !open;
}
void OriginalProcesses::Application::sampleCoin(uint8_t *coin,bool pulse,bool service) {
    if (!configured || !coin[4]) return;
    // 1005D160 consumes the previous SERVICE edge, then 101695D0
    // queues the next one. No physical counter or remote post is implied.
    const auto pending = word(coin+20)-word(coin+24);
    const bool inserted = pulse && !coinBlocked;
    if (inserted) event("/coin/slot1");
    if (pending) event("/coin/service");
    const uint32_t count = unsigned(inserted)+pending;
    coin[36] = count != 0;
    const auto type = ratio();
    const uint32_t denominator = type == 3 || type == 4 ? 2 : type >= 5 && type <= 12 ? type-2 : 1;
    const uint32_t numerator = type == 1 ? 2 : type == 2 || type == 4 ? 3 : 1;
    const auto units = count+word(coin+32);
    put(coin+28,word(coin+28)+numerator*(units/denominator));
    put(coin+32,units%denominator);
    put(coin+24,word(coin+20));
    auto sounds = coin[12] ? word(coin+8)+count : 0u;
    if (sounds) { coinSound(); --sounds; }
    put(coin+8,sounds);
    if (service && coin[38]) put(coin+20,word(coin+20)+1);
    if (shop.active) {
        refreshClock();
        if (!shop.testing && !coinBlocked && shop.state >= 2) gate(coin,false);
    }
}
bool OriginalProcesses::AppSelection::machineNotice() const {
    return !route12 && (ownerState == 3 || ownerCode == 2014 || ownerCode == 2015);
}
bool OriginalProcesses::AppSelection::serviceNotice() const {
    // 100A5DF0. Read the service on demand, never reuse a stale boot phase.
    if (route12) return false;
    if (machineNotice()) return true;
    if (!gameStatus) throw Error("Missing EA3 service status");
    const auto status = gameStatus();
    return status == 0 || status == 2;
}
bool OriginalProcesses::AppSelection::attractNotice(unsigned region) const {
    return mode != 3 && serviceNotice() && (region != 2 || ownerCode == 2014);
}
uint32_t OriginalProcesses::Scene4::first() const {
    if (!checkA5E60) throw Error("Missing 100A5E60 decision");
    if (checkA5E60()) return 20;
    if (!startCoins) throw Error("Missing /coin/start reader");
    return startCoins().value_or(0) > 0 && !eventMode && !freePlay ? 16 : 13;
}
uint32_t OriginalProcesses::Scene4::next(uint32_t child) {
    // 100EB4F0, jump table at 100EB544.
    static constexpr uint32_t targets[] = {14,15,16,17,18,13,19,13,emptyId};
    return child >= 13 && child <= 21 ? targets[child - 13] : 16;
}

// 100ED4F0 plus the TEST acknowledgement at 100ED970.
uint32_t OriginalProcesses::AppSelection::first() {
    if (route12) return 12;
    if (startupTest) {
        startupTest = testRequested = false;
        return 3;
    }
    if ((mode != 3 || cabinet248 == 1) && ownerState == 6 && enable28) return 28;
    return 4;
}

// 100ED610 reads live flags after the TEST cleanup callback.
uint32_t OriginalProcesses::AppSelection::next(uint32_t child, bool entered28) {
    if (testRequested && testEnabled) {
        testRequested = false;
        return 3;
    }
    switch (child) {
    case 1: case 31: return 4;
    case 3:
        if (!afterTest) throw Error("TEST cleanup unavailable");
        afterTest();
        if (route12) return 12;
        if (!checkAF000) throw Error("Missing 100AF000 decision");
        if (!checkAF000()) return 4;
        if (!checkA08F0) throw Error("Missing 100A08F0 decision");
        return checkA08F0() && entered28 ? 28 : 4;
    case 4: case 21: return 32;
    case 7: case 8: case 9: case 10: return sessionFlag ? 30 : 31;
    case 22:
        if (route27) {
            if (!before27) throw Error("Scene 27 preparation unavailable");
            before27();
            return 27;
        }
        return sessionFlag && sessionCount <= 1 ? 24 : 23;
    case 23: return 8;
    case 24: case 27: return 23;
    case 30: return 31;
    case 32: return 22;
    case 33: return 33;
    default: return 5;
    }
}

bool OriginalProcessTable::valid() const {
    bool boot = false;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        if (row.id == end)
            break;
        // 10069024 compares the low byte with 8 using JA, not JAE.
        if (uint8_t(row.level) > 8 || !row.factory)
            return false;
        if (!row.id)
            boot = true;
        for (size_t j = 0; j < i; ++j)
            if (rows[j].id == row.id)
                return false;
    }
    return boot;
}
OriginalErrorStatus::OriginalErrorStatus() {
    // 10184B70 -> 100F5260, 100757D0. Numeric type tags are data, never
    // callable host pointers. 1249F248 is still zero at this point.
    component(bytes_.data(), 0x1029043c);
    for (size_t i = 0; i < labels; ++i) {
        auto *p = bytes_.data() + 32 + stride * i;
        component(p, 0x10293950);
        put(p + 20, 2);
        put(p + 1060, 0x3f800000);
        put(p + 1064, 0x3f800000);
    }
}
void OriginalErrorStatus::initialize(uint32_t layer) {
    put(bytes_.data() + 16, layer);
    for (size_t i = 0; i < labels; ++i) {
        auto *p = bytes_.data() + 32 + stride * i;
        put(p + 16, layer);
        put(p + 20, 2);
        put(p + 24, 0);
        white(p + 1068);
        // 100755D0 formats the empty UTF-16 string at 10272C4C.
        p[28] = p[29] = 0;
        put(p + 1052, 0);
        put(p + 1056, 0);
        p[12] = 0;
    }
    put(bytes_.data() + 4, 34);
    put(bytes_.data() + 8, 581);
}
void OriginalErrorStatus::visible(bool value) {
    bytes_[12] = uint8_t(value);
    for (size_t i = 0; i < labels; ++i)
        bytes_[32 + stride * i + 12] = uint8_t(value);
}
void OriginalErrorStatus::usbError(const OriginalBootText::Dialog &dialog, bool alternate,
                                   const Decode &decode,unsigned code) {
    if (code != 1 && code != 2) throw Error("Invalid device error number");
    if (word(bytes_.data() + 24) == code)
        return;
    if (!decode)
        throw Error("Game error label decoder unavailable");
    text_ = {dialog.title[alternate], dialog.number, dialog.description[alternate]};
    // 100755F0 -> 100755D0: the child stores a terminated 512-unit
    // UTF-16 string. Never hand PE data to a host printf implementation.
    for (size_t i = 0; i < text_.size(); ++i) {
        const auto wide = decode(text_[i]);
        if (wide.empty() || wide.size() >= 512)
            throw Error("Invalid USB error label");
        std::memcpy(bytes_.data() + 32 + i * stride + 28, wide.c_str(), (wide.size() + 1) * 2);
    }
    put(bytes_.data() + 20, 0);
    put(bytes_.data() + 24, code);
}
BootPanel OriginalErrorStatus::draw(const OriginalBootText::Dialog &dialog,
                                    std::vector<BootLabel> &lines) {
    const auto *base = bytes_.data();
    if (!base[12] || !word(base + 24))
        return {};
    if (word(base + 24) > 2 || word(base + 20) != 0)
        throw Error("Unsupported boot error panel");
    const auto x = int32_t(word(base + 4)), y = int32_t(word(base + 8));
    // 100F5300 and 100F4C30 position children 0, 1 and 2 relative to
    // the panel, then submit them at the parent's level, above its sprite.
    for (unsigned i = 0; i < 3; ++i) {
        auto *child = bytes_.data() + 32 + i * stride;
        const int32_t left = x + dialog.offsets[i][0], top = y + dialog.offsets[i][1];
        put(child + 1052, uint32_t(left));
        put(child + 1056, uint32_t(top));
        put(child + 16, word(base + 16));
        put(child + 1080, 0x3f800000);
        if (child[12])
            lines.push_back({left, top, 0xffffffff, text_[i]});
    }
    return {dialog.sprite, x, y, word(base + 16) + 1};
}
namespace {
uint32_t serviceErrorRow(uint32_t code) {
    // 100F4EA0 leaves gaps at 2001, 2010 and 2011.
    constexpr uint32_t codes[] = {2000,2002,2003,2004,2005,2006,2007,2008,2009,
                                  2012,2013,2014,2015,2016,2017,2018,2019,2020};
    const auto it = std::find(std::begin(codes),std::end(codes),code);
    return it == std::end(codes) ? 0u : 7u+unsigned(it-std::begin(codes));
}
} // namespace
BootPanel OriginalErrorStatus::devicePanel(const OriginalBootText &text,uint32_t row,bool alternate,
        const Decode &decode,std::vector<BootLabel> &lines) {
    if (row < 4 || row > 6) throw Error("Invalid boot device dialog");
    // 100F4E60/50/40 all pass zero to the numbered text formatter.
    return drawPanel(text.device[row-4],row,0,alternate,false,1.f,decode,lines);
}
BootPanel OriginalErrorStatus::servicePanel(const OriginalBootText &text,uint32_t code,int32_t detail,
        bool waiting,bool alternate,bool mode3,float alpha,const Decode &decode,std::vector<BootLabel> &lines) {
    // 100C6770 selects row 25 directly and retains the last notice for an unmapped code.
    const auto selected = waiting ? 25u : serviceErrorRow(code);
    const auto row = selected ? selected : word(bytes_.data()+24);
    if (row < 7 || row > 25) return {};
    return drawPanel(text.service[row-7],row,detail,alternate,mode3,alpha,decode,lines);
}
BootPanel OriginalErrorStatus::drawPanel(const OriginalBootText::ServiceDialog &item,uint32_t row,
        int32_t detail,bool alternate,bool mode3,float alpha,const Decode &decode,std::vector<BootLabel> &lines) {
    if (!bytes_[12]) return {};
    const auto previous = word(bytes_.data()+24);
    if (item.base.sprite.empty() || !decode)
        throw Error(row < 7 ? "Missing boot device dialog" : "Missing service dialog");
    if (row != previous) {
        std::string number;
        if (row != 25) {
            auto digits = std::to_string(detail);
            if (digits.size() < 4) digits.insert(detail < 0 ? 1 : 0,4-digits.size(),'0');
            number = item.base.number+digits;
        }
        text_ = {item.base.title[alternate],number,item.base.description[alternate]};
        footer_ = {item.footer[0][alternate],item.footer[1][alternate]};
        for (unsigned i : {0,1,2,8,9}) {
            const auto &line = i < 3 ? text_[i] : footer_[i-8];
            const auto wide = line.empty() ? std::u16string{} : decode(line);
            if (wide.size() >= 512 || (!line.empty() && wide.empty())) throw Error("Invalid service text");
            std::memcpy(bytes_.data()+32+i*stride+28,wide.c_str(),(wide.size()+1)*2);
        }
        put(bytes_.data()+20,uint32_t(row == 25));
        put(bytes_.data()+24,row);
    }
    const auto x = int32_t(word(bytes_.data()+4)), y = int32_t(word(bytes_.data()+8));
    const auto level = word(bytes_.data()+16);
    const auto opacity = uint8_t(std::clamp(alpha,0.f,1.f)*255.f);
    for (unsigned i : {0,1,2,8,9}) {
        if ((row == 25 && i == 1) || (i == 9 && !mode3)) continue;
        const auto &line = i < 3 ? text_[i] : footer_[i-8];
        if (line.empty()) continue;
        const auto &offset = i < 3 ? item.base.offsets[i] : item.footerOffsets[i-8];
        const auto left = x+offset[0],top = y+offset[1]+(i == 9 && !footer_[0].empty() ? 22 : 0);
        auto *child = bytes_.data()+32+i*stride;
        put(child+1052,uint32_t(left));
        put(child+1056,uint32_t(top));
        put(child+16,level);
        std::memcpy(child+1080,&alpha,4);
        if (child[12]) lines.push_back({left,top,0xffffffu|(uint32_t(opacity)<<24),line});
    }
    return {item.base.sprite,x,y,level+1,opacity};
}
void OriginalFrameClock::reset(uint64_t counterFrequency) {
    if (!uint32_t(counterFrequency))
        throw Error("Invalid game performance counter frequency");
    *this = {};
    frequency = counterFrequency;
}
void OriginalFrameClock::sample(uint64_t counter) {
    if (!uint32_t(frequency))
        throw Error("Game performance counter not initialized");
    // 10067CB0 takes only the low DWORD of the unsigned difference and of
    // the frequency, then writes the ring at 12478F00 + 8 * previous index.
    seconds[index] = double(uint32_t(counter - previous)) / double(uint32_t(frequency));
    previous = counter;
    index = (index + 1) % 30;
    ++samples;
}
std::string OriginalProcesses::PostCaution::categoryImage(unsigned category) {
    // 100AC9D0 indexes seven contiguous families in the selection package.
    if (category == 36) return "shibori_bt_mylist";
    constexpr unsigned start[] = {0,15,22,29,34,37,43};
    constexpr const char *names[] = {"level","genre","rank","clear","music","ver"};
    for (unsigned i = 0; i < std::size(names); ++i) {
        if (category >= start[i+1]) continue;
        const auto number = category-start[i];
        return std::string("shibori_bt_")+names[i]+(number < 10 ? "_0" : "_")+std::to_string(number);
    }
    throw Error("Invalid music category");
}
std::string OriginalProcesses::PostCaution::difficultyImage(unsigned part,unsigned difficulty) {
    constexpr const char *prefix[] = {"main_mj_base_","main_dif_","main_kazari_ball_","main_kazari_ball_"};
    constexpr const char *suffix[] = {"b","m","h","wh"};
    if (part >= 4 || difficulty >= 4) throw Error("Invalid music difficulty image");
    return std::string(prefix[part])+suffix[difficulty];
}
std::string OriginalProcesses::PostCaution::bpmImage(int tempo,unsigned place) {
    constexpr int scale[] = {1,10,100};
    if (tempo < 0 || place >= 3) throw Error("Invalid music tempo digit");
    return "bpm_as_0"+std::to_string(tempo/scale[place]%10);
}

void OriginalProcesses::PostCaution::Preview::update(AvsArenaSpan owner,State &s) const {
    // 1011D4C0. The row pointer is represented by a one-based catalog index.
    if (!owner.data || owner.size < 24) throw Error("Missing preview owner");
    auto *p = owner.data;
    if (word(p+8) == 1) {
        if (!busy || !request || !play || !stop) throw Error("Missing preview services");
        if (!busy()) {
            s.queued = 0;
            s.stopping = true;
            put(p+12,0);
            put(p+16,0);
            p[21] = 1;
            put(p+8,2);
        }
    } else if (word(p+8) == 2) {
        const auto ticks = word(p+12);
        put(p+12,ticks+1);
        if (ticks > 6) {
            if (p[20] && word(p)) {
                if (word(p) > 945) throw Error("Invalid preview song");
                s.queued = word(p);
                s.stopping = false;
                put(p+4,s.queued-1);
                put(p,0);
            }
            put(p+8,0);
        }
    }
    if (p[21]) {
        put(p+16,word(p+16)+1);
        if (word(p+16) >= 600) {
            p[21] = 0;
            put(p+4,UINT32_MAX);
        }
    }
}
void OriginalProcesses::PostCaution::Preview::complete(State &s) const {
    // 1006BCE0 follows the process pass. A queued change or stop cancels
    // playback of a bank that finished loading on this same tick.
    if (s.loading) {
        if (busy()) return;
        if (!s.queued && !s.stopping) {
            if (play()) s.playing = s.loading;
            else s.failed = s.loading;
        }
        s.loading = 0;
        s.stopping = false;
        return;
    }
    if (s.stopping || s.queued) {
        stop();
        s.playing = 0;
        s.stopping = false;
    }
    if (s.queued) {
        s.failed = 0;
        if (request(s.queued-1)) s.loading = s.queued;
        else s.failed = s.queued;
        s.queued = 0;
    }
}
void OriginalProcesses::PostCaution::Preview::release(State &s) const {
    if (stop && (s.playing || s.loading || s.queued || s.stopping)) stop();
    s = {};
}

struct OriginalProcesses::Impl {
    struct Block {
        std::unique_ptr<uint8_t[]> data;
        uint32_t size;
    };
    std::deque<Block> blocks;
    Allocate allocate;
    OriginalProcessTable table;
    OriginalErrorStatus errors;
    std::array<BootCheck, 7> checks{};
    struct {
        OriginalErrorStatus::Decode decode;
        bool alternate = false, mode3 = false;
    } bootError;
    BootPanel panel;
    std::unique_ptr<OriginalProcessMail> router;
    std::unique_ptr<OriginalTestFlow> testFlow;
    std::unique_ptr<OriginalTestMain> testPage;
    std::unique_ptr<OriginalTestSound> testSound;
    std::unique_ptr<OriginalTestNetwork> testNetwork;
    std::unique_ptr<OriginalTestNetworkCheck> testNetworkCheck;
    std::unique_ptr<OriginalTestShopName> testShopName;
    std::array<char,25> shopNameEdit{};
    std::unique_ptr<OriginalTestBookkeeping> testBookkeeping;
    std::unique_ptr<OriginalTestClock> testClock;
    std::unique_ptr<OriginalTestGame> testGame;
    std::unique_ptr<OriginalTestSystemInfo> testSystemInfo;
    std::unique_ptr<OriginalTestDisplay> displayCheck;
    std::unique_ptr<FadeLayer> fade;
    uint32_t fadeBlock = emptyId;
    Scene4 *flow4 = nullptr;
    std::optional<ServiceNotice> notice;
    AppSelection *noticeSelection = nullptr;
    Application *noticeRuntime = nullptr;
    AppSelection *activeSelection = nullptr;
    // 1005BCB0 creates all five owners before calling virtual +4.
    std::array<uint32_t, 5> devices{};
    bool devicesActive = false;
    // 10062410 binds the contact table and input adapter to the touch owner.
    std::array<uint32_t,5> touchBlocks{};
    bool touchActive = false, tutorialMultiTouch = false;
    FieldGeometry touchField{};
    std::array<TouchEffect,15> effects{};
    void advanceEffects(bool enabled) {
        if (!enabled) {
            effects = {};
            return;
        }
        const auto *slots = at(touchBlocks[1], 4);
        // 10165740 updates existing movies before admitting new presses.
        for (auto &effect : effects) {
            if (!effect.active) continue;
            ++effect.elapsed;
            if (!effect.tracking) {
                effect.alpha = std::max(0.f, effect.alpha - 0.05f);
                if (!effect.alpha) effect = {};
                continue;
            }
            const uint8_t *found = nullptr;
            for (unsigned i = 0; i < 15; ++i) {
                const auto *s = slots + 64*i;
                if (s[0] && word(s+4) == effect.contact) {
                    found = s;
                    break;
                }
            }
            if (found) {
                effect.x = int32_t(word(found+24));
                effect.y = int32_t(word(found+28));
            } else {
                effect.tracking = false;
                effect.contact = UINT32_MAX;
            }
            // 10165A00 performs one last growth step on loss of contact.
            effect.alpha = std::min(1.f, effect.alpha + 0.2f);
            effect.scale = std::min(1.f, effect.scale + 0.2f);
        }
        unsigned admitted = 0;
        for (unsigned i = 0; i < 15 && admitted < 10; ++i) {
            const auto *s = slots + 64*i;
            if (!s[0] || !(s[32] & 1) || s[56]) continue;
            auto free = std::find_if(effects.begin(), effects.end(),
                                     [](const auto &e) { return !e.active; });
            if (free == effects.end()) break;
            *free = {word(s+4), int32_t(word(s+8)), int32_t(word(s+12)), 0.f, 0.3f, true, true};
            ++admitted;
        }
    }
    void releaseTouch() {
        if (!touchActive) return;
        effects = {};
        for (auto i = touchBlocks.rbegin(); i != touchBlocks.rend(); ++i) release(*i);
        touchActive = false;
    }
    uint32_t nextTouchId = 0;
    // 10020540 ages all ten entries, including unused ones.
    static void ageTouches(uint8_t *owner) {
        for (unsigned i = 0; i < 10; ++i) {
            auto *entry = owner + 16*i;
            const auto age = word(entry+8) + 1;
            if (age > 30) std::memset(entry, 0, 16);
            else put(entry+8, age);
        }
    }
    static void rememberTouch(uint8_t *owner, uint32_t x, uint32_t y, uint32_t id) {
        const auto index = (word(owner+160)+1) % 10;
        put(owner+160, index);
        auto *entry = owner + 16*index;
        put(entry, x);
        put(entry+4, y);
        put(entry+8, 0);
        put(entry+12, id);
    }
    // 10061770 examines existing holds and earlier presses in this pass.
    bool suppressTouch(const uint8_t *slots, uint32_t x, uint32_t y) const {
        const auto &field = touchField;
        for (unsigned j = 0; j < 15; ++j) {
            const auto *s = slots + 64*j;
            if (!s[0]) continue;
            if (s[32] & 2) {
                const auto heldY = int32_t(word(s+28));
                if (word(s+36) >= 2 && std::abs(int64_t(word(s+24)) - x) < 40 &&
                    (heldY <= field.y(1) || heldY >= field.y(0))) return true;
            } else if ((s[32] & 1) && word(s+8) == x &&
                       std::abs(int64_t(word(s+12)) - y) < 40) return true;
        }
        return false;
    }
    void trackMultiple(CabinetControls::Contacts &contacts, uint8_t *current,
                       const std::array<size_t, 15> &sources) {
        auto *slots = at(touchBlocks[1], 4);
        auto *owner = at(touchBlocks[0]);
        const auto input = contacts;
        contacts = {};
        const auto count = word(current);
        auto *used = current + 0xcc;
        const auto point = [&](unsigned i, unsigned axis) { return word(current+4+8*i+axis); };
        std::array<TouchPoint,15> points{};
        if (count > points.size()) throw Error("Too many cabinet contacts");
        for (unsigned i = 0; i < count; ++i)
            points[i] = {int32_t(point(i,0)),int32_t(point(i,4))};
        // 10061520 scans the current calibrated sample at owner +220.
        // Neither the +424 marks nor the slot allocation restrict this query.
        if (info.supplementalTouch) {
            tutorialTouch.supplemental.assign(points.begin(),points.begin()+count);
            info.supplementalPoints = count;
        }
        const auto filtered = TouchInputConfig::stage(touchField).nearLineMask(points.data(),count);
        for (unsigned i = 0; i < count; ++i) used[i] = uint8_t((filtered >> i) & 1u);
        // 100619D0 retires last frame's releases before matching.
        for (unsigned j = 0; j < contacts.size(); ++j) {
            auto *s = slots + 64*j;
            if (s[0] && (s[32] & 4)) {
                std::memset(s, 0, 64);
                put(s+4, UINT32_MAX);
                put(s+32, 255);
                put(s+40, 1);
                put(s+60, 0xbf800000);
            }
            s[53] = s[54] = s[55] = 0;
        }
        // 10061E50 chooses a global minimum, scanning slots first on ties.
        // Only a matched column is removed from the distance table. The
        // pre-existing flags at owner +424 affect allocation in 10061810.
        uint32_t matched = 0;
        for (;;) {
            float best = float(word(owner + 0x428));
            uint8_t *match = nullptr;
            unsigned index = 0;
            for (unsigned j = 0; j < contacts.size(); ++j) {
                auto *s = slots + 64*j;
                if (!s[0] || s[55] || !(s[32] & 3)) continue;
                for (unsigned i = 0; i < count; ++i) {
                    if (matched & (1u << i)) continue;
                    const auto dx = int32_t(word(s+24) - point(i,0));
                    const auto dy = int32_t(word(s+28) - point(i,4));
                    const float distance = std::sqrt(float(double(dx)*dx + double(dy)*dy));
                    float limit = -1;
                    std::memcpy(&limit,s+60,4);
                    if (distance < best && (limit < 0 || limit > distance)) {
                        best = distance;
                        match = s;
                        index = i;
                    }
                }
            }
            if (!match) break;
            auto *s = match;
            matched |= 1u << index;
            used[index] = 1;
            if (input[sources[index]].claimed) s[56] = 1;
            const auto x = point(index,0), y = point(index,4);
            const bool stationary = word(s+24) == x && word(s+28) == y;
            put(s+44, stationary ? word(s+44)+1 : 0);
            std::memcpy(s+16, s+24, 8);
            put(s+24, x);
            put(s+28, y);
            const auto dx = x - word(s+8), dy = y - word(s+12);
            if (int32_t(dx*dx + dy*dy) >= 400) s[52] = 1;
            put(s+32, 2);
            put(s+36, word(s+36)+1);
            put(s+40, 1);
            put(s+48, word(s+48)+1);
            s[55] = 1;
        }
        for (unsigned j = 0; j < contacts.size(); ++j) {
            auto *s = slots + 64*j;
            if (s[0] && !s[55]) {
                put(s+32, 4);
                put(s+48, word(s+48)+1);
                s[55] = 1;
            }
        }
        const auto unmatched = std::count(used, used + count, 0);
        // 10061810 assigns new points to the first vacant record.
        for (unsigned i = 0; i < count; ++i) {
            if (used[i]) continue;
            const bool suppressed = unmatched >= 3 && suppressTouch(slots, point(i,0), point(i,4));
            const auto id = nextTouchId;
            nextTouchId = id == INT32_MAX ? 0 : id+1;
            for (unsigned j = 0; j < contacts.size(); ++j) {
                auto *s = slots + 64*j;
                if (s[0]) continue;
                s[0] = s[55] = 1;
                s[56] = suppressed || input[sources[i]].claimed;
                put(s+4, id);
                for (unsigned k : {8u,16u,24u}) {
                    put(s+k, point(i,0));
                    put(s+k+4, point(i,4));
                }
                put(s+32, 1);
                put(s+48, 1);
                break;
            }
            rememberTouch(owner, point(i,0), point(i,4), id);
            used[i] = 1;
        }
        for (unsigned j = 0; j < contacts.size(); ++j) {
            auto *s = slots + 64*j;
            if (!s[0] || !(s[32] & 3)) continue;
            auto &out = contacts[j];
            out.id = word(s+4);
            out.active = true;
            out.pressed = s[32] == 1;
            out.x = int32_t(word(s+24));
            out.y = int32_t(word(s+28));
            out.claimed = s[56] != 0;
        }
    }
    void sampleTouch(CabinetControls::Contacts &contacts, bool multi = false) {
        put(at(touchBlocks[0], 0x424), multi ? 1 : 0);
        put(at(touchBlocks[0], 0x428), multi ? 70 : 2720);
        // 100623A0 preserves the preceding 25-point sample before 100611A0.
        auto *current = at(touchBlocks[0], 0xdc);
        std::memcpy(current + 0x118, current, 0x118);
        std::memset(current, 0, 0x118);
        // CabinetControls already supplied one synchronized snapshot. Encode
        // panel axes once, without a second polling thread or hardware handle.
        auto *sample = at(touchBlocks[3], 0x6b0);
        uint32_t count = 0;
        for (const auto &point : contacts) {
            if (!point.active) continue;
            put(sample + 4 + count * 8, 1360u - uint32_t(point.y));
            put(sample + 8 + count * 8, uint32_t(point.x));
            ++count;
        }
        put(sample, count);
        auto *input = at(touchBlocks[2], 4);
        std::memcpy(input, sample, 0x3a0);
        const auto inPanel = [](uint32_t x) { return x - 10u <= 0x53c; };
        std::array<size_t, 15> sources{};
        size_t source = 0;
        uint32_t accepted = 0;
        for (uint32_t i = 0; i < word(input) && accepted < sources.size(); ++i) {
            while (source < contacts.size() && !contacts[source].active) ++source;
            const auto index = source++;
            const auto x = word(input + 8 + 8*i);
            if (!inPanel(x)) {
                contacts[index] = {};
                continue;
            }
            sources[accepted] = index;
            put(current + 4 + accepted*8, x);
            put(current + 8 + accepted*8, 1360u - word(input + 4 + 8*i));
            ++accepted;
        }
        put(current, accepted);
        // 100613C0 retains the first pre-selection point even on an empty frame.
        auto *first = at(touchBlocks[0], 0x30c);
        std::memset(first, 0, 0x118);
        put(first, 1);
        std::memcpy(first + 4, current + 4, 8);
        // 100623A0 preserves the uncalibrated first point, then 10061BB0
        // converts the current sample before either tracking mode runs.
        OriginalCabinetInput::Calibration calibration;
        std::memcpy(calibration.coefficients.data(),at(touchBlocks[0],164),16);
        for (unsigned i = 0; i < accepted; ++i) {
            auto &point = contacts[sources[i]];
            calibration.apply(point);
            put(current+4+8*i,uint32_t(point.x));
            put(current+8+8*i,uint32_t(point.y));
        }
        ageTouches(at(touchBlocks[0]));
        if (multi) {
            trackMultiple(contacts, current, sources);
            return;
        }
        if (accepted) {
            // 100621E0 compares against the previous filtered point.
            const auto *previous = current + 0x118;
            uint32_t selected = 0;
            if (word(previous)) {
                float best = 9999.f;
                for (uint32_t i = 0; i < accepted; ++i) {
                    const float dx = float(int32_t(word(current+4+8*i) - word(previous+4)));
                    const float dy = float(int32_t(word(current+8+8*i) - word(previous+8)));
                    const float distance = std::sqrt(float(double(dx)*dx + double(dy)*dy));
                    if (distance < best) {
                        selected = i;
                        best = distance;
                    }
                }
            }
            const auto point = contacts[sources[selected]];
            std::memset(current, 0, 0x118);
            put(current, 1);
            put(current + 4, uint32_t(point.x));
            put(current + 8, uint32_t(point.y));
            for (size_t i = 0; i < contacts.size(); ++i)
                if (i != sources[selected]) contacts[i] = {};
        }
        auto *slots = at(touchBlocks[1], 4);
        for (const auto &contact : contacts) {
            // The input range check belongs to the pre-calibration sample.
            const bool active = contact.active;
            if (active && (contact.pressed || !slots[0] || word(slots+4) != contact.id)) {
                put(slots + 8, uint32_t(contact.x));
                put(slots + 12, uint32_t(contact.y));
            }
            put(slots + 24, active ? uint32_t(contact.x) : 0);
            put(slots + 28, active ? uint32_t(contact.y) : 0);
            slots[0] = active;
            put(slots + 4, active ? contact.id : UINT32_MAX);
            put(slots + 32, active ? uint32_t(contact.pressed) : 255u);
            put(slots + 40, 1);
            slots[56] = active && contact.claimed;
            put(slots + 60, 0xbf800000);
            slots += 64;
        }
    }
    void startTouch(const std::array<int32_t,8> &v) {
        if (touchActive) throw Error("Duplicate touch owner");
        constexpr uint32_t sizes[] = {0x438,0x3c4,0x3a4,0xa60,4};
        size_t count = 0;
        try {
            for (; count < touchBlocks.size(); ++count) touchBlocks[count] = create(sizes[count]);
        } catch (...) {
            while (count) release(touchBlocks[--count]);
            throw;
        }
        touchActive = true;
        auto *owner = at(touchBlocks[0]);
        std::memcpy(owner + 180, v.data(), 32);
        const auto calibration = OriginalCabinetInput::Calibration::fromCabinet(v);
        std::memcpy(owner+164,calibration.coefficients.data(),16);
        put(owner + 1064, 2720);
        put(at(touchBlocks[1]), 0x10293efc);
        put(at(touchBlocks[2]), 0x10293ee8);
        link(touchBlocks[0], 212, touchBlocks[1]);
        link(touchBlocks[0], 216, touchBlocks[2]);
        // 10023AB0 / 10023C40 leave the physical handle invalid.
        link(touchBlocks[3], 0, touchBlocks[4]);
        put(at(touchBlocks[4]), UINT32_MAX);
        put(at(touchBlocks[3], 0xa50), 1360);
        put(at(touchBlocks[3], 0xa54), 768);
        CabinetControls::Contacts empty{};
        sampleTouch(empty);
        std::memset(owner, 0, 160); // No elapsed frame during construction.
    }
    void startDevices() {
        constexpr uint32_t sizes[] = {40, 20, 40, 8, 72};
        constexpr uint32_t tags[] = {0x102944b8, 0x102944e4, 0x10294568, 0x1029453c, 0x10294488};
        if (devicesActive) throw Error("Duplicate application device initialization");
        size_t allocated = 0;
        try {
            for (auto &device : devices) {
                device = create(sizes[allocated]);
                put(at(device), tags[allocated]);
                ++allocated;
            }
        } catch (...) {
            while (allocated) release(devices[--allocated]);
            throw;
        }
        auto *coin = at(devices[0]);
        auto *tower = at(devices[2]);
        auto *reader = at(devices[4]);
        coin[12] = 1;
        put(reader + 8, 4);
        put(reader + 64, 1);
        // 1005D060 and 1005CF00 with no physical driver. The coin
        // command is unavailable and no accounting records are changed.
        coin[4] = coin[37] = 1;
        coin[12] = 0;
        *at(devices[1], 4) = 1;
        tower[21] = tower[28] = 1;
        *at(devices[3], 4) = 1;
        reader[4] = reader[12] = 1;
        put(reader + 8, 0);
        devicesActive = true;
    }
    void sampleDevices(const OriginalCabinetInput::Frame &frame,Application *runtime) {
        if (!devicesActive) return;
        auto *switches = at(devices[1]);
        if (!switches[4]) return;
        // 1005C0D0 reads the three physical button bits only.
        put(switches + 8, OriginalCabinetInput::translate(frame.driver.pressed));
        put(switches + 12, OriginalCabinetInput::translate(frame.driver.held));
        put(switches + 16, OriginalCabinetInput::translate(frame.driver.repeated));
        if (runtime) {
            auto *coin = at(devices[0]);
            runtime->sampleCoin(coin,frame.coinPulse,(word(switches+8)&0x8000u)!=0);
            runtime->coinActive = coin[36] != 0;
            runtime->readerActive = *at(devices[4],16) != 0;
            runtime->panelPressed = frame.firstPanelPress().has_value();
            runtime->panelHeld = std::any_of(lastInput.contacts.begin(),lastInput.contacts.end(),
                [](const auto &p) { return p.active && !p.pressed && !p.claimed; });
        }
    }
    void releaseDevices() {
        if (!devicesActive) return;
        for (auto device : devices) release(device);
        devicesActive = false;
    }
    License::Pages licensePages;
    Logo *logo = nullptr;
    Logo *activeLogo = nullptr;
    AppSelection *logoSelection = nullptr;
    void startLogo(uint8_t *scene, uint8_t *seq, const AppServices &app) {
        auto *l = app.logo;
        if (!l || !l->tasks || !app.selection || !flow4 || !flow4->checkA5E60 ||
            !l->load || !l->bind || !l->visible || !l->fade || !l->prepare ||
            !l->finishWarning || !l->exit || !l->checkA5EF0 || !l->checkA5FF0 ||
            !l->checkA5FA0 || !l->advanceServices || !l->timeState || sceneTask)
            throw Error("Logo scene services unavailable");
        seq[4] = 0;
        if (!l->load(48)) throw Error("Logo package 48 unavailable");
        constexpr std::string_view names[] = {
            "warning_ja","warning_aa","warning_ka","konami","bemani_ja","bemani_aa",
            "bemani_ka","e_logo","rsa_ja","rsa_aa","rsa_ka"};
        for (unsigned i = 0; i < std::size(names); ++i)
            l->bind(i, i == 3 && l->variant == 3 ? "konami_50" : names[i], 17);
        put(scene + 88, 11);
        l->prepare();
        if (l->checkA5FA0()) {
            if (flow4->state == 2) flow4->state = 3;
            else flow4->flag13 = true;
            flow4->flag18 = true;
        }
        logo = l;
        logoSelection = app.selection;
        sceneTasks = l->tasks;
    }
    void stepLogo(uint8_t *scene, uint8_t *seq) {
        if (flow4->checkA5E60()) router->pop(14, seq, 20);
        const auto phase = word(scene + 44);
        if (phase == 5) router->pop(14, seq, 0);
        if (phase == 3) {
            const auto state = word(scene + 72), tick = word(scene + 76);
            const unsigned warning = logo->region == 2 ? 2 :
                (logo->region == 1 || logo->region == 3 ? 1 : 0);
            // 100C754C dispatches five groups of enter, hold and leave.
            if (state < 15) {
                const unsigned group = state / 3, part = state % 3;
                const unsigned layers[] = {warning, 3, 4 + warning, 7, 8 + warning};
                const auto layer = layers[group];
                const unsigned fadeTicks = group == 1 ? 20 : 30;
                const unsigned duration = part == 1 ? (group == 1 ? 200 : 180) : fadeTicks;
                if (!tick && part != 1) {
                    logo->fade(part == 0 ? 2 : 3, fadeTicks);
                    if (part == 0) {
                        if (group == 1) {
                            if (!logo->cueMovie) throw Error("Logo movie playback unavailable");
                            logo->cueMovie(layer, false);
                        }
                        logo->visible(layer, true);
                    }
                }
                bool advance = tick + 1 >= duration;
                if (group >= 2 && part == 1 && tick + 1 >= 30) {
                    if (const auto contact = lastInput.firstPanelPress()) {
                        info.lastContact = *contact;
                        advance = true;
                    }
                }
                if (advance) {
                    auto next = state + 1;
                    if (state == 3) logo->cueMovie(layer, true);
                    if (part == 2) {
                        if (state == 2) logo->finishWarning();
                        logo->visible(layer, false);
                        if (state == 5 && (logoSelection->mode != 3 || logoSelection->cabinet248 == 1))
                            next = 9;
                        if (state == 8) next = 12;
                        if (state == 11) next = 6;
                        if (state == 14) router->pop(14, seq, 0);
                    }
                    put(scene + 76, 0);
                    if (state != 14) put(scene + 72, next);
                } else put(scene + 76, tick + 1);
            }
        }
        if (logo->checkA5EF0()) router->pop(14, seq, 16);
        if (logo->checkA5FF0()) router->pop(14, seq, 21);
        logo->advanceServices();
        if (logo->timeState() == 3) router->pop(14, seq, 19);
        stepBaseScene(scene, seq);
    }
    NetworkUpdate *update13 = nullptr;
    AvsTasks *sceneTasks = nullptr;
    uint32_t sceneTask = 0;
    std::atomic<bool> sceneReady{false};

    // 100BEDD3..100BEF55. Allocate on the dispatcher after the worker
    // release fence so it never mutates the shared block directory.
    static void cardButton(uint8_t *p, bool movie) {
        put(p, movie ? 0x10294414 : 0x10294354);
        p[5] = p[12] = p[44] = 1;
        put(p+8,7);
        put(p+40,7);
        put(p+100,UINT32_MAX);
        if (movie) {
            put(p+0xc8,0x10293ecc);
            put(p+0xcc,0x3f800000);
            put(p+0xd4,0x3f800000);
            p[0xe4] = p[0x1e5] = p[0x1e6] = 1;
        }
    }
    void releaseCardFonts(uint32_t manager) {
        for (unsigned offset : {24u,4u}) {
            auto *pool = at(manager,offset);
            const auto token = word(pool+4);
            if (token) release((token >> 16)-1);
            std::memset(pool+4,0,16);
        }
    }
    void setupCardFonts(uint8_t *scene) {
        const auto manager = target(scene+0x104);
        if (!cardEntry->fonts) throw Error("Card font table unavailable");
        const auto &fonts = *cardEntry->fonts;
        const auto language = cardEntry->language;
        const auto &text = fonts.initial[language == 2];
        if (text.size() >= 512) throw Error("Card font text exceeds field");
        constexpr uint32_t stride = 0x4c0;
        constexpr float color[] = {100.f/255,53.f/255,11.f/255,1.f};
        releaseCardFonts(manager);
        try {
            for (unsigned i = 0; i < 2; ++i) {
                const auto field = 4 + 20*i;
                const unsigned count = i ? 40 : 15;
                const auto block = create(4 + count*stride);
                put(at(block),count);
                link(manager,field+4,block,4);
                link(manager,field+8,block,4);
                put(at(manager,field+16),count);
                for (unsigned j = 0; j < count; ++j) {
                    const auto base = 4 + stride*j;
                    auto *p = at(block,base);
                    put(p,0x102939c8);
                    p[12] = p[13] = 1;
                    put(p+16,21);
                    put(p+20,fonts.style(i,language));
                    put(p+24,5);
                    if (language <= 4) std::memcpy(p+28,text.data(),2*text.size());
                    for (unsigned offset : {0x424u,0x428u,0x4acu}) put(p+offset,0x3f800000);
                    std::memcpy(p+0x42c,color,sizeof(color));
                    put(p+0x458,4);
                    put(p+0x4a4,2);
                    p[0x4b0] = 1;
                    if (j+1 < count) link(block,base+0x4bc,block,base+stride);
                }
            }
        } catch (...) {
            releaseCardFonts(manager);
            throw;
        }
    }
    uint32_t takeCardText(uint32_t manager, unsigned index,
                          const std::array<std::u16string,2> &texts,
                          unsigned owner, const char *name, unsigned layout = 5) {
        if (index > 1) throw Error("Invalid card text pool");
        auto *pool = at(manager,4+20*index);
        const auto token = word(pool+8);
        if (!token) throw Error("Card text pool exhausted");
        auto *row = at((token>>16)-1,token&65535);
        put(pool+8,word(row+0x4bc));
        put(row+0x4bc,0);
        put(pool+12,word(pool+12)+1);
        const auto lang = cardEntry->language;
        const auto &text = texts[lang == 2];
        put(row+20,cardEntry->fonts->style(index,lang));
        put(row+24,layout);
        std::memset(row+28,0,1024);
        if (lang <= 4) std::memcpy(row+28,text.data(),2*std::min<size_t>(511,text.size()));
        put(row+0x45c,owner);
        std::memset(row+0x460,0,64);
        std::memcpy(row+0x460,name,std::min<size_t>(63,std::strlen(name)));
        return token;
    }
    static void attachCardButton(uint8_t *button, unsigned owner, const char *name,
                                 unsigned movie) {
        // 1005DEB0 with no global button manager (1005F9F0).
        button[4] = button[0x68] = 1;
        button[5] = 0;
        put(button+0x6c,owner);
        std::memcpy(button+0x70,name,std::min<size_t>(63,std::strlen(name))+1);
        put(button+0xc4,movie);
    }
    void setupCardIntro(uint8_t *scene) {
        const auto manager = target(scene+0x104), intro = target(scene+0x108);
        auto *p = at(intro);
        if (!cardEntry->bindIntro) throw Error("Missing card intro graphics");
        if (word(p+0x48)) throw Error("Duplicate card intro");
        const auto movies = create(12);
        uint32_t button = emptyId;
        try {
            button = create(0x1f0);
            cardButton(at(button),true);
            cardEntry->bindIntro();
        } catch (...) {
            if (button != emptyId) release(button);
            release(movies);
            throw;
        }
        link(intro,0x44,target(find(32)+12),0x90);
        link(intro,0x48,movies);
        put(p+0x4c,3);
        link(intro,0x50,button);
        // One-based native slot handles, never original function pointers.
        for (unsigned i = 0; i < 3; ++i) put(at(movies,i*4),i+1);
        attachCardButton(at(button),1,"bt_guest",3);
        for (unsigned i = 0; i < 2; ++i)
            put(p+0x5c+4*i,takeCardText(manager,i,cardEntry->fonts->intro[i],1,
                                       i ? "te_a_01" : "te_a_00"));
        link(intro,0x14,intro);
        put(p+0x18,0x10144280);
        p[13] = 0;
    }
    void setupNewCardMovies(uint8_t *scene) {
        // 10141320 through 101414E2, package 19 at base level 21.
        const auto menu = target(scene+0x10c);
        auto *p = at(menu);
        if (!cardEntry->bindNewMovies || !cardEntry->setNewMovieParam) throw Error("Missing new card graphics");
        if (word(p+0x48)) throw Error("Duplicate new card movies");
        link(menu,0x44,target(find(32)+12),0x90);
        constexpr unsigned count = CardEntry::newMovies.size();
        const auto slots = create(4*count);
        try {
            cardEntry->bindNewMovies();
            // 10141509..101415BC dispatch to 1002B580 in movie vtable 1018A294.
            for (unsigned i = 5; i < count; ++i) cardEntry->setNewMovieParam(i,0x80000001u);
        } catch (...) {
            release(slots);
            throw;
        }
        for (unsigned i = 0; i < count; ++i) put(at(slots,4*i),i+1);
        link(menu,0x48,slots);
        put(p+0x4c,count);

        // 101415BE..10141918. Owner handles are one-based, zero means unattached.
        struct Field { unsigned id, owner; const char *name; unsigned layout; };
        static constexpr Field fields[] = {
            {7,1,"te_c_00",5},{8,1,"te_c_01",9},{9,1,"te_c_02",5},
            {10,0,"",5},{10,0,"",5},{10,0,"",5},{10,0,"",5},
            {10,1,"te_c_03",1},{10,0,"",1},{12,2,"te_d_01",0},
            {17,3,"te_e_00",0},{18,3,"te_e_01",0},{19,3,"te_e_02",0},
            {21,3,"te_e_04",0},{20,3,"te_e_03",4}
        };
        const auto manager = target(scene+0x104);
        for (unsigned i = 0; i < std::size(fields); ++i) {
            const auto &f = fields[i];
            const auto &source = cardEntry->fonts->menu[f.id];
            const auto token = takeCardText(manager,source.pool,source.text,f.owner,f.name,f.layout);
            put(p+0x50+4*i,token);
            if (i == 7) put(at((token>>16)-1,token&65535)+0x458,2);
        }
    }
    void releaseNewCardButtons(uint8_t *menu) {
        for (unsigned i = 0; i < 6; ++i) {
            auto *field = menu+0x8c+4*i;
            if (word(field)) release(target(field));
            put(field,0);
        }
    }
    void setupNewCardButtons(uint8_t *scene) {
        const auto menu = target(scene+0x10c);
        // 1014191E builds six triples of parent slot, attachment name and movie slot.
        constexpr unsigned parents[] = {1,0,0,2,2,4};
        try {
            for (unsigned i = 0; i < std::size(parents); ++i) {
                const auto button = create(0x1f0);
                link(menu,0x8c+4*i,button);
                auto *p = at(button);
                cardButton(p,true);
                attachCardButton(p,parents[i]+1,CardEntry::newMovies[5+i].name,6+i);
                std::memcpy(p+0xe5,"touch",6);
            }
        } catch (...) {
            releaseNewCardButtons(at(menu));
            throw;
        }
    }
    void releaseCardKeypad(uint8_t *menu, unsigned offset) {
        if (!word(menu+offset)) return;
        const auto child = target(menu+offset);
        for (unsigned i = 0; i < 19; ++i) {
            auto *field = at(child,0x14+4*i);
            if (word(field)) release(target(field));
        }
        release(child);
        put(menu+offset,0);
    }
    void setupCardKeypad(uint8_t *scene, bool second) {
        // 1013D160, groups 0 and 1 at 10369F90 and 10369FDC. These are AFP bindings only.
        static constexpr const char *names[] = {
            "f_bt_00","f_bt_01","f_bt_02","f_bt_03","f_bt_04","f_bt_05",
            "f_bt_06","f_bt_07","f_bt_08","f_bt_09","f_bt_10",
            "f_passa_00","f_passa_01","f_passa_02","f_passa_03",
            "f_passb_00","f_passb_01","f_passb_02","f_passb_03"
        };
        const auto menu = target(scene+(second ? 0x110 : 0x10c));
        const unsigned offset = second ? 0x934 : 0x958;
        const auto child = create(0x64);
        link(menu,offset,child);
        auto *group = at(child);
        put(group,0x1028ee24);
        group[12] = group[13] = 1;
        put(group+0x60,second ? 0 : 1);
        try {
            for (unsigned i = 0; i < std::size(names); ++i) {
                const auto id = create(0xd8);
                link(child,0x14+4*i,id);
                auto *p = at(id);
                put(p,0x10293c64);
                p[12] = p[13] = 1;
                put(p+0x14,second ? 1 : 4); // cmp_h or cmp_f
                const char *name = second && i == 15 ? "f_passb_0" : names[i];
                std::memcpy(p+0x18,name,std::strlen(name)+1);
                put(p+0x84,UINT32_MAX);
                put(p+0x9c,0xbf800000);
                put(p+0xa0,0xbf800000);
                for (unsigned j = 0; j < 4; ++j) put(p+0xa4+4*j,0x3f800000);
                if (i == 10) std::memcpy(p+0x38,"f_bt_10",8);
                if (i > 10) std::memcpy(p+0x38,"f_pass",7);
            }
            group[13] = 0; // 1013D050 -> 10167130
        } catch (...) {
            releaseCardKeypad(at(menu),offset);
            throw;
        }
    }
    void setupCardLabel(uint32_t menu, bool second) {
        // 10141B06 / 1013CC03, standalone text outside the two pooled lists.
        const auto label = create(0x4bc);
        link(menu,second ? 0x944 : 0xac,label);
        auto *p = at(label);
        put(p,0x1029398c);
        p[12] = p[13] = p[0x4b0] = 1;
        put(p+16,21);
        put(p+20,10);
        put(p+24,5);
        for (unsigned offset : {0x424u,0x428u,0x438u,0x4acu}) put(p+offset,0x3f800000);
        if (second) {
            constexpr float rgb[] = {100.f/255,53.f/255,11.f/255};
            std::memcpy(p+0x42c,rgb,sizeof(rgb));
        }
        put(p+0x45c,second ? 1 : 4);
        std::memcpy(p+0x460,second ? "te_h_05" : "te_f_06",8);
    }
    void finishCardPanel(uint32_t menu, bool second) {
        auto *p = at(menu);
        auto *input = p+(second ? 0x8c : 0xb0);
        auto bindKeys = [&] {
            // 10008390 calls 1005E490 on embedded controls, without a movie button tail.
            std::memset(input,0,0x14);
            std::memset(input+0x880,0,0x28);
            for (unsigned i = 0; i < 11; ++i) {
                auto *key = input+0x14+0xc4*i;
                key[4] = key[0x68] = 1;
                put(key+0x6c,second ? 1 : 4);
                char name[] = "f_bt_00";
                name[5] += i/10;
                name[6] += i%10;
                std::memcpy(key+0x70,name,sizeof(name));
                put(key+0xb0,0);
                put(key+0xb4,0);
            }
        };
        if (!second) bindKeys();
        if (!cardEntry->hideMenuObject) throw Error("Missing card panel visibility");
        auto hide = [&](unsigned slot, char panel, unsigned count) {
            char name[] = "te_c_00";
            name[3] = panel;
            for (unsigned i = 0; i < count; ++i) {
                name[6] = char('0'+i);
                cardEntry->hideMenuObject(second,slot,name);
            }
        };
        if (second) {
            hide(1,'e',6); hide(0,'h',9); hide(2,'i',3);
            bindKeys();
        } else {
            hide(0,'c',4); hide(1,'d',7); hide(2,'e',6); hide(3,'f',10); hide(4,'g',5);
        }
        link(menu,0x14,menu);
        put(p+0x18,second ? 0x1013c0c0 : 0x10141130);
        std::memset(p+0x1c,0,0x28);
        p[0x31] = 1;
        if (second) {
            const auto group = target(p+0x934);
            for (unsigned i = 0; i < 8; ++i)
                *at(target(at(group,0x40+4*i)),12) = 0;
        }
        p[13] = 0;
    }
    void setupSecondCardPanel(uint8_t *scene) {
        // 1013C610, reached through 100BFB46.
        const auto menu = target(scene+0x110);
        auto *p = at(menu);
        link(menu,0x44,target(find(32)+12),0x90);
        if (!cardEntry->bindSecondMovies) throw Error("Missing second card graphics");
        const auto slots = create(24);
        try {
            cardEntry->bindSecondMovies();
        } catch (...) {
            release(slots);
            throw;
        }
        link(menu,0x48,slots);
        put(p+0x4c,6);
        for (unsigned i = 0; i < 6; ++i) put(at(slots,4*i),i+1);
        struct Field { unsigned id, owner; const char *name; unsigned layout; };
        static constexpr Field fields[] = {
            {40,1,"te_h_00",5},{33,1,"te_h_01",5},{13,1,"te_h_04",5},
            {15,1,"te_h_07",5},{16,1,"te_h_08",5},{43,3,"te_i_00",5},
            {35,1,"te_h_06",1},{17,2,"te_e_00",0},{18,2,"te_e_01",0},
            {19,2,"te_e_02",0},{21,2,"te_e_04",0},{23,3,"te_i_01",0},{20,2,"te_e_03",4}
        };
        for (unsigned i = 0; i < std::size(fields); ++i) {
            const auto &f = fields[i];
            const auto &source = cardEntry->fonts->menu[f.id];
            put(p+0x50+4*i,takeCardText(target(scene+0x104),source.pool,source.text,
                                       f.owner,f.name,f.layout));
        }
        for (unsigned i = 0; i < 3; ++i) {
            const auto button = create(0x1f0);
            link(menu,0x938+4*i,button);
            auto *b = at(button);
            cardButton(b,true);
            attachCardButton(b,i ? 2 : 1,CardEntry::secondMovies[3+i].name,4+i);
            std::memcpy(b+0xe5,"touch",6);
        }
        setupCardKeypad(scene,true);
        setupCardLabel(menu,true);
        finishCardPanel(menu,true);
    }
    void releaseNameEntry(uint8_t *owner) {
        if (!word(owner+0x50)) return;
        const auto child = target(owner+0x50);
        auto *p = at(child);
        auto drop = [&](unsigned offset) {
            if (word(p+offset)) release(target(p+offset));
        };
        for (unsigned i = 0; i < 60; ++i) {
            drop(0x28c+4*i);
            drop(0x19c+4*i);
            drop(0xa8+4*i);
        }
        for (unsigned offset = 0x5c; offset < 0xa8; offset += 4) drop(offset);
        if (word(p+0x58)) {
            auto *effect = at(target(p+0x58));
            if (word(effect+0x18)) release(target(effect+0x18));
            drop(0x58);
        }
        drop(0x50);
        drop(0x48);
        release(child);
        put(owner+0x50,0);
    }
    void setupNameEntry(uint8_t *scene) {
        // 1013F5D0 -> 10142740 -> 101434D0.
        if (!cardEntry->bindNameMovies) throw Error("Missing name entry graphics");
        const auto owner = target(scene+0x114);
        const auto context = target(find(32)+12);
        link(owner,0x44,context,0x90);
        const auto child = create(0x3a8);
        link(owner,0x50,child);
        auto *p = at(child);
        put(p,0x1028ecb4);
        p[12] = p[13] = p[0x31] = 1;
        link(child,0x44,context,0x90);
        put(p+0x39c,cardEntry->region ? 2 : 0);
        auto add = [&](unsigned offset, unsigned size) {
            const auto id = create(size);
            link(child,offset,id);
            return id;
        };
        try {
            for (unsigned off : {0x48u,0x50u}) {
                const unsigned count = off == 0x48 ? 7 : 60;
                const auto table = add(off,4*count);
                put(p+off+4,count);
                for (unsigned i = 0; i < count; ++i) put(at(table,4*i),i+1);
            }
            cardEntry->bindNameMovies();
            const auto effect = add(0x58,0x5c);
            auto *e = at(effect);
            put(e,0x10293a5c);
            e[12] = e[13] = 1;
            put(e+0x14,6);
            constexpr char effectName[] = "bt_eff";
            const auto name = create(sizeof(effectName));
            link(effect,0x18,name);
            std::memcpy(at(name),effectName,sizeof(effectName));
            put(e+0x1c,7);
            put(e+0x48,UINT32_MAX);
            for (unsigned offset : {0x4c,0x50,0x54}) put(e+offset,0xbf800000);
            auto part = [&](unsigned offset, unsigned movie, const std::string &path,
                            const char *label = "") {
                auto *partData = at(add(offset,0xd8));
                put(partData,0x10293c64);
                partData[12] = partData[13] = 1;
                put(partData+0x14,movie);
                std::memcpy(partData+0x18,path.c_str(),path.size()+1);
                std::memcpy(partData+0x38,label,std::strlen(label)+1);
                put(partData+0x84,UINT32_MAX);
                put(partData+0x9c,0xbf800000);
                put(partData+0xa0,0xbf800000);
                for (unsigned i = 0; i < 4; ++i) put(partData+0xa4+4*i,0x3f800000);
                return partData;
            };
            part(0x5c,1,"as/title_sort","title_sort_00");
            for (unsigned i = 0; i < 4; ++i)
                part(0x60+4*i,1,"as/position_point_0"+std::to_string(i),"position_point_y");
            auto *confirm = part(0x70,6,"bt_deside","bt_deside");
            confirm[0xb4] = 1;
            put(confirm+16,1);
            for (unsigned i = 0; i < 8; ++i) {
                auto *glyph = part(0x74+4*i,1,"ok_as_0"+std::to_string(i));
                glyph[12] = 0; // 10142560 -> 10142240
                put(p+0x37c+4*i,UINT32_MAX);
            }
            auto button = [&](unsigned offset, unsigned movie, const char *path) {
                auto *b = at(add(offset,0x1f0));
                cardButton(b,true);
                attachCardButton(b,1,path,movie);
                std::memcpy(b+0xe5,"touch",6);
            };
            for (unsigned i = 0; i < 5; ++i)
                button(0x94+4*i,i+2,CardEntry::nameMovies[i+1].name);
            for (unsigned i = 0; i < 60; ++i) {
                char key[] = "as/bt_00";
                key[6] += i/10;
                key[7] += i%10;
                button(0xa8+4*i,i+1,key);
                part(0x28c+4*i,i+1,"bt_base");
                part(0x19c+4*i,i+1,"as");
            }
            const auto &text = cardEntry->fonts->menu[44];
            put(p+0x198,takeCardText(target(scene+0x104),0,text.text,1,"text"));
            link(child,0x14,child);
            put(p+0x18,0x10143170);
            p[13] = 0;
            link(owner,0x14,owner);
            put(at(owner,0x18),0x1013f510);
            *at(owner,13) = 0;
        } catch (...) {
            releaseNameEntry(at(owner));
            throw;
        }
    }
    void releaseMatchPanel(uint8_t *p, bool rival) {
        const unsigned effects = rival ? 0x50 : 0x80c;
        const unsigned labels = rival ? 0x60 : 0x81c;
        auto drop = [&](unsigned field) {
            if (word(p+field)) release(target(p+field));
            put(p+field,0);
        };
        for (unsigned i = 0; i < 4; ++i) {
            const unsigned field = effects+4*i;
            if (!word(p+field)) continue;
            auto *effect = at(target(p+field));
            if (word(effect+0x18)) release(target(effect+0x18));
            drop(field);
        }
        for (unsigned i = 0; i < (rival ? 2u : 4u); ++i) drop(labels+4*i);
        drop(rival ? 0x48 : 0x44);
        put(p+(rival ? 0x4c : 0x48),0);
    }
    void setupMatchPanel(uint8_t *scene, bool rival) {
        // 1013E020 and 1013D4F0 both reference package 25 at level 21.
        if (!cardEntry->bindMatchMovies) throw Error("Missing match graphics");
        const auto id = target(scene+(rival ? 0x120 : 0x11c));
        auto *p = at(id);
        link(id,rival ? 0x258 : 0x82c,target(find(32)+12),0x90);
        if (rival) put(p+16,21);
        else p[13] = 0;
        auto add = [&](unsigned field, unsigned size) {
            const auto block = create(size);
            link(id,field,block);
            return block;
        };
        try {
            const unsigned count = rival ? CardEntry::rivalMovies.size() : CardEntry::playerMovies.size();
            const unsigned table = rival ? 0x48 : 0x44;
            const auto slots = add(table,count*4);
            put(p+table+4,count);
            for (unsigned i = 0; i < count; ++i) put(at(slots,4*i),i+1);
            cardEntry->bindMatchMovies(rival);
            if (!rival) {
                constexpr const char *paths[] = {"bt_1p","bt_2p","bt_tuto","bt_notuto"};
                for (unsigned i = 0; i < 4; ++i) {
                    auto *button = p+0x4c+0x1f0*i;
                    attachCardButton(button,i < 2 ? 1 : 2,paths[i],3+i);
                    std::memcpy(button+0xe5,"touch",6);
                    button[12] = 0; // 1005ED10
                }
            }
            struct Attachment { unsigned parent; const char *path; unsigned layer; };
            constexpr Attachment matching[] = {
                {1,"matching",2},{3,"bt_eff",4},{1,"kyotai_1p",5},{1,"kyotai_2p",6}
            };
            for (unsigned i = 0; i < 4; ++i) {
                const auto desc = rival ? matching[i] : Attachment{3+i,"bt_eff",7+i};
                const auto effect = add((rival ? 0x50 : 0x80c)+4*i,0x5c);
                auto *e = at(effect);
                put(e,0x10293a5c);
                e[12] = e[13] = 1;
                put(e+0x14,desc.parent);
                const auto bytes = std::strlen(desc.path)+1;
                const auto name = create(uint32_t(bytes));
                link(effect,0x18,name);
                std::memcpy(at(name),desc.path,bytes);
                put(e+0x1c,desc.layer);
                put(e+0x48,UINT32_MAX);
                for (unsigned off : {0x4c,0x50,0x54}) put(e+off,0xbf800000);
            }
            struct Label { unsigned movie; const char *path, *label; };
            constexpr Label labels[] = {
                {3,"bt_te_player","bt_player_1p"},{4,"bt_te_player","bt_player_2p"},
                {5,"bt_te_yes","bt_te_yes"},{6,"bt_te_no","bt_te_no"},
                {3,"bt_te_cancel","bt_te_cancel"},{1,"te_m_00","text_02"}
            };
            for (unsigned i = 0; i < (rival ? 2u : 4u); ++i) {
                const auto &desc = labels[(rival ? 4 : 0)+i];
                auto *part = at(add((rival ? 0x60 : 0x81c)+4*i,0xd8));
                put(part,0x10293c64);
                part[12] = part[13] = part[0xb4] = 1;
                put(part+16,rival ? 0 : 22);
                put(part+0x14,desc.movie);
                std::memcpy(part+0x18,desc.path,std::strlen(desc.path)+1);
                std::memcpy(part+0x38,desc.label,std::strlen(desc.label)+1);
                put(part+0x84,UINT32_MAX);
                put(part+0x9c,0xbf800000);
                put(part+0xa0,0xbf800000);
                for (unsigned j = 0; j < 4; ++j) put(part+0xa4+4*j,0x3f800000);
            }
            if (rival) {
                attachCardButton(p+0x68,1,"bt_cancel",3);
                p[0x68+0x2c] = 0;
            }
            link(id,0x14,id);
            put(p+0x18,rival ? 0x1013d2f0 : 0x1013dd70);
        } catch (...) {
            releaseMatchPanel(p,rival);
            throw;
        }
    }
    void releaseStartPanel(uint8_t *owner) {
        auto *p = owner+0x50;
        if (word(p+0x30)) {
            const auto head = target(p+0x30);
            auto node = target(at(head));
            while (node != head) {
                const auto next = target(at(node));
                release(node);
                node = next;
            }
            release(head);
            put(p+0x30,0);
            put(p+0x34,0);
        }
        auto drop = [&](unsigned field) {
            if (word(p+field)) release(target(p+field));
            put(p+field,0);
        };
        for (unsigned i = 0; i < 3; ++i) {
            const unsigned field = 0xbc+4*i;
            if (word(p+field)) {
                auto *effect = at(target(p+field));
                if (word(effect+0x18)) release(target(effect+0x18));
                drop(field);
            }
        }
        for (unsigned i = 0; i < 17; ++i) drop(0xc8+4*i);
        for (unsigned i = 0; i < 6; ++i) drop(0x78+4*i);
        drop(0x70);
        put(p+0x74,0);
    }
    void setupStartPanel(uint8_t *scene) {
        // 10147BF0 delegates to 10146720 on the embedded owner at +0x50.
        if (!cardEntry->bindStartMovies || !cardEntry->hideStartObject || !cardEntry->price)
            throw Error("Missing start panel services");
        const auto id = target(scene+0x118);
        const auto context = target(find(32)+12);
        const auto manager = target(scene+0x104);
        link(id,0x44,context,0x90);
        link(id,0x64,context,0x90);
        auto *p = at(id,0x50);
        auto add = [&](unsigned field,unsigned bytes) {
            const auto block = create(bytes);
            link(id,0x50+field,block);
            return block;
        };
        // Native allocation timing of the list sentinel is deferred until first use.
        const auto head = add(0x30,12);
        link(head,0,head);
        link(head,4,head);
        auto append = [&](uint32_t token) {
            const auto node = create(12);
            const auto tail = target(at(head,4));
            link(node,0,head);
            link(node,4,tail);
            put(at(node,8),token);
            link(tail,0,node);
            link(head,4,node);
            put(p+0x34,word(p+0x34)+1);
        };
        const auto slots = add(0x70,21*4);
        put(p+0x74,21);
        for (unsigned i = 0; i < 21; ++i) put(at(slots,4*i),i+1);
        cardEntry->bindStartMovies();
        for (unsigned i = 0; i < 3; ++i) {
            const auto effect = add(0xbc+4*i,0x5c);
            auto *e = at(effect);
            put(e,0x10293a5c);
            e[12] = e[13] = 1;
            put(e+0x14,7+i);
            constexpr char path[] = "start_bt_text";
            const auto name = create(sizeof(path));
            link(effect,0x18,name);
            std::memcpy(at(name),path,sizeof(path));
            put(e+0x48,UINT32_MAX);
            for (unsigned off : {0x4c,0x50,0x54}) put(e+off,0xbf800000);
            append(word(p+0xbc+4*i));
        }
        auto part = [&](unsigned i,unsigned movie,const char *path,const char *label) {
            const unsigned field = 0xc8+4*i;
            auto *q = at(add(field,0xd8));
            put(q,0x10293c64);
            q[12] = q[13] = 1;
            put(q+0x14,movie);
            std::memcpy(q+0x18,path,std::strlen(path)+1);
            std::memcpy(q+0x38,label,std::strlen(label)+1);
            put(q+0x84,UINT32_MAX);
            put(q+0x9c,0xbf800000);
            put(q+0xa0,0xbf800000);
            for (unsigned j = 0; j < 4; ++j) put(q+0xa4+4*j,0x3f800000);
            append(word(p+field));
        };
        part(0,1,"bg","bg_green");
        part(1,1,"paseli_logo","paseli_logo");
        for (unsigned i = 0; i < 2; ++i) {
            part(2+2*i,14+4*i,"start_coin_as_001","start_coin_as_01");
            part(3+2*i,14+4*i,"start_coin_as_010","start_coin_as_00");
        }
        part(6,2,"free_p","free_p");
        constexpr const char *digits[] = {"start_paseli_as_001","start_paseli_as_010",
                                         "start_paseli_as_100","start_paseli_as_1000"};
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < 4; ++j) part(7+5*i+j,10+i,digits[j],"");
            part(11+5*i,10+i,"start_bt_base","start_bt_base_01");
        }
        // Signed division and remainder also apply to EA3 errors (101470F8).
        for (unsigned i = 0; i < 2; ++i) {
            auto value = cardEntry->price(i ? "/eacoin/nstart" : "/eacoin/start");
            for (unsigned j = 0; j < 4; ++j,value /= 10) {
                auto *q = at(target(p+0xe4+20*i+4*j));
                if (j && value <= 0) {
                    q[12] = 0;
                    continue;
                }
                const auto digit = value%10;
                const auto label = std::string("start_paseli_as_")+(digit < 0 ? "" : "0")+std::to_string(digit);
                std::memcpy(q+0x38,label.c_str(),label.size()+1);
            }
        }
        *at(target(p+0xe0),12) = 0;
        struct Button { unsigned parent, movie; const char *path; };
        constexpr Button controls[] = {
            {20,21,"bt_cancel"},{2,7,"bt_start"},{3,8,"bt_paseli"},
            {3,9,"bt_start"},{4,10,"bt_paseli_00"},{4,11,"bt_paseli_01"}
        };
        for (unsigned i = 0; i < 6; ++i) {
            auto *b = at(add(0x78+4*i,0x1f0));
            cardButton(b,true);
            attachCardButton(b,controls[i].parent,controls[i].path,controls[i].movie);
            if (!i) std::memcpy(b+0xe5,"touch",6);
        }
        struct Text { unsigned movie,id,layout; const char *path; };
        constexpr Text texts[] = {
            {5,52,9,"te_i_00"},{3,56,9,"te_s_00"},{3,60,5,"te_s_02"},{3,59,5,"te_s_03"},
            {4,56,9,"te_s_00"},{4,74,6,"te_s_01"},{4,58,5,"te_s_02"},{4,57,5,"te_s_03"},
            {4,59,5,"te_s_04"},{6,56,9,"te_sta_00"}
        };
        for (unsigned i = 0; i < 10; ++i) {
            const auto &t = texts[i];
            const auto &source = cardEntry->fonts->menu[t.id];
            const auto token = takeCardText(manager,source.pool,source.text,t.movie,t.path,t.layout);
            put(p+0x90+4*i,token);
            append(token);
        }
        put(at((word(p+0xa4)>>16)-1,word(p+0xa4)&65535)+20,7);
        cardEntry->hideStartObject(4,"te_i_01");
        for (unsigned slot : {2,3})
            for (unsigned i = 0; i < 5; ++i)
                cardEntry->hideStartObject(slot,"te_s_0"+std::to_string(i));
        for (unsigned slot : {2,3}) cardEntry->hideStartObject(slot,"paseli_rogo");
        link(id,0x90,id,0x50);
        put(p+0x44,0x10145520);
        p[13] = 0;
        link(id,0x14,id);
        put(at(id,0x18),0x10147b20);
        *at(id,13) = 0;
    }
    void releaseCommonPanel(uint8_t *scene) {
        auto *p = scene+0x12c;
        for (unsigned field : {0x5c,0x7c}) {
            if (!word(p+field)) continue;
            const auto head = target(p+field);
            auto node = target(at(head));
            while (node != head) {
                const auto next = target(at(node));
                release(node);
                node = next;
            }
            release(head);
            put(p+field,0);
            put(p+field+4,0);
        }
        auto drop = [&](unsigned field) {
            if (word(p+field)) release(target(p+field));
            put(p+field,0);
        };
        for (unsigned off = 0x8c; off <= 0x1a0; off += 4) {
            if (!word(p+off)) continue;
            if (off < 0xcc) {
                auto *effect = at(target(p+off));
                if (word(effect+0x18)) release(target(effect+0x18));
            }
            drop(off);
        }
        for (unsigned i = 0; i < 4; ++i) drop(0x1b0+4*i);
        for (unsigned i = 0; i < 3; ++i) drop(0x1a4+4*i);
        for (unsigned off = 0x1c0; off < 0x290; off += 4) {
            if (!word(p+off)) continue;
            auto *number = at(target(p+off));
            for (unsigned j = 0; j < 10; ++j) {
                const auto *field = number+0x2c8+j*4;
                if (word(field)) release(target(field));
            }
            drop(off);
        }
        if (word(p+0x290)) {
            auto *grade = at(target(p+0x290));
            if (word(grade+0x14)) release(target(grade+0x14));
            drop(0x290);
        }
        drop(0x84);
        put(p+0x88,0);
    }
    // 100720A0 / 10072330. The common panel initializes every number to zero.
    void initCommonNumber(uint32_t id, unsigned movie, unsigned width, int spacing,
                          unsigned level, const std::string &path, const std::string &format,
                          bool pad, unsigned opacity, unsigned flags, int shift, bool selection = false) {
        auto *q = at(id);
        put(q,0x10293bcc);
        q[12] = q[13] = q[0x2f8] = q[0x314] = 1;
        put(q+0x10,level);
        put(q+0x14,movie);
        put(q+0x18,width);
        put(q+0x1c,uint32_t(-spacing));
        put(q+0x20,level);
        q[0x24] = pad;
        std::memcpy(q+0x25,path.c_str(),path.size()+1);
        if (format.size() < 4 || format.compare(format.size()-4,4,"%02d"))
            throw Error("Invalid common digit format");
        for (unsigned j = 0; j < 10; ++j) {
            const auto label = format.substr(0,format.size()-4)+"0"+std::to_string(j);
            std::memcpy(q+0x45+64*j,label.c_str(),label.size()+1);
        }
        put(q+0x2f4,100);
        put(q+0x2fc,0x10293ebc);
        put(q+0x308,1);
        put(q+0x30c,1);
        put(q+0x31c,opacity);
        put(q+0x320,shift);
        const auto alignment = flags & 3;
        const int origin = (alignment == 1 ? spacing/2 : alignment == 0 ? spacing : 0)*int(width-1);
        put(q+0x328,origin);
        put(q+0x32c,alignment);
        for (unsigned j = 0; j < 4; ++j) put(q+0x330+4*j,0x3f800000);
        for (unsigned j = 0; j < width; ++j) {
            const auto digit = selection ? selectAllocate(0xe4) : create(0xe4);
            link(id,0x2c8+4*j,digit);
            auto *d = at(digit);
            put(d,0x10293b5c);
            d[12] = !j || pad;
            d[13] = 1;
            put(d+16,level);
            put(d+20,movie);
            std::memcpy(d+0x18,q+0x25,32);
            std::memcpy(d+0x38,q+0x45,64);
            put(d+0x84,!j ? 100u : pad ? opacity : UINT32_MAX);
            put(d+0x94,uint32_t(origin+shift-int(j)*spacing));
            put(d+0x9c,0xbf800000);
            put(d+0xa0,0xbf800000);
            for (unsigned k = 0; k < 4; ++k) put(d+0xa4+4*k,0x3f800000);
        }
    }
    void setupCommonPanel(uint8_t *scene) {
        // 100BFB92 -> 10132190. The first argument is null for card entry.
        if (!cardEntry->bindCommonMovies) throw Error("Missing common panel graphics");
        const auto id = target(find(32)+12);
        auto *p = scene+0x12c;
        auto add = [&](unsigned field,unsigned bytes) {
            const auto block = create(bytes);
            link(id,0x12c+field,block);
            return block;
        };
        put(p+0x10,21);
        put(p+0x294,0);
        try {
            const auto slots = add(0x84,23*4);
            put(p+0x88,23);
            for (unsigned i = 0; i < 23; ++i) put(at(slots,4*i),i+1);
            cardEntry->bindCommonMovies();
            auto initList = [&](unsigned field) {
                const auto sentinel = add(field,12);
                link(sentinel,0,sentinel);
                link(sentinel,4,sentinel);
            };
            auto append = [&](unsigned field) {
                const unsigned list = field >= 0x210 && field < 0x290 ? 0x7c : 0x5c;
                const auto head = target(p+list);
                const auto node = create(12);
                const auto tail = target(at(head,4));
                link(node,0,head);
                link(node,4,tail);
                put(at(node,8),word(p+field));
                link(tail,0,node);
                link(head,4,node);
                put(p+list+4,word(p+list+4)+1);
            };
            initList(0x5c);
            // 10132850..10132CC1, one-based layer handles, zero means unbound.
            struct Attachment { unsigned parent; const char *name; unsigned layer; };
            constexpr Attachment attachments[] = {
                {16,"connect",0},
                {1,"characard",19},
                {1,"pastel",20},
                {20,"pastelcard",21},
                {2,"bt_eff",6},
                {3,"bt_eff",7},
                {1,"pastel_lvgauge",22},
                {1,"pastel_lvup",23},
                {1,"ranking_00",8},
                {1,"ranking_01",9},
                {1,"ranking_02",10},
                {1,"ranking_03",11},
                {1,"ranking_04",12},
                {1,"ranking_05",13},
                {1,"ranking_06",14},
                {1,"ranking_07",15},
            };
            for (unsigned i = 0; i < std::size(attachments); ++i) {
                const auto &a = attachments[i];
                const auto field = 0x8c+4*i;
                const auto effect = add(field,0x5c);
                auto *e = at(effect);
                put(e,0x10293a5c);
                e[12] = i != 7;
                e[13] = 1;
                put(e+0x14,a.parent);
                const auto bytes = uint32_t(std::strlen(a.name)+1);
                const auto name = create(bytes);
                link(effect,0x18,name);
                std::memcpy(at(name),a.name,bytes);
                put(e+0x1c,a.layer);
                put(e+0x48,UINT32_MAX);
                for (unsigned off : {0x4c,0x50,0x54}) put(e+off,0xbf800000);
                append(field);
            }
            // Registration order differs from field order for the two score groups.
            struct Part { unsigned field, parent; const char *path, *label; };
            constexpr Part parts[] = {
                {0xcc,1,"grade",""},
                {0xd0,1,"plus","result_as_plus"},
                {0xd4,1,"sp_01",""},
                {0xd8,19,"characard_s",""},
                {0xdc,1,"property",""},
                {0xe0,2,"bt_te_next","next_bt"},
                {0xe4,3,"bt_te_score","score_bt_text_00"},
                {0xe8,4,"bt_rank","bt_rank_on_00"},
                {0xec,5,"bt_rank","bt_rank_off_01"},
                {0xf0,1,"class",""},
                {0xf4,1,"sp_00",""},
                {0xf8,1,"sp_10",""},
                {0xfc,1,"sp_100",""},
                {0x100,1,"sp_1000",""},
                {0x104,1,"rank_00",""},
                {0x108,1,"rank_10",""},
                {0x10c,1,"level_00",""},
                {0x110,1,"level_10",""},
                {0x114,1,"hp_00",""},
                {0x118,1,"hp_10",""},
                {0x11c,1,"hp_100",""},
                {0x120,1,"hp_1000",""},
                {0x124,1,"hit_00",""},
                {0x128,1,"hit_10",""},
                {0x12c,1,"hit_100",""},
                {0x130,8,"ninnuki","score_card_ninnuki"},
                {0x134,9,"ninnuki","score_card_ninnuki"},
                {0x138,10,"ninnuki","score_card_ninnuki"},
                {0x13c,11,"ninnuki","score_card_ninnuki"},
                {0x140,12,"ninnuki","score_card_ninnuki"},
                {0x16c,13,"ninnuki","score_card_ninnuki"},
                {0x170,14,"ninnuki","score_card_ninnuki"},
                {0x174,15,"ninnuki","score_card_ninnuki"},
                {0x144,8,"card_title","bg_scorerank_all"},
                {0x148,9,"card_title","bg_scorerank_b"},
                {0x14c,10,"card_title","bg_scorerank_m"},
                {0x150,11,"card_title","bg_scorerank_h"},
                {0x154,12,"card_title","bg_scorerank_wh"},
                {0x178,13,"card_title","bg_rankquest_b"},
                {0x17c,14,"card_title","bg_rankquest_m"},
                {0x180,15,"card_title","bg_rankquest_h"},
                {0x158,8,"card_score_plus","scorerank_as_plus"},
                {0x15c,9,"card_score_plus","scorerank_as_plus"},
                {0x160,10,"card_score_plus","scorerank_as_plus"},
                {0x164,11,"card_score_plus","scorerank_as_plus"},
                {0x168,12,"card_score_plus","scorerank_as_plus"},
                {0x184,13,"card_score_plus","scorerank_as_plus"},
                {0x188,14,"card_score_plus","scorerank_as_plus"},
                {0x18c,15,"card_score_plus","scorerank_as_plus"},
                {0x190,21,"head",""},
                {0x194,21,"top",""},
                {0x198,21,"under",""},
                {0x19c,21,"arm_r",""},
                {0x1a0,21,"arm_l",""},
            };
            for (const auto &part : parts) {
                auto *q = at(add(part.field,0xd8));
                put(q,0x10293c64);
                q[12] = q[13] = 1;
                put(q+0x14,part.parent);
                std::memcpy(q+0x18,part.path,std::strlen(part.path)+1);
                std::memcpy(q+0x38,part.label,std::strlen(part.label)+1);
                put(q+0x84,UINT32_MAX);
                put(q+0x9c,0xbf800000);
                put(q+0xa0,0xbf800000);
                for (unsigned j = 0; j < 4; ++j) put(q+0xa4+4*j,0x3f800000);
                if (part.field == 0xd0) {
                    put(q+16,27);
                    q[0xb4] = 1;
                }
                if (part.field == 0xe0 || part.field == 0xe4) put(q+16,23);
                append(part.field);
            }
            constexpr const char *buttons[] = {
                "playdata_score_bt","playdata_next_bt","bt_rank_00","bt_rank_01"
            };
            for (unsigned i = 0; i < 4; ++i) {
                auto *b = at(add(0x1b0+4*i,0x1f0));
                cardButton(b,true);
                attachCardButton(b,1,buttons[i],2+i);
                b[0xe4] = i < 2;
                if (i < 2) std::memcpy(b+0xe5,"touch",6);
            }
            // 10134115: independent empty fields, using color 12479494.
            constexpr const char *names[] = {"name","torina","id"};
            constexpr float color[] = {100.f/255,53.f/255,11.f/255,1.f};
            for (unsigned i = 0; i < 3; ++i) {
                const auto field = 0x1a4+4*i;
                auto *label = at(add(field,0x4bc));
                put(label,0x102939c8);
                label[12] = label[13] = 1;
                put(label+16,27);
                put(label+20,10);
                put(label+24,5);
                for (unsigned off : {0x424u,0x428u,0x4acu}) put(label+off,0x3f800000);
                std::memcpy(label+0x42c,color,sizeof(color));
                put(label+0x45c,1);
                std::memcpy(label+0x460,names[i],std::strlen(names[i])+1);
                append(field);
            }
            auto number = [&](unsigned field,unsigned movie,unsigned width,int spacing,unsigned level,
                              const std::string &path,const std::string &format,bool pad,
                              unsigned opacity,unsigned flags,int shift = 0) {
                const auto block = add(field,0x384);
                initCommonNumber(block,movie,width,spacing,level,path,format,pad,opacity,flags,shift);
                append(field);
            };
            constexpr const char *prefix[] = {"b","m","h","wh","fcb","fcm","fch","fcwh"};
            for (unsigned i = 0; i < 16; ++i)
                number(0x1c0+4*i,1,3,14,27,std::string(prefix[i/2])+(i%2 ? "_r" : "_l"),
                       "result_as_f_%02d",true,30,i%2 ? 4 : 6);
            number(0x200,1,7,14,27,"score_0","result_as_f_%02d",false,0,5);
            number(0x204,1,5,14,27,"plus","result_as_f_%02d",false,0,5);
            number(0x208,1,2,23,26,"ranking_title_00","ranking_title_%02d",true,100,6);
            number(0x20c,1,2,23,26,"ranking_day_00","ranking_title_%02d",true,100,6);
            initList(0x7c);
            constexpr const char *ranks[] = {"all","b","m","h","wh","all","all","all"};
            for (unsigned i = 0; i < 8; ++i) {
                const unsigned base = i < 5 ? 0x210+4*i : 0x260+4*(i-5);
                const unsigned stride = i < 5 ? 20 : 12;
                number(base,8+i,7,15,26,"card_rank_nuki","ninnuki_as_%02d",false,25,6);
                number(base+stride,8+i,7,18,26,"card_rank",
                       std::string("scorerank_as_")+ranks[i]+"_%02d",false,25,6);
                number(base+2*stride,8+i,7,18,26,"card_score","scorerank_as_%02d",false,25,5);
                number(base+3*stride,8+i,5,18,26,"card_score_plus","scorerank_as_%02d",false,25,5,9);
            }
            const auto grade = add(0x290,0x68);
            auto *g = at(grade);
            put(g,0x1028f4d4);
            g[12] = g[13] = 1;
            put(g+16,27);
            put(g+0x1c,1);
            std::memcpy(g+0x20,"grade",6);
            const auto icons = create(20);
            link(grade,0x14,icons);
            put(g+0x18,5);
            for (unsigned i = 0; i < 5; ++i) put(at(icons,4*i),i+1);
            if (!cardEntry->bindCommonGrade) throw Error("Missing grade graphics");
            cardEntry->bindCommonGrade();
            put(g+0x64,1);
            append(0x290);
            link(id,0x12c+0x14,id,0x12c);
            put(p+0x18,0x100050e0);
            p[13] = 0;
        } catch (...) {
            releaseCommonPanel(scene);
            throw;
        }
    }
    void releaseCardObjects(uint8_t *scene) {
        releaseCommonPanel(scene);
        // 100BE8D0 releases the player-count and rival owners last.
        for (unsigned field : {0x118,0x114,0x110,0x10c,0x108,0x104,0x11c,0x120}) {
            if (!word(scene+field)) continue;
            if (field == 0x118) releaseStartPanel(at(target(scene+field)));
            if (field == 0x11c || field == 0x120)
                releaseMatchPanel(at(target(scene+field)),field == 0x120);
            if (field == 0x114) releaseNameEntry(at(target(scene+field)));
            if (field == 0x110) {
                auto *menu = at(target(scene+field));
                releaseCardKeypad(menu,0x934);
                for (unsigned offset : {0x944,0x938,0x93c,0x940,0x48})
                    if (word(menu+offset)) release(target(menu+offset));
            }
            if (field == 0x10c) {
                auto *menu = at(target(scene+field));
                releaseCardKeypad(menu,0x958);
                if (word(menu+0xac)) release(target(menu+0xac));
                releaseNewCardButtons(menu);
                if (word(menu+0x48)) release(target(menu+0x48));
            }
            if (field == 0x108) {
                auto *intro = at(target(scene+field));
                if (word(intro+0x50)) release(target(intro+0x50));
                if (word(intro+0x48)) release(target(intro+0x48));
            }
            if (field == 0x104) releaseCardFonts(target(scene+field));
            release(target(scene+field));
            put(scene+field,0);
        }
    }
    void createCardObjects(uint8_t *scene) {
        constexpr uint32_t sizes[] = {44,100,0x95c,0x94c,84,0x164,0x83c,0x260};
        constexpr uint32_t tags[] = {0x1028ec58,0x1028ec6c,0x1028ed04,0x1028ee6c,
                                     0x1028ed4c,0x1028ebc4,0x1028ed9c,0x1028ede4};
        const auto owner = target(find(32)+12);
        try {
            for (unsigned i = 0; i < std::size(tags); ++i) {
                const auto id = create(sizes[i]);
                link(owner,0x104+4*i,id);
                auto *p = at(id);
                put(p,tags[i]);
                if (!i) {
                    put(p+4,0x1028ec60);
                    put(p+24,0x1028ec60);
                    continue;
                }
                p[12] = p[13] = p[49] = 1;
                switch (i) {
                case 1: put(p+0x58,UINT32_MAX); break;
                case 2: case 3: {
                    put(p+(i == 2 ? 0xa8 : 0x88),UINT32_MAX);
                    auto *buttons = p+(i == 2 ? 0xb0 : 0x8c)+0x14;
                    for (unsigned j = 0; j < 11; ++j) cardButton(buttons+j*0xc4,false);
                    break;
                }
                case 4: put(p+0x4c,UINT32_MAX); break;
                case 5:
                    put(p+0x4c,UINT32_MAX);
                    put(p+0x50,0x1028ec0c);
                    p[0x5c] = p[0x5d] = p[0xad] = 1;
                    put(p+0x68,0x1028d6b4);
                    put(p+0x8c,UINT32_MAX);
                    break;
                case 6:
                    for (unsigned j = 0; j < 4; ++j) cardButton(p+0x4c+j*0x1f0,true);
                    put(p+0x834,1);
                    break;
                case 7: cardButton(p+0x68,true); break;
                }
            }
        } catch (...) {
            releaseCardObjects(scene);
            throw;
        }
    }
    CardEntry *cardEntry = nullptr;
    Title *title = nullptr;
    Title::StartButton startButton, guestButton;
    void enterCardServices(const AppServices &app) {
        if (app.overlays) {
            app.overlays->enterCard();
            if (app.overlays->menu && cardEntry->eventMode)
                app.overlays->menu->countdown = 99*60;
        }
        else if (find(71)) throw Error("Process 71 card overlays unavailable");
        auto *flow = flow4 ? flow4 : app.scene4;
        if (!flow) throw Error("Card flow owner unavailable");
        flow->flag18 = true;
        if (flow->state == 2) flow->state = 3;
        else flow->flag13 = true;
    }
    void openCardIntro(uint8_t *scene,const AppServices &app) {
        auto &card = *cardEntry;
        auto *intro = at(target(scene+0x108));
        if (!app.logo || !app.logo->timeState || !app.license || !app.license->checkA5DF0 ||
            !app.selection || !card.playIntroSound)
            throw Error("Card intro gates unavailable");
        card.playIntroSound();
        const auto time = app.logo->timeState();
        const auto &s = *app.selection;
        if (time == 2 || time == 3 || (s.mode == 3 && s.cabinet248 != 1) ||
            s.ownerState.value_or(0) || app.license->checkA5DF0() || !scene[0xeb]) {
            finishGuest(scene,intro);
            return;
        }
        put(intro+0x24,card.cardPresent || card.continuation[4] ? 0x10143eb0 : 0x10144280);
        intro[0x30] = 1;
        put(intro+0x2c,0);
        intro[13] = 1;
    }
    void finishGuest(uint8_t *scene,uint8_t *intro) {
        auto &card = *cardEntry;
        scene[0xea] = 1;
        card.bypassed = true;
        put(intro+0x58,5);
        intro[0x54] = 1;
        if (!card.skippedResult) throw Error("Card bypass result 100AFC30 unavailable");
        put(scene+0xf4,card.skippedResult());
    }
    void stepGuest(uint8_t *scene,uint8_t *intro,const AppServices &app) {
        auto &card = *cardEntry;
        auto *button = at(target(intro+0x50));
        auto *menu = app.overlays ? app.overlays->menu : nullptr;
        auto timer = [&](bool enabled) {
            if (card.timer) card.timer(enabled);
            if (menu) {
                menu->timerPending = !menu->ready;
                menu->timerEnabled = enabled && !card.eventMode;
            }
        };
        auto queue = [&](unsigned state) {
            put(intro+0x2c,state);
            intro[0x30] = 1;
        };
        const bool first = !word(intro+0x38);
        if (!card.introFinished || !card.introOut || !card.playCommand)
            throw Error("Card wait services unavailable");
        switch (word(intro+0x28)) {
        case 1: {
            // 101442F5 consumes the previous button update (10060D90).
            if (first) timer(true);
            const auto edge = word(button+0x28);
            if (menu && menu->ready && menu->timerEnabled && menu->countdown <= 0) {
                put(intro+0x58,1);
                intro[0x54] = 1;
                break;
            }
            if (!app.logo || !app.logo->checkA5FA0) throw Error("Card admission gate unavailable");
            if (app.logo->checkA5FA0() && card.cardPresent) {
                queue(2);
                card.playCommand(0x25a0);
            } else if (edge == 5 || edge == 6) {
                if (!card.beginGuest) throw Error("Guest request 100B1610 unavailable");
                card.beginGuest();
                card.playCommand(0x6470);
                card.introOut();
                timer(false);
                button[12] = 0;
                queue(3);
            }
            break;
        }
        case 2:
            if (first) {
                card.introOut();
                timer(false);
            }
            if (card.introFinished()) {
                put(intro+0x24,0x10143eb0);
                queue(0);
            }
            break;
        case 3:
            if (!app.selection) throw Error("Guest session owner unavailable");
            if (!app.selection->ownerState.value_or(0)) {
                if (!card.introFinished()) break;
                if (!card.guestStatus) throw Error("Guest request status 100B15A0 unavailable");
                const auto status = card.guestStatus();
                if (status == 3) break;
                if (status == 4) {
                    if (!card.guestResult) throw Error("Guest result 100B1580 unavailable");
                    put(scene+0xf0,card.guestResult());
                }
            }
            queue(4);
            break;
        case 4:
            if (card.introFinished()) finishGuest(scene,intro);
            break;
        default: throw Error("Unknown guest entry substate");
        }
    }
    void stepCardResume(uint8_t *scene,uint8_t *intro) {
        // 10143EB0 states 1..4. The session owner supplies the actual card.
        auto &card = *cardEntry;
        const auto tick = word(intro+0x38);
        auto queue = [&](unsigned state) {
            put(intro+0x2c,state);
            intro[0x30] = 1;
        };
        switch (word(intro+0x28)) {
        case 1:
            if (!tick) {
                if (!card.beginCard) throw Error("Card request 100B17F0 unavailable");
                if (!word(scene+0xb8) && card.cardPresent) put(scene+0xb8,card.sessionType);
                if (!scene[0x94] && card.cardPresent) {
                    if (card.sessionCard.size() > 16) throw Error("Card identifier exceeds field");
                    std::memset(scene+0x94,0,17);
                    if (!card.sessionCard.empty())
                        std::memcpy(scene+0x94,card.sessionCard.data(),card.sessionCard.size());
                }
                const auto *first = reinterpret_cast<const char *>(scene+0x94);
                const auto *end = std::find(first,first+17,'\0');
                if (end == first+17) throw Error("Unterminated card identifier");
                if (!card.beginCard(std::string_view(first,size_t(end-first)),word(scene+0xb8)))
                    queue(3);
                break;
            }
            if (!card.cardStatus) throw Error("Card status 100B1780 unavailable");
            switch (card.cardStatus()) {
            case 3: break;
            case 9:
                put(intro+0x58,2);
                queue(2);
                break;
            case 4: {
                if (!card.cardResult) throw Error("Card result 100B1720 unavailable");
                const auto result = card.cardResult();
                if (result.identifier.back()) throw Error("Unterminated card response");
                std::memcpy(scene+0xbc,result.identifier.data(),17);
                for (unsigned i = 0; i < 3; ++i) scene[0xe4+i] = result.flags[i];
                put(intro+0x58,3);
                queue(2);
                break;
            }
            default: queue(3); break;
            }
            break;
        case 2:
        case 3: {
            const bool error = word(intro+0x28) == 3;
            if (!tick) {
                const auto token = word(intro+0x5c);
                auto *row = at((token>>16)-1,token&65535);
                const auto &texts = error ? card.fonts->cardError : card.fonts->initial;
                const auto &text = texts[card.language == 2];
                std::memset(row+28,0,1024);
                if (card.language <= 4) std::memcpy(row+28,text.data(),2*std::min<size_t>(511,text.size()));
                put(row+20,card.fonts->style(0,card.language));
                put(row+24,5);
                if (error) put(intro+0x58,1);
                if (!card.playCommand) throw Error("Card result sound unavailable");
                card.playCommand(error ? 0x2640 : 0x25f0);
            }
            if (tick >= 30) {
                bool pressed = false;
                for (const auto &point : lastInput.contacts)
                    if (point.active && point.pressed && !point.claimed) {
                        info.lastContact = point.id;
                        pressed = true;
                        break;
                    }
                if (pressed || tick >= (error ? 180u : 90u)) queue(4);
            }
            break;
        }
        case 4:
            if (!card.introOut || !card.introFinished || !card.hideIntro)
                throw Error("Card result movie unavailable");
            if (!tick) card.introOut();
            if (card.introFinished()) {
                card.hideIntro();
                intro[0x54] = 1;
            }
            break;
        default: throw Error("Unknown card continuation state");
        }
    }
    void stepCardIntro(uint8_t *scene,uint8_t *intro,const AppServices &app) {
        if (!intro[13]) return;
        // 10143D30 -> 10008D60, pending callback and substate commit independently.
        if (word(intro+0x24)) {
            put(intro+0x1c,word(intro+0x18));
            put(intro+0x18,word(intro+0x24));
            put(intro+0x24,0);
            put(intro+0x34,0);
            put(intro+0x3c,0);
        }
        if (intro[0x30]) {
            put(intro+0x28,word(intro+0x2c));
            intro[0x30] = 0;
            put(intro+0x38,0);
            put(intro+0x40,0);
        }
        if (!intro[0x31]) return;
        auto &card = *cardEntry;
        const bool resume = word(intro+0x18) == 0x10143eb0;
        if (word(intro+0x28)) {
            if (resume) stepCardResume(scene,intro);
            else stepGuest(scene,intro,app);
        } else if (!word(intro+0x38)) {
            if (!card.cueIntro) throw Error("Card intro timeline unavailable");
            if (resume && card.timer) card.timer(false);
            card.cueIntro(resume ? 1 : 0);
            if (resume) {
                const auto token = word(intro+0x5c);
                auto *row = at((token>>16)-1,token&65535);
                put(row+0x45c,2);
                std::memcpy(row+0x460,"te_b_00",8);
                const auto &text = card.fonts->intro[2][card.language == 2];
                std::memset(row+28,0,1024);
                if (card.language <= 4) std::memcpy(row+28,text.data(),2*std::min<size_t>(511,text.size()));
                put(row+20,card.fonts->style(0,card.language));
                put(row+24,5);
            }
        }
        if (!word(intro+0x28) && !word(card.render.data+748)) {
            put(intro+0x2c,1);
            intro[0x30] = 1;
        }
        for (unsigned off : {0x34,0x38}) put(intro+off,word(intro+off)+1);
    }
    void bindCardSummary(uint8_t *scene) {
        auto &card = *cardEntry;
        if (!card.summary || !card.selectGrade || !card.showSummary)
            throw Error("Missing card summary providers");
        auto *p = scene+0x12c;
        p[13] = 0;
        p[0x29f] = !scene[0xea];
        const auto s = card.summary(p[0x29f] != 0);
        auto part = [&](unsigned field) { return at(target(p+field)); };
        auto label = [&](unsigned field,const std::string &name) {
            if (name.size() >= 64) throw Error("Invalid card summary label");
            auto *q = part(field);
            q[12] = 1;
            std::memset(q+0x38,0,64);
            std::memcpy(q+0x38,name.data(),name.size());
            q[0x89] = 0;
        };
        for (unsigned i = 0; i < 5; ++i) {
            put(p+0x2d4+4*i,s.previous[i]);
            put(p+0x2e8+4*i,s.current[i]);
        }
        put(p+0x2fc,s.rankingScore);
        p[0x300] = uint8_t(s.rankingIndex);
        put(p+0x304,uint32_t(s.eventValue));
        for (unsigned i = 0; i < 4; ++i) {
            put(p+0x2a4+4*i,s.charts[i]);
            put(p+0x2b4+4*i,s.cleared[i]);
            put(p+0x2c4+4*i,s.fullCombo[i]);
        }
        for (unsigned i = 0; i < 3; ++i) {
            auto *q = part(0x1a4+4*i);
            std::memset(q+28,0,1024);
            std::memcpy(q+28,s.labels[i].data(),2*std::min<size_t>(511,s.labels[i].size()));
            if (!i) std::memcpy(q+0x42c,s.color.data(),16);
        }
        label(0xcc,"grade_00");
        if (s.playerClass == -1) part(0xf0)[12] = 0;
        else label(0xf0,s.classKey());
        auto setNumber = [&](unsigned field,uint32_t value) {
            auto *n = part(field);
            unsigned capacity = 1;
            for (unsigned i = 0; i < word(n+24); ++i) capacity *= 10;
            const auto goal = std::min(capacity-1,unsigned(std::max(0,int32_t(value))));
            const auto current = word(n+0x300);
            const auto distance = std::max(current,goal)-std::min(current,goal);
            put(n+0x304,goal);
            put(n+0x308,std::max(1u,distance/10));
            if (distance) put(n+0x30c,distance < 10 ? uint32_t(1.0f/(float(distance)/10.f)) : 1);
            n[0x318] = 1;
        };
        const unsigned delta = unsigned(std::max(0,int32_t(s.current[0]-s.previous[0])));
        setNumber(0x200,s.current[0]);
        setNumber(0x204,delta);
        const unsigned width = unsigned(std::to_string(delta).size());
        auto *plus = part(0x204);
        if (width != word(plus+24) && width <= 9) {
            // 10072210 rebuilds the digit children after the target was clamped.
            const auto goal = word(plus+0x304);
            const auto step = word(plus+0x308), interval = word(plus+0x30c);
            for (unsigned i = 0; i < word(plus+24); ++i) {
                auto *field = plus+0x2c8+4*i;
                release(target(field));
                put(field,0);
            }
            initCommonNumber(target(p+0x204),1,width,14,27,"plus","result_as_f_%02d",false,0,5,0);
            put(plus+0x304,goal);
            put(plus+0x308,step);
            put(plus+0x30c,interval);
        }
        put(part(0xd0)+0x94,0u-7*(width+1));
        put(part(0xd0)+0x98,0);
        part(0xd0)[0xb4] = 1;
        for (unsigned i = 0; i < 4; ++i) {
            setNumber(0x1c4+8*i,s.charts[i]);
            setNumber(0x1e4+8*i,s.charts[i]);
            setNumber(0x1c0+8*i,s.cleared[i]);
            setNumber(0x1e0+8*i,s.fullCombo[i]);
        }
        auto *grade = part(0x290);
        const auto [icon,frame] = s.gradeSelection();
        put(grade+0x60,s.grade);
        put(grade+0x64,icon+1);
        card.selectGrade(icon,frame);
        auto digits = [&](unsigned start,unsigned count,unsigned value,const char *prefix,bool hide) {
            for (unsigned i = 0; i < count; ++i,value /= 10) {
                const unsigned off = start+4*i;
                if (hide || (i && !value)) part(off)[12] = 0;
                else label(off,prefix+panelSuffix(value%10));
            }
        };
        label(0xd4,"skill_ass_"+panelSuffix(s.skill%10));
        unsigned score = s.skill/10;
        for (unsigned i = 0; i < 4; ++i,score /= 10) {
            const unsigned off = 0xf4+4*i;
            label(off,"skill_as_"+panelSuffix(score%10));
            put(part(off)+0x84,i && !score ? 30 : 100);
            std::memcpy(part(off)+0xa4,s.color.data(),16);
        }
        put(part(0xd4)+0x84,100);
        std::memcpy(part(0xd4)+0xa4,s.color.data(),16);
        label(0xd8,s.portraitKey());
        if (s.missingCharacter) part(0xdc)[12] = 0;
        else label(0xdc,"prop_"+panelSuffix(s.property));
        digits(0x104,2,s.rank+1,"result_as_f_",s.missingCharacter);
        digits(0x10c,2,s.level+1,"result_as_f_",false);
        digits(0x114,4,s.hp,"result_as_f_",false);
        digits(0x124,3,s.hit,"result_as_f_",false);
        const auto wear = s.wearKeys();
        for (unsigned i = 0; i < wear.size(); ++i) label(0x190+4*i,wear[i]);
        card.showSummary(s);
        p[13] = 1;
        put(p+0x24,0x10135520);
        put(p+0x2c,0);
        p[0x30] = 1;
    }
    std::array<Title::StartButton,2> playerButtons{};
    void stepPlayerSelection(uint8_t *scene,const AppServices &app) {
        auto &card = *cardEntry;
        auto *p = at(target(scene+0x11c));
        auto *menu = app.overlays ? app.overlays->menu : nullptr;
        if (!card.playerCue || !card.playersFinished || !card.playerArea)
            throw Error("Missing player selection graphics");
        if (word(p+0x24)) {
            put(p+0x1c,word(p+0x18));
            put(p+0x18,word(p+0x24));
            put(p+0x24,0);
            put(p+0x34,0);
        }
        if (p[0x30]) {
            put(p+0x28,word(p+0x2c));
            p[0x30] = 0;
            put(p+0x38,0);
        }
        auto queue = [&](uint32_t callback) {
            put(p+0x24,callback);
            put(p+0x2c,0);
            p[0x30] = 1;
        };
        const auto tick = word(p+0x34);
        const auto callback = word(p+0x18);
        const bool tutorial = callback == 0x1013e7c0 || callback == 0x1013e6c0 || callback == 0x1013df20;
        const auto panel = tutorial ? CardEntry::PlayerPanel::tutorial : CardEntry::PlayerPanel::count;
        switch (callback) {
        case 0x1013e7c0:
        case 0x1013eaa0:
            if (!tick) {
                playerButtons = {};
                card.playerCue(panel,false);
                // 10167E10 reapplies nonzero menu IDs, even if the ID is unchanged.
                if (menu) {
                    if (!menu->apply) throw Error("Missing player menu graphics");
                    menu->requested = 15;
                    menu->apply(15);
                    menu->current = 15;
                    menu->countdown = (card.eventMode ? 99 : 15)*60;
                    menu->timerEnabled = false;
                    menu->ready = true;
                    menu->callback = 0x101676b0;
                    menu->ticks = 0;
                }
                for (unsigned i = 0; i < 4; ++i) p[0x4c+0x1f0*i+12] = 1;
            } else if (tick >= 30) queue(tutorial ? 0x1013e6c0 : 0x1013e9a0);
            break;
        case 0x1013e6c0:
        case 0x1013e9a0:
            if (!tick) {
                if (menu) menu->timerEnabled = !card.eventMode;
            } else {
                unsigned choice = 0;
                for (unsigned i = 0; i < 2; ++i)
                    if (playerButtons[i].ready()) { choice = i+1; break; }
                if (menu && menu->timerEnabled && menu->countdown <= 0) choice = tutorial ? 2 : 1;
                if (choice) {
                    if (tutorial) p[0x838] = choice == 1;
                    else put(p+0x834,choice);
                    if (card.playCommand) card.playCommand(0x2000+195*80);
                    queue(tutorial ? 0x1013df20 : 0x1013e880);
                }
            }
            break;
        case 0x1013df20:
        case 0x1013e880:
            if (!tick) {
                if (tutorial && scene[0xea] && word(p+0x834) == 1) queue(0x1013dd70);
                else card.playerCue(panel,true);
                if (menu) menu->timerEnabled = false;
                for (unsigned i = 0; i < 4; ++i) p[0x4c+0x1f0*i+12] = 0;
            } else if (card.playersFinished()) {
                if (!tutorial && !scene[0xea]) throw Error("Signed-in tutorial gate 1013E954 unavailable");
                queue(tutorial ? 0x1013dd70 : 0x1013e7c0);
            }
            break;
        case 0x1013dd70:
            p[0x830] = 1;
            break;
        default: throw Error("Unknown player panel callback");
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto *button = p+0x4c+0x1f0*(i+(tutorial ? 2 : 0));
            if (!button[12]) continue;
            playerButtons[i].update(card.playerArea(i),lastInput.contacts);
            put(button+0x28,uint32_t(playerButtons[i].state));
            if (playerButtons[i].ready()) info.lastContact = *playerButtons[i].captured;
        }
        for (unsigned offset : {0x34,0x38}) put(p+offset,word(p+offset)+1);
        auto *common = scene+0x12c;
        if (word(common+0x24)) {
            put(common+0x1c,word(common+0x18));
            put(common+0x18,word(common+0x24));
            put(common+0x24,0);
            common[0x30] = 0;
        }
        for (unsigned offset : {0x34,0x38}) put(common+offset,word(common+offset)+1);
        // 10071F60 advances a value once per logic tick, independently of drawing.
        for (unsigned i = 0; i < 18; ++i) {
            auto *n = at(target(common+0x1c0+4*i));
            advanceNumber(n);
        }
    }
    void advanceNumber(uint8_t *n) {
        const auto old = word(n+0x300), goal = word(n+0x304);
        if (n[0x314]) {
            const auto elapsed = word(n+0x310)+1;
            const bool due = elapsed >= word(n+0x30c);
            put(n+0x310,due ? 0 : elapsed);
            if (due && old != goal) {
                const auto step = word(n+0x308);
                put(n+0x300,old < goal ? old+std::min(goal-old,step) : old-std::min(old-goal,step));
            }
        }
        auto value = word(n+0x300);
        n[0x319] = value != old;
        if (!n[0x319] && !n[0x318]) return;
        n[0x318] = 0;
        for (unsigned j = 0; j < word(n+24); ++j,value /= 10) {
            auto *digit = at(target(n+0x2c8+4*j));
            const bool leading = j && !value;
            digit[12] = (!leading || n[0x24]) && n[0x2f8];
            if (!digit[12]) continue;
            put(digit+0x84,leading ? word(n+0x31c) : word(n+0x2f4));
            std::memcpy(digit+0x38,n+0x45+64*(value%10),64);
        }
    }
    // 10008D60 commits pending panel methods before running the next update.
    static void enterPanelTick(uint8_t *state) {
        if (word(state+0x10)) {
            put(state+8,word(state+4));
            put(state+4,word(state+0x10));
            put(state+0x10,0);
            put(state+0x20,0);
            put(state+0x28,0);
        }
        if (state[0x1c]) {
            put(state+0x14,word(state+0x18));
            state[0x1c] = 0;
            put(state+0x24,0);
            put(state+0x2c,0);
        }
    }
    static void queuePanelTick(uint8_t *state,uint32_t callback) {
        put(state+0x10,callback);
        put(state+0x18,0);
        state[0x1c] = 1;
    }
    static void finishPanelTick(uint8_t *state) {
        for (unsigned off : {0x20,0x24}) put(state+off,word(state+off)+1);
    }
    void stepGuestStart(uint8_t *scene) {
        auto &card = *cardEntry;
        auto *start = at(target(scene+0x118));
        auto *inner = start+0x50;
        if (!word(scene+0x7c)) {
            if (!card.prepareGuestStart) throw Error("Guest start data 100BEBB0 unavailable");
            card.prepareGuestStart(word(scene+0xf0));
            queuePanelTick(start+0x14,0x10147c50);
            start[13] = 1;
        }
        if (start[0x48]) {
            put(scene+0x68,word(start+0x4c) ? 0x100bec40 : 0x100bf280);
            put(scene+0x6c,0);
            put(scene+0x74,0);
            scene[0x78] = 1;
        }
        if (!start[13]) return;
        enterPanelTick(start+0x14);
        switch (word(start+0x18)) {
        case 0x10147c50:
            if (!word(start+0x34)) {
                if (!scene[0xea]) throw Error("Member start selection 10147C85 unavailable");
                // 10145C40 immediately enters the cabinet credit check for guests.
                queuePanelTick(inner+0x40,0x10145360);
                inner[13] = 1;
            }
            if (inner[0x38]) {
                start[0x48] = 1;
                const bool rejected = word(inner+0x3c) != 0;
                put(start+0x4c,rejected);
                if (rejected) card.bypassed = false;
                queuePanelTick(start+0x14,0x10147b20);
            }
            break;
        case 0x10147b20: break;
        default: throw Error("Unknown start owner callback");
        }
        finishPanelTick(start+0x14);
        if (!inner[13]) return;
        enterPanelTick(inner+0x40);
        switch (word(inner+0x44)) {
        case 0x10145360:
            if (!word(inner+0x60)) {
                if (word(inner+0x10c)) throw Error("Non-guest credit mode unavailable");
                if (!card.canConsume) throw Error("EA3 credit query unavailable");
                const auto admitted = card.canConsume("/coin/start");
                if (!admitted.value_or(false)) {
                    if (word(inner+0x3c) == 1) break;
                    put(inner+0x3c,1);
                    if (!card.slotState) throw Error("EA3 slot state unavailable");
                    if (card.slotState() == 2) {
                        if (!card.cancelSlot) throw Error("EA3 slot cancellation unavailable");
                        card.cancelSlot();
                    }
                    inner[0x38] = 1;
                    queuePanelTick(inner+0x40,0x10144bc0);
                    break;
                }
                if (!card.postCoin || !card.skippedResult)
                    throw Error("Guest credit event unavailable");
                const auto path = card.eventMode || card.freePlay ? "/coin/sfree" : "/coin/start";
                if (!card.postCoin(path)) throw Error("Guest credit event rejected");
                if (word(inner+0x3c)) {
                    put(inner+0x3c,0);
                    inner[0x38] = 1;
                }
                queuePanelTick(inner+0x40,0x10144bd0);
                put(scene+0xf4,card.skippedResult());
            }
            break;
        case 0x10144bd0: inner[0x38] = 1; break;
        case 0x10144bc0: break;
        default: throw Error("Unknown guest credit callback");
        }
        finishPanelTick(inner+0x40);
    }
    void cancelCard(uint8_t *scene) {
        auto &card = *cardEntry;
        if (!card.resetMatching || !card.cancelSession || !card.render.data || card.render.size < 760)
            throw Error("Missing card exit owners");
        if (!scene[0xea] && int32_t(word(scene+0xf0)) > 0) {
            if (!card.cancelMember) throw Error("Member cancellation 100B0FD0 unavailable");
            card.cancelMember(scene+0xbc);
        }
        card.bypassed = false;
        card.resetMatching();
        if (card.releaseSessionOwner) card.releaseSessionOwner();
        if (fadeBlock != emptyId) {
            auto *p = at(fadeBlock);
            put(p+0x34,10);
            put(p+0x38,8);
            p[0x44] = 0;
            put(p+0x10,0x10077040);
            put(p+0x18,0);
            p[0x1c] = 1;
        }
        auto *render = card.render.data;
        render[742] = 1;
        render[741] = 0;
        put(render+744,0);
        put(render+748,40);
        put(render+752,40);
        put(render+756,0);
        if (card.stopSessionAudio) card.stopSessionAudio();
        card.cancelSession();
        if (!router->pop(32,at(target(scene+40)),4)) throw Error("Card exit mailbox full");
    }
    void stepCard(uint8_t *scene,const AppServices &app) {
        // 100BE830 -> 1000DEC0. Scene-local counters start at +0x7c.
        if (word(scene+0x68)) {
            put(scene+0x58,word(scene+0x50));
            put(scene+0x5c,word(scene+0x54));
            put(scene+0x50,word(scene+0x68));
            put(scene+0x54,word(scene+0x6c));
            put(scene+0x68,0);
            put(scene+0x6c,0);
            put(scene+0x7c,0);
            put(scene+0x84,0);
        }
        if (scene[0x78]) {
            put(scene+0x70,word(scene+0x74));
            scene[0x78] = 0;
            put(scene+0x80,0);
            put(scene+0x88,0);
        }
        auto &card = *cardEntry;
        auto *intro = at(target(scene+0x108));
        if (scene[0x79]) {
            if (word(scene+0x50) == 0x100bf590) {
                if (!word(scene+0x7c)) {
                    if (!card.prepareSummary) throw Error("Card player data unavailable");
                    card.prepareSummary();
                    bindCardSummary(scene);
                    if (!scene[0xea]) throw Error("Signed-in panel preparation 100B0260 unavailable");
                    auto *players = at(target(scene+0x11c));
                    put(players+0x24,0x1013eaa0);
                    put(players+0x2c,0);
                    players[0x30] = players[13] = 1;
                    players[0x830] = players[0x838] = 0;
                }
                auto *players = at(target(scene+0x11c));
                if (players[0x830]) {
                    // 100BF6BA reads the previous child update before dispatching this tick.
                    const auto count = word(players+0x834);
                    put(scene+0x43c,count);
                    scene[0x438] = players[0x838];
                    put(scene+0x68,count == 2 ? 0x100bf410 : 0x100bf390);
                    put(scene+0x6c,0);
                    put(scene+0x74,0);
                    scene[0x78] = 1;
                    if (!scene[0xea] || count == 2) players[13] = 0;
                }
                if (players[13]) stepPlayerSelection(scene,app);
            } else if (word(scene+0x50) == 0x100bf390) {
                stepGuestStart(scene);
            } else if (word(scene+0x50) == 0x100bf280) {
                if (!scene[0xea]) throw Error("Member session 100BEF70 unavailable");
                if (!card.beginGuestSession) throw Error("Guest session data unavailable");
                card.beginGuestSession(uint16_t(word(scene+0xf4)),uint16_t(word(scene+0xf8)),scene[0xee]!=0);
                if (scene[0xed] || card.continuation[4]) throw Error("Existing guest parameters unavailable");
                if (!card.guestRegion || !card.completeGuest || !app.selection ||
                    !card.render.data || card.render.size < 760)
                    throw Error("Guest transition services unavailable");
                card.guestRegion();
                card.displayMode = 16;
                card.displayStarted = card.milliseconds();
                const bool tutorial = scene[0x438] != 0;
                const auto players = word(scene+0x43c);
                if (players == 1 || players == 2) {
                    if (tutorial) {
                        if (!card.postCoin) throw Error("Missing tutorial event provider");
                        card.postCoin(players == 1 ? "/coin/tutorial_online" : "/coin/tutorial_local");
                    }
                    card.followingScene = 23;
                }
                card.tutorialSelected = tutorial;
                auto &selection = *app.selection;
                selection.sessionFlag = false;
                selection.route27 = tutorial || scene[0x439];
                card.completeGuest(selection.route27);
                auto *r = card.render.data;
                put(r+744,0);
                put(r+748,40);
                put(r+752,40);
                put(r+756,0);
                r[741] = 0;
                r[742] = 1;
                if (!router->pop(32,at(target(scene+40)),0)) throw Error("Guest return mailbox full");
            } else if (word(scene+0x50) == 0x100bec40) {
                cancelCard(scene);
            } else if (word(scene+0x50) == 0x100bf410) {
                if (!word(scene+0x70)) {
                    if (!card.beginMatching) throw Error("Matching session 1007C480 unavailable");
                    card.beginMatching(scene[0x438] != 0);
                    put(scene+0x74,1);
                    scene[0x78] = 1;
                } else throw Error("Matching panel 1013DC30 unavailable");
            } else if (word(scene+0x50) != 0x100bf940) {
                throw Error("Card scene callback unavailable");
            } else switch (word(scene+0x70)) {
            case 0:
                if (!card.stopIntroSound) throw Error("Card intro sound owner unavailable");
                card.stopIntroSound();
                put(scene+0x74,1);
                scene[0x78] = 1;
                break;
            case 1:
                if (!word(scene+0x80)) {
                    if (!card.render.data || card.render.size < 760) throw Error("Card renderer unavailable");
                    if (fade && word(at(fadeBlock,56)) != 8) {
                        if (!app.logo || !app.logo->fade) throw Error("Card fade unavailable");
                        const auto mode = word(at(fadeBlock,56));
                        if (mode == 1 || mode == 3 || mode == 5 || mode == 7)
                            app.logo->fade(mode-1,10);
                    }
                    auto *r = card.render.data;
                    if (word(r+748)) {
                        put(r+744,1);
                        put(r+748,40);
                        put(r+752,40);
                        put(r+756,0);
                    }
                    openCardIntro(scene,app);
                }
                put(scene+0x74,2);
                scene[0x78] = 1;
                break;
            case 2:
                if (intro[0x54]) {
                    const auto result = word(intro+0x58);
                    const auto next = result == 5 ? 0x100bf590 : result == 2 ? 0x100bf8a0 :
                                      result == 3 ? 0x100bf7e0 : 0x100bec40;
                    put(scene+0x68,next);
                    put(scene+0x6c,0);
                    put(scene+0x74,0);
                    scene[0x78] = 1;
                    if (result != 1) intro[13] = 0;
                }
                break;
            }
            for (unsigned off : {0x7c,0x80}) put(scene+off,word(scene+off)+1);
        }
        stepCardIntro(scene,intro,app);
        if (intro[13] && word(intro+0x18) == 0x10144280) {
            auto *button = at(target(intro+0x50));
            if (button[12]) {
                if (!card.guestArea) throw Error("Guest button geometry unavailable");
                guestButton.update(card.guestArea(),lastInput.contacts);
                put(button+0x28,uint32_t(guestButton.state));
                if (guestButton.ready()) info.lastContact = *guestButton.captured;
            }
        }
        if (app.overlays && app.overlays->menu) {
            auto &menu = *app.overlays->menu;
            // 1013A3F0 runs after the card callback, once per logic tick.
            if (!menu.managed && menu.timerEnabled && menu.countdown > 0) {
                --menu.countdown;
                if (menu.countdown >= 60 && menu.countdown <= 600 && menu.countdown%60 == 0) {
                    if (!card.playCommand) throw Error("Missing countdown sound");
                    card.playCommand(0x5d90);
                }
            }
        }
        // 1013D350 calls the no-op 1013D2F0 while the matching UI is idle.
        auto *rival = at(target(scene+0x120));
        if (rival[0x31] && word(rival+0x18) == 0x1013d2f0)
            for (unsigned off : {0x34,0x38}) put(rival+off,word(rival+off)+1);
    }
    void stepTitle(uint8_t *scene, uint8_t *seq, const AppServices &app) {
        auto &t = *title;
        auto *l = app.logo;
        if (!flow4 || !flow4->checkA5E60 || !flow4->startCoins || !l || !l->timeState ||
            !l->checkA5FF0 || !l->fade || !t.render.data || t.render.size < 760 ||
            !t.play || !t.skip || !t.atBgm || !t.atSkip || !t.startArea || !t.timing ||
            !t.updateObjects || !t.drawObjects || !t.fadeDone || !t.coinActive || !t.random)
            throw Error("Title interaction services unavailable");
        if (flow4->checkA5E60()) {
            router->pop(16,seq,20);
            return;
        }
        if (word(scene+104)) {
            put(scene+88,word(scene+80));
            put(scene+80,word(scene+104));
            put(scene+104,0);
            put(scene+124,0);
            put(scene+128,0);
            put(scene+132,0);
            put(scene+136,0);
            scene[120] = 0;
        }
        auto queue = [&](uint32_t target) {
            put(scene+104,target);
            put(scene+116,0);
            scene[120] = 1;
        };
        auto music = [&] {
            if (scene[184]) return;
            if (t.sound) { t.sound(87); t.sound(189); }
            scene[184] = 1;
        };
        auto transition = [&](bool entering) {
            auto *r = t.render.data;
            if (!entering) { r[741] = 0; r[742] = 1; }
            put(r+744,entering ? 1 : 0);
            put(r+748,40);
            put(r+752,40);
            put(r+756,0);
        };
        startButton.update(t.startArea(), lastInput.contacts);
        auto start = [&] {
            if (flow4->startCoins().value_or(0) > 0 && startButton.ready())
                info.lastContact = *startButton.captured;
            else if (!l->checkA5FF0()) return false;
            t.timing(16,750);
            queue(0x100c5a60);
            return true;
        };
        const auto tick = word(scene+124);
        switch (word(scene+80)) {
        case 0x100c5c00: {
            if (!tick) {
                t.play();
                t.timing(0,70);
                if (fade && word(at(fadeBlock,56)) != 8) {
                    // 10077600 reverses the most recent outgoing fade.
                    const auto mode = word(at(fadeBlock,56));
                    if (mode == 1 || mode == 3 || mode == 5 || mode == 7) l->fade(mode-1,10);
                }
                if (word(t.render.data+748)) transition(true);
            }
            if (!start()) {
                if (t.atBgm()) music();
                const auto press = lastInput.firstPanelPress();
                if (press || flow4->startCoins().value_or(0) > 0) t.skip();
                if (t.atSkip()) queue(0x100c5b10);
                if (press) {
                    info.lastContact = *press;
                    if (t.touchSound) t.touchSound();
                }
            }
            if (scene[184]) put(scene+188,word(scene+188)+1);
            break;
        }
        case 0x100c5b10: {
            if (!tick) music();
            if (word(scene+188)+word(scene+132) >= 1500) queue(0x100c5020);
            if (start()) break;
            auto elapsed = word(scene+132)+1;
            if (t.coinActive()) elapsed = std::min(elapsed,600u);
            put(scene+132,elapsed);
            if (auto press = lastInput.firstPanelPress()) {
                info.lastContact = *press;
                if (t.touchSound) t.touchSound();
            }
            break;
        }
        case 0x100c5a60:
            if (!tick) {
                if (t.stopSound) t.stopSound();
                if (t.touchSound) t.touchSound();
                transition(false);
                if (t.sound) t.sound(190);
                // 100A6A10 consumes one shared draw even without a sound owner.
                // 102925B4 holds 0x2000 + 80 * slot for slots 88 through 91.
                const auto slot = 88u + (t.random->next() & 3u);
                if (t.sound) t.sound(slot);
            } else if (tick > 60) router->pop(16,seq,emptyId);
            break;
        case 0x100c5020:
            if (!tick) {
                if (flow4->eventMode || flow4->freePlay || flow4->startCoins().value_or(0) <= 0) {
                    transition(false);
                    if (t.stopSound) t.stopSound();
                    router->pop(16,seq,0);
                    break;
                }
                l->fade(1,60);
            }
            if (t.fadeDone()) {
                if (t.stopSound) t.stopSound();
                router->pop(16,seq,16);
            }
            break;
        default: throw Error("Unknown title callback");
        }
        put(scene+124,tick+1);
        put(scene+128,word(scene+128)+1);
        if (t.prompt) {
            const auto credits = flow4->startCoins().value_or(0);
            const auto time = l->timeState();
            auto prompt = Title::Prompt::select(credits,time,1);
            if (prompt.cost) {
                if (!t.startCost) throw Error("Title start cost unavailable");
                prompt = Title::Prompt::select(credits,time,t.startCost());
            }
            t.prompt(prompt);
        }
        t.updateObjects();
        if (l->timeState() == 3) router->pop(16,seq,19);
    }
    std::array<Title::StartButton,4> openingButtons{};
    std::array<Title::StartButton,7> modeButtons{};
    unsigned modeTicks = 0;
    PostCaution::ModeInfoFrame infoMovie{};
    std::array<Title::StartButton,5> infoButtons{};
    PostCaution::UnlockFrame reward{};
    Title::StartButton equipButton{};
    AppSelection *followingSelection = nullptr;
    std::shared_ptr<MusicSheet> activeSheet;
    std::unique_ptr<StageSession> activeSession;
    Title::StartButton tutorialEndButton{};
    TouchState tutorialTouch{};
    StageSoundQueue tutorialCues;
    std::shared_ptr<TutorialController> activeController;
    PostCaution *following = nullptr;
    uint32_t followingId = 0;
    uint32_t followingOwner = emptyId, selectedCharacter = 0;
    // 101533B0 shared by the 10153C00 manager and its display children.
    uint32_t tutorialPanel(uint32_t parent,unsigned field,uint32_t bytes,uint32_t methods) {
        const auto id = create(bytes);
        link(parent,field,id);
        auto *p = at(id);
        put(p,methods);
        p[12] = p[13] = p[20] = p[21] = 1;
        put(p+0x1c,100);
        put(p+0x20,2);
        put(p+0x28,100);
        put(p+0x3c,UINT32_MAX);
        put(p+0x40,UINT32_MAX);
        initPanelList(id,0x44);
        return id;
    }
    void dropTutorialPanel(uint32_t id) {
        dropPanelList(at(id),0x44);
        release(id);
    }
    void setupStageNotes(uint32_t pool,const OriginalStageController &stage) {
        // 10005DC0 interleaves 1015ADA0 and 1015B7B0 for each slot.
        for (unsigned i = 0; i < 256; ++i) {
            const auto note = tutorialPanel(pool,0x64+4*i,0x1b4,0x1028de34);
            auto *p = at(note);
            p[0x14] = 0;
            p[0x8d] = 1;
            p[0x1a1] = 0xff;
            for (unsigned off : {0x6c,0x10c,0x118}) put(p+off,0x3f800000);
            for (unsigned off : {0xd8,0xe0,0x16c,0x174}) put(p+off,UINT32_MAX);
            put(p+0x114,100);
            put(p+0x12c,9999);
            put(p+0x138,6);
            put(p+0xec,stage.noteDisplay);

            // 100A4080 and 100A3FE0. Inactive positions use the original float sentinel.
            const auto motion = create(0x164);
            link(note,0xd4,motion);
            auto *m = at(motion);
            put(m+0x24,3);
            put(m+0x28,3);
            put(m+0x34,6);
            for (unsigned off : {0x2c,0x30,0x38,0x3c,0x40,0x4c,0x50,0x54,0x58})
                put(m+off,UINT32_MAX);
            for (unsigned j = 0; j < 7; ++j) put(m+0x9c+4*j,8);
            for (unsigned off : {0x144,0x148,0x14c,0x15c}) put(m+off,0xc61c3f9a);
            for (unsigned off : {0x150,0x154,0x158,0x160}) put(m+off,4);

            const auto display = create(0x3c);
            link(note,0x108,display);
            put(at(display),0x1028e1ac);
            put(at(display,0x1c),UINT32_MAX);
            put(at(display,0x20),1);
            for (unsigned off : {0x2c,0x30,0x34,0x24,0x28}) {
                const auto part = tutorialPanel(display,off,0x78,0x1028dc0c);
                *at(part,0x14) = 0;
                put(at(part,0x6c),0x3f800000);
                put(at(part,0x70),UINT32_MAX);
            }
            put(at(display,0x38),stage.noteOption);
            link(note,0x70,note);
            put(p+0x74,0x1015b3f0);
        }
        *at(pool,0x464) = 1;
    }
    // 10157EA0. Each owner is linked before its first allocation for partial unwind.
    void setupRemainingPools(uint32_t objects,const OriginalStageController &stage) {
        auto pool = [&](unsigned field,unsigned count,uint32_t methods) {
            const unsigned size = 0x6c+4*count;
            const auto id = tutorialPanel(objects,field,size,methods);
            put(at(id,size-4),count);
            return id;
        };
        auto inactive = [&](uint32_t owner,unsigned field,unsigned size,uint32_t methods) {
            const auto id = tutorialPanel(owner,field,size,methods);
            *at(id,0x14) = 0;
            put(at(id,0x6c),0x3f800000);
            return id;
        };
        const auto secondary = pool(8,128,0x1028dfb4);
        for (unsigned i = 0; i < 128; ++i) {
            const auto id = inactive(secondary,0x64+4*i,0x88,0x1028db94);
            put(at(id,0x70),3);
            put(at(id,0x84),0x3f800000);
        }
        *at(secondary,0x264) = 1;
        auto sprite = [&](uint32_t owner,unsigned offset,unsigned kind) {
            if (!following->createTutorialLongSprite) throw Error("Missing long sprite service");
            const auto handle = following->createTutorialLongSprite(kind);
            if (!handle) throw Error("Tutorial long sprite unavailable");
            put(at(owner,offset),handle);
        };
        for (unsigned type = 0; type < 2; ++type) {
            const unsigned count = type ? 32 : 34;
            const auto group = pool(12+4*type,count,type ? 0x1028e094 : 0x1028e024);
            for (unsigned i = 0; i < count; ++i) {
                const auto id = inactive(group,0x64+4*i,type ? 0x278 : 0xa0,
                                         type ? 0x1028e134 : 0x1028dd44);
                put(at(id,type ? 0x15c : 0x88),0x3f800000);
                put(at(id,type ? 0x160 : 0x90),0x3f800000);
                // 101574C0 has three arrays of sixteen plus the tail.
                for (unsigned j = 0; j < (type ? 49u : 2u); ++j) {
                    const auto part = inactive(id,0x70+4*j,0x78,0x1028dc0c);
                    put(at(part,0x70),UINT32_MAX);
                }
                if (type) sprite(id,0x134,3);
                else for (unsigned j = 0; j < 3; ++j) sprite(id,0x94+4*j,j);
            }
            *at(group,0x64+4*count) = 1;
        }
        const auto queue = create(16);
        link(objects,0x14,queue);
        put(at(queue),0x1028e104);
        const auto entries = create(162*4);
        link(queue,4,entries);
        put(at(queue,8),162);
        const auto reserve = create(0x340);
        link(objects,0x24,reserve);
        put(at(reserve),0x1028e10c);
        for (unsigned i = 0; i < 200; ++i) inactive(reserve,0x1c+4*i,0x90,0x1028ddbc);
        *at(reserve,0x33c) = 1;
        put(at(objects,0x20),stage.noteOption);
    }
    void dropRemainingPools(uint32_t objects) {
        for (unsigned field : {0x24,0x14,0x10,0xc,8}) {
            if (!word(at(objects,field))) continue;
            const auto owner = target(at(objects,field));
            if (field == 0x14) {
                if (word(at(owner,4))) release(target(at(owner,4)));
                release(owner);
                continue;
            }
            const unsigned count = field == 0x24 ? 200 : field == 0x10 ? 32 : field == 12 ? 34 : 128;
            for (unsigned i = 0; i < count; ++i) {
                auto *slot = at(owner,(field == 0x24 ? 0x1c : 0x64)+4*i);
                if (!word(slot)) continue;
                const auto id = target(slot);
                const unsigned parts = field == 0x10 ? 49 : field == 12 ? 2 : 0;
                for (unsigned j = 0; j < parts; ++j) {
                    auto *part = at(id,0x70+4*j);
                    if (word(part)) dropTutorialPanel(target(part));
                }
                dropTutorialPanel(id);
            }
            if (field == 0x24) release(owner);
            else dropTutorialPanel(owner);
        }
    }
    void dropStageNotes(uint32_t pool) {
        for (unsigned i = 0; i < 256; ++i) {
            auto *slot = at(pool,0x64+4*i);
            if (!word(slot)) continue;
            const auto note = target(slot);
            if (word(at(note,0x108))) {
                const auto display = target(at(note,0x108));
                for (unsigned off : {0x28,0x24,0x34,0x30,0x2c})
                    if (word(at(display,off))) dropTutorialPanel(target(at(display,off)));
                release(display);
            }
            if (word(at(note,0xd4))) release(target(at(note,0xd4)));
            dropTutorialPanel(note);
        }
        dropTutorialPanel(pool);
    }
    void setupStagePanel(uint32_t game,const OriginalStageController &stage) {
        const auto panel = tutorialPanel(game,0x58,0xb0,0x1028e1cc);
        auto *p = at(panel);
        put(p+0xac,UINT32_MAX);
        if (!following->bindTutorialPanel) throw Error("Missing tutorial panel service");
        following->bindTutorialPanel();
        const auto count = uint32_t(PostCaution::tutorialLayers.size());
        const auto movies = create(4*count);
        link(panel,0xa0,movies);
        put(p+0xa4,count);
        for (unsigned i = 0; i < count; ++i) put(at(movies,4*i),i+1);
        const auto button = create(0x1f0);
        link(panel,0xa8,button);
        auto *b = at(button);
        cardButton(b,true);
        attachCardButton(b,0,"skip_bt",word(at(movies,20)));
        std::memcpy(b+0xe5,"touch",6);
        const auto top = tutorialPanel(panel,0x64,0x9c,0x1028e89c);
        *at(top,0x81) = 1;
        const auto damage = tutorialPanel(panel,0x68,0x78,0x1028e494);
        const auto side = tutorialPanel(panel,0x6c,0x9c,0x1028e6d4);
        put(at(side,0x88),stage.movieSettings[0]);
        put(at(side,0x90),UINT32_MAX);
        put(at(side,0x94),UINT32_MAX);
        const auto next = tutorialPanel(panel,0x70,0xac,0x1028e664);
        *at(next,0x81) = 1;
        // 1014CED0. The backing block is zeroed by create().
        const auto labels = tutorialPanel(panel,0x74,0x33b4,0x1028e82c);
        *at(labels,0x81) = 1;
        auto initPart = [](uint8_t *item) {
            put(item,0x10293c64);
            item[12] = item[13] = 1;
            put(item+0x84,UINT32_MAX);
            put(item+0x9c,0xbf800000);
            put(item+0xa0,0xbf800000);
            for (unsigned j = 0; j < 4; ++j) put(item+0xa4+4*j,0x3f800000);
        };
        for (unsigned i = 0; i < 8; ++i) initPart(at(labels,0x9c+0xd8*i));
        auto *caption = at(labels,0x75c);
        put(caption,0x1028f514);
        caption[12] = caption[13] = 1;
        for (unsigned off : {0x60,0x64,0x98}) put(caption+off,UINT32_MAX);
        put(caption+0x68,14);
        put(caption+0x78,0x3f800000); // opaque black from 10184290
        auto font = [&](unsigned offset,bool extended) {
            auto *record = at(labels,offset);
            put(record,extended ? 0x1028f424 : 0x102939c8);
            record[12] = record[13] = 1;
            put(record+20,2);
            // 10188090 has initialized 1249F248 by the time the tutorial starts.
            for (unsigned off : {0x424,0x428,0x42c,0x430,0x434,0x438,0x4ac})
                put(record+off,0x3f800000);
        };
        for (unsigned i = 0; i < 7; ++i) font(0x810+i*0x4bc,false);
        for (unsigned i = 0; i < 2; ++i) font(0x2934+i*0x53c,true);

        const auto meter = tutorialPanel(panel,0x78,0xb4,0x1028e38c);
        *at(meter,0x81) = 1;
        put(at(meter,0x9c),100);
        put(at(meter,0xa0),98);
        put(at(meter,0xac),0x3f800000);
        const auto effects = tutorialPanel(panel,0x7c,0xb4,0x1028e5f4);
        *at(effects,0x81) = 1;
        const auto mode = tutorialPanel(panel,0x80,0x98,0x1028e31c);
        put(at(mode,0x8c),1);
        *at(mode,0x6c) = stage.mode != 6;
        const auto gauges = tutorialPanel(panel,0x84,0x13c,0x1028e3fc);
        const auto shutter = tutorialPanel(panel,0x88,0x16c,0x1028e504);

        // 101543BD dispatches +4 only after all ten constructors return.
        if (!following->bindTutorialReady) throw Error("Missing tutorial ready service");
        following->bindTutorialReady();
        const auto ready = create(4);
        link(top,0x94,ready);
        put(at(top,0x98),1);
        put(at(ready),7);
        link(top,0x64,top);
        put(at(top,0x68),0x1014bb40);

        // 10150750 and 1014EC50 use separate local movie arrays.
        auto attachMovies = [&](uint32_t owner,unsigned first,unsigned size) {
            const auto array = create(4*size);
            link(owner,0x64,array);
            put(at(owner,0x68),size);
            for (unsigned i = 0; i < size; ++i) put(at(array,4*i),first+i);
        };
        if (!following->bindTutorialDamage || !following->bindTutorialCombo ||
            !following->bindStageLines) throw Error("Missing tutorial effect services");
        const unsigned color = stage.movieSettings[0];
        if (color > 1) throw Error("Invalid tutorial side");
        put(at(damage,0x3c),2);
        following->bindTutorialDamage(color);
        attachMovies(damage,8,PostCaution::damageLayers.size());
        for (unsigned i = 0; i < 2; ++i) {
            const auto part = create(0xd8);
            link(damage,0x6c+i*4,part);
            auto *item = at(part);
            initPart(item);
            put(item+0x14,8+i);
            std::memcpy(item+0x18,"damage_eff",11);
            const auto *name = (color^i) ? "damage_eff_blue" : "damage_eff_red";
            std::memcpy(item+0x38,name,std::strlen(name)+1);
        }
        put(at(damage,0x74),stage.displayOption);
        following->bindTutorialCombo();
        attachMovies(side,10,PostCaution::comboLayers.size());
        put(at(side,0x8c),stage.displayOption);

        // 1014F640 uses four sprite references in body/background order.
        following->bindStageLines(color,touchField);
        for (unsigned i = 0; i < 2; ++i) {
            put(at(next,0x94+i*4),1+2*i);
            put(at(next,0x9c+i*4),2+2*i);
        }
        link(next,0x64,next);
        put(at(next,0x68),0x1014f480);
        setupStageFrame(labels,stage);

        // 10152210 initializes the two background timelines before the primitive.
        if (!following->bindTutorialBackground || !following->createTutorialLayer)
            throw Error("Missing tutorial background services");
        put(at(meter,0xa0),stage.backgroundPackage);
        following->bindTutorialBackground(stage.backgroundPackage);
        const auto backgrounds = create(8);
        link(meter,0x94,backgrounds);
        put(at(meter,0x98),2);
        put(at(backgrounds),32);
        put(at(backgrounds,4),33);
        const auto primitive = create(0x20);
        link(meter,0xa8,primitive);
        put(at(primitive),0x1018a0ec);
        put(at(primitive,12),1);
        const auto handle = following->createTutorialLayer();
        if (!handle) throw Error("Tutorial background layer unavailable");
        put(at(primitive,4),handle);
        put(at(meter,0x9c),stage.backgroundLevel);
        link(meter,0x64,meter);
        put(at(meter,0x68),0x10151ef0);

        // 10150260 interleaves local/opponent chips by lane.
        if (!following->bindTutorialChip) throw Error("Missing tutorial top chip service");
        link(effects,0x64,effects);
        put(at(effects,0x68),0x1014f930);
        const auto &field = touchField;
        unsigned active = 0;
        for (unsigned i = 0; i < 6; ++i) {
            const unsigned opponent = i & 1;
            if ((i >= 4 && !stage.centerTop) || (opponent && (stage.hideOpponentTop || *at(effects,0xb2))))
                continue;
            *at(effects,0xac+i) = 1;
            const auto chip = tutorialPanel(effects,0x94+4*i,0x9c,0x1028e574);
            const auto x = field.x(i < 2 ? 2 : i < 4 ? 4 : 3);
            const auto y = field.y(opponent ? 7 : 6);
            put(at(chip,0x78),x);
            put(at(chip,0x7c),y);
            put(at(chip,0x80),i);
            put(at(chip,0x84),opponent);
            *at(chip,0x8c) = stage.topAssist && !opponent;
            following->bindTutorialChip(i,color,x,y);
            attachMovies(chip,34+active*2,2);
            for (unsigned j = 0; j < 3; ++j) put(at(chip,0x6c+4*j),5+3*active+j);
            ++active;
        }

        // 10152E60. Stage type zero uses score parts even when hidden in the tutorial.
        if (!following->bindTutorialScore || !following->bindTutorialGauges)
            throw Error("Missing tutorial score services");
        following->bindTutorialScore(color);
        for (unsigned i = 0; i < 2; ++i) {
            put(at(mode,0x88+4*i),color^i);
            const auto partId = create(0xd8);
            link(mode,0x64+4*i,partId);
            auto *item = at(partId);
            initPart(item);
            item[12] = *at(mode,0x6c);
            put(item+0x14,1);
            const std::string name = i ? "score_rival" : "score_you";
            const auto image = name+((color^i) ? "_blue" : "_red");
            std::memcpy(item+0x18,name.c_str(),name.size()+1);
            std::memcpy(item+0x38,image.c_str(),image.size()+1);
            put(at(mode,0x90+4*i),uint32_t(int32_t(stage.battle.maxGauge[3+i])));
        }

        // 10150ED0 builds the nested movie bindings in list order.
        put(at(gauges,0x134),stage.frameOption);
        put(at(gauges,0x138),stage.gaugeOption);
        const auto frames = following->bindTutorialGauges();
        if (!frames) throw Error("Empty tutorial clear gauge");
        const unsigned first = 34+active*2;
        attachMovies(gauges,first,4);
        const char *paths[] = {"cl_gauge_you","cl_gauge","jr_gauge_tubu","jr_gauge_rival"};
        const unsigned parents[] = {1,first,first,1};
        for (unsigned i = 0; i < 4; ++i) {
            const auto effect = create(0x5c);
            link(gauges,0x6c+i*4,effect);
            auto *e = at(effect);
            put(e,0x10293a5c);
            e[12] = e[13] = 1;
            put(e+0x14,parents[i]);
            const auto bytes = uint32_t(std::strlen(paths[i])+1);
            const auto path = create(bytes);
            link(effect,0x18,path);
            std::memcpy(at(path),paths[i],bytes);
            put(e+0x1c,first+i);
            put(e+0x48,UINT32_MAX);
            for (unsigned off : {0x4c,0x50,0x54}) put(e+off,0xbf800000);
            appendPanelObject(gauges,0x44,effect);
        }
        const auto clear = create(0x88);
        link(gauges,0x11c,clear);
        auto *record = at(clear);
        put(record,0x10293a04);
        record[12] = record[13] = 1;
        put(record+0x14,first+1);
        put(record+0x18,1); // 10151311 attaches to gmbase_00
        std::memcpy(record+0x1c,"cl_gauge",9);
        put(record+0x5c,0x10293ebc);
        const auto value = !stage.frameOption ? 0 : stage.frameOption == 3 ?
            int32_t(stage.battle.gauge[2])/10 : 1000;
        for (unsigned off : {0x60,0x64,0x84}) put(record+off,uint32_t(value));
        put(record+0x68,100);
        put(record+0x6c,1);
        record[0x74] = 1;
        put(record+0x78,frames-1);
        put(record+0x80,1000);
        appendPanelObject(gauges,0x44,clear);

        if (!following->bindTutorialJR || !following->bindGaugePart || !following->bindShutter)
            throw Error("Missing tutorial gauge services");
        // 1015137B -> 10073FD0. Each child owns its copy of the attachment path.
        for (unsigned i = 0; i < 10; ++i) {
            const auto id = create(0x90);
            link(gauges,0x7c+4*i,id);
            auto *child = at(id);
            put(child,0x10293ab4);
            child[12] = child[13] = child[0x20] = child[0x71] = child[0x8c] = 1;
            put(child+0x14,first+2+i/5);
            const auto path = "jr_gauge_tubu_0"+std::to_string(i%5);
            const auto name = create(uint32_t(path.size()+1));
            link(id,0x18,name);
            std::memcpy(at(name),path.c_str(),path.size()+1);
            following->bindTutorialJR(i,color^(i/5));
            put(child+0x1c,first+4+i);
            put(child+0x48,UINT32_MAX);
            for (unsigned off : {0x4c,0x50,0x54}) put(child+off,0xbf800000);
            put(child+0x5c,106);
            put(child+0x64,100);
            put(child+0x74,0x10293ebc);
            put(child+0x80,10);
            put(child+0x84,1);
            appendPanelObject(gauges,0x44,id);
        }
        auto gaugePart = [&](unsigned offset,const std::string &path,const std::string &image) {
            const auto id = create(0xd8);
            link(gauges,offset,id);
            auto *item = at(id);
            initPart(item);
            put(item+0x14,first);
            std::memcpy(item+0x18,path.c_str(),path.size()+1);
            std::memcpy(item+0x38,image.c_str(),image.size()+1);
            if (offset < 0x108) put(item+0x84,50);
            put(item+0x9c,0x3f800000);
            put(item+0xa0,0x3f800000);
            following->bindGaugePart(path,image);
            appendPanelObject(gauges,0x44,id);
        };
        const char *grades[] = {"just","great","good","keep","miss"};
        const char *places[] = {"0001","0010","0100","1000"};
        for (unsigned i = 0; i < 5; ++i) {
            const auto path = std::string("cl_gauge_judge_")+grades[i];
            gaugePart(0xa4+4*i,path,path);
            for (unsigned digit = 0; digit < 4; ++digit)
                gaugePart(0xb8+16*i+4*digit,path+"_"+places[digit],"cl_gauge_judge_as_00");
        }
        const auto &player = stage.players[0];
        if (stage.gaugeOption > 2) throw Error("Invalid tutorial gauge option");
        const auto rate = stage.gaugeOption == 2 ? player.projectedRate() :
                          stage.gaugeOption == 1 ? player.currentRate() : player.finalRate();
        int digits = int(double(rate)*1000.);
        const std::string tint = stage.gaugeOption == 2 ? "red" : stage.gaugeOption ? "green" : "white";
        const char *fields[] = {"cl_gauge_ars","cl_gauge_ar_as_001","cl_gauge_ar_as_010","cl_gauge_ar_as_100"};
        for (unsigned i = 0; i < 4; ++i) {
            const auto prefix = i ? "cl_gauge_ar_as_" : "cl_gauge_ars_as_";
            gaugePart(0x108+4*i,fields[i],prefix+tint+"_0"+std::to_string(digits%10));
            digits /= 10;
        }
        gaugePart(0x118,"cl_gauge_ar_per","cl_gauge_ar_per_"+tint);
        *at(gauges,0x15) = 1;

        // 10150530 and the pointer array immediately after the ten-child loop.
        put(at(shutter,0x3c),3);
        following->bindShutter();
        attachMovies(shutter,first+14,1);
        const auto queue = create(0x10);
        link(panel,0x8c,queue);
        put(at(queue),0x1028e104);
        const auto entries = create(512*4);
        link(queue,4,entries);
        put(at(queue,8),512);

        // 10148840 and 10147FB0 use the same inactive display base.
        auto slot = [&](uint32_t owner,unsigned index,uint32_t methods) {
            const auto id = tutorialPanel(owner,0x64+4*index,0x78,methods);
            *at(id,0x14) = 0;
            put(at(id,0x6c),0x3f800000);
            put(at(id,0x70),UINT32_MAX);
            return id;
        };
        const auto pool = tutorialPanel(panel,0x90,0x208,0x1028e984);
        for (unsigned i = 0; i < 5*10*2; ++i) slot(pool,i,0x1028e914);
        const auto destinations = tutorialPanel(panel,0x94,0x17c,0x1028eb54);
        for (unsigned i = 0; i < 35; ++i) {
            if ((i >= 9 && i <= 15) || (i >= 25 && i <= 27)) continue;
            for (unsigned side = 0; side < 2; ++side) {
                const auto id = slot(destinations,2*i+side,0x1028eadc);
                // 10148150 snaps wall effects to the outer field edge.
                auto point = field.destination(-1,i,side == 0);
                if (i < 25) point.x = field.x(point.x >= (field.x(0)+field.x(1))/2);
                put(at(id,0x64),uint32_t(point.x));
                put(at(id,0x68),uint32_t(point.y));
            }
        }
        const auto group = tutorialPanel(panel,0x9c,0x84,0x1028e23c);
        put(at(group,0x80),6);
        // 100069C0 -> 1015CF30 -> 10005AC0. The caller ignores AL and
        // the group publishes +7C only after all six children are ready.
        if (!following->createTutorialSpark) throw Error("Missing tutorial spark service");
        for (unsigned i = 0; i < 6; ++i) {
            const auto child = tutorialPanel(group,0x64+4*i,0x12c,0x1028dca4);
            *at(child,0x14) = 0;
            put(at(child,0x6c),0x3f800000);
            put(at(child,0x78),0x1028dc7c);
            for (unsigned field : {0x70,0x74}) {
                const auto sub = tutorialPanel(child,field,0x78,0x1028dc0c);
                *at(sub,0x14) = 0;
                put(at(sub,0x6c),0x3f800000);
                put(at(sub,0x70),UINT32_MAX);
            }
            for (unsigned j = 0; j < 32; ++j) {
                const auto particle = create(0x3c);
                link(child,0x94+4*j,particle);
                auto *p = at(particle);
                put(p,0x1028dd18);
                const auto sprite = following->createTutorialSpark();
                if (!sprite) throw Error("Tutorial spark creation failed");
                put(p+0x28,sprite);
                put(p+0x1c,100);
                put(p+0x24,3);
                put(p+0x2c,7);
            }
            *at(child,0x114) = 1;
        }
        *at(group,0x7c) = 1;

        // 101483C0 allocates side-major and stores lane-major.
        const auto lanes = tutorialPanel(panel,0x98,0x98,0x1028ea6c);
        for (unsigned side = 0; side < 2; ++side) {
            for (unsigned lane = 0; lane < 6; ++lane) {
                const auto id = tutorialPanel(lanes,0x64+8*lane+4*side,0x88,0x1028e9f4);
                *at(id,0x14) = 0;
                put(at(id,0x64),field.laneX(lane));
                put(at(id,0x68),field.laneY(lane,side));
                put(at(id,0x6c),0x3f800000);
                put(at(id,0x70),UINT32_MAX);
                put(at(id,0x7c),side);
                put(at(id,0x80),6);
                put(at(id,0x84),lane);
            }
        }
    }
    // 101538D0 after the normal judgment lines, on the first activation.
    void activateStagePanels(uint8_t *panel) {
        auto child = [&](unsigned field) { return at(target(panel+field)); };
        auto *frame = child(0x74);
        frame[0x75c+12] = !frame[0x33ac];
        frame[0x810+12] = frame[0x33ac];
        for (unsigned i = 0; i < 8; ++i) {
            auto *part = frame+0x9c+0xd8*i;
            part[0x88] = part[0x89] = 0;
        }
        auto reset = [](uint8_t *owner,uint32_t callback) {
            std::memset(owner+0x6c,0,0x28);
            put(owner+0x68,callback);
            owner[0x81] = 1;
        };
        reset(frame,0x1014c2a0);
        auto *background = child(0x78);
        background[0x14] = 0;
        background[0xa4] = 1;
        put(background+0x1c,0);
        reset(background,0x10151ef0);
        auto *top = child(0x7c);
        top[0x14] = 0;
        put(top+0x1c,0);
        put(top+0x74,0x1014f930);
        put(top+0x7c,0);
        top[0x80] = 1;
        unsigned chips = 0;
        for (unsigned i = 0; i < 6; ++i) chips += word(top+0x94+i*4) != 0;
        auto *score = child(0x80);
        score[0x14] = score[0x15] = 0;
        auto *gauges = child(0x84);
        gauges[0x15] = 1;
        auto *clear = at(target(gauges+0x11c));
        put(clear+0x60,word(clear+0x84));
        put(clear+0x64,word(clear+0x84));
        for (unsigned off = 0xa4; off <= 0x118; off += 4) {
            auto *part = at(target(gauges+off));
            part[0x88] = part[0x89] = 0;
        }
        auto *shutter = child(0x88);
        shutter[0x14] = shutter[0x15] = 0;
        if (!following->activateTutorialLayers) throw Error("Missing tutorial layer activation");
        following->activateTutorialLayers(chips,child(0xa8)[44] != 0);

        // Phase zero is dispatched after the skip button reset.
        child(0x64)[0x14] = 1;
        auto *lines = child(0x70);
        put(lines+0x74,0x1014f480);
        const auto level = word(background+0x9c);
        if (level) {
            background[0x14] = 1;
            put(background+0x20,3);
            put(background+0x24,1);
            put(background+0x28,level);
        }
        top[0x14] = score[0x14] = 1;
        score[0x15] = score[0x6c];
        auto *queue = child(0x8c);
        std::memset(at(target(queue+4)),0,4*word(queue+8));
        put(queue+12,0);
        // All pool entries are unbound at first activation (10164BC0).
        auto *group = child(0x9c);
        for (unsigned i = 0; i < 6; ++i) {
            auto *spark = at(target(group+0x64+4*i));
            spark[0x14] = 0;
            spark[0x128] = 1;
            for (unsigned j = 0; j < 32; ++j) {
                auto *particle = at(target(spark+0x94+4*j));
                particle[4] = 0;
                put(particle+0x1c,100);
                put(particle+0x20,0);
                put(particle+0x24,3);
                put(particle+0x2c,7);
            }
        }
        put(panel+0xac,UINT32_MAX);
    }
    void setupStageFrame(uint32_t labels,const OriginalStageController &stage) {
        // 1014C440, game panel slots 29..31 follow the combo movies.
        if (!following->bindTutorialFrame || !following->tutorialCaptionSpace)
            throw Error("Missing tutorial frame services");
        following->bindTutorialFrame(stage);
        const auto movies = create(12);
        link(labels,0x94,movies);
        for (unsigned i = 0; i < 3; ++i) put(at(movies,i*4),29+i);
        put(at(labels,0x98),3);
        auto copy = [](uint8_t *dst,size_t limit,const std::string &src) {
            if (src.size() >= limit) throw Error("Oversized tutorial binding");
            std::memcpy(dst,src.c_str(),src.size()+1);
        };
        auto part = [&](unsigned slot,const std::string &name,const std::string &image) {
            auto *item = at(labels,0x9c+slot*0xd8);
            put(item+0x14,29);
            copy(item+0x18,32,name);
            copy(item+0x38,64,image);
            return item;
        };
        constexpr const char *difficultyNames[] = {"frame_dif_b","frame_dif_m","frame_dif_h","frame_dif_wh"};
        part(0,"frame_round","frame_round_0"+std::to_string(stage.mode));
        part(1,"frame_dif",difficultyNames[stage.difficulty]);
        auto text = [&](uint8_t *item,unsigned movie,const std::string &name,unsigned style,
                        unsigned alignment,const std::string &source,bool white) {
            put(item+0x45c,movie);
            copy(item+0x460,64,name);
            put(item+16,21);
            put(item+20,style);
            put(item+24,alignment);
            const float ink[] = {100.f/255,53.f/255,11.f/255,1};
            if (!white) std::memcpy(item+0x42c,ink,sizeof(ink));
            const auto label = TutorialController::decodeLabel(source);
            std::memcpy(item+0x1c,label.data(),label.size()*2);
        };
        for (unsigned i = 0; i < 2; ++i) {
            const std::string suffix = i ? "_rival" : "_you";
            const std::string color = (stage.movieSettings[0]^i) ? "_blue" : "_red";
            const unsigned base = 2+3*i;
            part(base,"player"+suffix,"player"+suffix+color);
            part(base+1,"orb"+suffix,"orb"+color);
            const auto &player = stage.framePlayers[i];
            auto *portrait = part(base+2,"characard_s"+suffix,player.portrait);
            put(portrait+16,23);
            put(portrait+0x78,3);
            put(portrait+0x7c,3);
            put(portrait+0x94,uint32_t(player.offset[0]));
            put(portrait+0x98,uint32_t(player.offset[1]));
            portrait[0xb4] = portrait[0xc0] = 1;
            put(portrait+0xc4,i ? 609 : 14);
            put(portrait+0xc8,1245);
            put(portrait+0xcc,144);
            put(portrait+0xd0,94);
        }
        for (unsigned i = 0; i < 2; ++i) {
            const std::string suffix = i ? "_rival" : "_you";
            const auto &player = stage.framePlayers[i];
            const char *names[] = {"area","name","shop"};
            for (unsigned j = 0; j < 3; ++j) {
                auto *field = at(labels,0xccc+(2*j+i)*0x4bc);
                text(field,29,names[j]+suffix,8,0,player.text[j],false);
                if (j == 2) field[0x4b1] = 1;
            }
            auto *title = at(labels,0x2934+i*0x53c);
            text(title,29,"torina"+suffix,16,0,player.text[3],false);
            title[0x4b0] = 1;
            copy(title+0x4bc,128,player.text[3]);
        }
        auto *caption = at(labels,0x75c);
        put(caption+0x14,2);
        copy(caption+0x18,64,"mn");
        put(caption+0x60,0);
        put(caption+0x64,2);
        put(caption+0x68,15);
        put(caption+0x7c,21);
        put(caption+0x80,5);
        const float advance = following->tutorialCaptionSpace();
        std::memcpy(caption+0xa4,&advance,4);
        const auto child = create(0x4bc);
        link(labels,0x75c+0x5c,child);
        auto *song = at(child);
        put(song,0x102939c8);
        song[12] = song[13] = song[0x4b0] = 1;
        for (unsigned off : {0x424,0x428,0x42c,0x430,0x434,0x438,0x4ac})
            put(song+off,0x3f800000);
        for (unsigned i = 0; i < 4; ++i) put(caption+0x6c+4*i,0x3f800000);
        text(song,2,"mn",15,5,stage.songTitle,true);
        auto *title = at(labels,0x810);
        text(title,2,"mn",15,5,stage.frameTitle,true);
        title[12] = 0;
        *at(labels,0x33ac) = stage.mode == 6;
        put(at(labels,0x33b0),stage.frameOption);
        link(labels,0x64,labels);
        put(at(labels,0x68),0x1014c2a0);
    }
    void initPanelList(uint32_t owner,unsigned offset) {
        put(at(owner,offset),0x1028d6b4);
        const auto proxy = create(4);
        link(owner,offset+4,proxy);
        link(proxy,0,owner,offset+4);
        const auto head = create(12);
        link(owner,offset+24,head);
        link(head,0,head);
        link(head,4,head);
    }
    void appendPanelObject(uint32_t owner,unsigned offset,uint32_t object) {
        auto *list = at(owner,offset);
        const auto head = target(list+24);
        const auto tail = target(at(head,4));
        const auto node = create(12);
        link(node,0,head);
        link(node,4,tail);
        link(node,8,object);
        link(tail,0,node);
        link(head,4,node);
        put(list+28,word(list+28)+1);
    }
    void dropPanelList(uint8_t *p,unsigned offset) {
        if (word(p+offset+24)) {
            const auto head = target(p+offset+24);
            auto node = target(at(head));
            while (node != head) {
                auto next = target(at(node));
                release(node);
                node = next;
            }
            release(head);
        }
        if (word(p+offset+4)) release(target(p+offset+4));
        std::memset(p+offset,0,32);
    }
    // 124A3EFC holds distinct jacket bindings in registration order.
    std::array<uint32_t,2> modeJackets{};
    void releaseUnlocks(uint32_t sub) {
        modeJackets = {};
        auto *p = at(sub);
        for (unsigned field = 0x74; field <= 0xfc; field += 4) {
            if (!word(p+field)) continue;
            const auto block = target(p+field);
            if (field < 0x98 && word(at(block,0x18))) release(target(at(block,0x18)));
            if ((field == 0xe8 || field == 0xec) && word(at(block,0x5c)))
                release(target(at(block,0x5c)));
            release(block);
        }
        for (unsigned offset : {0x64,0x6c,0x104,0x110})
            if (word(p+offset)) release(target(p+offset));
        dropPanelList(p,0x44);
        release(sub);
    }
    void bindUnlocks(uint32_t sub,unsigned slot = 2) {
        const unsigned priority = slot < 2 ? 26 : 18;
        if (!(slot < 2 ? bool(following->bindResultUnlocks) : bool(following->bindUnlocks)) ||
            !following->captionSpace)
            throw Error("Missing unlock graphics services");
        auto *p = at(sub);
        put(p+16,priority);
        auto add = [&](unsigned offset,unsigned size) {
            const auto id = create(size);
            link(sub,offset,id);
            return id;
        };
        for (unsigned field : {0x64,0x6c}) {
            const unsigned count = field == 0x64 ? 11 : 9;
            const auto table = add(field,4*count);
            put(p+field+4,count);
            for (unsigned i = 0; i < count; ++i) put(at(table,4*i),i+1);
        }
        if (slot < 2) following->bindResultUnlocks(slot);
        else following->bindUnlocks();
        for (unsigned i = 0; i < 9; ++i) {
            const auto effect = add(0x74+4*i,0x5c);
            auto *e = at(effect);
            put(e,0x10293a5c);
            e[12] = e[13] = 1;
            put(e+0x14,7);
            const auto path = PostCaution::unlockMovies[11+i].name;
            const auto bytes = unsigned(std::strlen(path))+1;
            const auto name = create(bytes);
            link(effect,0x18,name);
            std::memcpy(at(name),path,bytes);
            put(e+0x1c,12+i);
            put(e+0x48,UINT32_MAX);
            for (unsigned off : {0x4c,0x50,0x54}) put(e+off,0xbf800000);
            appendPanelObject(sub,0x44,effect);
        }
        struct Part { unsigned movie; const char *name; };
        constexpr Part parts[] = {
            {1,"mj"},{1,"mj_base"},{1,"open_dif_00"},{1,"open_dif_01"},
            {1,"open_dif_02"},{1,"open_dif_03"},{2,"characard_s"},{2,"card_element"},
            {3,"characard_s"},{3,"reflesia_card_element"},{4,"icon"},{4,"item_title"},
            {4,"item_info"},{5,"item_title"},{6,"reflesia_icon"},{6,"reflesia_title"},
            {6,"reflesia_info"},{7,"mj"},{8,"return_as_01"},{8,"return_as_10"}
        };
        for (unsigned i = 0; i < std::size(parts); ++i) {
            const auto block = add(0x98+4*i,0xd8);
            auto *q = at(block);
            put(q,0x10293c64);
            q[12] = q[13] = 1;
            put(q+0x14,parts[i].movie);
            std::memcpy(q+0x18,parts[i].name,std::strlen(parts[i].name)+1);
            put(q+0x84,UINT32_MAX);
            put(q+0x9c,0xbf800000);
            put(q+0xa0,0xbf800000);
            for (unsigned j = 0; j < 4; ++j) put(q+0xa4+4*j,0x3f800000);
            appendPanelObject(sub,0x44,block);
        }
        put(at(target(p+0xc0),0xb8),0x80000001u);
        for (unsigned i = 0; i < 2; ++i) {
            const auto id = target(p+(i ? 0xdc : 0x98));
            put(at(id,0xd4),3);
            if (slot == 2) modeJackets[i] = id;
        }
        auto initText = [&](uint32_t block,unsigned movie,const char *name,unsigned style) {
            auto *q = at(block);
            put(q,0x102939c8);
            q[12] = q[13] = q[0x4b0] = 1;
            put(q+16,priority+1);
            put(q+20,style);
            for (unsigned off : {0x424,0x428,0x438,0x4ac}) put(q+off,0x3f800000);
            put(q+0x45c,movie);
            std::memcpy(q+0x460,name,std::strlen(name)+1);
            return q;
        };
        for (unsigned i = 0; i < 2; ++i) {
            const auto caption = add(0xe8+4*i,0xb4);
            auto *q = at(caption);
            put(q,0x1028f514);
            q[12] = q[13] = 1;
            put(q+0x14,1);
            const char *name = i ? "art_name" : "music_name";
            std::memcpy(q+0x18,name,std::strlen(name)+1);
            put(q+0x60,i);
            put(q+0x64,1);
            put(q+0x68,14);
            put(q+0x78,0x3f800000);
            put(q+0x7c,priority+1);
            put(q+0x98,UINT32_MAX);
            const float advance = following->captionSpace();
            std::memcpy(q+0xa4,&advance,4);
            const auto text = create(0x4bc);
            link(caption,0x5c,text);
            initText(text,1,name,14);
            appendPanelObject(sub,0x44,caption);
        }
        for (unsigned i = 0; i < 3; ++i) {
            const auto block = add(0xf0+4*i,0x4bc);
            auto *q = initText(block,i == 2 ? 5 : 2+i,i == 2 ? "text" : "card_name",i == 2 ? 8 : 10);
            put(q+24,5);
            constexpr float dark[] = {89.f/255,53.f/255,18.f/255};
            constexpr float white[] = {1,1,1};
            std::memcpy(q+0x42c,i == 1 ? white : dark,12);
            appendPanelObject(sub,0x44,block);
        }
        auto *button = at(add(0xfc,0x1f0));
        cardButton(button,true);
        attachCardButton(button,4,"item_set_bt",10);
        std::memcpy(button+0xe5,"touch",6);
        link(sub,0x14,sub);
        put(p+0x18,0x100050e0);
    }
    void dropStageMain(uint32_t game) {
        if (word(at(game,64))) {
            const auto recording = target(at(game,64));
            if (word(at(recording,64))) release(target(at(recording,64)));
            release(recording);
        }
        if (word(at(game,0xcc))) release(target(at(game,0xcc)));
        if (word(at(game,0xc8))) {
            const auto objects = target(at(game,0xc8));
            dropRemainingPools(objects);
            if (word(at(objects,4))) dropStageNotes(target(at(objects,4)));
            release(objects);
        }
        if (word(at(game,0x58))) {
            const auto panel = target(at(game,0x58));
            auto *manager = at(panel);
            if (word(manager+0x64)) {
                auto *ready = at(target(manager+0x64),0x94);
                if (word(ready)) release(target(ready));
            }
            if (word(manager+0x98)) {
                const auto lanes = target(manager+0x98);
                for (unsigned i = 0; i < 12; ++i) {
                    auto *entry = at(lanes,0x64+4*i);
                    if (word(entry)) dropTutorialPanel(target(entry));
                }
                dropTutorialPanel(lanes);
            }
            if (word(manager+0x9c)) {
                const auto group = target(manager+0x9c);
                for (unsigned i = 0; i < 6; ++i) {
                    auto *entry = at(group,0x64+4*i);
                    if (!word(entry)) continue;
                    const auto child = target(entry);
                    for (unsigned j = 0; j < 32; ++j) {
                        auto *item = at(child,0x94+4*j);
                        if (word(item)) release(target(item));
                    }
                    for (unsigned field : {0x70,0x74})
                        if (word(at(child,field))) dropTutorialPanel(target(at(child,field)));
                    dropTutorialPanel(child);
                }
                dropTutorialPanel(group);
            }
            for (unsigned off : {0x94,0x90}) {
                if (!word(manager+off)) continue;
                const auto pool = target(manager+off);
                for (unsigned i = 0; i < (off == 0x94 ? 70u : 100u); ++i) {
                    auto *slot = at(pool,0x64+4*i);
                    if (word(slot)) dropTutorialPanel(target(slot));
                }
                dropTutorialPanel(pool);
            }
            if (word(manager+0x8c)) {
                const auto queue = target(manager+0x8c);
                if (word(at(queue,4))) release(target(at(queue,4)));
                release(queue);
            }
            if (word(manager+0x88)) {
                auto *movies = at(target(manager+0x88),0x64);
                if (word(movies)) release(target(movies));
            }
            if (word(manager+0x84)) {
                auto *gauges = at(target(manager+0x84));
                if (word(gauges+0x11c)) release(target(gauges+0x11c));
                for (unsigned off = 0xa4; off <= 0x118; off += 4)
                    if (word(gauges+off)) release(target(gauges+off));
                for (unsigned off = 0x6c; off <= 0xa0; off += 4) {
                    if (!word(gauges+off)) continue;
                    const auto effect = target(gauges+off);
                    if (word(at(effect,0x18))) release(target(at(effect,0x18)));
                    release(effect);
                }
                if (word(gauges+0x64)) release(target(gauges+0x64));
            }
            if (word(manager+0x80)) {
                auto *score = at(target(manager+0x80));
                for (unsigned off : {0x68,0x64})
                    if (word(score+off)) release(target(score+off));
            }
            if (word(manager+0x7c)) {
                auto *chips = at(target(manager+0x7c));
                for (unsigned i = 0; i < 6; ++i) {
                    auto *slot = chips+0x94+4*i;
                    if (!word(slot)) continue;
                    const auto chip = target(slot);
                    if (word(at(chip,0x64))) release(target(at(chip,0x64)));
                    dropTutorialPanel(chip);
                }
            }
            if (word(manager+0x78)) {
                auto *background = at(target(manager+0x78));
                for (unsigned off : {0xa8,0x94})
                    if (word(background+off)) release(target(background+off));
            }
            if (word(manager+0x74)) {
                auto *frame = at(target(manager+0x74));
                for (unsigned off : {0x75c+0x5c,0x94})
                    if (word(frame+off)) release(target(frame+off));
            }
            if (word(manager+0x6c)) {
                auto *array = at(target(manager+0x6c),0x64);
                if (word(array)) release(target(array));
            }
            if (word(manager+0x68)) {
                auto *damage = at(target(manager+0x68));
                for (unsigned off : {0x70,0x6c,0x64})
                    if (word(damage+off)) release(target(damage+off));
            }
            for (unsigned off : {0x88,0x84,0x80,0x7c,0x78,0x74,0x70,0x6c,0x68,0x64})
                if (word(manager+off)) dropTutorialPanel(target(manager+off));
            for (unsigned off : {0xa8,0xa0})
                if (word(manager+off)) release(target(manager+off));
            dropTutorialPanel(panel);
        }
        if (word(at(game,0x3c))) {
            auto *sheet = at(target(at(game,0x3c)));
            if (word(sheet+0x98)) release(target(sheet+0x98));
        }
        for (unsigned field : {4,8,0x50,0x3c,0x4c})
            if (word(at(game,field))) release(target(at(game,field)));
        release(game);
    }
    void releaseFollowing(unsigned id,uint8_t *p,bool retired = false) {
        if (id == 31) {
            if (following->stopEndAudio) following->stopEndAudio();
            guestEndAge = gameOverAge = 0;
            dropPanelList(p,144);
            for (auto it = selectBlocks.rbegin(); it != selectBlocks.rend(); ++it) release(*it);
            selectBlocks.clear();
        } else if (id == 26) {
            for (unsigned offset : {348,344})
                if (word(p+offset)) releaseUnlocks(target(p+offset));
            resultAge = 0;
            resultNext = {};
            resultRankAge = 0;
            resultRankOut = false;
            resultNumbers = {};
            resultControls = {};
            resultAreas = {};
            dropPanelList(p,144);
            for (auto it = selectBlocks.rbegin(); it != selectBlocks.rend(); ++it) release(*it);
            selectBlocks.clear();
        } else if (id == 37) {
            activeSession.reset();
            activeController.reset();
            activeSheet.reset();
            stageRequest = {};
            tutorialTouch = {};
            tutorialCues.reset();
            stageRuntime = {};
            touchField = {};
            if (following->cleanupTutorial) following->cleanupTutorial(false);
            if (word(p+72)) dropStageMain(target(p+72));
        } else if (id == 35) {
            if (overlayOwner) overlayOwner->hide();
            for (auto it = selectBlocks.rbegin(); it != selectBlocks.rend(); ++it) release(*it);
            selectBlocks.clear();
            vs = {};
            if (word(p+248)) release(target(p+248));
            dropPanelList(p,216);
        } else if (id == 25) {
            following->preview.release(musicPanels.preview);
            memoryLayers = {};
            recommendations = {};
            recommendationLayout = {};
            musicFriends.clear();
            selectControls = shopControls = {};
            releaseMusicPanels();
            for (auto it = selectBlocks.rbegin(); it != selectBlocks.rend(); ++it) release(*it);
            selectBlocks.clear();
            for (unsigned field : {0x1ec,0x1d4}) {
                if (word(p+field)) release(target(p+field));
                put(p+field,0);
            }
            dropPanelList(p,0x98);
        } else if (id == 23) {
            if (word(p+0x11c)) {
                const auto child = target(p+0x11c);
                auto *panel = at(child);
                for (unsigned field = 0x70; field <= 0xa4; field += 4)
                    if (word(panel+field)) release(target(panel+field));
                if (word(panel+0x64)) release(target(panel+0x64));
                dropPanelList(panel,0x44);
                release(child);
                put(p+0x11c,0);
            }
            if (word(p+0x118)) {
                const auto overlay = target(p+0x118);
                if (word(at(overlay,0x44))) release(target(at(overlay,0x44)));
                release(overlay);
                put(p+0x118,0);
            }
            if (word(p+0x120)) {
                const auto sub = target(p+0x120);
                releaseUnlocks(sub);
                put(p+0x120,0);
            }
            for (unsigned field = 0xb8; field <= 0x114; field += 4)
                if (word(p+field)) {
                    release(target(p+field));
                    put(p+field,0);
                }
            if (word(p+0x90)) {
                release(target(p+0x90));
                put(p+0x90,0);
            }
            dropPanelList(p,0x98);
        } else if (id == 24) {
            for (unsigned offset : {0xb8,0xbc,0xc0,0xc4,0xc8,0xcc,0xb0}) {
                if (!word(p+offset)) continue;
                const auto block = target(p+offset);
                if ((offset == 0xb8 || offset == 0xbc) && word(at(block,0x18)))
                    release(target(at(block,0x18)));
                release(block);
                put(p+offset,0);
            }
            dropPanelList(p,0x90);
        } else if (id == 27 && word(p+0x48)) {
            const auto child = target(p+0x48);
            if (word(at(child,0x3c))) release(target(at(child,0x3c)));
            activeSession.reset();
            tutorialTouch = {};
            tutorialEndButton = {};
            tutorialCues.reset();
            if (following->cleanupTutorial) following->cleanupTutorial(p[0x4e] != 0);
            activeController.reset();
            activeSheet.reset();
            if (word(at(child,0x44))) {
                const auto game = target(at(child,0x44));
                dropStageMain(game);
            }
            if (word(at(child,0x34))) release(target(at(child,0x34)));
            release(child);
            put(p+0x48,0);
        }
        interruptScene = {};
        if (following) following->release(id);
        if (id == 31 && retired) {
            following->postCoinEnd();
            if (followingSelection) followingSelection->testEnabled = true;
        }
        if (followingSelection && id == 24) followingSelection->testEnabled = true;
        followingSelection = nullptr;
        following = nullptr;
        followingId = 0;
        tutorialMultiTouch = info.supplementalTouch = false;
        info.supplementalPoints = 0;
        followingOwner = emptyId;
    }
    PostCaution *battleServices = nullptr;
    void stepBattle(unsigned id,uint8_t *scene,uint8_t *seq,unsigned argument) {
        // 1006ABF0 -> 1006AC90. A nonzero resume argument overrides +88.
        const auto phase = word(scene+44);
        if (!phase) { put(scene+44,1); return; }
        if (phase > 3) return;
        if (!battleServices) throw Error("Missing battle flow owner");
        const auto child = phase == 1 ? 25u : phase == 3 ? emptyId :
                           argument ? argument : battleServices->nextBattleScene(word(scene+48));
        if (phase != 3) put(scene+48,child);
        if (child == emptyId) {
            if (!router->pop(id,seq,0)) throw Error("Battle return mailbox full");
            return;
        }
        battleServices->beforeBattleScene(child);
        if (!router->push(id,seq,child,phase == 1 ? 0 : word(scene+52),false))
            throw Error("Battle child mailbox full");
        if (phase == 1) put(scene+44,2);
        else put(scene+52,0);
    }
    // 1036C990..1036C99C. The view array and its free list are shared
    // across folder resets and live until the last folder is detached.
    struct MusicPanelPool {
        std::vector<uint32_t> allocations;
        uint32_t array = emptyId, jackets = emptyId, folder = emptyId;
        uint32_t first = 0, used = 0;
        PostCaution::MusicPanelLayout layout{};
        PostCaution::MusicFrame frame{};
        PostCaution::Preview::State preview{};
        std::array<Title::StartButton,PostCaution::musicPanelCount> cards{};
        std::array<unsigned,PostCaution::musicPanelCount> assignedAt{};
        std::array<StartArea,15> jumps{};
        std::array<Title::StartButton,15> jumpButtons{};
        Title::StartButton bar, swipe, friendSwipe, sortButton;
        std::array<Title::StartButton,6> genres{};
        std::array<Title::StartButton,7> info{};
        std::array<Title::StartButton,2> options{};
        std::array<Title::StartButton,4> menuButtons{};
        unsigned ticks = 0, captionStart = 0;
        int swipeDelta = 0, friendDelta = 0;
        bool genreOut = false, jacketQueued = false;
        PostCaution::SelectedMusic selection{};
    } musicPanels;
    uint32_t panelAllocate(unsigned size) {
        const auto id = create(size);
        try { musicPanels.allocations.push_back(id); }
        catch (...) { release(id); throw; }
        return id;
    }
    void releaseMusicPanels() {
        // 10126300 -> 10125E00. Reclaim even a partially built graph.
        for (auto it = musicPanels.allocations.rbegin(); it != musicPanels.allocations.rend(); ++it)
            release(*it);
        musicPanels = {};
    }
    static constexpr unsigned panelStride = 204;
    static constexpr unsigned panelOffset(unsigned slot) { return 4+panelStride*slot; }
    void resetMusicViews() {
        // 10124650 runs 10009240 again, then dispatches +20 to every view.
        auto &pool = musicPanels;
        constexpr auto count = PostCaution::musicPanelCount;
        pool.first = ((pool.array+1)<<16) | panelOffset(0);
        pool.used = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto base = panelOffset(i);
            auto *p = at(pool.array,base);
            if (i+1 < count) link(pool.array,base+200,pool.array,panelOffset(i+1));
            else put(p+200,0);
            p[12] = p[13] = p[93] = 0;
            p[92] = 1;
            for (unsigned off : {32,44,48,52,56}) put(p+off,0);
            put(p+60,UINT32_MAX);
            auto *clear = at(target(p+184));
            clear[12] = 0;
            put(clear+40,UINT32_MAX);
            *at(target(clear+28),12) = *at(target(clear+32),12) = 0;
        }
    }
    void appendMusicNode(uint32_t head,uint32_t item) {
        const auto node = panelAllocate(12);
        const auto tail = target(at(head,4));
        link(node,0,head);
        link(node,4,tail);
        link(node,8,item);
        link(tail,0,node);
        link(head,4,node);
    }
    void bindMusicView(unsigned index) {
        // 1011EC40 and its 101237A0 clear-mark child. Movie numbers are
        // one-based across the eleven selection exports and all panel sets.
        const auto owner = musicPanels.array, base = panelOffset(index);
        const unsigned movie = 12+index*8;
        auto *p = at(owner,base);
        auto attach = [&](unsigned offset,unsigned size) {
            const auto id = panelAllocate(size);
            link(owner,base+offset,id);
            return id;
        };
        auto component = [&](uint32_t id) {
            appendMusicNode(target(p+132),id);
            put(p+136,word(p+136)+1);
        };
        auto part = [&](uint32_t id,const char *name,const char *key,bool visible) {
            selectImage(at(id),movie,name,key,visible);
        };
        put(p+16,57);
        put(p+36,0x3f800000);
        put(p+40,0x3f800000);
        p[92] = p[94] = 1;
        auto *button = at(attach(28,108));
        cardButton(button,false);
        put(button,0x10293f04);
        button[4] = button[104] = 1;
        put(button+48,1);
        // 1036C9B8 is shared by the panel and CUIBaseButton.
        constexpr int32_t bounds[] = {18,22,308,140};
        std::memcpy(p+76,bounds,sizeof bounds);
        std::memcpy(button+16,bounds,sizeof bounds);
        auto *table = at(attach(100,24));
        put(p+104,6);
        for (unsigned i = 0; i < 6; ++i) put(table+4*i,movie+i);
        const char *parts[] = {"mjs","card_dif_base","main_difas","main_skillas_01",
                               "main_skillas_10","card_rank","card_rank_base","card_base_sdw"};
        for (unsigned i = 0; i < 8; ++i) {
            const auto id = attach(144+i*4,216);
            part(id,parts[i],i == 6 ? "match_card_rank_base" : i == 7 ? parts[i] : nullptr,i == 2 || i == 7);
            if (i == 7) { put(at(id,16),61); at(id)[180] = 1; }
            component(id);
        }
        const auto jacket = target(p+144);
        put(at(jacket,212),1);
        appendMusicNode(musicPanels.jackets,jacket);
        for (unsigned i = 0; i < 2; ++i) {
            const char *name = i ? "card_art_name" : "card_music_name";
            const auto caption = attach(176+4*i,180);
            auto *q = at(caption);
            put(q,0x1028f514);
            q[12] = q[13] = 1;
            put(q+20,movie);
            std::memcpy(q+24,name,std::strlen(name)+1);
            put(q+96,i);
            put(q+104,13);
            // 10184230 and 10184260 initialize separate caption and text colors.
            constexpr float green[] = {43.f/255,111.f/255,7.f/255,1.f};
            std::memcpy(q+108,green,sizeof green);
            put(q+124,56);
            put(q+152,UINT32_MAX);
            std::memcpy(q+164,&musicPanels.layout.space,sizeof(float));
            const auto text = panelAllocate(0x4bc);
            link(caption,92,text);
            auto *t = at(text);
            put(t,0x102939c8);
            t[12] = t[13] = t[0x4b0] = 1;
            put(t+16,56);
            put(t+20,13);
            for (unsigned off : {0x424,0x428,0x438,0x4ac}) put(t+off,0x3f800000);
            put(t+0x45c,movie);
            std::memcpy(t+0x460,name,std::strlen(name)+1);
            component(caption);
        }
        const auto mark = attach(184,44);
        auto *m = at(mark);
        put(m,0x1028f6a8);
        m[13] = 1;
        put(m+16,58);
        const auto layers = panelAllocate(8);
        link(mark,20,layers);
        put(m+24,2);
        put(at(layers),movie+6);
        put(at(layers,4),movie+7);
        put(m+36,movie);
        const auto effect = panelAllocate(92);
        link(mark,28,effect);
        auto *e = at(effect);
        put(e,0x10293a5c);
        e[13] = 1;
        put(e+20,movie);
        constexpr char clearName[] = "card_clear";
        const auto name = panelAllocate(sizeof clearName);
        link(effect,24,name);
        std::memcpy(at(name),clearName,sizeof clearName);
        put(e+72,UINT32_MAX);
        for (unsigned off : {76,80,84}) put(e+off,0xbf800000);
        const auto image = panelAllocate(216);
        link(mark,32,image);
        part(image,clearName,"match_card_clear_00",false);
        put(at(image,16),58);
        at(image)[180] = 1;
        component(mark);
    }
    void createMusicViews() {
        auto &pool = musicPanels;
        if (pool.array != emptyId) return;
        if (!following->bindMusicPanels) throw Error("Missing music panel movies");
        pool.layout = following->bindMusicPanels();
        constexpr auto count = PostCaution::musicPanelCount;
        pool.allocations.reserve(1984);
        pool.jackets = panelAllocate(12);
        link(pool.jackets,0,pool.jackets);
        link(pool.jackets,4,pool.jackets);
        pool.array = panelAllocate(4+panelStride*count);
        put(at(pool.array),count);
        // 10009160 constructs every list before 10125EF0 initializes the movies.
        for (unsigned i = 0; i < count; ++i) {
            const auto base = panelOffset(i);
            put(at(pool.array,base),0x1028f7dc);
            put(at(pool.array,base+108),0x1028d6b4);
            const auto proxy = panelAllocate(4);
            link(pool.array,base+112,proxy);
            link(proxy,0,pool.array,base+112);
            const auto head = panelAllocate(12);
            link(pool.array,base+132,head);
            link(head,0,head);
            link(head,4,head);
        }
        for (unsigned i = 0; i < count; ++i) bindMusicView(i);
        resetMusicViews();
    }
    void createMusicFolder(uint32_t catalog) {
        if (!following->musicPanelRecords) throw Error("Missing music record provider");
        createMusicViews();
        auto &pool = musicPanels;
        // 10125CC0 creates 3780 logical records. These are independent
        // of the sixty reusable 1011EA20 views.
        pool.folder = panelAllocate(0x99c24);
        link(catalog,4,pool.folder);
        auto *folder = at(pool.folder);
        put(folder,0x1028f640);
        put(folder+4,2);
        folder[8] = folder[10] = 1;
        put(folder+12,7);
        put(folder+32,UINT32_MAX);
        put(folder+44,0x3f800000);
        put(folder+56,10);
        for (unsigned i = 0; i < 3780; ++i) {
            const auto offset = 9072+124*i;
            auto *p = folder+offset;
            put(p,0x1028f7a0);
            p[12] = p[13] = p[36] = p[37] = 1;
            put(p+32,UINT32_MAX);
            put(p+116,UINT32_MAX);
            // Folder-relative byte offsets retain all 32 bits for this 615 KiB owner.
            put(folder+477792+4*i,offset);
        }
        resetMusicViews();
        put(folder+629712,34);
        put(folder+629716,5);
        put(folder+629720,3);
        put(folder+629724,768);
        put(folder+629728,uint32_t(pool.layout.stepX));
        put(folder+629732,uint32_t(pool.layout.stepY));
        put(folder+629736,uint32_t(pool.layout.left));
        put(folder+629740,uint32_t(pool.layout.top));
        put(folder+629748,0x3f800000);
        put(folder+629752,57);
        const auto movie = panelAllocate(4);
        link(pool.folder,629756,movie);
        put(at(movie),12+8*PostCaution::musicPanelCount);
        put(folder+629760,1);
        put(folder+629764,0x10293ecc);
        put(folder+629768,0x3f800000);
        put(folder+629776,0x3f800000);
        following->musicPanelRecords(at(catalog),blocks.at(catalog).size);
    }
    void createMusicSelect(uint32_t owner) {
        // 100E3220. The scene, its embedded button and the music data
        // owner have separate lifetimes. The selection tree starts empty.
        auto *p = at(owner);
        p[0x81] = 1;
        initPanelList(owner,0x98);
        cardButton(p+0x130,false);
        put(p+0x130,0x10293f04);
        std::memset(p+0x1a9,1,30);
        put(p+0x1c8,UINT32_MAX);
        p[0x1cc] = p[0x201] = 1;
        const auto proxy = create(4);
        link(owner,0x1d4,proxy);
        link(proxy,0,owner,0x1d4);
        const auto head = create(20);
        link(owner,0x1ec,head);
        for (unsigned field : {0u,4u,8u}) link(head,field,head);
        at(head)[16] = at(head)[17] = 1;
        for (unsigned field : {0x208,0x20c,0x210}) put(p+field,UINT32_MAX);
    }
    // The dispatcher owns these blocks. Allocate them on its thread
    // before submitting the image loads, preserving 100E41E0 ordering.
    std::vector<uint32_t> selectBlocks;
    uint32_t selectAllocate(unsigned size) {
        const auto id = create(size);
        try { selectBlocks.push_back(id); }
        catch (...) { release(id); throw; }
        return id;
    }
    uint32_t selectChild(uint32_t owner,unsigned field,unsigned size) {
        const auto id = selectAllocate(size);
        link(owner,field,id);
        return id;
    }
    void selectAppend(uint32_t owner,unsigned offset,uint32_t object) {
        auto *list = at(owner,offset);
        const auto head = target(list+24);
        const auto tail = target(at(head,4));
        const auto node = selectAllocate(12);
        link(node,0,head);
        link(node,4,tail);
        link(node,8,object);
        link(tail,0,node);
        link(head,4,node);
        put(list+28,word(list+28)+1);
    }
    void selectMovieTable(uint32_t owner,unsigned field,unsigned count,unsigned first) {
        const auto table = selectChild(owner,field,4*count);
        put(at(owner,field+4),count);
        for (unsigned i = 0; i < count; ++i) put(at(table,4*i),first+i);
    }
    static void selectImage(uint8_t *p,unsigned movie,const char *marker,const char *key,bool visible) {
        put(p,0x10293c64);
        p[12] = visible;
        p[13] = 1;
        put(p+20,movie);
        std::memcpy(p+24,marker,std::strlen(marker)+1);
        if (key) std::memcpy(p+56,key,std::strlen(key)+1);
        put(p+132,UINT32_MAX);
        for (unsigned off : {156,160}) put(p+off,0xbf800000);
        for (unsigned off : {164,168,172,176}) put(p+off,0x3f800000);
    }
    uint32_t selectComposition(unsigned parent,unsigned movie,bool visible,bool attached) {
        const auto id = selectAllocate(92);
        auto *p = at(id);
        put(p,0x10293a5c);
        p[12] = visible;
        p[13] = 1;
        put(p+20,parent);
        put(p+28,movie);
        p[33] = attached;
        put(p+72,UINT32_MAX);
        for (unsigned off : {76,80,84}) put(p+off,0xbf800000);
        return id;
    }
    void selectCompositionName(uint32_t id,const char *name) {
        const auto length = unsigned(std::strlen(name))+1;
        const auto text = selectChild(id,24,length);
        std::memcpy(at(text),name,length);
    }
    static void selectButton(uint8_t *p,unsigned parent,const char *marker,unsigned movie = 0) {
        cardButton(p,movie != 0);
        attachCardButton(p,parent,marker,movie);
        if (movie) std::memcpy(p+229,"touch",6);
        else p[5] = 1; // 1005E490 keeps the user-layer button enabled.
    }
    PostCaution::MusicInfoLayout selectControls{}, shopControls{};
    void bindMusicInfo(uint32_t owner,unsigned parent = 3) {
        // Both 100E7380 and 1011A060 call 10121930 with their own parent and level.
        if (!following->bindMusicInfo || !following->captionSpace)
            throw Error("Missing music information services");
        const bool shop = parent != 3;
        const unsigned first = shop ? parent+1 : PostCaution::musicInfoFirst;
        const unsigned level = shop ? 29 : 54;
        auto &controls = shop ? shopControls : selectControls;
        controls = following->bindMusicInfo(shop);
        auto *p = at(owner);
        put(p+16,level);
        put(p+68,parent);
        selectMovieTable(owner,60,9,first);
        for (unsigned i = 0; i < PostCaution::musicAttachments.size(); ++i) {
            const auto &d = PostCaution::musicAttachments[i];
            const auto offset = first-PostCaution::musicInfoFirst;
            const auto id = selectComposition(d.parent == 3 ? parent : d.parent+offset,
                                              d.movie+offset,true,controls.attached[i]);
            link(owner,72+4*i,id);
            selectCompositionName(id,d.marker);
            selectAppend(owner,28,id);
        }
        const char *names[] = {
            "mj","main_mj_base","main_dif","main_kazari_ball_up","main_kazari_ball_down",
            "bpm_as_001","bpm_as_010","bpm_as_100","bpma_as_001","bpma_as_010","bpma_as_100",
            "bpmb_as_001","bpmb_as_010","bpmb_as_100"
        };
        for (unsigned i = 0; i < std::size(names); ++i) {
            const auto id = selectChild(owner,104+4*i,216);
            selectImage(at(id),i < 5 ? parent : i < 8 ? first : first+1,names[i],nullptr,true);
        }
        for (unsigned i = 0; i < 4; ++i) {
            auto *number = at(selectChild(owner,196+4*i,28));
            put(number,0x10293ebc);
            put(number+4,UINT32_MAX);
            put(number+8,UINT32_MAX);
            put(number+12,1);
            put(number+16,1);
            number[24] = 1;
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto id = selectChild(owner,160+4*i,180);
            auto *caption = at(id);
            const char *name = i ? "main_art_name" : "main_music_name";
            put(caption,0x1028f514);
            caption[12] = caption[13] = 1;
            put(caption+20,parent);
            std::memcpy(caption+24,name,std::strlen(name)+1);
            put(caption+96,i);
            put(caption+100,1);
            put(caption+104,14);
            put(caption+120,0x3f800000);
            put(caption+124,level);
            put(caption+152,UINT32_MAX);
            const auto advance = following->captionSpace();
            std::memcpy(caption+164,&advance,sizeof(float));
            auto *text = at(selectChild(id,92,0x4bc));
            put(text,0x102939c8);
            text[12] = text[13] = text[0x4b0] = 1;
            put(text+16,level);
            put(text+20,14);
            for (unsigned off : {0x424,0x428,0x438,0x4ac}) put(text+off,0x3f800000);
            put(text+0x45c,parent);
            std::memcpy(text+0x460,name,std::strlen(name)+1);
            selectAppend(owner,28,id);
        }
        selectButton(at(selectChild(owner,168,0x1f0)),parent,"main_decide_bt",first+2);
        selectButton(at(selectChild(owner,172,0x1f0)),parent,"main_change_bt",first+4);
        selectButton(at(selectChild(owner,176,0xc4)),parent,"mj");
        for (unsigned i = 0; i < 4; ++i)
            selectButton(at(selectChild(owner,180+4*i,0xc4)),first+5+i,"main_dif_base");
        link(owner,224,owner);
        put(p+228,0x10120cf0);
        p[253] = 1;
    }
    void bindMusicDetail(uint32_t owner) {
        // 10122F60 owns the hidden detail_score composition. 10073AA0
        // stores separate glyph families for the fractional place.
        constexpr unsigned movie = PostCaution::musicInfoFirst+9;
        auto *p = at(owner);
        p[12] = 0;
        put(p+16,44);
        selectMovieTable(owner,52,1,movie);
        const auto composition = selectComposition(0,0,true,false);
        link(owner,60,composition);
        at(composition)[34] = 1;
        selectAppend(owner,20,composition);
        const char *paths[] = {"score","miss_count","skill_point_10","skill_point_01"};
        constexpr unsigned widths[] = {4,4,3,1};
        for (unsigned i = 0; i < 4; ++i) {
            const auto id = selectChild(owner,64+i*4,900);
            initCommonNumber(id,movie,widths[i],8,44,paths[i],i == 3 ? "detail_ass_%02d" : "detail_as_%02d",
                             false,0,6,0,true);
            selectAppend(owner,20,id);
        }
        const char *prefixes[] = {"ar","just_col_red","just_col_blue"};
        const char *colors[] = {"","_red","_blue"};
        for (unsigned i = 0; i < 3; ++i) {
            const auto id = selectChild(owner,80+4*i,0x6bc);
            auto *number = at(id);
            put(number,0x10293b1c);
            number[12] = number[13] = 1;
            put(number+20,movie);
            put(number+24,3);
            for (unsigned digit = 0; digit < 10; ++digit) {
                for (unsigned field : {349u,1073u}) {
                    const auto key = std::string(field == 349 ? "detail_as" : "detail_ass")+
                                     colors[i]+"_0"+std::to_string(digit);
                    std::memcpy(number+field+64*digit,key.c_str(),key.size()+1);
                }
            }
            constexpr const char *places[] = {"_0010","_0100","_1000","_0001"};
            for (unsigned j = 0; j < 4; ++j) {
                const auto path = std::string(prefixes[i])+places[j];
                if (j != 3) std::memcpy(number+29+32*j,path.c_str(),path.size()+1);
                auto *digit = at(selectChild(id,j == 3 ? 1716 : 992+4*j,216));
                const auto *key = reinterpret_cast<const char *>(number+(j == 3 ? 1073 : 349));
                selectImage(digit,movie,path.c_str(),key,j == 0 || j == 3);
            }
            put(number+1032,UINT32_MAX);
            put(number+1036,0x10293ebc);
            put(number+1048,1);
            put(number+1052,1);
            number[1060] = number[1072] = 1;
            selectAppend(owner,20,id);
        }
        appendPanelObject(followingOwner,0x98,owner);
    }
    std::vector<PostCaution::FriendRow> musicFriends;
    void bindFriendCard(uint32_t owner,unsigned slot,int x,int y) {
        // 10166E50 and 10113D80. The three vectors each retain a single
        // component pointer in addition to the display list's reference.
        auto *card = at(owner);
        put(card,0x1028fcc4);
        put(card+4,uint32_t(x));
        put(card+8,uint32_t(y));
        card[12] = card[13] = 1;
        put(card+16,70);
        put(card+28,0x1028d6b4);
        const auto proxy = selectChild(owner,32,4);
        link(proxy,0,owner,32);
        const auto head = selectChild(owner,52,12);
        link(head,0,head);
        link(head,4,head);
        for (unsigned field : {60u,84u,108u}) {
            const auto v = selectChild(owner,field,4);
            link(v,0,owner,field);
        }
        auto retain = [&](unsigned field,uint32_t child) {
            const auto storage = selectChild(owner,field+12,4);
            link(storage,0,child);
            link(owner,field+16,storage,4);
            link(owner,field+20,storage,4);
            selectAppend(owner,28,child);
        };
        put(card+132,slot);
        const auto first = PostCaution::musicInfoFirst+10+slot*3;
        selectMovieTable(owner,20,3,first);
        const auto composition = selectComposition(first,first+1,false,false);
        retain(84,composition);
        selectCompositionName(composition,"friend_card_score");
        for (unsigned i = 0; i < 3; ++i) {
            const auto number = selectChild(owner,136+4*i,900);
            const std::string path = i == 2 ? "friend_card_as_small" : "friend_card_as_big";
            initCommonNumber(number,first+(i ? 2 : 1),i == 1 ? 4 : 1,18,70,path,path+"_%02d",
                             false,0,i ? 2 : 1,0,true);
            selectAppend(owner,28,number);
        }
        const auto portrait = selectAllocate(216);
        retain(60,portrait);
        selectImage(at(portrait),first,"characard_s","characard_s_999",true);
        const auto label = selectAllocate(0x4bc);
        retain(108,label);
        auto *text = at(label);
        put(text,0x102939c8);
        text[12] = text[13] = 1;
        put(text+16,70);
        put(text+20,12);
        put(text+24,5);
        for (unsigned off : {0x424,0x428,0x42c,0x430,0x434,0x438,0x4ac}) put(text+off,0x3f800000);
        put(text+0x45c,first);
        constexpr char name[] = "friend_card_name";
        std::memcpy(text+0x460,name,sizeof name);
        auto *button = at(selectChild(owner,148,0xc4));
        selectButton(button,first,"friend_card_waku");
        put(button+48,1);
        button[12] = 0;
    }
    void bindMusicFriends(uint32_t owner,unsigned sort) {
        if (!following->musicFriends || !following->bindFriendCards)
            throw Error("Missing music friend services");
        musicFriends = following->musicFriends();
        if (musicFriends.empty() || musicFriends.size() > 8) throw Error("Invalid music friend list");
        auto *p = at(owner);
        put(p+16,70);
        put(p+20,1);
        // 10113130 assembles up to eight rows. Use session indices for
        // the original player record and CP932 name pointers.
        const unsigned bytes = unsigned(musicFriends.size())*32;
        const auto rows = selectChild(owner,72,bytes);
        link(owner,76,rows,bytes);
        link(owner,80,rows,bytes);
        const auto layout = following->bindFriendCards();
        put(p+4,uint32_t(layout.x));
        put(p+8,uint32_t(layout.y));
        auto *list = at(selectChild(owner,24,136));
        put(list,0x1028fa98);
        cardButton(list+4,false);
        put(list+4,0x10293f04);
        list[8] = list[108] = 1;
        put(list+24,uint32_t(layout.y));
        put(list+28,768);
        put(list+32,uint32_t(layout.height));
        put(list+52,1);
        put(list+128,2);
        // 10112DD0 places all eight slots, including the initially empty ones.
        int x = layout.x;
        if (x+1320 < 768) x += 1320;
        for (unsigned i = 0; i < 8; ++i) {
            if (x > 768) x -= 1320;
            bindFriendCard(selectChild(owner,28+i*4,152),i,x,layout.y);
            x += 165;
        }
        put(p+88,sort);
        p[85] = sort <= 2;
        std::array<unsigned,8> order{0,1,2,3,4,5,6,7};
        if (sort < 2) {
            std::stable_sort(order.begin(),order.begin()+musicFriends.size(),[&](unsigned a,unsigned b) {
                const auto &left = musicFriends[a], &right = musicFriends[b];
                const auto lv = sort ? left.rank : left.points, rv = sort ? right.rank : right.points;
                return lv == rv ? left.stamp > right.stamp : int32_t(lv) > int32_t(rv);
            });
        }
        for (unsigned i = 0; i < musicFriends.size(); ++i) {
            const auto &row = musicFriends[order[i]];
            auto *q = at(rows,i*32);
            put(q,row.source);
            put(q+4,order[i]+1);
            put(q+8,row.character);
            put(q+12,row.rank);
            put(q+16,row.points);
            put(q+20,row.stamp);
        }
        appendPanelObject(followingOwner,0x98,owner);
    }
    PostCaution::Recommendations recommendations;
    PostCaution::RecommendationLayout recommendationLayout{};
    void prepareRecommendationList(uint32_t owner,unsigned group,unsigned positionMovie) {
        // 1012BD60 creates five selectable rows. 1012C410 binds a scroll
        // point to the same clipped region, including for an empty list.
        constexpr auto first = PostCaution::recommendationFirst;
        const auto count = unsigned(recommendations[group].size());
        const auto list = selectChild(owner,224+group*4,144);
        auto *p = at(list);
        put(p,0x1028f3a8);
        p[13] = 1;
        put(p+16,31);
        const auto items = selectChild(list,20,120);
        for (unsigned i = 0; i < 5; ++i) put(at(items,24*i+8),UINT32_MAX);
        put(p+24,5);
        put(p+28,count);
        p[32] = 1;
        put(p+36,1);
        for (unsigned field : {52u,68u}) copyRecommendationClip(p+field);
        p[84] = 1;
        put(p+88,UINT32_MAX);
        p[92] = count > 3;
        selectMovieTable(list,96,1,positionMovie);
        for (unsigned field : {120u,124u,128u}) put(p+field,UINT32_MAX);
        put(p+132,0x3f800000);
        const auto scroll = selectChild(list,104,0x5b0);
        auto *q = at(scroll);
        put(q,0x1028f59c);
        q[13] = 1;
        put(q+16,31);
        put(q+20,first);
        put(q+24,positionMovie);
        // The two name tokens identify position_range_l and position_range_r.
        put(q+56,0x1027743c);
        put(q+60,0x10277450);
        put(q+64,1);
        put(q+68,first);
        put(q+72,0x1029413c);
        q[77] = 1;
        put(q+80,5);
        put(q+112,7);
        for (unsigned field : {172u,264u,268u,392u}) put(q+field,UINT32_MAX);
        put(q+204,1);
        put(q+208,1);
        put(q+340,0x3f800000);
        put(q+348,0x10293bc0);
        put(q+768,2);
        put(q+776,0x3f800000);
        put(q+1144,768);
        put(q+1148,1360);
        put(q+1160,0x10294294);
        q[1165] = 1;
        put(q+1168,5);
        put(q+1200,7);
        q[1204] = 1;
        put(q+1260,UINT32_MAX);
        link(scroll,1316,scroll);
        put(q+1320,0x10127430);
        q[1345] = 1;
        put(q+1380,0x10293ecc);
        put(q+1392,0x3f800000);
        put(q+1416,positionMovie);
        q[1452] = 1;
        if (count) {
            q[1164] = 1;
            copyRecommendationClip(q+1176);
            put(q+1208,1);
            q[1264] = 1;
            q[1412] = 1;
        }
        if (count <= 3) {
            put(q+1332,0x10127bb0);
            q[1344] = 1;
        } else {
            const float range = float(PostCaution::recommendationRange(count));
            std::memcpy(q+1372,&range,4);
        }
        selectAppend(owner,68,list);
    }
    static void copyRecommendationClip(uint8_t *dest) {
        const auto &clip = PostCaution::recommendationClip;
        for (unsigned i = 0; i < clip.size(); ++i) put(dest+4*i,uint32_t(clip[i]));
    }
    void bindRecommendationCard(uint32_t owner,unsigned group,unsigned slot,unsigned movie) {
        constexpr auto first = PostCaution::recommendationFirst;
        auto &rows = recommendations[group];
        const auto &row = rows.at(slot);
        const unsigned index = group*5+slot;
        const auto list = target(at(owner,224+group*4));
        const auto items = target(at(list,20));
        auto *item = at(items,24*slot);
        const int x = PostCaution::recommendationX(unsigned(rows.size()),slot);
        const auto button = selectChild(items,24*slot,0x1f0);
        auto *b = at(button);
        selectButton(b,first,"fcard",movie);
        put(b+8,5);
        b[12] = b[228] = 0;
        std::memset(b+229,0,6);
        put(b+48,1);
        b[57] = 1;
        copyRecommendationClip(b+60);
        put(b+188,uint32_t(x));
        put(item+4,movie);
        put(item+8,row.id);
        put(item+12,uint32_t(x));
        item[20] = item[21] = item[22] = 1;
        const auto caption = selectAllocate(0x4bc);
        auto *text = at(caption);
        put(text,0x102939c8);
        text[12] = text[13] = 1;
        put(text+16,29);
        put(text+20,8);
        put(text+24,5);
        const auto &label = recommendationLayout.labels[index];
        if (label.size() >= 512) throw Error("Recommendation caption too long");
        std::memcpy(text+28,label.data(),label.size()*sizeof(char16_t));
        for (unsigned off : {0x424,0x428,0x42c,0x430,0x434,0x438,0x4ac}) put(text+off,0x3f800000);
        copyRecommendationClip(text+0x440);
        text[0x450] = text[0x4b8] = 1;
        put(text+0x45c,movie);
        constexpr char name[] = "friend_name";
        std::memcpy(text+0x460,name,sizeof name);
        selectAppend(owner,68,caption);
        auto *action = at(target(at(owner,184+4*index)));
        put(action+108,movie);
        if (row.linked) {
            action[12] = 0;
            auto *part = at(target(at(owner,136+4*index)));
            std::memcpy(part+56,"friend_bt_01",13);
        }
    }
    unsigned bindRecommendations(uint32_t owner) {
        // 10111800 snapshots the two groups independently. Compact only
        // within each five-element group, preserving each source offset.
        if (!following->friendRecommendations || !following->bindRecommendations)
            throw Error("Missing friend recommendation services");
        recommendations = following->friendRecommendations();
        auto *p = at(owner);
        for (unsigned group = 0; group < recommendations.size(); ++group) {
            const auto &rows = recommendations[group];
            if (rows.empty()) continue;
            if (rows.size() > 5) throw Error("Too many friend recommendations");
            const unsigned field = 236+24*group, used = unsigned(rows.size());
            const auto capacity = used == 5 ? 6u : used;
            const auto records = selectChild(owner,field+12,capacity*4);
            link(owner,field+16,records,used*4);
            link(owner,field+20,records,capacity*4);
            for (unsigned i = 0; i < used; ++i) put(at(records,4*i),rows[i].source);
        }
        recommendationLayout = following->bindRecommendations(recommendations);
        constexpr auto first = PostCaution::recommendationFirst;
        selectMovieTable(owner,100,6,first);
        selectMovieTable(owner,108,10,first+6);
        for (unsigned i = 0; i < 2; ++i) {
            const auto binding = selectComposition(first+1+i*2,first+2+i*2,true,false);
            link(owner,116+i*4,binding);
            selectCompositionName(binding,i ? "friend_change_bt_cmp" : "friend_close_bt_cmp");
            selectAppend(owner,68,binding);
        }
        for (unsigned i = 0; i < 13; ++i) {
            const auto part = selectChild(owner,124+4*i,216);
            auto *q = at(part);
            const char *markers[] = {"base","title","no_player"};
            const char *images[] = {"base","title_osusume","no_player"};
            selectImage(q,i < 3 ? first : first+3+i,i < 3 ? markers[i] : "friend_bt",
                        i < 3 ? images[i] : "friend_bt_00",i != 2 || recommendations[0].empty());
            if (i < 2) {
                put(q+16,30-i);
                q[180] = 1;
            }
            selectAppend(owner,68,part);
        }
        selectButton(at(selectChild(owner,176,0x1f0)),first,"friend_close_bt",first+1);
        selectButton(at(selectChild(owner,180,0x1f0)),first,"friend_change_bt",first+3);
        for (unsigned i = 0; i < 10; ++i) {
            auto *button = at(selectChild(owner,184+i*4,0x1f0));
            selectButton(button,0,"friend_bt",first+6+i);
            button[57] = 1;
            copyRecommendationClip(button+60);
        }
        for (unsigned i = 0; i < 2; ++i) prepareRecommendationList(owner,i,first+16+i);
        unsigned movie = first+18;
        for (unsigned group = 0; group < 2; ++group)
            for (unsigned i = 0; i < recommendations[group].size(); ++i)
                bindRecommendationCard(owner,group,i,movie++);
        link(owner,20,owner);
        put(p+24,0x100050e0);
        p[49] = 1;
        p[13] = 0;
        appendPanelObject(followingOwner,0x98,owner);
        return movie;
    }
    void bindMusicSortJump(uint32_t owner,unsigned first) {
        // 101101A0 installs the jump panels before the sort window.
        if (!following->bindSortJump) throw Error("Missing sort jump movies");
        following->bindSortJump();
        auto *p = at(owner);
        put(p+16,47);
        put(p+84,1);
        selectMovieTable(owner,68,1,first);
        selectMovieTable(owner,76,8,first+1);
        auto *button = at(selectChild(owner,88,0x1f0));
        selectButton(button,first+1,"sort_bt",first);
        put(button+192,uint32_t(-4));
        button[44] = 0;
        for (unsigned i = 0; i < 15; ++i) {
            auto *control = at(selectChild(owner,96+4*i,108));
            cardButton(control,false);
            put(control,0x10293f04);
            control[4] = control[104] = 1;
            control[5] = control[12] = 0;
            put(control+48,1);
        }
        link(owner,20,owner);
        put(p+24,0x1010fb30);
        p[12] = p[860];
    }
    void bindMusicSortWindow(uint32_t owner,unsigned first) {
        // 1010F500. The dimming layer and full-canvas button share
        // CScreenTouchMask, but have their own enabled states.
        if (!following->bindSortWindow) throw Error("Missing sort window services");
        const auto handle = following->bindSortWindow();
        if (!handle) throw Error("Sort window primitive unavailable");
        auto *p = at(owner);
        put(p+16,39);
        selectMovieTable(owner,20,9,first);
        const auto base = selectComposition(1,first,true,false);
        const auto storage = selectChild(owner,96,4);
        link(storage,0,base);
        link(owner,100,storage,4);
        link(owner,104,storage,4);
        selectAppend(owner,28,base);
        selectCompositionName(base,"sort_select");
        for (unsigned i = 0; i < 8; ++i) {
            auto *button = at(selectChild(owner,180+4*i,0x1f0));
            const auto name = "sort_bt_0"+std::to_string(i);
            selectButton(button,first,name.c_str(),first+1+i);
            put(button+8,5);
        }
        const auto mask = selectChild(owner,220,28);
        auto *q = at(mask);
        put(q,0x1028f204);
        q[12] = q[13] = 1;
        put(q+16,41);
        auto *button = at(selectChild(mask,20,108));
        cardButton(button,false);
        put(button,0x10293f04);
        button[4] = button[56] = button[104] = 1;
        button[12] = 0;
        put(button+8,6);
        put(button+24,768);
        put(button+28,1360);
        const auto plate = selectChild(mask,24,72);
        auto *shade = at(plate);
        put(shade,0x1028f1bc);
        shade[13] = 1;
        put(shade+16,41);
        put(shade+20,0x10293ecc);
        for (unsigned field : {24,32,64}) put(shade+field,0x3f800000);
        auto *primitive = at(selectChild(plate,68,32));
        put(primitive,0x1018a0ec);
        put(primitive+4,handle);
        link(owner,132,owner);
        put(p+136,0x100050e0);
        p[161] = 1;
        appendPanelObject(followingOwner,0x98,owner);
    }
    void bindMusicGenre(uint32_t owner,unsigned first) {
        if (!following->bindGenreWindow) throw Error("Missing genre movies");
        following->bindGenreWindow();
        // 10123B60 consumes all six nodes of the eight-byte layer pool.
        auto *p = at(owner);
        put(p+16,29);
        selectMovieTable(owner,20,1,first);
        const auto entries = selectChild(owner,32,48);
        put(p+40,6);
        put(p+44,6);
        p[48] = 1;
        for (unsigned i = 0; i < 6; ++i) {
            put(at(entries,i*8),first+1+i);
            auto *button = at(selectChild(owner,52+4*i,0x1f0));
            const auto marker = "genre_select_bt_0"+std::to_string(i);
            selectButton(button,first,marker.c_str(),first+1+i);
            put(button+48,1);
        }
        appendPanelObject(followingOwner,0x98,owner);
    }
    void bindShopDifficulty(uint32_t owner,unsigned parent) {
        // 1011A060 creates a second CMusicInfo below the hidden shop_decide movie.
        auto *p = at(owner);
        put(p+16,29);
        selectMovieTable(owner,40,1,parent);
        const auto child = selectChild(owner,36,272);
        auto *q = at(child);
        put(q,0x1028f734);
        q[12] = q[13] = q[220] = q[253] = 1;
        put(q+20,UINT32_MAX);
        put(q+24,UINT32_MAX);
        put(q+28,0x1028d6b4);
        const auto proxy = selectChild(child,32,4);
        link(proxy,0,child,32);
        const auto head = selectChild(child,52,12);
        link(head,0,head);
        link(head,4,head);
        bindMusicInfo(child,parent);
        link(owner,52,owner);
        put(p+56,0x10119e70);
        p[81] = 1;
        appendPanelObject(followingOwner,0x98,owner);
    }
    void bindRivalWait(uint8_t *scene,unsigned first) {
        if (!following->bindRivalWait) throw Error("Missing rival wait movies");
        const auto area = following->bindRivalWait();
        // 1010D690 creates the hidden matching layers and two compositions.
        const auto rival = target(scene+236);
        auto *p = at(rival);
        put(p+16,25);
        selectMovieTable(rival,20,9,first);
        link(rival,28,rival);
        put(p+32,0x1010d300);
        for (unsigned i = 0; i < 2; ++i) {
            const auto parent = first+5*i;
            const auto binding = selectComposition(parent,parent+1,true,false);
            link(rival,112+4*i,binding);
            selectCompositionName(binding,i ? "match_info" : "match_info_go");
        }
        scene[424] = 0;
        std::memset(scene+425,1,30);
        // 1011CD20 uses the left and right positions in the music movie,
        // including the markers' registration points.
        const auto scroll = target(scene+216);
        auto *bar = at(scroll);
        put(bar+16,53);
        link(scroll,20,scroll);
        put(bar+24,0x1011ca70);
        put(bar+68,1);
        bar[76] = bar[176] = 1;
        // 1011CD20 calls 1011CA00 with zero before setting its idle callback.
        bar[84] = 0;
        put(bar+120,1);
        for (unsigned i = 0; i < 4; ++i) {
            put(bar+88+4*i,uint32_t(area[i]));
            put(bar+196+4*i,uint32_t(area[i]));
        }
        auto *image = at(selectChild(scroll,220,216));
        selectImage(image,1,"position_range_l","position_point",true);
        put(image+16,53);
        appendPanelObject(followingOwner,0x98,scroll);
        tutorialMultiTouch = false;
        if (touchActive) {
            put(at(touchBlocks[0],0x428),2720);
            put(at(touchBlocks[0],0x424),0);
        }
        put(at(target(scene+244),16),20);
    }
    void selectList(uint32_t owner,unsigned offset) {
        put(at(owner,offset),0x1028d6b4);
        const auto proxy = selectChild(owner,offset+4,4);
        link(proxy,0,owner,offset+4);
        const auto head = selectChild(owner,offset+24,12);
        link(head,0,head);
        link(head,4,head);
    }
    void selectPrimitive(uint32_t owner,unsigned field,unsigned handle,unsigned capacity) {
        if (!handle) throw Error("Music memory primitive unavailable");
        auto *p = at(selectChild(owner,field,32));
        put(p,0x1018a0ec);
        put(p+4,handle);
        put(p+12,capacity);
    }
    void bindComposerMemory(uint32_t owner,unsigned first,const PostCaution::MemoryWindow &state) {
        // 101054F0. The two pages use different column counts and share
        // the main window. Each chart has its own movie, parts and button.
        auto *p = at(owner);
        put(p,0x102900ec);
        p[12] = p[49] = 1;
        link(owner,20,owner);
        put(p+24,0x100050e0);
        selectList(owner,68);
        selectMovieTable(owner,100,9,first);
        put(p+232,state.page);
        for (unsigned field : {236,240,244,248}) put(p+field,UINT32_MAX);
        for (unsigned i = 0; i < 3; ++i) {
            const auto binding = selectComposition(i ? first+4+i : first,
                i ? first+6+i : first+1+state.page,true,false);
            link(owner,108+4*i,binding);
            selectCompositionName(binding,i ? "hunt_bt_cmp" : "com_base");
            selectAppend(owner,68,binding);
        }
        const char *actions[] = {"com_bt_00","com_bt_01","hunt_bt_01","hunt_bt_00"};
        for (unsigned i = 0; i < 4; ++i) {
            auto *button = at(selectChild(owner,120+4*i,496));
            selectButton(button,first,actions[i],first+3+i);
            if (i < 2) {
                button[228] = 0;
                std::memset(button+229,0,6);
            }
        }
        for (unsigned i = 0; i < state.cards.size(); ++i) {
            const auto &card = state.cards[i];
            if (card.song >= 945 || card.difficulty >= 4 || card.level >= 15 ||
                card.jacket.size() >= 64) throw Error("Invalid composer panel data");
            const auto index = i%12, columns = i < 12 ? 4u : 3u;
            const auto x = index%columns*135, y = index/columns*130;
            const auto base = first+1+i/12, movie = first+9+2*i;
            const auto id = selectChild(owner,136+i*4,96);
            auto *item = at(id);
            put(item,0x102900ac);
            item[12] = item[13] = 1;
            selectList(id,20);
            selectMovieTable(id,52,2,movie);
            put(item+88,card.song);
            item[93] = card.cleared;
            for (unsigned j = 0; j < 2; ++j) {
                const auto binding = selectComposition(base,movie+j,j != 0,false);
                link(id,60+4*j,binding);
                selectCompositionName(binding,j ? "hunt_dif" : "mjs_sel");
                put(at(binding,64),x);
                put(at(binding,68),y);
                selectAppend(id,20,binding);
            }
            constexpr const char *markers[] = {"mjs","toubatsu","hunt_dif_base","hunt_difas"};
            constexpr const char *suffix[] = {"b","m","h","wh"};
            const std::string keys[] = {
                card.jacket,"toubatsu_00",std::string("dif_base_")+suffix[card.difficulty],
                std::string("difas_")+suffix[card.difficulty]+"_"+(card.level < 10 ? "0" : "")+
                    std::to_string(card.level)
            };
            for (unsigned j = 0; j < 4; ++j) {
                const auto image = selectChild(id,68+4*j,216);
                auto *q = at(image);
                selectImage(q,j < 2 ? base : movie+1,markers[j],keys[j].c_str(),
                            !j || (j == 1 ? card.cleared : !card.cleared));
                if (j < 2) {
                    put(q+16,40-j);
                    put(q+148,x);
                    put(q+152,y);
                    q[180] = 1;
                }
                selectAppend(id,20,image);
            }
            auto *button = at(selectChild(id,84,196));
            selectButton(button,base,"mjs");
            button[12] = !card.cleared;
            put(button+188,x);
            put(button+192,y);
            selectAppend(owner,68,id);
        }
    }
    PostCaution::MemoryLayers memoryLayers{};
    void bindMusicMemory(uint8_t *scene,unsigned first) {
        if (!following->musicMemory || !following->bindMusicMemory || !following->beginMusicSession)
            throw Error("Missing music memory services");
        const auto state = following->musicMemory(scene[515] != 0);
        if (state.event && (!state.enabled || state.page > 1)) throw Error("Invalid composer page");
        const auto sort = word(scene+516);
        memoryLayers = following->bindMusicMemory(state,sort);
        // 100E7944. Disable all four buttons until their original callbacks
        // enable them. The memory feature gate controls a separate flag.
        const auto stone = selectComposition(1,7,state.enabled,false);
        link(followingOwner,252,stone);
        selectCompositionName(stone,"music_memory_stone");
        appendPanelObject(followingOwner,0x98,stone);
        constexpr const char *names[] = {"shibori_bt","friend_switch_bt","music_memory_bt","music_memory_bt_event"};
        constexpr unsigned movies[] = {4,5,6,8};
        for (unsigned i = 0; i < 4; ++i) {
            auto *button = at(selectChild(followingOwner,256+4*i,496));
            selectButton(button,1,names[i],movies[i]);
            button[12] = 0;
            if (i >= 2 && (!state.enabled || (i == 3 && !state.event))) button[44] = 0;
        }
        const char *markers[] = {"shibori_bt","friend_switch_text","info_text"};
        const char *keys[] = {"shibori_bt_music_00",PostCaution::friendSwitchImage(sort),"info_text_00"};
        for (unsigned i = 0; i < 3; ++i)
            selectImage(at(selectChild(followingOwner,272+i*4,216)),i ? 1 : 4,markers[i],keys[i],true);
        scene[308] = scene[408] = 1;
        put(scene+324,795);
        put(scene+328,768);
        put(scene+332,450);
        put(scene+352,1);
        selectPrimitive(followingOwner,288,memoryLayers.list,1024);
        // 10115150 -> 10114410 creates the dormant customization window.
        const auto customize = selectChild(followingOwner,284,236);
        auto *custom = at(customize);
        put(custom,0x1028fc7c);
        custom[12] = custom[13] = custom[161] = custom[218] = 1;
        put(custom+16,33);
        selectList(customize,28);
        for (unsigned field : {60,84,108}) {
            const auto proxy = selectChild(customize,field,4);
            link(proxy,0,customize,field);
        }
        link(customize,132,customize);
        put(custom+136,0x100050e0);
        put(custom+232,UINT32_MAX);
        appendPanelObject(followingOwner,0x98,customize);
        const auto memory = target(scene+296);
        auto *ghost = at(memory);
        ghost[13] = 0;
        link(memory,20,memory);
        put(ghost+24,0x100050e0);
        selectMovieTable(memory,100,6,first);
        const auto close = selectComposition(first+4,first+5,true,false);
        link(memory,108,close);
        selectCompositionName(close,"friend_close_bt_cmp");
        selectAppend(memory,68,close);
        for (unsigned i = 0; i < 4; ++i) {
            auto *button = at(selectChild(memory,112+4*i,496));
            selectButton(button,first,PostCaution::memoryMovies[i+1].name,first+1+i);
            if (i != 3) {
                button[228] = 0;
                std::memset(button+229,0,6);
            }
        }
        appendPanelObject(followingOwner,0x98,memory);
        first += 6;
        if (state.event) {
            const auto event = selectChild(followingOwner,300,256);
            bindComposerMemory(event,first,state);
            appendPanelObject(followingOwner,0x98,event);
            first += 9+2*unsigned(state.cards.size());
        }
        const auto plate = target(scene+292);
        auto *shade = at(plate);
        shade[12] = 0;
        put(shade+16,28);
        put(shade+64,0x3f800000);
        selectPrimitive(plate,68,memoryLayers.plate,1);
        appendPanelObject(followingOwner,0x98,plate);
        const auto options = target(scene+220);
        auto *tab = at(options);
        put(tab+16,18);
        link(options,20,options);
        put(tab+24,0x1011c3c0);
        selectMovieTable(options,68,3,first);
        for (unsigned i = 0; i < 2; ++i) {
            auto *button = at(selectChild(options,76+4*i,496));
            selectButton(button,first,PostCaution::optionMovies[i+1].name,first+1+i);
            if (i && state.local) button[44] = 0;
        }
        // 100E35B0 binds the session owner and clears scratch state.
        following->beginMusicSession(scene[513] != 0);
        put(scene+500,1); // One session service per application.
        scene[504] = scene[505] = 0;
        at(target(scene+188))[220] = scene[513];
        for (unsigned i = 0; i < PostCaution::musicPanelCount; ++i)
            *at(musicPanels.array,panelOffset(i)+94) = scene[513];
        at(target(scene+240))[125] = scene[513];
        link(followingOwner,80,followingOwner);
        put(scene+88,0x100e71b0);
        scene[129] = 1;
    }
    void selectInitialSong(uint8_t *scene) {
        if (!following->initialMusicChoice) throw Error("Missing initial song service");
        const auto choice = following->initialMusicChoice();
        if (choice.song >= 945 || choice.difficulty >= 4) throw Error("Invalid initial song");
        put(scene+416,choice.song);
        put(scene+420,choice.difficulty);
        updateMusicScores(scene,choice.score,choice.stamp);
    }
    void updateMusicScores(uint8_t *scene,uint32_t score,uint32_t stamp) {
        auto *friends = at(target(scene+196));
        const auto count = (word(friends+76)-word(friends+72))/32;
        if (count != musicFriends.size()) throw Error("Changed music friend range");
        auto *rows = at(target(friends+72));
        for (unsigned i = 0; i < count; ++i) {
            auto *row = rows+32*i;
            put(row+24,word(row) ? 0 : score);
            put(row+28,word(row) ? 0 : stamp);
        }
        if (word(friends+88) == 2) {
            std::array<std::array<uint8_t,32>,8> sorted{};
            std::memcpy(sorted.data(),rows,32*count);
            std::stable_sort(sorted.begin(),sorted.begin()+count,[](const auto &a,const auto &b) {
                const auto x = int32_t(word(a.data()+24)), y = int32_t(word(b.data()+24));
                return x != y ? x > y : word(a.data()+28) < word(b.data()+28);
            });
            std::memcpy(rows,sorted.data(),32*count);
        }
        friends[85] = 1;
    }
    void bindSelectedSong(uint8_t *scene,uint32_t catalog,uint32_t folder) {
        if (!following->restoreMusicFolder || !following->bindSelectedMusic || !following->displayTiming)
            throw Error("Missing selected song services");
        const auto choice = following->restoreMusicFolder({at(catalog),blocks.at(catalog).size},
                                                          {at(folder),blocks.at(folder).size});
        if (choice.song != word(scene+416) || choice.difficulty != word(scene+420) ||
            choice.sort >= 8 || choice.category >= 43 || choice.levels != bool(scene[513]))
            throw Error("Inconsistent saved music selection");
        resetMusicViews();
        publishMusicInfo(scene,choice);
        publishMusicSections(scene,choice);
        following->displayTiming(7,140.0);
        enableMusicInput(scene,false);
    }
    void publishMusicInfo(uint8_t *scene,const PostCaution::SelectedMusic &choice) {
        auto &pool = musicPanels;
        pool.selection = choice;
        pool.captionStart = pool.ticks;
        auto image = [&](uint8_t *slot,const std::string &key,bool visible = true) {
            if (key.empty() || key.size() >= 64) throw Error("Invalid music image key");
            auto *part = at(target(slot));
            part[12] = visible;
            std::memcpy(part+56,key.c_str(),key.size()+1);
            return part;
        };
        image(scene+272,PostCaution::categoryImage(choice.category));
        // 10122570 attaches the large jacket to the same queue as the card views.
        const auto labels = following->bindSelectedMusic(choice);
        auto *info = at(target(scene+188));
        put(info+20,choice.song);
        put(info+24,choice.difficulty);
        put(image(info+104,labels.jacket)+212,3);
        // The native image object retains a single jacket registration as
        // the slot is reused for different songs.
        if (!pool.jacketQueued) {
            appendMusicNode(pool.jackets,target(info+104));
            pool.jacketQueued = true;
        }
        const bool range = labels.low != labels.high;
        put(at(target(info+100),28),PostCaution::musicInfoFirst+unsigned(range));
        auto tempo = [&](unsigned field,int bpm) {
            for (unsigned i = 0; i < 3; ++i)
                image(info+field+4*i,PostCaution::bpmImage(bpm,i),i != 2 || bpm/100%10 != 0);
        };
        tempo(range ? 136 : 124,labels.low);
        if (range) tempo(148,labels.high);

        // 10128EA0 and 10128DC0 use one shared color for both caption objects.
        constexpr unsigned colors[4][3] = {{43,111,7},{218,113,0},{164,0,0},{146,9,124}};
        for (unsigned i = 0; i < 2; ++i) {
            auto *caption = at(target(info+160+4*i));
            put(caption+88,choice.song+1);
            for (unsigned j = 0; j < 3; ++j) {
                const float channel = float(colors[choice.difficulty][j])/255.f;
                std::memcpy(caption+108+4*j,&channel,4);
            }
            put(caption+152,UINT32_MAX);
            put(caption+156,0);
            auto *text = at(target(caption+92));
            std::memcpy(text+0x42c,caption+108,16);
            text[12] = labels.useText[i];
            if (!text[12]) continue;
            if (labels.text[i].size() >= 512) throw Error("Music caption too long");
            std::memcpy(text+28,labels.text[i].c_str(),(labels.text[i].size()+1)*2);
        }
        // 10120E60 initializes CScrollNumber before 10121030 shows the controls.
        for (unsigned i = 0; i < 4; ++i) {
            info[212+i] = choice.available[i];
            at(target(info+84+4*i))[12] = choice.available[i];
            image(info+108+4*i,PostCaution::difficultyImage(i,choice.difficulty));
            auto *number = at(target(info+196+4*i));
            if (!choice.available[i]) {
                put(number+4,UINT32_MAX);
                put(number+8,UINT32_MAX);
                continue;
            }
            const int current = int32_t(word(number+4));
            const int initial = current < 0 ? int(!choice.levels) :
                                choice.levels ? std::min(14,current) : current;
            if (choice.values[i] < 0) throw Error("Invalid available difficulty");
            const auto distance = unsigned(std::abs(choice.values[i]-initial));
            put(number+4,initial);
            put(number+8,choice.values[i]);
            put(number+12,std::max(1u,distance/10));
            put(number+16,1);
        }
    }
    void publishMusicSections(uint8_t *scene,const PostCaution::SelectedMusic &choice) {
        auto *scroll = at(target(scene+216));
        std::memcpy(scroll+228,&choice.extent,sizeof(float));
        const auto folder = musicPanels.folder;
        auto *jump = at(target(scene+204));
        put(jump+160,choice.sort);
        put(jump+164,choice.category);
        std::memcpy(jump+168,at(folder,8380),692);
        put(jump+36,0x1010ff40);
        put(jump+44,0);
        jump[48] = 1;
    }
    void enableMusicInput(uint8_t *scene,bool enabled) {
        // 100E2870 preserves the independent feature and visibility gates.
        auto *scroll = at(target(scene+216));
        scroll[240] = enabled;
        scroll[84] = enabled && word(scroll+228);
        auto enable = [&](uint8_t *slot,bool allowed = true) { at(target(slot))[12] = enabled && allowed; };
        enable(scene+256);
        enable(scene+260);
        enable(scene+264,scene[515]);
        enable(scene+268,word(scene+300) != 0);
        at(musicPanels.folder)[10] = enabled;
        auto *friends = at(target(scene+196));
        friends[84] = enabled;
        for (unsigned i = 0; i < 8; ++i) enable(at(target(friends+28+4*i),148));
        auto *jump = at(target(scene+204));
        enable(jump+88);
        for (unsigned i = 0; i < 15; ++i) enable(jump+96+4*i,musicPanels.frame.groups[i]);
        auto *options = at(target(scene+220));
        enable(options+76);
        enable(options+80);
        scene[514] = enabled;
    }
    void constructSelectChildren() {
        struct Child { unsigned offset, size, tag; };
        static constexpr Child children[] = {
            {184,0x2f3f4,0},{188,0x110,0x1028f734},{192,0x6c,0x1028f6e4},
            {196,0x5c,0x1028fd0c},{200,0xdc,0x1028f99c},{204,0x360,0x1028fdd4},
            {208,0xe0,0x1028fe14},{228,0x50,0x1028f66c},{212,0x4cc,0x1028fd8c},
            {216,0xf4,0x1028f904},{220,0x5c,0x1028f94c},{232,0x64,0x1028fa5c},
            {236,0x78,0x1028feac},{240,0x84,0},{224,0x18,0},{244,0x488,0x1028ff34},
            {248,0x11c,0x1028fd4c},{292,0x48,0x1028f1bc},{296,0x84,0x1029006c}
        };
        selectBlocks.reserve(768);
        auto allocateChild = [&](unsigned size) { return selectAllocate(size); };
        auto fader = [](uint8_t *p) {
            put(p,0x10293ecc);
            put(p+4,0x3f800000);
            put(p+12,0x3f800000);
        };
        auto component = [](uint8_t *p,uint32_t tag) {
            put(p,tag);
            p[12] = p[13] = 1;
        };
        for (const auto &desc : children) {
            const auto id = allocateChild(desc.size);
            link(followingOwner,desc.offset,id);
            auto *p = at(id);
            if (desc.tag) component(p,desc.tag);
            auto proxy = [&](unsigned offset) {
                const auto block = allocateChild(4);
                link(id,offset,block);
                link(block,0,id,offset);
            };
            auto list = [&](unsigned offset,unsigned nodeSize = 12) {
                proxy(offset);
                const auto head = allocateChild(nodeSize);
                link(id,offset+20,head);
                link(head,0,head);
                link(head,4,head);
            };
            auto panel = [&](unsigned offset) {
                put(p+offset,0x1028d6b4);
                list(offset+4);
            };
            switch (desc.offset) {
            case 184: break; // 1011FA50 and 1011F940 clear the catalog buffers.
            case 188: // CMusicInfo
                put(p+20,UINT32_MAX);
                put(p+24,UINT32_MAX);
                panel(28);
                p[220] = p[253] = 1;
                break;
            case 192:
                panel(20);
                put(p+100,UINT32_MAX);
                put(p+104,UINT32_MAX);
                break;
            case 196:
                proxy(60);
                put(p+88,UINT32_MAX);
                break;
            case 200: case 208: case 212:
                // 10166E50 initializes the inherited list and three vectors.
                panel(28);
                for (unsigned field : {60,84,108}) proxy(field);
                p[161] = 1;
                if (desc.offset == 200) put(p+212,UINT32_MAX);
                break;
            case 204:
                p[49] = 1;
                put(p+156,UINT32_MAX);
                put(p+164,34);
                break;
            case 228:
                put(p+28,0x10293eac);
                put(p+76,UINT32_MAX);
                break;
            case 216:
                p[49] = 1;
                cardButton(p+72,false);
                put(p+72,0x10294294);
                break;
            case 220:
                p[49] = 1;
                put(p+84,UINT32_MAX);
                break;
            case 232: p[81] = 1; break;
            case 236:
                p[57] = 1;
                fader(p+76);
                put(p+104,UINT32_MAX);
                break;
            case 240: p[29] = p[125] = 1; break;
            case 224: put(p+4,UINT32_MAX); p[20] = 1; break;
            case 244: // CChatWindow owns CChatLogTab and CCommentWordSelectWindow.
                component(p+20,0x1028feec);
                put(p+48,0x1028ff2c);
                proxy(68);
                for (unsigned i = 0; i < 3; ++i) list(92+28*i,92);
                put(p+184,69);
                put(p+188,574);
                fader(p+196);
                p[257] = 1;
                component(p+276,0x10290030);
                panel(296);
                // 10107700 embeds the comment input box (1010A680).
                component(p+664,0x1028ff74);
                p[713] = 1;
                std::memset(p+736,0xff,80);
                fader(p+968);
                fader(p+1000);
                p[1057] = p[1129] = 1;
                break;
            case 248:
                p[49] = 1;
                panel(68);
                proxy(236);
                proxy(260);
                break;
            case 292: fader(p+20); break;
            case 296:
                p[49] = 1;
                panel(68);
                put(p+128,UINT32_MAX);
                break;
            }
        }
    }
    void enterMusicSelect(uint8_t *scene,const AppServices &app) {
        if (!following->enterMusicSelect || !following->prepareMusicSelect ||
            !following->loadSmallJackets || !following->finishMusicSelect)
            throw Error("Missing music selection services");
        // 100E5680 requests menu 2, then applies the first-play timer.
        auto *menu = app.overlays ? app.overlays->menu : nullptr;
        if (menu) {
            menu->requested = 2;
            menu->ready = menu->timerEnabled = menu->timerPending = false;
            menu->countdown = -1;
            menu->ticks = 0;
            menu->callback = menu->current ? 0x10167d80 : 0x101676b0;
            if (!menu->current) {
                if (!menu->apply) throw Error("Music selection menu unavailable");
                menu->apply(2);
                menu->current = 2;
                menu->ready = true;
            }
        }
        if (app.overlays) app.overlays->selectBackground();
        const auto state = following->enterMusicSelect();
        if (menu && state.firstTimer) {
            menu->countdown = 1200;
            menu->timerPending = true;
        }
        scene[0x1cc] = 1;
        put(scene+0x204,state.parameter);
    }
    void startFollowing(unsigned id,uint8_t *scene,uint8_t *seq,const AppServices &app) {
        auto *s = app.postCaution;
        if (sceneTask || following || !s || !s->tasks || !s->load || !s->bind || !s->release ||
            !s->render.data || s->render.size < 760)
            throw Error("Missing post-caution services");
        interruptScene = [release=s->release,id] { release(id); };
        following = s;
        followingSelection = app.selection;
        openingButtons = {};
        modeButtons = {};
        modeTicks = 0;
        reward = {};
        equipButton = {};
        followingId = id;
        followingOwner = target(find(id)+12);
        sceneTasks = s->tasks;
        sceneLoadFailure = nullptr;
        seq[4] = 0;
        if (id == 31) {
            // 100BE020 snapshots the account before requesting menu close.
            if (!s->cardOutSignedIn) throw Error("Missing card-out account");
            scene[216] = s->cardOutSignedIn();
            if (app.overlays && app.overlays->menu) {
                auto &menu = *app.overlays->menu;
                menu.requested = 0;
                menu.timerEnabled = menu.timerPending = false;
                menu.ticks = 0;
                menu.callback = 0x101678f0;
                if (menu.apply) {
                    menu.apply(0);
                    menu.current = 0;
                    menu.ready = true;
                } else menu.ready = false;
            }
            if (overlayOwner) overlayOwner->selectBackground();
        } else if (id == 35 && overlayOwner) {
            // 100B91B0 explicitly commits row 20 via 10167BB0.
            auto &m = *overlayOwner->menu;
            m.requested = 20;
            m.timerPending = false;
            m.apply(20);
            overlayOwner->selectBackground();
        } else if (id == 25) {
            enterMusicSelect(scene,app);
        } else if (id == 23) {
            if (!s->character || !s->loadCharacter || !s->displayMode)
                throw Error("Mode selection inputs unavailable");
            if (app.overlays) {
                auto *m = app.overlays->menu;
                if (m) {
                    m->requested = 1;
                    m->ready = false;
                    m->timerPending = m->timerEnabled = false;
                    m->countdown = 40*60;
                    m->ticks = 0;
                    m->callback = m->current ? 0x10167d80 : 0x101676b0;
                    if (!m->current) {
                        if (!m->apply) throw Error("Missing mode menu graphics");
                        m->apply(1);
                        m->current = 1;
                        m->ready = true;
                    }
                }
                app.overlays->selectBackground();
            } else if (find(71)) throw Error("Process 71 mode overlay unavailable");
            s->displayMode(6);
            link(followingOwner,0x48,followingOwner);
            put(scene+0x50,0x100bb240);
        }
    }
    void loadFollowing() {
        auto load = [&](const auto &rows) {
            for (unsigned row : rows)
                if (!following->load(row)) throw Error("Scene package failed: "+std::to_string(row));
        };
        if (followingId == 23) {
            const unsigned selected = following->character();
            const unsigned id = selected < 86 ? selected : 0;
            selectedCharacter = id;
            load(PostCaution::mode);
            if (!following->loadCharacter(id)) throw Error("Mode character archive unavailable");
        } else if (followingId == 25) {
            load(PostCaution::musicSelect);
            following->loadSmallJackets();
        } else if (followingId == 31) {
            // 100BDFE0 stops on the first failed member.
            for (const auto id : PostCaution::cardOutPackages)
                if (!following->load(id)) break;
        } else if (followingId == 26) {
            if (!following->loadStageResultPackages) throw Error("Missing result resource service");
            following->loadStageResultPackages(following->load);
        } else if (followingId == 35) load(PostCaution::versusPackages);
        else if (followingId == 37) {
            if (!following->stagePackages) throw Error("Missing stage package service");
            load(following->stagePackages());
        }
        else if (followingId == 24) load(PostCaution::opening);
        else load(PostCaution::tutorial);
    }
    PostCaution::StageRequest stageRequest{};
    void bindStageMain(uint32_t game,bool tutorial,uint32_t seed) {
        auto *g = at(game);
        if (!tutorial) {
            if (!following->stageRequest || !following->requestStageMusic ||
                !following->loadStageSheet || !following->stageController || !following->play)
                throw Error("Missing stage file services");
            stageRequest = following->stageRequest();
            put(g+208,stageRequest.firstOption);
            put(g+212,stageRequest.secondOption);
            touchField = stageRequest.geometry();
            seed = stageRequest.stamp;
        }
        // 10160D40 attaches both callback owners before any music load.
        for (unsigned field : {4,8}) {
            const auto callback = create(0x30);
            link(game,field,callback);
            link(callback,0,game);
            put(at(callback,4),field == 4 ? 0x10160800 : 0x100050e0);
            *at(callback,0x1d) = 1;
        }
        constexpr uint32_t methods[] = {
            0x10160800,0x1015ef50,0x1015fc60,0x1015fb80,0x1015e9c0,
            0x100050e0,0x100050e0,0x100050e0,0x100050e0,0x100050e0
        };
        std::memcpy(g+0x14,methods,sizeof(methods));
        if (tutorial) {
            if (!following->requestTutorialMusic || !following->requestTutorialMusic())
                throw Error("Tutorial music bank unavailable");
        } else {
            following->play(0x5b1a);
            following->stopVersusSound();
            if (!following->requestStageMusic(stageRequest.audioPath))
                throw Error("Stage 2DX bank unavailable: "+stageRequest.audioPath);
            if (!seed && following->tutorialTicks) seed = following->tutorialTicks();
            stageRequest.stamp = seed;
        }
        const auto sheet = create(0xa8);
        link(game,0x3c,sheet);
        auto *q = at(sheet);
        put(q,0x1028e90c);
        put(q+4,UINT32_MAX);
        put(q+0xa4,seed);
        if (tutorial) {
            if (!following->tutorialSheet) throw Error("Missing tutorial sheet service");
            activeSheet = following->tutorialSheet(seed);
        } else activeSheet = following->loadStageSheet(stageRequest);
        if (!activeSheet) throw Error(tutorial ? "Tutorial chart unavailable" : "Missing stage sheet");
        const auto &chart = activeSheet->chart;
        const auto &counts = activeSheet->counts;
        put(q+4,chart.version);
        put(q+0x40,uint32_t(activeSheet->objects.size()));
        const auto &sounds = activeSheet->rivalSounds;
        const auto capacity = sounds.size()+size_t(counts.extra[!activeSheet->options.localChartSide]);
        if (capacity > UINT32_MAX/8) throw Error("Rival sound table too large");
        if (capacity) {
            const auto rows = create(uint32_t(8*capacity));
            link(sheet,0x98,rows);
            auto *data = at(rows);
            for (size_t i = 0; i < capacity; ++i) {
                const auto row = i < sounds.size() ? sounds[i] : RivalSoundEvent{};
                put(data+8*i,uint32_t(row.tick));
                put(data+8*i+4,uint32_t(row.kind));
            }
        }
        put(q+0x9c,uint32_t(sounds.size()));
        put(q+0xa0,0);
        for (unsigned i = 0; i < 2; ++i) {
            put(q+0x58+4*i,counts.total[i]);
            if (!tutorial) {
                put(q+0x60+4*i,counts.justReflec[i]);
                put(q+0x68+4*i,counts.extra[i]);
                put(q+0x70+4*i,counts.afterJustReflec[i]);
                put(q+0x78+4*i,counts.longTicks[i]);
            }
        }
        if (!(chart.bpm > 0) || (tutorial && !chart.commands.empty()))
            throw Error("Invalid stage chart timing");
        put(q+0x38,chart.durationMs);
        put(q+0x3c,chart.unknownTime);
        put(q+0x48,chart.declaredEvents);
        put(q+0x4c,uint32_t(chart.extras.size()));
        put(q+0x50,millisecondsToTicks(chart.durationMs));
        put(q+0x54,tutorial ? following->tutorialTiming : stageRequest.timing);
        if (!tutorial) {
            const auto recording = create(76);
            link(game,64,recording);
            auto *record = at(recording);
            std::memcpy(record,stageRequest.recording.data(),76);
            const auto size = word(record+60);
            if (size) {
                const auto notes = create(size);
                link(recording,64,notes);
                for (unsigned offset = 0; offset < size; offset += 4)
                    put(at(notes,offset),0x06007fff);
            }
            // Stage-relative references retain the originating side.
            if (stageRequest.localGhost) put(g+68,56+76*stageRequest.side);
            if (stageRequest.rivalGhost) put(g+72,208);
            put(g+220,stageRequest.scoreOption);
        }
        auto &clock = following->tutorialClock;
        clock = {};
        clock.bpm = clock.previousBpm = chart.bpm;
        clock.end = millisecondsToTicks(chart.durationMs);
        clock.timingOption = int32_t(word(q+0x54));
        const auto sound = create(0x68);
        link(game,0x4c,sound);
        auto *bank = at(sound);
        put(bank,0x1028d7ac);
        for (unsigned off : {0x3c,0x48,0x50,0x58,0x60,0x64}) put(bank+off,0x2500);
        if (!following->tutorialSounds) throw Error("Missing tutorial sound provider");
        const auto selection = following->tutorialSounds();
        bank[4] = selection.typeFour;
        bank[5] = selection.alternate;
        for (unsigned i = 0; i < selection.ids.size(); ++i) put(bank+8+4*i,selection.ids[i]);
        if (!following->primeTutorialEffect) throw Error("Missing tutorial effect provider");
        uint32_t previous = 0x2500;
        for (unsigned group = 0; group < 2; ++group) {
            for (unsigned j = 0; j < 5; ++j) {
                const auto id = selection.ids[group*5+j];
                if (id == previous) continue;
                following->primeTutorialEffect(id);
                previous = id;
            }
            following->primeTutorialEffect(selection.ids[10+group]);
        }
        put(bank+0x38,selection.level);
        const auto controller = create(0x2c);
        link(game,0x50,controller);
        put(at(controller),0x1028d784);
        put(at(controller)+0x28,0xffffffffu);
        link(controller,4,sheet);
        activeController = tutorial ? (following->tutorialController ?
            following->tutorialController(*activeSheet) : nullptr) : following->stageController(*activeSheet);
        if (!activeController) throw Error("Stage controller unavailable");
        std::memcpy(at(controller,0x24),&activeController->rate,4);
        auto &stage = *activeController;
        if (!stage.stageStamp && !following->tutorialTicks) throw Error("Missing tutorial clock");
        stage.setupStage(stage.stageStamp ? 0 : following->tutorialTicks());
        put(at(game,0x5c),0);
        put(at(game,0x60),tutorial ? 1 : 3);
        put(at(controller,0x18),stage.controllerMode);
        if (!following->bindTutorialMovies) throw Error("Missing tutorial movie service");
        following->bindTutorialMovies(stage);
        if (!tutorial) {
            const auto manager = create(0x394);
            link(game,0xcc,manager);
            put(at(manager),0x1028d798);
            for (unsigned i = 0; i < stage.movieSettings.size(); ++i)
                put(at(manager,4+4*i),stage.movieSettings[i]);
            unsigned total = 0;
            for (unsigned i = 0; i < stage.timelines.size(); ++i) {
                const auto descriptor = OriginalAfpMoviePool::resolve(i,stage.movieSettings);
                auto *pool = at(manager,20+i*24);
                put(pool,0x10293eac);
                put(pool+16,descriptor.capacity);
                total += descriptor.capacity;
            }
            put(at(manager,908),total);
        }
        setupStagePanel(game,stage);
        // 10157DF0 resets five groups of 128 records and five trailing counters.
        const auto objects = create(0x643c);
        link(game,0xc8,objects);
        put(at(objects),0x1028df3c);
        for (unsigned i = 0; i < 640; ++i) {
            auto *entry = at(objects,0x28+0x28*i);
            put(entry+0x1c,3);
            put(entry+0x20,3);
        }
        std::memcpy(at(objects,0x18),&stage.objectScale,4);
        const auto notes = tutorialPanel(objects,4,0x46c,0x1028df44);
        put(at(notes,0x468),256);
        setupStageNotes(notes,stage);
        setupRemainingPools(objects,stage);
        // Both constructors reset the display after constructing the pools.
        if (!following->displayMode) throw Error("Missing tutorial display mode service");
        following->displayMode(12);
        if (!tutorial) {
            put(g+0xe0,uint32_t(clock.end));
            stage.objectFlags.assign(activeSheet->objects.size(),0);
        }
    }
    struct StageRuntime {
        int hint = -1;
        unsigned promptAge = 0, tempoCursor = 0;
        bool hintClosing = false;
        PostCaution::ComboPanel combo;
        Title::StartButton skip;
    } stageRuntime;
    void resetStageMain(uint32_t game,bool tutorial) {
        auto *g = at(game);
        auto &stage = *activeController;
        auto &clock = following->tutorialClock;
        auto *q = at(target(g+0x3c));
        const auto objects = target(g+0xc8);
        const auto notes = target(at(objects,4));
        stageRuntime = {};
        if (!following->stopTutorialStream || !following->tutorialRandom)
            throw Error("Missing stage reset services");
        clock.tick = -150;
        clock.previousBpm = clock.bpm;
        clock.rate = clock.previousRate = 1;
        clock.lastTick = -1;
        clock.drift = clock.correctionFrames = 0;
        clock.sampled = false;
        put(q+0xa0,0);
        stage.objectFlags.assign(activeSheet->objects.size(),0);
        following->stopTutorialStream();
        stage.resetScore(*following->tutorialRandom);

        auto resetDisplay = [&] {
            // 101538D0 visits ready, damage and combo in that order.
            auto *panel = at(target(g+0x58));
            auto *ready = at(target(panel+0x64));
            following->resetTutorialMovies(6,1);
            ready[0x14] = ready[0x16] = 0;
            put(ready+0x74,0x1014bb40);
            put(ready+0x7c,0);
            ready[0x80] = 1;
            *at(target(panel+0x68),0x14) = 0;
            following->resetTutorialMovies(7,2);
            auto *combo = at(target(panel+0x6c));
            std::memset(combo+0x6c,0,0x15);
            if (!following->positionComboLines) throw Error("Missing tutorial combo service");
            following->positionComboLines(PostCaution::comboLines(*activeSheet,touchField));
            put(combo+0x84,0);
            combo[0x14] = combo[0x16] = combo[0x98] = 0;
            put(combo+0x90,UINT32_MAX);
            put(combo+0x94,UINT32_MAX);
            auto *lines = at(target(panel+0x70));
            lines[0x14] = 1;
            for (unsigned off : {0x1c,0xa4,0xa8,0x7c}) put(lines+off,0);
            put(lines+0x74,0x1014f4c0);
            lines[0x80] = 1;
            activateStagePanels(panel);
        };
        resetDisplay();
        // 10157810 on newly constructed pools. Only +11C changes in the inactive notes.
        for (unsigned i = 0; i < 256; ++i)
            put(at(target(at(notes,0x64+4*i)),0x11c),40);
        if (!following->hideTutorialLongSprites) throw Error("Missing long sprite reset");
        following->hideTutorialLongSprites();
        auto *queue = at(target(at(objects,0x14)));
        std::memset(at(target(queue+4)),0,4*word(queue+8));
        put(queue+12,0);
        auto *callback = at(target(g+4));
        put(callback+0x10,0x10160800);
        put(callback+0x18,0);
        callback[0x1c] = 1;
        put(g+0xc,0);
        put(g+0x10,UINT32_MAX);
        put(g+0xb4,stage.lifeOption);
        put(g+0xb8,stage.frameOption);
        put(g+0xc0,stage.stageParameter);
        put(g+0xd8,0);
        // 1015E530 repeats the display reset specifically for the tutorial.
        if (tutorial) resetDisplay();
    }
    void bindFollowing(uint8_t *scene,const AppServices &app) {
        const auto owner = followingOwner;
        auto add = [&](unsigned offset,unsigned size) {
            const auto block = create(size);
            link(owner,offset,block);
            return block;
        };
        if (followingId == 27) {
            if (!following->prepareTutorial) throw Error("Missing tutorial stage owner");
            const auto seed = following->prepareTutorial();
            const auto child = add(0x48,0x80);
            auto *tutorial = at(child);
            put(tutorial,0x1028eef0);
            tutorial[0x21] = 1;
            put(tutorial+0x48,0x10293ecc);
            put(tutorial+0x4c,0x3f800000);
            put(tutorial+0x54,0x3f800000);
            const auto movies = create(12);
            link(child,0x34,movies);
            put(tutorial+0x38,3);
            for (unsigned i = 0; i < 3; ++i) put(at(movies,4*i),i+1);
            following->bind(27);
            // 1013AD50 -> 1015EBE0 -> 1015E180 -> 10160D40.
            const auto game = create(0xe8);
            link(child,0x44,game);
            auto *g = at(game);
            put(g,0x1028da84);
            put(g+0x10,UINT32_MAX);
            put(g+0x5c,1);
            put(g+0x60,1);
            put(g+0xbc,UINT32_MAX);
            bindStageMain(game,true,seed);
            const auto button = create(0x1f0);
            link(child,0x3c,button);
            auto *endButton = at(button);
            cardButton(endButton,true);
            attachCardButton(endButton,1,"tutorial_end_bt",3);
            std::memcpy(endButton+0xe5,"touch",6);
            endButton[12] = 0;
            link(child,4,child);
            put(tutorial+8,0x1013ac80);
            // 100BE440 immediately enters 1013AC40.
            tutorial[0x78] = tutorial[0x79] = 0;
            put(tutorial+0x64,0);
            // 1015E530 -> 10160E00. Reset the sheet before consuming CPU randomness.
            if (!following->tutorialRandom || !following->stopTutorialStream ||
                !following->resetTutorialMovies) throw Error("Missing tutorial activation service");
            std::memset(g+0x64,0,0x60);
            put(g+0xbc,UINT32_MAX);
            resetStageMain(game,true);
            auto *score = at(target(at(target(g+0x58),0x80)));
            score[0x14] = 1;
            score[0x15] = score[0x6c];
            put(g+0x10,0);
            put(tutorial+0x4c,0);
            return;
        }
        if (followingId == 23) {
            if (!following->modePhases || !following->hasModeInfo || !following->smallModeInfo || !following->bindMode ||
                !following->networkMode || !following->alternate) throw Error("Missing mode state");
            scene[0x130] = following->networkMode();
            scene[0x131] = following->alternate();
            put(scene+0x124,selectedCharacter);
            const auto infoPanel = add(0x11c,0xd0);
            auto *panel = at(infoPanel);
            put(panel,0x1028f034);
            panel[12] = panel[13] = panel[0x31] = 1;
            initPanelList(infoPanel,0x44);
            for (unsigned field : {0xac,0xc4,0xc8}) put(panel+field,UINT32_MAX);
            appendPanelObject(owner,0x98,infoPanel);
            put(panel+16,18);
            const auto table = create(24);
            link(infoPanel,0x64,table);
            put(panel+0x68,6);
            for (unsigned i = 0; i < 6; ++i) put(at(table,4*i),i+1);
            following->bind(23);
            put(panel+0x6c,1);
            const auto close = create(0x1f0);
            link(infoPanel,0x94,close);
            auto *button = at(close);
            cardButton(button,true);
            attachCardButton(button,1,"bt_close",6);
            std::memcpy(button+0xe5,"touch",6);
            auto newControl = [&](uint32_t parent,unsigned offset,const char *name,unsigned movie) {
                const auto block = create(0x1f0);
                link(parent,offset,block);
                auto *button = at(block);
                cardButton(button,true);
                attachCardButton(button,1,name,movie);
                return button;
            };
            for (unsigned i = 0; i < 4; ++i) {
                auto *icon = newControl(infoPanel,0x98+4*i,"mode_info_s_icon",i+2);
                std::memcpy(icon+0xe5,"touch",6);
            }
            auto part = [&](unsigned offset,unsigned movie,const char *path,const char *label,
                            bool mainPanel = false,unsigned level = 0) {
                const auto parent = mainPanel ? owner : infoPanel;
                const auto block = create(0xd8);
                link(parent,offset,block);
                auto *q = at(block);
                put(q,0x10293c64);
                q[12] = q[13] = 1;
                put(q+0x14,movie);
                std::memcpy(q+0x18,path,std::strlen(path)+1);
                std::memcpy(q+0x38,label,std::strlen(label)+1);
                put(q+0x84,UINT32_MAX);
                put(q+0x9c,0xbf800000);
                put(q+0xa0,0xbf800000);
                for (unsigned j = 0; j < 4; ++j) put(q+0xa4+4*j,0x3f800000);
                if (level) {
                    put(q+16,level);
                    q[0xb4] = 1;
                }
                appendPanelObject(parent,mainPanel ? 0x98 : 0x44,block);
                return q;
            };
            part(0x70,1,"mode_info","mode_info_b_00");
            for (unsigned i = 0; i < 4; ++i) {
                part(0x74+4*i,2+i,"mode_info_s","");
                auto *mark = part(0x84+4*i,2+i,"new_mark","new_mark");
                mark[0xb4] = 1;
                put(mark+16,18);
            }
            unsigned visible = 0;
            for (unsigned phase : following->modePhases()) {
                const auto value = std::clamp(int32_t(phase),0,82);
                if (value && following->hasModeInfo(unsigned(value)))
                    put(panel+0xb0+4*visible++,unsigned(value));
            }
            put(panel+0xc0,visible);
            if (visible) put(panel+0xc4,0);
            for (unsigned i = 0; i < 4; ++i) {
                auto *icon = at(target(panel+0x98+4*i));
                if (i >= visible) icon[12] = icon[44] = 0;
                put(icon+0xbc,uint32_t((2*int(i)+1-int(visible))*89));
            }
            link(infoPanel,0x14,infoPanel);
            put(panel+0x18,0x100050e0);
            put(scene+0x12c,visible);
            const auto mainTable = add(0x90,40);
            for (unsigned i = 0; i < 10; ++i) put(at(mainTable,4*i),i+1);
            put(scene+0x94,10);
            following->bindMode(scene[0x130] != 0);
            const char *paths[] = {"bt_normal","bt_new","bt_class"};
            for (unsigned i = 0; i < 3; ++i) {
                auto *control = newControl(owner,0xfc+4*i,paths[i],i+2);
                control[0xe4] = 0;
                if (i && (!scene[0x130] || scene[0x131])) control[44] = 0;
            }
            // 100B9FC9: four mode-info buttons, then 17 parent attachments.
            for (unsigned i = 0; i < 4; ++i) {
                auto *button = newControl(owner,0x108+4*i,"mode_info_s_icon",7+i);
                put(button+0x6c,6);
                put(button+0xc0,60*i);
                button[0xe4] = 0;
                button[0x2c] = i < visible;
            }
            const auto character = "characard_b_"+std::to_string(1000+selectedCharacter).substr(1);
            part(0xb8,1,"mode_white","mode_white",true,25);
            part(0xbc,1,"characard_b",character.c_str(),true,26);
            auto *shadow = part(0xc0,1,"characard_b_sdw",character.c_str(),true,27);
            put(shadow+0x84,50);
            std::memset(shadow+0xa4,0,12); // 10187790 initializes opaque black.
            for (unsigned i = 0; i < 3; ++i) {
                part(0xc4+8*i,2+i,"bt_base_kazari_r","bt_base_kazari_r",true,23);
                part(0xc8+8*i,2+i,"bt_base_kazari_l","bt_base_kazari_l",true,23);
            }
            for (unsigned i = 0; i < 4; ++i) {
                part(0xdc+4*i,7+i,"mode_info_s","",true);
                part(0xec+4*i,7+i,"new_mark","new_mark",true,23);
            }
            for (unsigned i = 0; i < visible; ++i) {
                const auto name = following->smallModeInfo(word(panel+0xb0+4*i));
                if (name.size() >= 64) throw Error("Mode information label too long");
                auto *icon = at(target(scene+0xdc+4*i));
                std::memcpy(icon+0x38,name.c_str(),name.size()+1);
            }
            const auto sub = add(0x120,0x134);
            auto *child = at(sub);
            put(child,0x1028f17c);
            child[12] = child[13] = child[0x31] = child[0x124] = 1;
            initPanelList(sub,0x44);
            const auto proxy = create(4);
            link(sub,0x104,proxy);
            link(proxy,0,sub,0x104);
            put(child+0x128,UINT32_MAX);
            put(child+0x12c,UINT32_MAX);
            appendPanelObject(owner,0x98,sub);
            bindUnlocks(sub);
            const auto overlay = add(0x118,0x48);
            auto *shade = at(overlay);
            put(shade,0x1028f1bc);
            shade[12] = shade[13] = 1;
            put(shade+0x14,0x10293ecc);
            put(shade+0x18,0x3f800000);
            put(shade+0x20,0x3f800000);
            appendPanelObject(owner,0x98,overlay);
            // 1012D560(22, opaque black), then 1012D4C0 hides the overlay.
            if (!following->bindModeOverlay || !following->modeInfoSeen || !following->prepareMode)
                throw Error("Missing mode overlay services");
            put(shade+0x10,22);
            put(shade+0x40,0x3f800000);
            const auto primitive = create(0x20);
            link(overlay,0x44,primitive);
            put(at(primitive),0x1018a0ec);
            put(at(primitive,12),1);
            PostCaution::ModeIcons icons;
            icons.count = visible;
            icons.extraButtons = scene[0x130] && !scene[0x131];
            for (unsigned i = 0; i < visible; ++i) {
                const auto *name = at(target(scene+0xdc+4*i),0x38);
                icons.labels[i] = reinterpret_cast<const char *>(name);
                icons.seen[i] = following->modeInfoSeen(word(panel+0xb0+4*i));
                if (icons.seen[i]) *at(target(scene+0xec+4*i),12) = 0;
            }
            const auto handle = following->bindModeOverlay(icons);
            if (!handle) throw Error("Mode overlay creation failed");
            put(at(primitive,4),handle);
            shade[12] = 0;
            following->prepareMode();
            return;
        }
        // 100B4300: opening and the three initially hidden card selectors.
        const auto movies = add(0xb0,16);
        put(scene+0xb4,4);
        for (unsigned i = 0; i < 4; ++i) put(at(movies,4*i),i+1);
        following->bind(24);
        for (unsigned i = 0; i < 2; ++i) {
            const auto effect = add(0xb8+4*i,0x5c);
            auto *p = at(effect);
            put(p,0x10293a5c);
            p[12] = p[13] = 1;
            put(p+0x14,i+1);
            put(p+0x1c,i+2);
            put(p+0x48,UINT32_MAX);
            for (unsigned field : {0x4c,0x50,0x54}) put(p+field,0xbf800000);
            const auto *name = i ? "characard_select_00" : "characard_select";
            const auto n = unsigned(std::strlen(name)+1);
            const auto path = create(n);
            link(effect,0x18,path);
            std::memcpy(at(path),name,n);
            appendPanelObject(owner,0x90,effect);
        }
        auto *confirm = at(add(0xc0,0x1f0));
        cardButton(confirm,true);
        attachCardButton(confirm,1,"deside_bt",4);
        confirm[12] = 0;
        std::memcpy(confirm+0xe5,"touch",6);
        for (unsigned i = 0; i < 3; ++i) {
            auto *b = at(add(0xc4+4*i,0xc4));
            cardButton(b,false);
            b[4] = b[0x68] = 1;
            b[12] = 0;
            put(b+0x6c,2);
            put(b+0xb8,1);
            const auto name = "characard_select_0"+std::to_string(i);
            std::memcpy(b+0x70,name.c_str(),name.size()+1);
        }
        if (app.overlays) {
            if (auto *m = app.overlays->menu) {
                if (!m->apply) throw Error("Opening menu unavailable");
                m->requested = 24;
                m->apply(24);
                m->current = 24;
                m->countdown = (following->eventMode ? 99 : 30)*60;
                m->ready = true;
                m->timerEnabled = false;
            }
            app.overlays->selectBackground();
        }
        link(owner,0x48,owner);
        put(scene+0x50,0x100b4270);
    }
    void updateStageScore(uint8_t *panel,const OriginalStageController &stage) {
        // 10152E10 -> 10152600 copies values even when tutorial digits are hidden.
        auto *score = at(target(panel+0x80));
        if (score[0x14]) {
            for (unsigned i = 0; i < 2; ++i) {
                put(score+0x70+4*i,stage.battle.displayedScore[i]);
                put(score+0x78+4*i,stage.players[i].combo);
                put(score+0x80+4*i,stage.players[i].counts[4]);
            }
            if (score[0x15]) {
                if (!following->drawStageScore) throw Error("Missing stage score renderer");
                following->drawStageScore(stage);
            }
        }
        auto *gauge = at(target(panel+0x84));
        if (!gauge[0x15]) return;
        PostCaution::GaugeFrame frame;
        for (unsigned i = 0; i < 5; ++i) put(gauge+0x120+4*i,stage.players[0].counts[i]);
        const auto mode = word(gauge+0x134);
        if (stage.mode != 6) {
            auto digit = [&](unsigned field,const std::string &prefix,unsigned value) {
                auto *image = at(target(gauge+field));
                auto *key = reinterpret_cast<char *>(image+56);
                const auto next = prefix+char('0'+value%10);
                if (next == key) return;
                if (next.size() >= 64) throw Error("Invalid gauge texture key");
                std::memcpy(key,next.c_str(),next.size()+1);
                following->bindGaugePart(reinterpret_cast<const char *>(image+24),next);
            };
            for (unsigned grade = 0; grade < 5; ++grade) {
                unsigned value = unsigned(std::max(0,stage.players[0].counts[grade]));
                for (unsigned i = 0; i < 4; ++i,value /= 10)
                    digit(0xb8+16*grade+4*i,"cl_gauge_judge_as_0",value);
            }
            const auto &player = stage.players[0];
            const float rate = stage.gaugeOption == 2 ? player.projectedRate() :
                               stage.gaugeOption == 1 ? player.currentRate() : player.finalRate();
            const std::string tint = stage.gaugeOption == 2 ? "red" : stage.gaugeOption ? "green" : "white";
            unsigned value = unsigned(std::clamp(int(double(rate)*1000.),0,1000));
            for (unsigned i = 0; i < 4; ++i,value /= 10) {
                frame.rateVisible[i] = i < 2 || value != 0;
                at(target(gauge+0x108+4*i))[12] = frame.rateVisible[i];
                digit(0x108+4*i,(i ? "cl_gauge_ar_as_" : "cl_gauge_ars_as_")+tint+"_0",value);
            }
        }
        auto *clear = at(target(gauge+0x11c));
        // 10150BF0 uses the chart performance for normal clear gauges
        // and the selected battle gauge for the alternate modes.
        const int meter = !mode ? stage.players[0].performanceScore(stage.difficulty) :
                          mode <= 3 ? stage.battle.selectedGauge(mode) : 0;
        put(clear+0x64,std::max(0,meter/10));
        auto advance = [](uint8_t *r) {
            // 10065BB0: wait for the configured interval, then approach the target.
            if (!r[0x18]) return;
            const auto tick = word(r+0x14)+1;
            if (tick < word(r+0x10)) { put(r+0x14,tick); return; }
            put(r+0x14,0);
            const auto value = word(r+4), goal = word(r+8), step = word(r+12);
            put(r+4,value < goal ? value+std::min(step,goal-value) : value-std::min(step,value-goal));
        };
        advance(clear+0x5c);
        frame.clear = int32_t(word(clear+0x60));
        std::array<std::array<uint8_t,28>,10> pending{};
        for (unsigned i = 0; i < 10; ++i) {
            auto *slot = at(target(gauge+0x7c+4*i));
            const auto meter = stage.players[i/5].displayedJustReflec;
            put(slot+0x7c,std::clamp(meter-int(i%5)*100,0,100));
            put(slot+0x48,75);
            std::memcpy(pending[i].data(),slot+0x74,pending[i].size());
            advance(pending[i].data());
            frame.jr[i] = int32_t(word(pending[i].data()+4));
        }
        if (!following->updateTutorialGauges) throw Error("Missing tutorial gauge update");
        const auto attached = following->updateTutorialGauges(frame);
        for (unsigned i = 0; i < 4; ++i)
            *at(target(gauge+0x6c+4*i),0x21) = (attached >> i) & 1;
        for (unsigned i = 0; i < 10; ++i) {
            auto *slot = at(target(gauge+0x7c+4*i));
            slot[0x21] = (attached >> (4+i)) & 1;
            // 10073E30 exits before 10065BB0 if the path is absent.
            if (slot[0x21]) std::memcpy(slot+0x74,pending[i].data(),pending[i].size());
        }
    }
    void stepStageCombo(uint8_t *panel) {
        auto &combo = stageRuntime.combo;
        if (!combo.active) return;
        if (!following->updateStageCombo || !following->tutorialRandom)
            throw Error("Missing stage combo services");
        const auto ended = following->updateStageCombo(combo);
        combo.advance(ended,*following->tutorialRandom,following->play);
        auto *actor = at(target(panel+0x6c));
        actor[0x14] = combo.active;
        actor[0x16] = combo.finished;
        for (unsigned i = 0; i < 2; ++i) {
            actor[0x6c+i] = combo.kind[i] >= 0;
            put(actor+0x90+4*i,uint32_t(combo.kind[i]));
        }
        for (unsigned i = 0; i < combo.elapsed.size(); ++i)
            actor[0x6e + i] = (combo.waiting >> i) & 1;
        put(actor+0x84,combo.age);
        actor[0x98] = combo.announced;
    }
    void updateStageDisplay(uint8_t *panel,unsigned elapsed) {
        // 10160D14 -> 10153D20. The ready, line and top callbacks were
        // queued during activation. The other callbacks are already installed.
        auto child = [&](unsigned off) { return at(target(panel+off)); };
        auto advance = [](uint8_t *p) {
            if (word(p+0x74)) {
                put(p+0x6c,word(p+0x68));
                put(p+0x68,word(p+0x74));
                put(p+0x74,0);
                put(p+0x84,0);
                put(p+0x8c,0);
            }
            if (p[0x80]) {
                put(p+0x78,word(p+0x7c));
                p[0x80] = 0;
                put(p+0x88,0);
                put(p+0x90,0);
            }
            put(p+0x84,word(p+0x84)+1);
            put(p+0x88,word(p+0x88)+1);
        };
        auto fadeIn = [&](uint8_t *p) {
            // 101532B0(3,0,100,2) followed by 10153350.
            put(p+0x20,3);
            put(p+0x24,2);
            put(p+0x28,100);
            put(p+0x1c,std::min(100u,2*(elapsed+1)));
            advance(p);
        };
        advance(child(0x64));
        auto *lines = child(0x70);
        fadeIn(lines);
        put(lines+0xa4,word(lines+0x1c));
        put(lines+0xa8,word(lines+0x1c));
        auto *frame = child(0x74);
        put(frame+0x75c+0x9c,std::min(120u,elapsed+1));
        // 1014BFF0 commits the pending callback first. The common
        // scheduler has already incremented the callback age for this pass.
        advance(frame);
        const auto warning = PostCaution::DangerFrame::sample(
            word(frame+0x68),word(frame+0x84)-1,word(frame+0x33b0),activeController->battle);
        if (warning.pending) {
            put(frame+0x74,warning.pending);
            put(frame+0x7c,0);
            frame[0x80] = 1;
        }
        auto *background = child(0x78);
        unsigned opacity = 0;
        if (background[0x14]) {
            // 10151EF0 samples the first step before 10152120 advances again.
            opacity = std::min(word(background+0x28),elapsed*2+1);
            put(background+0x1c,std::min(word(background+0x28),elapsed*2+2));
            advance(background);
        }
        fadeIn(child(0x7c));
        if (!following->updateTutorialDisplay) throw Error("Missing tutorial display update");
        following->updateTutorialDisplay(opacity,elapsed,warning);
    }
    void releaseStageEffect(uint8_t *actor) {
        if (const auto token = word(actor+0x74))
            activeController->movies->release(word(actor+0x70),token-1);
        put(actor+0x70,UINT32_MAX);
        put(actor+0x74,0);
        actor[0x14] = 0;
    }
    void bindStageEffect(uint8_t *panel,uint32_t id,unsigned movie) {
        auto *actor = at(id);
        const bool queued = actor[0x14] != 0;
        // 10164C30 returns any previous binding before taking a new slot.
        releaseStageEffect(actor);
        const auto slot = activeController->movies->acquire(movie);
        if (!slot) return;
        auto &state = activeController->movies->state(movie,*slot);
        state = {};
        state.visible = state.layerPlaying = true;
        put(actor+0x70,movie);
        put(actor+0x74,*slot+1);
        actor[0x14] = 1;
        if (queued) return;
        auto *queue = at(target(panel+0x8c));
        auto *entries = at(target(queue+4));
        unsigned index = 0;
        while (index < word(queue+8) && word(entries+index*4)) ++index;
        if (index == word(queue+8)) {
            releaseStageEffect(actor);
            return;
        }
        link(target(queue+4),4*index,id);
        put(queue+12,word(queue+12)+1);
    }
    void stageImpact(uint8_t *panel,unsigned side,unsigned grade,unsigned movie,MotionPoint point) {
        // 10153A50 shares each grade cursor between the two columns.
        auto *pool = at(target(panel+0x90));
        auto *counter = pool+0x1f4+4*grade;
        const auto cursor = word(counter);
        put(counter,(cursor+1)%10);
        const auto id = target(pool+0x64+8*(10*grade+cursor)+4*side);
        put(at(id,0x64),uint32_t(point.x));
        put(at(id,0x68),uint32_t(point.y));
        bindStageEffect(panel,id,movie);
    }
    void stageJudgment(uint8_t *game,const SessionJudgmentEvent &event) {
        if (!event.visual || (word(game+0xd0) == 1 && event.side == 1)) return;
        const auto &v = *event.visual;
        auto *panel = at(target(game+0x58));
        auto *lanes = at(target(panel+0x98));
        const unsigned side = unsigned(event.side), grade = unsigned(event.result.original.grade);
        const auto id = target(lanes+0x64+8*v.lane+4*side);
        // 101539E0 -> 10148510 restarts the lane even for the same grade.
        put(at(id,0x78),30);
        put(at(id,0x80),grade);
        bindStageEffect(panel,id,grade);
        if (!v.drawImpact) return;
        stageImpact(panel,side,grade,v.movie,v.impact);
        // 10153A50 sends MISS to the damage panel. Its +116 flag
        // suppresses only the opponent flash at 10150670.
        using Flash = PostCaution::StageFlash;
        if (grade == 4 && (!side || !word(at(target(panel+0x68),0x74)))) {
            if (!following->stageFlash) throw Error("Missing damage movie service");
            following->stageFlash(side ? Flash::rivalDamage : Flash::localDamage);
        }
        // 1015FA24 calls 10153630 for a successful local bigbang.
        if (!side && event.kind == 3 && grade != 4 && !word(game+0xd4)) {
            if (!following->stageFlash) throw Error("Missing bigbang movie service");
            following->stageFlash(Flash::bigbang);
        }
    }
    void startStageEffects(uint8_t *panel) {
        unsigned side = 0;
        for (unsigned movie : {5,9,6,10}) {
            stageImpact(panel,side,0,movie,{0,1360});
            side ^= 1;
        }
        if (!following->startTutorialReady) throw Error("Missing tutorial ready service");
        following->startTutorialReady();
    }
    void stepStageEffects(uint8_t *panel) {
        // 1005DB70: skip has no parent during pre-roll. Do not capture a contact.
        auto *skip = at(target(panel+0xa8));
        if (!word(skip+0x6c)) {
            put(skip+0x28,7);
            put(skip+0x64,UINT32_MAX);
            std::memset(skip+0x10,0,16);
            std::memset(skip+0x5c,0,4);
            put(skip+0x1e8,0);
        }
        // 10006BC0 sorts live entries by allocation, with empty entries last.
        auto *queue = at(target(panel+0x8c));
        auto *entries = at(target(queue+4));
        std::array<uint32_t,512> live;
        if (word(queue+8) != live.size()) throw Error("Invalid stage effect capacity");
        unsigned count = 0;
        for (unsigned i = 0; i < live.size(); ++i)
            if (const auto token = word(entries+4*i)) live[count++] = token;
        if (count != word(queue+12)) throw Error("Invalid stage effect queue");
        std::sort(live.begin(),live.begin()+count);
        std::memset(entries+4*count,0,4*(live.size()-count));
        for (unsigned i = 0; i < count; ++i) {
            put(entries+4*i,live[i]);
            auto *effect = at(target(entries+4*i));
            if (!effect[0x14] || !word(effect+0x74)) continue;
            const unsigned movie = word(effect+0x70), slot = word(effect+0x74)-1;
            auto &state = activeController->movies->state(movie,slot);
            // 101485A0 owns the grade's 30-tick timer. Impacts instead
            // use the movie's end test at 10148940.
            if (movie < 5) {
                const auto remaining = word(effect+0x78);
                put(effect+0x78,remaining ? remaining-1 : 0);
                if (remaining <= 1) {
                    releaseStageEffect(effect);
                    continue;
                }
            }
            const bool ended = following->updateStageEffect({
                movie,slot,unsigned(state.labelTick),int32_t(word(effect+0x64)),int32_t(word(effect+0x68))});
            if (movie >= 5 && ended) releaseStageEffect(effect);
            else ++state.labelTick;
        }
        // 10153840 removes inactive entries against the shrinking count.
        // The next update sorts the remaining nonempty tokens to the front.
        for (unsigned i = 0; i < word(queue+12); ++i) {
            auto *entry = entries+4*i;
            if (word(entry) && !*at(target(entry),0x14)) {
                put(entry,0);
                put(queue+12,word(queue+12)-1);
            }
        }
    }
    void startStageTouch() {
        // 1015EF50 selects multi-touch before 10061C50 clears the current sample.
        tutorialMultiTouch = true;
        // 1015EF8C latches the phase byte at 10A71054 +184 once per entry.
        info.supplementalTouch = following->supplementalTouch && following->supplementalTouch();
        info.supplementalPoints = 0;
        tutorialTouch.supplemental.clear();
        if (info.supplementalTouch) tutorialTouch.supplemental.reserve(lastInput.contacts.size());
        effects = {};
        lastInput.contacts = {};
        if (!touchActive) return;
        auto *owner = at(touchBlocks[0]);
        put(owner+0x424,1);
        put(owner+0x428,70);
        std::memset(owner+0xdc,0,4+25*8);
        std::memset(owner+0x1a8,0,75);
        auto *slots = at(touchBlocks[1],4);
        for (unsigned i = 0; i < 15; ++i) {
            auto *slot = slots+64*i;
            std::memset(slot,0,64);
            put(slot+4,UINT32_MAX);
            put(slot+32,255);
            put(slot+40,1);
            put(slot+60,0xbf800000);
        }
    }
    void updateTutorialTimeline(uint8_t *tutorial,uint8_t *game) {
        // 1013AEF0 runs before 1015E120 and therefore sees the previous audio cursor.
        const auto &clock = following->tutorialClock;
        if (clock.tick == clock.timingOption && !tutorial[0x78]) {
            tutorial[0x78] = 1;
            put(tutorial+0x64,0);
        }
        if (!tutorial[0x78]) return;
        if (!following->tutorialTimeline || !following->tutorialStreamMs)
            throw Error("Missing tutorial timeline services");
        uint32_t age = word(tutorial+0x64);
        if (clock.tick != clock.timingOption) {
            ++age;
            const auto ms = following->tutorialStreamMs();
            if (ms) {
                const auto sampleTick = uint32_t(uint64_t(ms)*60/1000);
                if (std::abs(int64_t(age)-sampleTick) >= 2) age = sampleTick;
            }
        }
        put(tutorial+0x64,age);
        // 10063CF0(-1,15) and 10063BB0 advance the opacity once per logic update.
        float alpha;
        std::memcpy(&alpha,tutorial+0x4c,4);
        alpha = std::min(1.f,alpha+1.f/15.f);
        std::memcpy(tutorial+0x4c,&alpha,4);
        const auto frame = following->tutorialTimeline(age,alpha);
        if (clock.tick != clock.timingOption) game[0xe4] = frame.current < frame.autoOff;
        auto *button = at(target(tutorial+0x3c));
        std::memcpy(button+0xcc,&alpha,4);
        if (alpha == 1) button[12] = 1;
        // 1013AC80 tests the prior button event before the button's own update.
        if (tutorialEndButton.ready()) tutorial[0x7d] = 1;
        if (button[12]) {
            tutorialEndButton.update(frame.endButton,lastInput.contacts);
            put(button+40,uint32_t(tutorialEndButton.state));
            if (tutorialEndButton.ready()) info.lastContact = *tutorialEndButton.captured;
        }
    }
    PostCaution::StageRecording stageRecording(const uint8_t *game) {
        const auto record = target(game+64);
        auto *header = at(record);
        const auto bytes = word(header+60);
        AvsArenaSpan entries{};
        if (bytes) {
            const auto notes = target(header+64);
            entries = {at(notes),blocks.at(notes).size};
        }
        return {{header,blocks.at(record).size},entries};
    }
    unsigned publishHoldSparks(uint8_t *game, const SessionSnapshot &frame, unsigned previous) {
        if (!previous && frame.holdSparks.empty()) return 0;
        // The 200 records at note pool +36 persist until stage teardown.
        // Texture selection stays in the typed snapshot, outside x86 pointer fields.
        auto *objects = at(target(game+0xc8));
        auto *pool = at(target(objects+0x24));
        unsigned extent = frame.holdSparks.empty() ? 0 : frame.holdSparks.back().slot+1;
        auto next = frame.holdSparks.begin();
        for (unsigned i = 0; i < std::max(previous,extent); ++i) {
            auto *actor = at(target(pool+0x1c+4*i));
            if (next == frame.holdSparks.end() || next->slot != i) {
                if (actor[0x14]) put(actor+0x78,word(actor+0x7c));
                actor[0x14] = 0;
                continue;
            }
            actor[0x14] = 1;
            put(actor+0x64,uint32_t(next->position.x));
            put(actor+0x68,uint32_t(next->position.y));
            std::memcpy(actor+0x70,&next->origin.x,4);
            std::memcpy(actor+0x74,&next->origin.y,4);
            put(actor+0x78,uint32_t(next->age));
            put(actor+0x7c,uint32_t(next->duration));
            std::memcpy(actor+0x80,&next->opacity,4);
            std::memcpy(actor+0x84,&next->velocity.x,4);
            std::memcpy(actor+0x88,&next->velocity.y,4);
            ++next;
        }
        return extent;
    }
    void publishReflecTrails(uint8_t *panel, const SessionSnapshot &frame) {
        // Existing 1015CF30 actor records belong to this stage. Preserve
        // the 0x28 sprite handles installed by createTutorialSpark.
        auto *group = at(target(panel+0x9c));
        unsigned active = 0;
        for (const auto &trail : frame.trails) {
            auto *actor = at(target(group+0x64+4*trail.index));
            active |= 1u << trail.index;
            actor[0x14] = 1;
            put(actor+0x64,uint32_t(trail.x));
            put(actor+0x68,uint32_t(trail.y));
            put(actor+0x118,trail.side);
            put(actor+0x11c,trail.color);
            put(actor+0x124,trail.phase);
            actor[0x128] = trail.following;
            for (unsigned j = 0; j < trail.particles.size(); ++j) {
                const auto &p = trail.particles[j];
                auto *record = at(target(actor+0x94+4*j));
                record[4] = p.opacity > 0;
                put(record+0x20,uint32_t(p.opacity));
                if (!p.opacity) continue;
                put(record+8,uint32_t(p.x));
                put(record+12,uint32_t(p.y));
                put(record+0x1c,63);
                put(record+0x2c,p.texture);
                for (unsigned offset : {0x30,0x34,0x38}) put(record+offset,0x3f800000);
            }
        }
        for (unsigned i = 0; i < 6; ++i) {
            if (active & (1u << i)) continue;
            auto *actor = at(target(group+0x64+4*i));
            if (!actor[0x14]) continue;
            actor[0x14] = actor[0x128] = 0;
            for (unsigned j = 0; j < 32; ++j) {
                auto *record = at(target(actor+0x94+4*j));
                record[4] = 0;
                put(record+0x20,0);
            }
        }
    }
    void playStageTick(uint8_t *game, bool reuseContacts, bool advanceChart) {
        auto &clock = following->tutorialClock;
        auto &stage = *activeController;
        if (!activeSession) {
            SessionOptions options;
            options.endTick = clock.end;
            options.input.field = touchField;
            options.input.supplemental = info.supplementalTouch;
            options.input.degradeMiddle = (stage.stageParameter & 0x20) != 0;
            options.input.touchScale = stage.objectScale;
            options.classicMarkers = stage.noteOption == 1;
            options.noteDisplay = stage.noteDisplay;
            options.input.timingMode = stage.timingMode;
            options.input.rejectOuter = stage.goodOff;
            if (!following->bindTutorialSession || !following->tutorialRandom)
                throw Error("Missing stage session binding");
            following->bindTutorialSession(options,stage);
            const auto reflection = options.onReflection;
            options.onReflection = [this,game,reflection](unsigned side,unsigned destination) {
                // 10153980 -> 101480E0. Each destination owns two
                // independent actors at the coordinates chosen by 10148150.
                auto *panel = at(target(game+0x58));
                auto *destinations = at(target(panel+0x94));
                const auto *entry = destinations+0x64+8*destination+4*side;
                if (word(entry)) bindStageEffect(panel,target(entry),13+side);
                if (reflection) reflection(side,destination);
            };
            const auto observe = options.onJudgment;
            PostCaution::StageRecording recording{};
            if (stage.mode != 6) {
                recording = stageRecording(game);
                options.gaugeMode = stage.frameOption;
                options.onJustReflec = [recording](int16_t id) { recording.markJust(id); };
            }
            options.onJudgment = [this,observe,recording,game](const SessionJudgmentEvent &event) {
                if (recording.header.data && event.side == 0 && event.result.scored) {
                    const auto &source = activeSheet->objects.at(size_t(event.object)).source;
                    const auto &judgment = event.result.normalized;
                    recording.append(source.id,event.replayCursor,judgment.grade,judgment.reason);
                }
                stageJudgment(game,event);
                if (event.result.medal & 1) {
                    const auto *panel = at(target(game+0x58));
                    const auto *combo = at(target(panel+0x6c));
                    stageRuntime.combo.award(unsigned(event.side),event.result.medal,word(combo+0x8c) != 0);
                }
                if (observe) observe(event);
                if (word(game+12) == 3) return;
                const auto &result = event.result.original;
                const auto *bank = at(target(game+0x4c));
                if (!word(bank+0x38)) return;
                const bool damage = word(bank+0x18) == 0x3ae0;
                tutorialCues.submit(event.tick,event.side,event.kind,result.grade,result.reason,
                                    event.switchDirection,damage,
                                    event.result.scored ? word(game+0xb8) : 0);
            };
            // 10153D20 advances the ten panel children before the sorted
            // effect queue. The award voice and JR particles share one RNG.
            options.onStagePanel = [this,game] { stepStageCombo(at(target(game+0x58))); };
            const auto present = options.onPresentationFrame;
            options.onPresentationFrame = [this,present,game,hadTrails=false,holdExtent=0u]
                                          (const SessionSnapshot &snapshot) mutable {
                holdExtent = publishHoldSparks(game,snapshot,holdExtent);
                if (hadTrails || !snapshot.trails.empty())
                    publishReflecTrails(at(target(game+0x58)),snapshot);
                hadTrails = !snapshot.trails.empty();
                if (present) present(snapshot);
                // 1015E750 counts object launches. 1015F8C0 counts
                // judgments separately, including repeated hold events.
                put(game+108,snapshot.created);
                put(game+120,snapshot.processed);
                if (word(game+12) == 3) return;
                auto *bank = at(target(game+0x4c));
                put(at(target(game+0x3c),0xa0),snapshot.rivalSoundCursor);
                if (word(bank+0x38))
                    tutorialCues.submitRival(snapshot.tick,snapshot.rivalSoundKind);
                const auto cues = tutorialCues.drain(snapshot.tick);
                if (!word(bank+0x38)) return;
                constexpr unsigned pending[] = {0x3c,0x48,0x50,0x58};
                constexpr unsigned elapsed[] = {0x44,0x4c,0x54,0x5c};
                for (const auto &cue : cues) {
                    const auto id = cue.profileSlot < 0 ? uint32_t(cue.id)
                                                       : word(bank+8+4*cue.profileSlot);
                    put(bank+pending[cue.lane()],id);
                    if (!cue.lane()) put(bank+0x40,uint32_t(cue.priority));
                }
                for (unsigned i = 0; i < 4; ++i) {
                    const auto id = word(bank+pending[i]);
                    if (id == 0x2500) continue;
                    following->play(int32_t(id));
                    put(bank+elapsed[i],0);
                }
                // 10160620 aggregates local holds before the manager drains.
                const auto desired = snapshot.holdSoundActive ? 0x3950u : 0x2500u;
                put(bank+0x60,desired);
                const auto change = StageContinuousSound::transition(
                    word(bank+0x64) == 0x3950,snapshot.holdSoundActive,
                    bank[4] != 0,flow4 ? flow4->volume : 0);
                if (change != LoopChange::none && following->tutorialHoldSound)
                    following->tutorialHoldSound(change == LoopChange::start);
                put(bank+0x64,desired);
            };
            activeSession = std::make_unique<StageSession>(*activeSheet,std::move(options),
                                                            stage,*following->tutorialRandom);
        }
        if (word(game+12) == 2 && !game[0x66] && clock.tick >= clock.timingOption) {
            if (!following->playTutorialStream || !following->playTutorialStream())
                throw Error(stage.mode == 6 ? "Tutorial music playback failed" : "Stage music playback failed");
            game[0x66] = 1;
            if (!following->displayTiming) throw Error("Missing music display clock");
            following->displayTiming(stage.movieSettings[0] ? 13 : 14,double(clock.bpm)*.5);
        }
        // 10160510 may invoke the play callback twice. Preserve all
        // selections and captures made by the first pass on this sample.
        if (!reuseContacts) for (unsigned i = 0; i < tutorialTouch.contacts.size(); ++i) {
            auto &contact = tutorialTouch.contacts[i];
            const auto &src = lastInput.contacts[i];
            contact = {};
            contact.reuseDelay = -1;
            // 10178850 looks up the launching contact by slot ID, including
            // its release tick. Only state 1/2 is sent to the menu input.
            const auto *slot = touchActive ? at(touchBlocks[1],4+64*i) : nullptr;
            if (!src.active && !(slot && slot[0] && slot[32] == 4)) continue;
            contact.active = true;
            contact.id = slot ? int32_t(word(slot+4)) : int32_t(src.id);
            contact.x = slot ? int32_t(word(slot+24)) : src.x;
            contact.y = slot ? int32_t(word(slot+28)) : src.y;
            contact.initial = slot ? TouchPoint{int32_t(word(slot+8)), int32_t(word(slot+12))}
                                   : TouchPoint{src.x, src.y};
            contact.stateBits = slot ? slot[32] : (src.pressed ? 1 : 2);
            contact.blocked = src.claimed || tutorialEndButton.captured == src.id;
            if (slot) std::memcpy(&contact.reuseDelay,slot+60,4);
        }
        stage.scoringDisabled = game[177] != 0;
        activeSession->advanceLiveTick(clock.tick,{int32_t(word(game+0x5c)),int32_t(word(game+0x60))},
                                       tutorialTouch,advanceChart);
        for (unsigned i = 0; touchActive && i < tutorialTouch.contacts.size(); ++i) {
            const auto &contact = tutorialTouch.contacts[i];
            if (!contact.active || contact.stateBits == 4) continue;
            auto *slot = at(touchBlocks[1],4+64*i);
            slot[53] = contact.selected;
            slot[54] = contact.captured;
            std::memcpy(slot+60,&contact.reuseDelay,4);
        }
        // 1015DF70 advances the cursor through the prepared initial list.
        unsigned cursor = word(game+0x70);
        while (cursor < activeSheet->initialObjects.size()) {
            const auto index = activeSheet->initialObjects[cursor];
            if (activeSheet->objects[index].start > clock.tick) break;
            ++cursor;
        }
        put(game+0x70,cursor);
        game[0x74] = cursor == activeSheet->initialObjects.size();
    }
    static void commitPanelCallback(uint8_t *panel) {
        // 10008D60 commits the pending method and its substate independently.
        if (word(panel+0x24)) {
            put(panel+0x1c,word(panel+0x18));
            put(panel+0x18,word(panel+0x24));
            put(panel+0x24,0);
            put(panel+0x34,0);
            put(panel+0x3c,0);
        }
        if (panel[0x30]) {
            put(panel+0x28,word(panel+0x2c));
            put(panel+0x38,0);
            put(panel+0x40,0);
            panel[0x30] = 0;
        }
    }
    void startModeInfo(uint8_t *panel,unsigned slot) {
        // 10139FD0 validates the selected page against the loaded graphics.
        if (slot >= word(panel+0xc0) || slot >= 4) { panel[0xcd] = 1; return; }
        const auto id = word(panel+0xb0+4*slot);
        if (id > 82 || !following->hasModeInfo(id)) { panel[0xcd] = 1; return; }
        if (!following->updateModeInfo || !following->markModeInfo || !following->hideModeInfo || !following->play)
            throw Error("Missing mode information services");
        infoButtons = {};
        infoMovie = {};
        infoMovie.slot = slot;
        infoMovie.id = id;
        put(panel+0xc4,slot);
        panel[0xcc] = panel[0xcd] = 0;
        // All 83 rows at 1027C3B8 have a zero voice count in this revision.
        put(panel+0xac,UINT32_MAX);
        following->markModeInfo(id);
        *at(target(panel+0x84+4*slot),12) = 0;
        put(panel+0x24,0x10139c00);
        put(panel+0x2c,0);
        panel[0x30] = 1;
    }
    void stepModeInfo(uint8_t *panel) {
        // 10139060 consumes the previous button states before polling all five.
        using Phase = PostCaution::ModeInfoFrame::Phase;
        if (panel[0xcd] || (!word(panel+0x24) && word(panel+0x18) == 0x100050e0)) return;
        panel[0xce] = 0;
        commitPanelCallback(panel);
        auto queue = [&](unsigned state) {
            put(panel+0x2c,state);
            panel[0x30] = 1;
        };
        const auto age = word(panel+0x38), state = word(panel+0x28);
        const bool closing = word(panel+0x18) == 0x10139350;
        if (closing) {
            if (!word(panel+0x34)) {
                panel[0xcc] = 1;
                infoMovie.phase = Phase::closing;
                infoMovie.age = 0;
                following->play(0x2000+215*80);
            }
        } else if (state == 0) {
            following->play(0x2000+214*80);
            queue(2);
        } else if (state == 2) {
            if (panel[0xcc] || infoButtons[0].ready()) queue(4);
            else for (unsigned i = 0; i < word(panel+0xc0); ++i) {
                if (i == word(panel+0xc4)) continue;
                const bool requested = word(panel+0xc8) == i;
                if (!requested && !infoButtons[1+i].ready()) continue;
                if (!requested) following->play(0x2000+217*80);
                put(panel+0xc4,i);
                put(panel+0xc8,UINT32_MAX);
                panel[0xce] = 1;
                queue(3);
                break;
            }
        } else if (state == 3 && !age) {
            infoMovie.phase = Phase::changing;
            infoMovie.age = 0;
            infoMovie.slot = word(panel+0xc4);
            infoMovie.id = word(panel+0xb0+4*infoMovie.slot);
        } else if (state == 4) {
            put(panel+0x24,0x10139350);
            queue(0);
        }
        const auto result = following->updateModeInfo(infoMovie);
        if (closing && result.ended) {
            panel[0xcd] = 1;
            following->hideModeInfo();
        } else if (!closing && state == 3 && age && result.changed) {
            following->markModeInfo(infoMovie.id);
            *at(target(panel+0x84+4*infoMovie.slot),12) = 0;
            queue(2);
        }
        for (unsigned i = 0; i <= word(panel+0xc0); ++i) {
            auto &control = infoButtons.at(i);
            control.update(result.controls[i],lastInput.contacts);
            put(at(target(panel+0x94+4*i),40),uint32_t(control.state));
            if (control.ready()) info.lastContact = *control.captured;
        }
        ++infoMovie.age;
        put(panel+0x34,word(panel+0x34)+1);
        put(panel+0x38,age+1);
    }
    void stepUnlockPanel(uint8_t *panel) {
        // 1012D990 dispatches the pending method before sampling the next press.
        if (!following->updateUnlock || !following->hideUnlock || !following->play)
            throw Error("Missing unlock presentation services");
        const auto count = (word(panel+0x114)-word(panel+0x110))/20;
        auto schedule = [&](uint32_t method) {
            put(panel+0x24,method);
            put(panel+0x2c,0);
            panel[0x30] = 1;
        };
        commitPanelCallback(panel);
        const auto method = word(panel+0x18), age = word(panel+0x34);
        const bool first = method == 0x1012fe70;
        auto *button = at(target(panel+0xfc));
        if (!age && (first || method == 0x1012fc70)) {
            const auto index = first ? 0u : word(panel+0x11c)+1;
            if (index >= count) throw Error("Invalid unlock panel cursor");
            if (first) panel[0x124] = panel[0x125] = 0;
            put(panel+0x11c,index);
            put(panel+0x120,index+1);
            reward = {};
            std::memcpy(&reward.row,at(target(panel+0x110),index*20),20);
            reward.movie = PostCaution::unlockMovie(reward.row);
            const auto movie = word(at(target(panel+0x64),reward.movie*4));
            reward.change = !first && reward.movie <= 2 && word(panel+0x100) == movie;
            panel[0x131] = reward.change;
            put(panel+0x100,movie);
            panel[0x130] = 0;
            equipButton = {};
            button[12] = button[44] = reward.movie == 3;
            following->play(0x2000+202*80);
            if (reward.row.group == 13 && reward.row.parameter == 8) schedule(0x1012dac0);
        } else if (method == 0x1012dbe0 && !age) {
            panel[0x124] = 1;
            reward.closing = true;
            reward.age = 0;
            following->play(0x2000+195*80);
        }
        const auto result = following->updateUnlock(reward);
        const auto next = word(panel+0x120) == count ? 0x1012dbe0u : 0x1012fc70u;
        if (method == 0x1012dbe0) {
            if (result.ended) {
                panel[0x125] = 1;
                following->hideUnlock();
            }
        } else if (method == 0x1012dac0) {
            if (!word(panel+0x28)) {
                if (result.coverEnded) {
                    following->play(0x2000+202*80);
                    reward.revealedAt = reward.age+1;
                    put(panel+0x2c,1);
                    panel[0x30] = 1;
                }
            } else if (word(panel+0x38) >= 300 || (word(panel+0x38) >= 40 && panel[0x132]))
                schedule(next);
        } else if (age) {
            const bool equip = !panel[0x130] && button[12] && equipButton.ready();
            if (equip) {
                if (!following->equipModeItem) throw Error("Missing mode equipment service");
                following->equipModeItem(reward.row.group,reward.row.id);
                panel[0x130] = 1;
                button[12] = 0;
                reward.equippedAt = reward.age+1;
                following->play(0x2000+206*80);
            }
            if (age >= (first ? 340u : 300u) ||
                (age >= (first ? 80u : 40u) && panel[0x132] && !equip)) schedule(next);
        }
        ++reward.age;
        put(panel+0x34,age+1);
        put(panel+0x38,word(panel+0x38)+1);
        panel[0x132] = std::any_of(lastInput.contacts.begin(),lastInput.contacts.end(),
            [](const auto &p) { return p.active && p.pressed && !p.claimed; });
        if (button[12]) {
            equipButton.update(result.equip,lastInput.contacts);
            put(button+40,uint32_t(equipButton.state));
        }
    }
    void stepModeEntry(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        // 100B9590 commits the queued callback before processing the timer.
        if (word(scene+0x68)) {
            put(scene+0x58,word(scene+0x50));
            put(scene+0x50,word(scene+0x68));
            put(scene+0x68,0);
            put(scene+0x7c,0);
            put(scene+0x84,0);
        }
        if (scene[0x78]) {
            put(scene+0x70,word(scene+0x74));
            scene[0x78] = 0;
            put(scene+0x80,0);
            put(scene+0x88,0);
        }
        if (!following->resetModeSession || !following->updateMode)
            throw Error("Missing mode entry services");
        auto *r = following->render.data;
        auto *menu = app.overlays ? app.overlays->menu : nullptr;
        const auto age = word(scene+0x7c);
        auto queue = [&](uint32_t method) {
            put(scene+0x68,method);
            put(scene+0x6c,0);
            put(scene+0x74,0);
            scene[0x78] = 1;
        };
        auto buttons = [&](bool active) {
            for (unsigned i = 0; i < 7; ++i) {
                const bool allowed = i == 0 || (i < 3 ? scene[0x130] && !scene[0x131] :
                    !scene[0x132] && i-3 < word(scene+0x12c));
                *at(target(scene+0xfc+4*i),12) = active && allowed;
            }
        };
        switch (word(scene+0x50)) {
        case 0x100bb240:
            if (!age) {
                if (menu) menu->timerEnabled = false;
                buttons(false);
                following->resetModeSession();
                put(r+744,1);
                put(r+748,40);
                put(r+752,40);
                put(r+756,0);
            }
            if (!word(r+748)) {
                if (!word(scene+0x84)) {
                    if (!following->play) throw Error("Missing mode entry cue");
                    following->play(0x2000+92*80);
                    put(scene+0x84,1);
                }
                queue(0x100bb1a0);
            }
            break;
        case 0x100bb1a0: {
            const auto owner = target(scene+0x120);
            auto *panel = at(owner);
            if (!age) {
                if (!following->collectUnlocks) throw Error("Missing mode unlock source");
                const auto rows = following->collectUnlocks();
                if (!rows.empty()) {
                    static_assert(sizeof(PostCaution::Unlock) == 20);
                    if (rows.size() > 65535/20) throw Error("Mode unlock queue exceeds block size");
                    const auto size = uint32_t(rows.size()*20);
                    const auto entries = create(size);
                    link(owner,0x110,entries);
                    std::memcpy(at(entries),rows.data(),size);
                    put(panel+0x114,word(panel+0x110)+size);
                    put(panel+0x118,word(panel+0x114));
                    put(panel+0x24,0x1012fe70);
                    put(panel+0x2c,0);
                    panel[0x30] = 1;
                }
            }
            if (word(panel+0x114) == word(panel+0x110) || panel[0x125])
                queue(0x100bb090);
            else stepUnlockPanel(panel);
            break;
        }
        case 0x100bb090:
            if (!following->beginModeChoice || !following->beginModeChoice())
                throw Error("Mode acknowledgement unavailable");
            queue(0x100bae10);
            break;
        case 0x100bae10: {
            if (!menu || !following->modeArea || !following->submitModeChoice || !following->takeModeChoice)
                throw Error("Missing mode interaction services");
            const auto state = word(scene+0x70);
            if (state == 0) {
                if (!word(scene+0x80)) following->resetModeSession();
                if (menu->ready) {
                    menu->timerEnabled = !following->eventMode;
                    put(scene+0x74,1);
                    scene[0x78] = 1;
                }
            } else if (state == 1) {
                if (!word(scene+0x80)) buttons(true);
                unsigned chosen = UINT32_MAX;
                if (menu->timerEnabled && menu->countdown <= 0) chosen = !scene[0x130];
                else {
                    for (unsigned i = 0; i < 3; ++i)
                        if (modeButtons[i].ready()) {
                            chosen = !scene[0x130] ? 1 : i ? i+1 : 0;
                            break;
                        }
                    if (chosen == UINT32_MAX) {
                        for (unsigned i = 0; i < word(scene+0x12c); ++i)
                            if (modeButtons[i+3].ready()) {
                                startModeInfo(at(target(scene+0x11c)),i);
                                put(scene+0x74,2);
                                scene[0x78] = 1;
                                break;
                            }
                    }
                }
                if (chosen != UINT32_MAX) {
                    put(scene+0x128,chosen);
                    following->submitModeChoice(chosen);
                    menu->timerEnabled = false;
                    put(scene+0x74,3);
                    scene[0x78] = 1;
                }
            } else if (state == 2) {
                auto *panel = at(target(scene+0x11c));
                if (panel[0xcd]) {
                    put(scene+0x74,1);
                    scene[0x78] = 1;
                }
                if (scene[0x132]) panel[0xcc] = 1;
            }
            if (auto chosen = following->takeModeChoice()) {
                if (*chosen > 3) throw Error("Invalid mode selection");
                put(scene+0x128,*chosen);
                queue(0x100b98f0);
            }
            break;
        }
        case 0x100b98f0: {
            const auto mode = word(scene+0x128);
            constexpr unsigned destinations[] = {8,7,10,9};
            if (mode >= 4 || !following->confirmMode) throw Error("Missing mode confirmation");
            if (!age) {
                buttons(false);
                following->confirmMode(mode);
            }
            if (age > 60) {
                r[741] = 0;
                r[742] = 1;
                put(r+744,0);
                put(r+748,40);
                put(r+752,40);
                put(r+756,0);
                if (!router->pop(23,seq,destinations[mode])) throw Error("Mode return mailbox full");
            }
            break;
        }
        default: throw Error("Unknown mode callback");
        }
        if (menu && menu->timerEnabled && menu->countdown > 0) {
            if (!menu->managed) --menu->countdown;
            if (menu->countdown < 300) {
                scene[0x132] = 1;
                for (unsigned i = 0; i < 4; ++i) *at(target(scene+0x108+4*i),12) = 0;
            }
        }
        stepModeInfo(at(target(scene+0x11c)));
        for (unsigned i = 0; i < modeButtons.size(); ++i) {
            auto *button = at(target(scene+0xfc+4*i));
            if (!button[12] || !button[44]) { modeButtons[i] = {}; continue; }
            auto &control = modeButtons[i];
            control.update(following->modeArea(i),lastInput.contacts);
            put(button+40,uint32_t(control.state));
            if (control.ready()) info.lastContact = *control.captured;
        }
        following->updateMode(modeTicks++);
        put(scene+0x7c,age+1);
        put(scene+0x80,word(scene+0x80)+1);
    }
    // 10008D60 applies a queued method before resetting its local state.
    static void stepMusicMethod(uint8_t *callback) {
        if (word(callback+16)) {
            put(callback+8,word(callback+4));
            put(callback+4,word(callback+16));
            put(callback+16,0);
            put(callback+32,0);
            put(callback+40,0);
        }
        if (callback[28]) {
            put(callback+20,word(callback+24));
            callback[28] = 0;
            put(callback+36,0);
            put(callback+44,0);
        }
        if (!word(callback) || !word(callback+4) || !callback[29]) return;
        switch (word(callback+4)) {
        // The entry methods of the closed windows have no side effects.
        case 0x100050e0: case 0x1011af70: case 0x1011c3c0: case 0x10119e70:
        case 0x1010d300: case 0x1010c740: case 0x10120cf0: case 0x1011ca70:
        case 0x1010fb30: case 0x1011c380: break;
        case 0x1011c390:
            callback[69] = 1;
            put(callback+16,0x1011c380);
            put(callback+24,0);
            callback[28] = 1;
            break;
        case 0x1011cc60:
            if (!word(callback+36)) callback[204] = 1;
            put(callback+16,0x1011cbf0);
            put(callback+24,0);
            callback[28] = 1;
            break;
        case 0x1011cbf0: {
            // The touch test reads the preceding frame's button state.
            const auto left = int32_t(word(callback+176)), width = int32_t(word(callback+184));
            if (!word(callback+32)) {
                callback[220] = 1;
                callback[64] = word(callback+208) != 0;
            }
            const auto state = word(callback+92);
            callback[212] = (state == 5 || state == 6) && width;
            if (callback[212]) {
                const float position = float(int32_t(word(callback+128))-left)/float(width);
                std::memcpy(callback+216,&position,4);
            }
            break;
        }
        case 0x1010ff40:
            if (word(callback+36) >= 5) {
                put(callback+16,0x1010fab0);
                put(callback+24,0);
                callback[28] = 1;
            }
            break;
        case 0x1010fab0: break;
        default: throw Error("Unbound music component callback");
        }
        put(callback+32,word(callback+32)+1);
        put(callback+36,word(callback+36)+1);
    }
    static float musicFloat(const uint8_t *p) {
        float value;
        std::memcpy(&value,p,4);
        return value;
    }
    static void musicFloat(uint8_t *p,float value) {
        std::memcpy(p,&value,4);
    }
    static float musicVelocity(float force,float velocity) {
        const auto next = std::clamp((velocity+std::clamp(force,-100.f,100.f))*.95f,-100.f,100.f);
        return std::abs(next) < 1 ? 0.f : next;
    }
    void stepFriendCards(uint8_t *p) {
        auto &frame = musicPanels.frame;
        // 10113030 refreshes the names and numbers only when the list is dirty.
        if (p[85]) {
            auto *rows = at(target(p+72));
            frame.friends.clear();
            frame.friendsBy = word(p+88);
            for (unsigned i = 0; i < musicFriends.size(); ++i) {
                const auto *row = rows+i*32;
                const auto &player = musicFriends.at(word(row+4)-1);
                auto *card = at(target(p+28+4*i));
                const auto skill = frame.friendsBy == 1;
                auto *binding = at(target(at(target(card+96))));
                binding[12] = 1;
                const auto movie = PostCaution::musicInfoFirst+10+i*3;
                put(binding+28,movie+(skill ? 2 : 1));
                const auto points = frame.friendsBy == 0 ? word(row+16) :
                                    frame.friendsBy == 2 ? word(row+24) : 0u;
                const auto score = int32_t(skill ? word(row+12) : points);
                auto number = [&](unsigned field,int value) {
                    const auto id = target(card+field);
                    auto *q = at(id);
                    value = std::max(0,value);
                    if (!skill) {
                        const unsigned width = unsigned(std::to_string(value).size());
                        if (width != word(q+24) && width <= 9) {
                            // 10072210 rebuilds the digit sprites with the new width.
                            for (unsigned j = 0; j < word(q+24); ++j) {
                                const auto old = target(q+712+4*j);
                                const auto it = std::find(selectBlocks.begin(),selectBlocks.end(),old);
                                if (it == selectBlocks.end()) throw Error("Missing friend digit");
                                selectBlocks.erase(it);
                                release(old);
                            }
                            std::memset(q,0,900);
                            initCommonNumber(id,movie+1,width,18,70,"friend_card_as_big",
                                             "friend_card_as_big_%02d",false,0,1,0,true);
                        }
                    }
                    int limit = 1;
                    for (unsigned j = 0; j < word(q+24); ++j) limit *= 10;
                    put(q+768,std::min(value,limit-1));
                    put(q+772,word(q+768));
                    q[792] = 1;
                };
                if (skill) {
                    number(140,score/10);
                    number(144,score%10);
                } else number(136,score);
                const auto key = "characard_s_"+std::to_string(1000+player.character).substr(1);
                std::memcpy(at(target(at(target(card+72))),56),key.c_str(),key.size()+1);
                frame.friends.push_back({player,uint32_t(std::max(0,score))});
            }
            p[85] = 0;
        }
        // 10119CF0 and 10112DD0 wrap the eight cards independently of the song grid.
        auto *list = at(target(p+24));
        const float speed = musicVelocity(musicFloat(list+120),musicFloat(list+124));
        musicFloat(list+120,0);
        musicFloat(list+124,speed);
        musicFloat(list+112,musicFloat(list+112)+speed);
        int x = int32_t(word(p+4))-int(musicFloat(list+112))%1320;
        if (x+1320 < 768) x += 1320;
        for (unsigned i = 0; i < 8; ++i) {
            if (x > 768) x -= 1320;
            auto *card = at(target(p+28+i*4));
            put(card+4,x);
            put(card+8,word(p+8));
            if (i < frame.friends.size()) {
                frame.friends[i].x = x;
                frame.friends[i].y = int32_t(word(p+8));
            }
            x += 165;
        }
    }
    void stepMusicInfo(uint8_t *p,bool shop) {
        stepMusicMethod(p+224);
        for (unsigned i = 0; i < 4; ++i) {
            auto *q = at(target(p+196+4*i));
            int current = int32_t(word(q+4)), goal = int32_t(word(q+8));
            if (q[24]) {
                put(q+20,word(q+20)+1);
                if (word(q+20) >= word(q+16)) {
                    put(q+20,0);
                    const int step = int32_t(word(q+12));
                    if (current < goal) current = std::min(goal,current+step);
                    else if (current > goal) current = std::max(goal,current-step);
                    put(q+4,current);
                }
            }
            if (!shop) musicPanels.frame.numbers[i] = p[212+i] ? current : -1;
        }
    }
    void stepMusicComponents(uint8_t *scene) {
        auto &pool = musicPanels;
        auto &frame = pool.frame;
        // 10166A40 dispatches component +12 in list order. Closed windows
        // keep their own callback clocks and do not accept grid touches.
        const auto head = target(scene+176);
        auto node = target(at(head));
        for (unsigned i = 0; i < word(scene+180); ++i) {
            if (node == head) throw Error("Short music component list");
            auto *item = at(target(at(node,8)));
            switch (word(item)) {
            case 0x1028fd0c: stepFriendCards(item); break;
            case 0x1028f99c: case 0x1028fe14: case 0x1028fd8c:
                stepMusicMethod(item+132);
                break;
            case 0x1028fa5c:
                stepMusicMethod(item+52);
                stepMusicInfo(at(target(item+36)),true);
                break;
            case 0x1028f904: {
                stepMusicMethod(item+20);
                auto *button = item+72;
                StartArea area{};
                if (button[12]) {
                    area.tx = float(int32_t(word(button+16)));
                    area.ty = float(int32_t(word(button+20)));
                    area.bounds = {0,float(int32_t(word(button+24))),0,float(int32_t(word(button+28)))};
                }
                updateMusicButton(pool.bar,button,area,scene[514] != 0);
                break;
            }
            case 0x1028fc7c: if (item[216]) stepMusicMethod(item+132); break;
            case 0x1029006c: if (item[13]) stepMusicMethod(item+20); break;
            case 0x1028fd4c: if (item[13]) stepMusicMethod(item+20); break;
            case 0x1028f6e4: case 0x1028f66c: case 0x10293a5c: case 0x1028f1bc: break;
            default: if (!word(scene+300) || item != at(target(scene+300)))
                throw Error("Unknown selection component");
            }
            node = target(at(node));
        }
        if (node != head) throw Error("Long music component list");
        auto *options = at(target(scene+220));
        stepMusicMethod(options+20);
        put(options+84,UINT32_MAX);
        auto *folder = at(pool.folder);
        if (folder[9]) {
            if (folder[76]) {
                if (word(folder+56) == 0) {
                    if (!following->musicGrid)
                        throw Error("Missing music movement service");
                    const auto motion = following->musicGrid(word(folder+60));
                    frame.gridFrame = motion.frame;
                    frame.gridMoving = motion.frame >= motion.change;
                    for (unsigned i = 0; i < motion.markers.size(); ++i)
                        put(folder+584112+4*i,motion.markers[i] ? i+1 : 0);
                    if (!frame.gridMoving) {
                        folder[76] = 0;
                        put(folder+56,10);
                        std::memset(folder+584112,0,0xb220);
                    }
                } else if (word(folder+56) == 3 || word(folder+56) == 5 || word(folder+56) == 7) {
                    moveMusicGrid(folder);
                } else throw Error("Unbound music folder command");
                put(folder+60,word(folder+60)+1);
            }
            const float speed = musicVelocity(musicFloat(folder+48),musicFloat(folder+52));
            musicFloat(folder+48,0);
            musicFloat(folder+52,speed);
            placeMusicFolder(folder,musicFloat(folder+40)+speed);
        }
        stepMusicInfo(at(target(scene+188)),false);
        auto *jump = at(target(scene+204));
        stepMusicMethod(jump+20);
        if (word(jump+24) == 0x1010ff40 && word(jump+56) == 1) {
            if (!following->musicJumpAreas) throw Error("Missing jump placement service");
            jump[12] = jump[860] = 1;
            frame.sort = word(jump+160);
            pool.jumps = following->musicJumpAreas(frame.sort);
            if (word(jump+168) > 43) throw Error("Invalid jump group count");
            for (unsigned i = 0; i < 15; ++i) {
                const auto &area = pool.jumps[i];
                bool found = false;
                for (unsigned j = 0; j < word(jump+168); ++j)
                    if (word(jump+172+16*j) == i) found = true;
                auto *button = at(target(jump+96+4*i));
                frame.groups[i] = found && area.bounds[1] > area.bounds[0];
                button[12] = frame.groups[i];
                if (button[12]) {
                    put(button+16,int32_t(area.tx+area.bounds[0]));
                    put(button+20,int32_t(area.ty+area.bounds[2]));
                    put(button+24,int32_t(area.bounds[1]-area.bounds[0]));
                    put(button+28,int32_t(area.bounds[3]-area.bounds[2]));
                }
            }
        }
        if (word(jump+24) == 0x1010fab0) {
            put(jump+156,UINT32_MAX);
            jump[92] = pool.sortButton.ready();
            for (unsigned i = 0; !jump[92] && i < 15; ++i)
                if (pool.jumpButtons[i].ready()) { put(jump+156,i); break; }
        }
        for (unsigned i = 0; i < 15; ++i) {
            auto *button = at(target(jump+96+4*i));
            updateMusicButton(pool.jumpButtons[i],button,pool.jumps[i],scene[514] != 0);
        }
        stepMusicInputs(scene);
        stepMusicMethod(at(target(scene+236),28));
        stepMusicMethod(at(target(scene+240)));
        if (word(scene+88) != 0x100e3bd0)
            following->preview.update({at(target(scene+224)),24},pool.preview);
        // 100E23C0 keeps the first info caption opaque throughout entry.
        put(scene+532,word(scene+532)+1);
    }
    void drawMusicGrid(uint8_t *scene,std::vector<BootLabel> &labels) {
        auto &pool = musicPanels;
        auto &frame = pool.frame;
        auto *folder = at(pool.folder);
        auto *previous = folder+84, *visible = folder+3884;
        std::memset(visible,0,3800);
        frame.cards.clear();
        auto slot = [&](uint32_t token) {
            const unsigned offset = token&65535;
            if ((token>>16) != pool.array+1 || offset < 4 || (offset-4)%panelStride ||
                (offset-4)/panelStride >= PostCaution::musicPanelCount)
                throw Error("Invalid music panel slot");
            return (offset-4)/panelStride;
        };
        // 10124FE0 visits five columns, including the column entering from
        // the left. A short list wraps through the unassigned columns.
        if (folder[9] && word(folder+28) && musicFloat(folder+629768) != 0) {
            const auto &grid = pool.layout;
            const auto columns = int32_t(word(folder+7684));
            const int width = std::max(5,columns);
            if (columns <= 0 || columns > 1260 || grid.stepX <= 0 || word(folder+629720) != 3 ||
                word(folder+629716) != 5 || !(musicFloat(folder+629748) > 0))
                throw Error("Invalid music display grid");
            const float x = musicFloat(folder+40);
            const int start = int(x/(double(grid.stepX)*musicFloat(folder+629748)));
            for (int j = -1; j < 4; ++j) {
                const int column = ((start+j)%width+width)%width;
                for (unsigned i = 0; i < 3; ++i) {
                    const unsigned index = column*3+i;
                    const auto record = word(folder+492912+4*index);
                    if (!record) continue;
                    if (record < 9072 || record >= 477792 || (record-9072)%124)
                        throw Error("Invalid visible music record");
                    auto *row = folder+record;
                    auto *ref = folder+538512+4*index;
                    if (!previous[column]) {
                        if (!pool.first) throw Error("Music view pool exhausted");
                        auto *view = at(pool.array,pool.first&65535);
                        put(ref,pool.first);
                        pool.first = word(view+200);
                        ++pool.used;
                        put(view+200,0);
                        view[12] = view[13] = 1;
                        put(view+32,word(row+32));
                        put(view+44,record);
                        put(view+48,word(row+20));
                        put(view+52,word(row+24));
                        put(view+56,word(row+20)-1);
                        const auto group = word(row+72);
                        put(view+60,group <= 6 ? 6-group : UINT32_MAX);
                        put(view+64,word(row+104)&65535);
                        put(view+68,word(row+112));
                        put(view+40,word(folder+629748));
                    }
                    const auto viewId = slot(word(ref));
                    if (!previous[column]) pool.assignedAt[viewId] = frame.age;
                    auto *view = at(pool.array,panelOffset(viewId));
                    if (word(view+44) != record || word(view+56) >= 945 || word(view+52) >= 4)
                        throw Error("Stale music panel assignment");
                    auto *button = at(target(view+28));
                    if (!previous[column]) {
                        if (!following->musicBaseAnimated) throw Error("Missing card score service");
                        view[196] = following->musicBaseAnimated(word(view+56),word(view+52));
                    }
                    view[92] = row[36];
                    button[12] = folder[10];
                    view[93] = word(view+56) == word(folder+20) && word(view+52) == word(folder+24);
                    put(view+36,word(folder+629768));
                    const int px = grid.left+j*grid.stepX-int(x)%grid.stepX;
                    const int py = grid.top+int(i)*grid.stepY;
                    put(view+4,px);
                    put(view+8,py);
                    put(view+76,px+18);
                    put(view+80,py+22);
                    std::memcpy(button+16,view+76,16);
                    auto &control = pool.cards[viewId];
                    StartArea hit{1,0,0,1,float(px+18),float(py+22),{0,308,0,140}};
                    updateMusicButton(control,button,hit,scene[514] && view[92]);
                    // 1011EAF0 distinguishes an ordinary touch from a held card.
                    if (control.state == Title::StartButton::State::held) {
                        put(view+96,word(view+96)+1);
                        if (word(view+96) >= 20) view[95] = 1;
                    } else {
                        put(view+96,0);
                        view[95] = 0;
                    }
                    frame.cards.push_back({viewId,word(view+56),word(view+52),word(row+60),px,py,
                                           word(view+60),word(row+116),view[93] != 0,view[92] != 0,control.ready(),
                                           view[196] != 0,frame.age-pool.assignedAt[viewId]});
                }
                visible[column] = 1;
            }
        }
        // 10124B60 retires the previous columns after binding new ones.
        for (unsigned column = 0; column < 3800; ++column) {
            if (!previous[column] || visible[column]) continue;
            for (unsigned i = 0; i < 3; ++i) {
                auto *ref = folder+538512+12*column+4*i;
                const auto token = word(ref);
                if (!token) continue;
                const auto viewId = slot(token);
                auto *view = at(pool.array,panelOffset(viewId));
                view[12] = view[13] = view[93] = 0;
                put(view+200,pool.first);
                pool.cards[viewId] = {};
                pool.first = token;
                --pool.used;
                put(ref,0);
            }
        }
        std::memcpy(previous,visible,3800);
        if (frame.cards.size() != pool.used || pool.used > PostCaution::musicPanelCount)
            throw Error("Unbalanced music panel pool");
        frame.levels = scene[513] != 0;
        if (!following->drawMusic) throw Error("Missing music draw service");
        following->drawMusic(frame,labels);
    }
    static void musicMethod(uint8_t *scene,uint32_t method,uint32_t state = 0) {
        put(scene+112,method);
        put(scene+116,0);
        put(scene+124,state);
        scene[128] = 1;
    }
    static void musicState(uint8_t *scene,unsigned state) {
        put(scene+124,state);
        scene[128] = 1;
    }
    static float musicPosition(const uint8_t *folder,float x) {
        const float step = musicFloat(folder+629748)*int32_t(word(folder+629728));
        const float width = step*word(folder+7684);
        switch (word(folder+4)) {
        case 0:
            if (width <= 0) return 0;
            for (unsigned i = 0; i < 10; ++i) x += width;
            return std::fmod(x,width);
        case 1: {
            const float end = width+int32_t(word(folder+629744))-int32_t(word(folder+629724))+20.f;
            return std::clamp(x,0.f,std::max(0.f,end));
        }
        default: return 0.f;
        }
    }
    static void placeMusicFolder(uint8_t *folder,float position) {
        const auto x = musicPosition(folder,position);
        const float step = musicFloat(folder+629748)*int32_t(word(folder+629728));
        musicFloat(folder+40,x);
        musicFloat(folder+44,step > 0 ? std::fmod(x,step) : 0);
    }
    static const uint8_t *musicRow(const uint8_t *folder,unsigned index) {
        if (index >= word(folder+28) || index >= 3780) return nullptr;
        const auto offset = word(folder+477792+4*index);
        if (offset < 9072 || offset >= 477792 || (offset-9072)%124)
            throw Error("Invalid logical music row");
        return folder+offset;
    }
    static int musicIndex(const uint8_t *folder,unsigned song,unsigned difficulty) {
        const auto count = word(folder+28);
        if (count > 3780) throw Error("Invalid logical music count");
        for (unsigned i = 0; i < count; ++i) {
            const auto *row = musicRow(folder,i);
            if (word(row+20) == song+1 && word(row+24) == difficulty) return int(i);
        }
        return -1;
    }
    static int musicSection(const uint8_t *folder,unsigned group) {
        const auto count = word(folder+7688);
        if (count > 43) throw Error("Invalid music section count");
        for (unsigned i = 0; i < count; ++i)
            if (word(folder+7692+16*i) == group) return int(i);
        return -1;
    }
    void startMusicMove(unsigned command,uint32_t argument) {
        // 10125F80. Command 3 centers a song. Commands 5 and 7 move to
        // an indexed section or to the position chosen on the scrollbar.
        auto *folder = at(musicPanels.folder);
        std::memset(folder+48,0,28);
        put(folder+56,command);
        put(folder+64,argument);
        folder[76] = 1;
        auto cancel = [&] {
            put(folder+56,10);
            put(folder+64,0);
            folder[76] = 0;
        };
        const float step = musicFloat(folder+629748)*int32_t(word(folder+629728));
        const float width = step*word(folder+7684);
        const float start = musicFloat(folder+40);
        float distance;
        if (command == 3) {
            const auto index = musicIndex(folder,argument,word(folder+24));
            if (index < 0) return cancel();
            const auto center = (768-int32_t(word(folder+629736))-int(step))/-2;
            const auto origin = step*(index/3)+int32_t(word(folder+629744));
            distance = origin+center-start;
            if (!word(folder+4)) {
                if (distance < -width*.5f) distance += width;
                else if (distance > width*.5f) distance -= width;
            } else {
                const auto extent = musicPanels.selection.extent;
                distance = std::clamp(distance,-extent,extent);
            }
        } else {
            float dest;
            if (command == 5) {
                const int index = musicSection(folder,argument);
                if (index < 0) return cancel();
                dest = float(int32_t(word(folder+7704+16*index)));
            } else if (command == 7) {
                dest = musicFloat(folder+64);
            } else throw Error("Unknown music folder motion");
            if (dest < 0 || !std::isfinite(dest)) return cancel();
            distance = musicPosition(folder,dest)-start;
            const float other = distance+(distance < 0 ? width : -width);
            if (std::abs(other) < std::abs(distance)) distance = other;
        }
        musicFloat(folder+68,distance);
        musicFloat(folder+72,start);
    }
    void moveMusicGrid(uint8_t *folder) {
        // 10126400 uses a single-precision sine argument and finishes
        // early when the remaining displacement drops below one pixel.
        const auto age = word(folder+60);
        if (word(folder+4) == 2) {
            put(folder+56,10);
            folder[76] = 0;
            return;
        }
        const auto delta = musicFloat(folder+68);
        const float angle = float(double(age)/40.*1.5707963705062866);
        const float ratio = age >= 40 ? 1.f : float(std::sin(double(angle)));
        const float next = float(double(delta)*ratio+musicFloat(folder+72));
        placeMusicFolder(folder,next);
        if (age >= 40 || (age >= 5 && std::abs((1.-ratio)*delta) < 1.)) {
            put(folder+56,10);
            folder[76] = 0;
        }
    }
    bool chooseMusic(uint8_t *scene,unsigned song,unsigned difficulty,bool exact = false) {
        // 100E68D0 falls toward BASIC when the requested difficulty is
        // unavailable. Direct difficulty buttons require a valid chart.
        if (song >= 945 || difficulty >= 4 || !following->describeMusic) return false;
        const auto previous = word(scene+416), old = word(scene+420);
        auto choice = following->describeMusic(song,difficulty,scene[513]);
        if (!exact) while (difficulty && !choice.available[difficulty]) --difficulty;
        if (!choice.available[difficulty] || (song == previous && difficulty == old)) return false;
        if (difficulty != choice.difficulty) choice = following->describeMusic(song,difficulty,scene[513]);
        auto &pool = musicPanels;
        auto *folder = at(pool.folder);
        const auto catalog = target(scene+184);
        put(scene+416,song);
        put(scene+420,difficulty);
        put(at(catalog,192792),song);
        put(at(catalog,192796),difficulty);
        put(folder+20,song);
        put(folder+24,difficulty);
        choice.extent = pool.selection.extent;
        choice.columns = word(folder+7684);
        if (song != previous) following->play(0x2000+198*80);
        if (difficulty != old) {
            following->play(0x2000+200*80);
            if (!following->changeMusicDifficulty) throw Error("Missing difficulty transition service");
            following->changeMusicDifficulty({at(catalog),blocks.at(catalog).size},
                                             {folder,blocks.at(pool.folder).size},difficulty);
            // 101258B0 rebinds every active view, retaining its slot and position.
            for (unsigned i = 0; i < PostCaution::musicPanelCount; ++i) {
                auto *view = at(pool.array,panelOffset(i));
                if (!view[13]) continue;
                const auto *row = musicRow(folder,word(view+32));
                if (!row) throw Error("Detached music panel during change");
                put(view+44,uint32_t(row-folder));
                put(view+48,word(row+20));
                put(view+52,word(row+24));
                put(view+56,word(row+20)-1);
                put(view+60,word(row+72) <= 6 ? 6-word(row+72) : UINT32_MAX);
                view[196] = following->musicBaseAnimated(word(view+56),word(view+52));
                pool.assignedAt[i] = pool.ticks;
            }
            publishMusicSections(scene,choice);
        }
        choice.index = musicIndex(folder,song,difficulty);
        put(folder+32,uint32_t(choice.index));
        publishMusicInfo(scene,choice);
        updateMusicScores(scene,choice.score,choice.stamp);
        if (song != previous) {
            auto *preview = at(target(scene+224));
            if (word(preview+4) != song) {
                put(preview,song+1);
                put(preview+8,1);
            }
        }
        return true;
    }
    void stepGenreGuide(uint8_t *scene,SceneOverlays::Menu *menu) {
        // 100E6FA0 consumes button events from the previous component pass.
        auto &pool = musicPanels;
        auto &frame = pool.frame;
        auto *genre = at(target(scene+228));
        const auto age = word(scene+136);
        switch (word(scene+120)) {
        case 0:
            if (!age) {
                frame.genreVisible = true;
                pool.genreOut = false;
                frame.genreAge = 0;
                frame.genrePressed = -1;
                genre[12] = 1;
                following->play(0x2000+93*80);
                following->play(0x2000+214*80);
            } else {
                int group = menu && menu->timerEnabled && menu->countdown <= 0 ? 0 : -1;
                if (group < 0) {
                    for (unsigned i = 0; i < pool.genres.size(); ++i) {
                        if (!pool.genres[i].ready()) continue;
                        group = PostCaution::genreImages[i];
                        frame.genrePressed = int(i);
                        break;
                    }
                }
                if (group < 0) break;
                following->play(0x2000+219*80);
                const auto *folder = at(pool.folder);
                const int index = musicSection(folder,unsigned(group));
                if (index >= 0) {
                    const auto *row = musicRow(folder,word(folder+7696+16*index));
                    if (row && word(row+20) && word(row+20) <= 945) {
                        const auto song = word(row+20)-1;
                        chooseMusic(scene,song,word(scene+420));
                        startMusicMove(3,song);
                    }
                }
                for (unsigned i = 0; i < 6; ++i) at(target(genre+52+4*i))[12] = 0;
                musicState(scene,1);
            }
            break;
        case 1:
            if (age >= 15) {
                pool.genreOut = true;
                frame.genreAge = 0;
                musicState(scene,2);
            }
            break;
        case 2:
            if (frame.genre.ended) {
                if (menu) menu->countdown = following->musicEntry().longTimer ? 5940 : 4200;
                following->play(0x2000+94*80);
                musicMethod(scene,0x100e29a0);
                frame.genreVisible = false;
                genre[12] = 0;
            }
            break;
        }
    }
    void updateMusicGesture(Title::StartButton &touch,int &delta,const StartArea &area) {
        const auto x = touch.x;
        const bool tracked = touch.captured.has_value();
        touch.update(area,lastInput.contacts);
        if (touch.state == Title::StartButton::State::moved ||
            touch.state == Title::StartButton::State::outside) delta = x-touch.x;
        else if (touch.state == Title::StartButton::State::held || touch.ready()) delta = 0;
        else if (tracked && !touch.captured) touch.state = Title::StartButton::State::cancelled;
        else delta = 0;
    }
    void stepMusicSwipe(uint8_t *scene) {
        auto &pool = musicPanels;
        auto *folder = at(pool.folder);
        using State = Title::StartButton::State;
        // 100E2EB0 reads the embedded button before ticking it. 10120800
        // moves directly on drag and resets the pending force and velocity.
        switch (pool.swipe.state) {
        case State::outside: case State::cancelled: musicFloat(folder+48,float(pool.swipeDelta)); break;
        case State::held: case State::moved:
            placeMusicFolder(folder,musicFloat(folder+40)+pool.swipeDelta);
            put(folder+48,0);
            put(folder+52,0);
            break;
        default: break;
        }
        updateMusicGesture(pool.swipe,pool.swipeDelta,memoryLayers.swipe);
        put(scene+344,uint32_t(pool.swipe.state));
        auto *list = at(target(at(target(scene+196),24)));
        switch (pool.friendSwipe.state) {
        case State::outside: case State::cancelled: musicFloat(list+120,float(pool.friendDelta)); break;
        case State::held: case State::moved:
            musicFloat(list+112,musicFloat(list+112)+pool.friendDelta);
            put(list+120,0);
            put(list+124,0);
            break;
        default: break;
        }
        const StartArea friends{1,0,0,1,0,float(int32_t(word(list+24))),{0,768,0,float(word(list+32))}};
        updateMusicGesture(pool.friendSwipe,pool.friendDelta,friends);
    }
    // 1005EE10 uses +48 to distinguish a down action from a release
    // inside the original hit area. Losing a claimed contact cancels it.
    void updateMusicButton(Title::StartButton &control,uint8_t *button,const StartArea &area,bool visible) {
        using State = Title::StartButton::State;
        const auto before = control.captured;
        const auto age = control.age;
        const bool enabled = visible && button[12] && button[44];
        control.update(enabled ? area : StartArea{},lastInput.contacts);
        if (enabled && word(button+48) == 1) {
            if (control.ready()) {
                control.age = age >= 0 && age < 30 ? age+1 : -1;
                control.state = static_cast<State>(0);
            } else if (before && !control.captured && control.state == State::idle) {
                CabinetControls::Contacts released{};
                released[0] = {*before,true,true,false,control.x,control.y,false};
                if (area.press(released)) {
                    control.state = control.age < 0 ? State::pressed : State::doublePressed;
                    control.age = control.age < 0 ? 0 : -1;
                    info.lastContact = *before;
                }
            }
        }
        if (control.ready() && control.captured) info.lastContact = *control.captured;
        put(button+32,control.captured.value_or(0));
        button[36] = control.captured.has_value();
        put(button+40,uint32_t(control.state));
        put(button+76,control.x);
        put(button+80,control.y);
        put(button+100,uint32_t(control.age));
    }
    void stepMusicInputs(uint8_t *scene) {
        auto &pool = musicPanels;
        auto &frame = pool.frame;
        const bool enabled = scene[514] && word(scene+88) == 0x100e5b80;
        if (frame.genreVisible) {
            if (!following->genrePose) throw Error("Missing genre animation service");
            frame.genre = following->genrePose(pool.genreOut,frame.genreAge);
            auto *genre = at(target(scene+228));
            for (unsigned i = 0; i < pool.genres.size(); ++i) {
                auto *button = at(target(genre+52+4*i));
                updateMusicButton(pool.genres[i],button,frame.genre.areas[i],!pool.genreOut);
                auto &ticks = frame.genreTouchAge[i];
                if (pool.genres[i].ready()) ticks = 1;
                else if (ticks) ++ticks;
            }
            ++frame.genreAge;
        }
        auto *panel = at(target(scene+188));
        for (unsigned i = 0; i < pool.info.size(); ++i) {
            auto *button = at(target(panel+168+4*i));
            updateMusicButton(pool.info[i],button,selectControls.controls[i],
                              enabled && (i < 3 || panel[212+i-3]));
        }
        for (unsigned i = 0; i < pool.menuButtons.size(); ++i)
            updateMusicButton(pool.menuButtons[i],at(target(scene+256+4*i)),memoryLayers.buttons[i],enabled);
        auto *jump = at(target(scene+204));
        updateMusicButton(pool.sortButton,at(target(jump+88)),
                          following->musicSortArea ? following->musicSortArea() : StartArea{},enabled);
        auto *options = at(target(scene+220));
        if (frame.optionVisible && following->musicOptionAreas) {
            const auto areas = following->musicOptionAreas(frame.optionAge++);
            for (unsigned i = 0; i < 2; ++i) {
                if (pool.options[i].ready()) put(options+84,i);
                updateMusicButton(pool.options[i],at(target(options+76+4*i)),areas[i],enabled);
            }
        }
    }
    void tapMusicCard(uint8_t *scene,unsigned slot) {
        auto &pool = musicPanels;
        const auto *view = at(pool.array,panelOffset(slot));
        auto *folder = at(pool.folder);
        const auto index = word(view+32);
        if (!view[13] || !view[92] || !word(view+48)) return;
        if (index == word(folder+32)) {
            // 100AE360 cycles through the playable charts only.
            for (unsigned n = 1; n < 4; ++n) {
                const auto diff = (word(scene+420)+n)%4;
                if (!pool.selection.available[diff]) continue;
                if (chooseMusic(scene,word(scene+416),diff,true)) musicMethod(scene,0x100e2a00);
                break;
            }
        } else {
            const auto *row = musicRow(folder,index);
            if (!row || !word(row+20)) return;
            put(folder+32,index);
            put(folder+629792,0);
            const auto song = word(row+20)-1, diff = word(row+24);
            if (song == word(scene+416) && diff == word(scene+420)) following->play(0x2000+198*80);
            else if (!chooseMusic(scene,song,diff)) return;
            musicMethod(scene,0x100e2a00);
        }
    }
    void stepMusicSelection(uint8_t *scene,SceneOverlays::Menu *menu) {
        auto &pool = musicPanels;
        auto *jump = at(target(scene+204));
        auto *options = at(target(scene+220));
        const auto entry = following->musicEntry();
        if (!word(scene+132)) {
            enableMusicInput(scene,true);
            put(options+36,0x1011c390);
            put(options+44,0);
            options[48] = 1;
            pool.frame.optionVisible = true;
            pool.frame.optionAge = 0;
        }
        // 100E5940 precedes all list input. The peer completion path,
        // timer and decide button have separate exit reasons in 100E61F0.
        const bool timeout = menu && menu->timerEnabled && menu->countdown <= 0;
        const bool matched = entry.local && scene[504];
        if (matched || pool.info[0].ready() || timeout) {
            if (!following->confirmMusic) throw Error("Missing music confirmation service");
            if (menu) menu->timerEnabled = false;
            const auto reason = matched ? 5u : timeout ? 6u : 1u;
            if (word(scene+520) != UINT32_MAX || word(scene+528) != UINT32_MAX)
                throw Error("Filtered selection exit 100E61F0 unavailable");
            if (!pool.selection.available[word(scene+420)]) chooseMusic(scene,111,0,true);
            following->play(0x2000+219*80);
            musicMethod(scene,following->confirmMusic(word(scene+416),word(scene+420),reason));
            return;
        }
        if (pool.info[1].ready()) {
            if (!following->changeMusicDisplay) throw Error("Missing difficulty display switch");
            scene[513] = !scene[513];
            following->changeMusicDisplay(scene[513]);
            at(target(scene+188))[220] = scene[513];
            at(target(scene+240))[125] = scene[513];
            for (unsigned i = 0; i < PostCaution::musicPanelCount; ++i)
                *at(pool.array,panelOffset(i)+94) = scene[513];
            auto choice = following->describeMusic(word(scene+416),word(scene+420),scene[513]);
            choice.extent = pool.selection.extent;
            choice.columns = pool.selection.columns;
            choice.index = pool.selection.index;
            publishMusicInfo(scene,choice);
        } else if (pool.info[2].ready()) {
            throw Error("Jacket action 100E2BC0 unavailable");
        } else if (word(options+84) < 2) {
            musicMethod(scene,word(options+84) ? 0x100e57f0 : 0x100e3780);
            return;
        } else {
            for (unsigned i = 0; i < 4; ++i) {
                if (!pool.info[3+i].ready()) continue;
                const auto old = word(scene+420);
                const auto diff = i < 2 ? i : old < 2 ? (pool.selection.available[2] ? 2u : 3u) : old == 2 ? 3u : 2u;
                if (chooseMusic(scene,word(scene+416),diff,true)) musicMethod(scene,0x100e2a00);
                return;
            }
        }
        if (jump[92]) { musicMethod(scene,0x100e2da0); return; }
        if (int32_t(word(jump+156)) >= 0) {
            startMusicMove(5,word(jump+156));
            musicMethod(scene,0x100e29a0);
            return;
        }
        if (pool.menuButtons[0].ready()) { musicMethod(scene,0x100e5560); return; }
        if (pool.menuButtons[1].ready()) {
            const auto next = (word(scene+516)+1)%3;
            put(scene+516,next);
            const auto *image = PostCaution::friendSwitchImage(next);
            std::memcpy(at(target(scene+276),56),image,std::strlen(image)+1);
            auto *friends = at(target(scene+196));
            put(friends+88,next);
            auto *rows = at(target(friends+72));
            std::array<std::array<uint8_t,32>,8> order{};
            const auto count = musicFriends.size();
            std::memcpy(order.data(),rows,count*32);
            const auto field = next == 1 ? 12u : next == 2 ? 24u : 16u;
            std::stable_sort(order.begin(),order.begin()+count,[&](const auto &a,const auto &b) {
                const auto x = int32_t(word(a.data()+field)), y = int32_t(word(b.data()+field));
                return x != y ? x > y : word(a.data()+(next == 2 ? 28 : 20)) < word(b.data()+(next == 2 ? 28 : 20));
            });
            std::memcpy(rows,order.data(),count*32);
            friends[85] = 1;
            return;
        }
        if (pool.menuButtons[2].ready()) { musicMethod(scene,0x100e52d0); return; }
        if (pool.menuButtons[3].ready()) { musicMethod(scene,0x100e5150); return; }
        bool tapped = false;
        for (unsigned i = 0; i < pool.cards.size(); ++i) {
            if (!pool.cards[i].ready() || !at(pool.array,panelOffset(i))[13]) continue;
            tapped = true;
            tapMusicCard(scene,i);
            break;
        }
        auto *bar = at(target(scene+216));
        if (!tapped && bar[232]) {
            const float extent = musicFloat(bar+228);
            const float dest = extent > 0 ? std::max(1.f,musicFloat(bar+236)*extent) : 0.f;
            uint32_t bits;
            std::memcpy(&bits,&dest,4);
            musicMethod(scene,0x100e2a70,bits);
        }
        stepMusicSwipe(scene);
    }
    void finishMusicStage(uint8_t *scene,uint8_t *seq,SceneOverlays::Menu *menu) {
        // 100E3BD0 transfers the in-memory options and chosen chart to
        // 100E3A50. The enclosing battle resumes via 10068190 with arg 0.
        if (!following->prepareBattleStage || !following->displayMode)
            throw Error("Missing music stage handoff services");
        if (scene[507]) throw Error("Remote player transfer 1007F570 unavailable");
        if (!word(scene+136)) {
            if (menu) menu->timerPending = false;
            following->preview.release(musicPanels.preview);
            auto *render = following->render.data;
            render[741] = 0;
            render[742] = 1;
            put(render+744,0);
            put(render+748,40);
            put(render+752,40);
            put(render+756,0);
            following->displayMode(16);
        }
        following->displayMode(15);
        PostCaution::StageChoice choice{};
        choice.song = word(scene+416);
        choice.difficulty = word(scene+420);
        choice.filter = word(scene+520);
        choice.parameter = word(scene+524);
        std::copy_n(scene+424,choice.groups.size(),choice.groups.begin());
        following->prepareBattleStage(choice);
        if (!router->pop(25,seq,0)) throw Error("Selection return mailbox full");
    }
    void stepMusicPicker(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        auto *menu = app.overlays ? app.overlays->menu : nullptr;
        switch (word(scene+88)) {
        case 0x100e6fa0: stepGenreGuide(scene,menu); break;
        case 0x100e29a0:
            if (!word(scene+132)) enableMusicInput(scene,false);
            if (!at(musicPanels.folder)[76]) {
                enableMusicInput(scene,true);
                musicMethod(scene,0x100e5b80);
            }
            break;
        case 0x100e2a00:
            if (!word(scene+132)) {
                put(scene+140,scene[514]);
                enableMusicInput(scene,false);
            } else if (word(scene+132) >= 5) {
                enableMusicInput(scene,word(scene+140));
                musicMethod(scene,word(scene+96));
            }
            break;
        case 0x100e2a70:
            startMusicMove(7,word(scene+120));
            musicMethod(scene,0x100e29a0);
            break;
        case 0x100e5b80: stepMusicSelection(scene,menu); break;
        case 0x100e4e60:
            if (!following->matchingAvailable) throw Error("Missing matching status service");
            // 100A21E0 gates the live matching display on status zero.
            if (following->matchingAvailable()) throw Error("Live music matching 100E4E60 unavailable");
            musicMethod(scene,0x100e49b0);
            break;
        case 0x100e6120:
            if (!following->submitLocalSelection || !following->finishLocalSelection)
                throw Error("Missing local confirmation service");
            if (!word(scene+120)) {
                if (!scene[504]) following->submitLocalSelection();
                musicState(scene,1);
            } else if (word(scene+120) == 1 && scene[504]) {
                musicMethod(scene,following->finishLocalSelection() ? 0x100e4a90 : 0x100e5dd0);
            }
            break;
        case 0x100e4a90:
            if (!word(scene+120)) {
                if (!following->networkMode || !following->networkMode())
                    throw Error("Live rival wait 100E4A90 unavailable");
                musicState(scene,3);
            } else if (word(scene+120) == 3) {
                if (!following->singleBattleEvent) throw Error("Missing local battle event");
                following->singleBattleEvent(true,word(scene+420));
                musicMethod(scene,0x100e49b0);
            }
            break;
        case 0x100e5dd0: throw Error("Peer confirmation 100E5DD0 unavailable");
        case 0x100e4a10:
            scene[412] = 0;
            scene[505] = 1;
            enableMusicInput(scene,false);
            following->preview.release(musicPanels.preview);
            if (!following->singleBattleEvent) throw Error("Missing single battle event");
            following->singleBattleEvent(false,word(scene+420));
            musicMethod(scene,0x100e49b0);
            break;
        case 0x100e49b0:
            scene[507] = 0;
            musicMethod(scene,0x100e3bd0);
            break;
        case 0x100e3bd0:
            finishMusicStage(scene,seq,menu);
            break;
        case 0x100e2da0: throw Error("Music sort window 100E2DA0 unavailable");
        case 0x100e5560: throw Error("Music filter window 100E5560 unavailable");
        case 0x100e3780: throw Error("Music options 100E3780 unavailable");
        case 0x100e57f0: throw Error("Music customization 100E57F0 unavailable");
        case 0x100e52d0: throw Error("Music memory 100E52D0 unavailable");
        case 0x100e5150: throw Error("Event memory 100E5150 unavailable");
        default: throw Error("Unknown music selection callback");
        }
        if (menu && !menu->managed && menu->timerEnabled && menu->countdown > 0) --menu->countdown;
    }
    void stepMusicEntry(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        auto &frame = musicPanels.frame;
        if (word(scene+112)) {
            put(scene+96,word(scene+88));
            put(scene+100,word(scene+92));
            put(scene+88,word(scene+112));
            put(scene+92,word(scene+116));
            put(scene+112,0);
            put(scene+116,0);
            put(scene+132,0);
            put(scene+140,0);
        }
        if (scene[128]) {
            put(scene+120,word(scene+124));
            scene[128] = 0;
            put(scene+136,0);
            put(scene+144,0);
        }
        if (!scene[129] ||
            !following->render.data || following->render.size < 760)
            throw Error("Invalid selection entry callback");
        auto *folder = at(musicPanels.folder);
        auto *scroll = at(target(scene+216));
        auto *render = following->render.data;
        frame.age = musicPanels.ticks;
        if (word(scene+88) != 0x100e71b0) {
            stepMusicPicker(scene,seq,app);
        } else if (!word(scene+120)) {
            if (app.overlays && app.overlays->menu) app.overlays->menu->timerEnabled = false;
            std::memset(folder+48,0,16);
            put(folder+64,word(at(target(scene+72))));
            folder[76] = 1;
            put(scroll+36,0x1011cc60);
            put(scroll+44,0);
            scroll[48] = 1;
            put(render+744,1);
            put(render+748,40);
            put(render+752,40);
            put(render+756,0);
            put(scene+124,1);
            scene[128] = 1;
        } else if (word(scene+120) == 1) {
            put(scene+124,2);
            scene[128] = 1;
        } else if (word(scene+120) == 2) {
            if (!following->musicEntry || !following->play) throw Error("Missing music entry services");
            if (!word(scene+136)) {
                const auto entry = following->musicEntry();
                put(scene+456,entry.style);
                following->play(23318);
                if (entry.preview) {
                    auto *preview = at(target(scene+224));
                    if (word(preview+4) != word(scene+416)) {
                        put(preview,word(scene+416)+1);
                        put(preview+8,1);
                    }
                }
            }
            if (!word(render+748)) {
                const auto entry = following->musicEntry();
                if (app.overlays && app.overlays->menu)
                    app.overlays->menu->timerEnabled = app.overlays->menu->timerPending;
                if (!entry.guide) following->play(0x2000+94*80);
                put(scene+112,entry.guide ? 0x100e6fa0 : 0x100e5b80);
                put(scene+116,0);
                put(scene+124,0);
                scene[128] = 1;
            }
        }
        put(scene+132,word(scene+132)+1);
        put(scene+136,word(scene+136)+1);
        frame.effectFrame = (frame.effectFrame+1)%80;
        frame.method = word(scene+88);
        frame.substate = word(scene+120);
        frame.interactive = scene[514] != 0;
        frame.song = word(scene+416);
        frame.difficulty = word(scene+420);
        frame.captionAge = frame.age-musicPanels.captionStart;
        ++musicPanels.ticks;
        auto *marker = at(target(scroll+220));
        const float position = musicFloat(folder+40), extent = musicFloat(scroll+228);
        const auto x = extent > 0 ? int(double(position/extent)*int32_t(word(scroll+204))) : -3840;
        put(marker+148,uint32_t(x));
        put(marker+152,0);
        marker[180] = 1;
        frame.scrollX = x;
    }
    struct Versus {
        PostCaution::VersusSetup setup;
        PostCaution::VersusFrame frame;
        PostCaution::VersusLayout layout;
        std::array<Title::StartButton,8> controls{};
        std::array<Title::StartButton,40> stamps{};
        Title::StartButton scroll;
        int delta = 0;
        unsigned ticks = 0;
    } vs;
    static void queueVs(uint8_t *owner,unsigned method,unsigned state) {
        if (method) {
            put(owner+32,method);
            put(owner+36,0);
        }
        put(owner+44,state);
        owner[48] = 1;
    }
    static void commitVs(uint8_t *owner) {
        // 1000DEC0. The two independent clocks share the dispatch layout.
        if (word(owner+32)) {
            put(owner+16,word(owner+8));
            put(owner+20,word(owner+12));
            put(owner+8,word(owner+32));
            put(owner+12,word(owner+36));
            put(owner+32,0);
            put(owner+36,0);
            put(owner+52,0);
            put(owner+60,0);
        }
        if (owner[48]) {
            put(owner+40,word(owner+44));
            owner[48] = 0;
            put(owner+56,0);
            put(owner+64,0);
        }
    }
    void vsComponent(uint32_t owner,unsigned field,uint32_t id) {
        link(owner,field,id);
        if (owner == followingOwner) appendPanelObject(owner,216,id);
        else selectAppend(owner,20,id);
    }
    void vsLink(uint32_t owner,unsigned field,unsigned parent,const char *name,unsigned movie,bool visible) {
        const auto id = selectComposition(parent,movie,visible,false);
        if (name) selectCompositionName(id,name);
        vsComponent(owner,field,id);
    }
    uint8_t *vsImage(uint32_t owner,unsigned field,unsigned parent,const char *name,const std::string &key) {
        const auto id = selectAllocate(216);
        auto *p = at(id);
        selectImage(p,parent,name,key.empty() ? nullptr : key.c_str(),!key.empty());
        vsComponent(owner,field,id);
        return p;
    }
    static void vsImageName(uint8_t *image,const std::string &key) {
        if (key.size() >= 64) throw Error("Invalid VS texture key");
        std::memcpy(image+56,key.c_str(),key.size()+1);
    }
    void vsSpeed(uint8_t *scene) {
        auto speed = word(scene+380)+10;
        for (unsigned off : {336,332}) {
            vsImageName(at(target(scene+off)),"hspeed_as_0"+std::to_string(speed%10));
            speed /= 10;
        }
    }
    void bindVsPlayer(unsigned side) {
        const auto owner = selectAllocate(136);
        auto *p = at(owner);
        const auto &data = vs.setup.players[side];
        put(p,0x102903fc);
        p[12] = p[13] = 1;
        put(p+16,24);
        selectList(owner,20);
        const unsigned first = 17+side*2;
        selectMovieTable(owner,52,2,first);
        put(p+128,side);
        put(p+132,vs.setup.side^side);
        vsLink(owner,60,1,side ? "vs_player_rival" : "vs_player_you",first,true);
        vsLink(owner,64,first,"pastel",first+1,true);
        const auto color = word(p+132) ? "blue" : "red";
        vsImage(owner,84,first,"vs_player_base",std::string("vs_player_base_")+color);
        vsImage(owner,88,first,"vs_player",std::string(side ? "vs_player_rival_" : "vs_player_you_")+color);
        vsImage(owner,92,first,"characard_s","characard_s_"+std::to_string(1000+data.character).substr(1));
        vsImage(owner,96,first,"class",data.rank == UINT32_MAX ? "" :
                "class_"+std::to_string(100+data.rank).substr(1));
        constexpr const char *parts[] = {"head","top","under","arm_r","arm_l"};
        for (unsigned i = 0; i < 5; ++i) {
            const auto id = data.wear[std::min(3u,i)];
            vsImage(owner,100+4*i,first+1,parts[i],std::string(parts[i])+"_"+std::to_string(100+id).substr(1));
        }
        const char *fields[] = {"area","shop","name","torina"};
        for (unsigned i = 0; i < 4; ++i) {
            const auto child = selectAllocate(i == 3 ? 0x53c : 0x4bc);
            auto *label = at(child);
            put(label,0x102939c8);
            label[12] = label[13] = label[1200] = 1;
            label[1201] = i == 1;
            put(label+16,25);
            put(label+20,i == 3 ? 16 : 8);
            put(label+24,i == 3 ? 0 : 4);
            for (unsigned off : {1060,1064,1080,1196}) put(label+off,0x3f800000);
            put(label+1116,first);
            std::memcpy(label+1120,fields[i],std::strlen(fields[i])+1);
            vsComponent(owner,68+i*4,child);
        }
        const auto grade = selectAllocate(104);
        auto *icon = at(grade);
        icon[12] = icon[13] = 1;
        put(icon+16,25);
        put(icon+20,first);
        std::memcpy(icon+32,"grade",6);
        put(icon+96,data.grade);
        put(icon+100,data.grade < 60 ? data.grade/12+1 : 1);
        vsComponent(owner,120,grade);
        vsComponent(followingOwner,372+4*side,owner);
    }
    void bindVsStamps() {
        const auto owner = selectAllocate(0x2e0);
        auto *p = at(owner);
        put(p,0x1029017c);
        p[12] = p[13] = 1;
        put(p+16,24);
        selectList(owner,20);
        selectMovieTable(owner,52,3,21);
        put(p+60,0x10293eac);
        const auto entries = selectChild(owner,64,40*8);
        for (unsigned i = 0; i < 40; ++i) {
            put(at(entries,8*i),24+i);
            if (i+1 < 40) link(entries,8*i+4,entries,8*i+8);
        }
        const auto count = unsigned(vs.setup.stamps.size());
        if (count > 40) throw Error("Too many stamp buttons");
        if (count < 40) link(owner,68,entries,8*count);
        put(p+72,count);
        put(p+76,40);
        p[80] = 1;
        vsLink(owner,84,1,"stamp",21,true);
        for (unsigned i = 0; i < 2; ++i) {
            vsLink(owner,88+4*i,17+i*2,"stamp_hukidashi",22+i,false);
            vsImage(owner,256+4*i,22+i,"stamp_icon","");
        }
        std::memset(p+548,0xff,160);
        constexpr int bounds[] = {24,950,720,274};
        for (unsigned i = 0; i < count; ++i) {
            put(p+548+4*i,vs.setup.stamps[i]);
            auto *button = at(selectChild(owner,96+4*i,496));
            selectButton(button,21,"stamp_icon_00",24+i);
            button[12] = button[228] = 0;
            button[57] = 1;
            put(button+48,1);
            std::memcpy(button+60,bounds,sizeof bounds);
            auto *image = vsImage(owner,264+4*i,24+i,"stamp_icon",
                "stamp_icon_"+std::to_string(100+vs.setup.stamps[i]).substr(1));
            put(image+16,24);
            image[180] = image[192] = 1;
            std::memcpy(image+196,bounds,sizeof bounds);
        }
        cardButton(p+424,false);
        put(p+424,0x10294294);
        p[428] = p[528] = 1;
        p[436] = count > 10;
        std::memcpy(p+440,bounds,sizeof bounds);
        put(p+708,count);
        p[720] = 1;
        if (count > 10) musicFloat(p+728,130.f*(5-int((count+1)/2)));
        vsComponent(followingOwner,368,owner);
    }
    void bindVsScene(uint8_t *scene) {
        if (!following->bindVersus || !following->drawVersus || !following->prepareStageNotes ||
            !following->finishVersus || !following->play || !following->stopVersusSound || !following->fadeVersusSound)
            throw Error("Missing VS services");
        vs.layout = following->bindVersus(vs.setup);
        auto &data = vs.setup;
        auto &frame = vs.frame;
        frame.speed = word(scene+380);
        frame.just = word(scene+384);
        frame.color = word(scene+388);
        frame.goodOff = scene[421];
        frame.side = data.side;
        if (frame.speed > 20 || frame.just > 1 || frame.color > 2) throw Error("Invalid VS configuration");
        const auto root = followingOwner;
        vsLink(root,256,1,"main",2,true);
        vsLink(root,260,2,"main_dif_select",3,true);
        vsLink(root,264,3,"main_dif_select_eff",4,true);
        vsLink(root,268,2,nullptr,8,scene[418]);
        vsLink(root,272,14,"connect",0,true);
        vsLink(root,276,1,"record_stone_s",12,false);
        const char *names[] = {"mj","main_mj_base","main_dif","main_kazari_ball_up","main_kazari_ball_down",
                              "hspeed_as_10","hspeed_as_01","main_dif_base","main_dif_title","main_difas","record_change_bt"};
        const char *suffix = data.difficulty == 3 ? "wh" : data.difficulty == 2 ? "h" : data.difficulty ? "m" : "b";
        const std::string keys[] = {vs.layout.jacket,PostCaution::difficultyImage(0,data.difficulty),
            PostCaution::difficultyImage(1,data.difficulty),PostCaution::difficultyImage(2,data.difficulty),
            PostCaution::difficultyImage(3,data.difficulty),"hspeed_as_00","hspeed_as_00",
            std::string("main_dif_base_")+suffix,std::string("main_dif_title_")+suffix,
            std::string("main_difas_")+suffix+"_"+std::to_string(100+data.level).substr(1),"record_change_bt_01"};
        for (unsigned i = 0; i < 11; ++i) {
            auto *p = vsImage(root,312+4*i,i == 10 ? 13 : i >= 7 ? 3 : 2,names[i],keys[i]);
            if (i == 9) { p[180] = 1; put(p+16,21); }
        }
        vsSpeed(scene);
        static constexpr const char *buttons[] = {"main_skip_bt","hspeed_bt_plus","hspeed_bt_minus",
            "justcol_bt","record_change_bt","color_select_01","color_select_00","color_select_02"};
        const unsigned movies[] = {5,6,7,frame.just ? 10u : 9u,13,0,0,0};
        for (unsigned i = 0; i < 8; ++i) {
            auto *button = at(selectChild(root,280+4*i,i < 5 ? 496 : 196));
            selectButton(button,i == 4 ? 1 : 2,buttons[i],movies[i]);
            button[12] = 0;
            if (i >= 5) put(button+184,1);
            if (!i) button[44] = scene[417];
            if (i == 4) button[44] = 0;
        }
        selectCompositionName(target(scene+268),buttons[5+frame.color]);
        bindSongCaptions(root,356,216,data.song,23,vs.layout.captionSpace,vs.layout.captions);
        const auto good = selectAllocate(0x4bc);
        auto *text = at(good);
        put(text,0x102939c8);
        text[12] = scene[421];
        text[13] = 1;
        put(text+16,21);
        put(text+20,8);
        put(text+24,4);
        put(text+1116,2);
        std::memcpy(text+1120,"good_off",9);
        std::memcpy(text+28,u"GOOD OFF",18);
        vsComponent(root,364,good);
        for (unsigned i = 0; i < 2; ++i) bindVsPlayer(i);
        bindVsStamps();
        link(root,72,root);
        link(root,144,root);
        put(scene+80,0x100b7280);
        put(scene+152,0x100b7950);
    }
    static void tickVsClock(uint8_t *callback) {
        put(callback+52,word(callback+52)+1);
        put(callback+56,word(callback+56)+1);
    }
    void stepVsData(uint8_t *scene) {
        auto *callback = scene+144;
        commitVs(callback);
        const auto step = word(callback+40);
        switch (word(callback+8)) {
        case 0x100b7950:
            if (!step) {
                following->prepareStageNotes();
                put(scene+404,4);
                queueVs(callback,0,1);
            } else if (step == 1) queueVs(callback,0,2);
            else if (step == 2) queueVs(callback,0x100b7340,0);
            break;
        case 0x100b7340:
            // LABEL_42 is the original unfiltered guest branch. No ghost
            // transfer or fabricated network response occurs on this path.
            if (!step) {
                put(scene+428,UINT32_MAX);
                put(scene+432,UINT32_MAX);
                put(scene+408,4);
                put(scene+392,UINT32_MAX);
                queueVs(callback,0,1);
            } else if (step == 1) queueVs(callback,0,2);
            else if (step == 2) queueVs(callback,0x100b6640,0);
            break;
        case 0x100b6640:
            if (!word(callback+52) && (word(scene+404) != 4 || word(scene+408) != 4))
                put(scene+392,UINT32_MAX);
            break;
        default: throw Error("Invalid VS data callback");
        }
        tickVsClock(callback);
    }
    void enableVsButtons(uint8_t *scene,bool enabled) {
        for (unsigned i = 1; i < 8; ++i)
            at(target(scene+280+4*i))[12] = enabled && i != 4 && (i < 5 || scene[418]);
        auto *stamp = at(target(scene+368));
        for (unsigned i = 0; i < word(stamp+708); ++i) at(target(stamp+96+4*i))[12] = enabled;
    }
    void stepVsInputs(uint8_t *scene) {
        auto &frame = vs.frame;
        for (unsigned i = 0; i < vs.controls.size(); ++i) {
            auto *b = at(target(scene+280+4*i));
            updateMusicButton(vs.controls[i],b,vs.layout.controls[i],true);
            if (i < frame.buttonAges.size()) {
                if (vs.controls[i].ready()) frame.buttonAges[i] = 1;
                else if (frame.buttonAges[i]) ++frame.buttonAges[i];
            }
        }
        auto *stamp = at(target(scene+368));
        if (stamp[436]) {
            // 10102A00 bounds the two-row stamp strip inside 1036CAB0.
            const StartArea bounds{1,0,0,1,24,950,{0,720,0,274}};
            updateMusicGesture(vs.scroll,vs.delta,bounds);
            float x = musicFloat(stamp+724);
            float velocity = musicFloat(stamp+540);
            if (vs.scroll.state == Title::StartButton::State::moved) {
                velocity = std::clamp(float(vs.delta),-100.f,100.f);
                x -= vs.delta;
            } else {
                if (vs.scroll.captured) velocity = 0;
                velocity = musicVelocity(0,velocity);
                x -= velocity;
            }
            musicFloat(stamp+540,velocity);
            musicFloat(stamp+724,std::clamp(x,musicFloat(stamp+728),0.f));
        }
        frame.stampOffset = int(musicFloat(stamp+724)+.5f);
        for (unsigned i = 0; i < vs.setup.stamps.size(); ++i) {
            auto *b = at(target(stamp+96+4*i));
            const int x = frame.stampOffset+130*int(i/2), y = 130*int(i%2);
            put(b+188,x);
            put(b+192,y);
            auto area = vs.layout.stamp;
            area.tx += x;
            area.ty += y;
            area.bounds[0] = std::max(area.bounds[0],24.f-area.tx);
            area.bounds[1] = std::min(area.bounds[1],744.f-area.tx);
            updateMusicButton(vs.stamps[i],b,area,true);
        }
    }
    void stepVsOptions(uint8_t *scene,SceneOverlays::Menu &menu) {
        auto &frame = vs.frame;
        if (!word(scene+128)) {
            menu.timerEnabled = true;
            menu.countdown = 720;
            enableVsButtons(scene,true);
        }
        auto *stamp = at(target(scene+368));
        if (word(stamp+716)) put(stamp+716,word(stamp+716)-1);
        else for (unsigned i = 0; i < vs.setup.stamps.size(); ++i) {
            if (!vs.stamps[i].ready()) continue;
            frame.stampIndex = int(i);
            frame.stampAge = 0;
            put(stamp+716,30);
            auto *image = at(target(stamp+256));
            const auto key = "stamp_icon_"+std::to_string(100+vs.setup.stamps[i]).substr(1);
            vsImageName(image,key);
            image[12] = at(target(stamp+88))[12] = 1;
            break;
        }
        const bool ready = word(scene+152) == 0x100b6640 && !word(scene+156);
        if (ready && !word(scene+204)) {
            put(scene+204,1);
            at(target(scene+280))[12] = scene[417];
        }
        auto held = false, down = false;
        for (const auto &point : lastInput.contacts) {
            if (!point.active || point.claimed || point.x <= 47 || point.x >= 259 ||
                point.y <= 601 || point.y >= 813) continue;
            held |= !point.pressed;
            down |= point.pressed;
        }
        if (scene[421]) {
            if (down) {
                following->play(0x5e80);
                scene[421] = 0;
            }
        } else if (scene[420] && held) {
            put(scene+424,word(scene+424)+1);
            if (word(scene+424) >= 70) {
                following->play(0x5e80);
                scene[421] = 1;
                put(scene+424,0);
            }
        } else put(scene+424,0);
        frame.goodOff = scene[421];
        at(target(scene+364))[12] = scene[421];
        if (ready && ((menu.timerEnabled && menu.countdown <= 0) || vs.controls[0].ready())) {
            following->play(0x5c00);
            queueVs(scene+72,0,2);
        } else if (vs.controls[1].ready() || vs.controls[2].ready()) {
            const int delta = vs.controls[1].ready() ? 1 : -1;
            if (scene[419] && unsigned(int(frame.speed)+delta) <= 20) {
                frame.speed = unsigned(int(frame.speed)+delta);
                put(scene+380,frame.speed);
                vsSpeed(scene);
                following->play(0x63d0);
            } else following->play(0x6420);
        } else if (vs.controls[3].ready()) {
            frame.just = !frame.just;
            put(scene+384,frame.just);
            put(at(target(scene+292),196),frame.just ? 10 : 9);
            following->play(0x62e0);
        } else if (scene[418]) {
            for (unsigned i = 0; i < 3; ++i) {
                if (i == frame.color || !vs.controls[5+i].ready()) continue;
                frame.color = i;
                put(scene+388,i);
                auto *binding = at(target(scene+268));
                std::memcpy(at(target(binding+24)),at(target(scene+300+4*i),112),16);
                if (i) {
                    frame.side = i-1;
                    for (unsigned j = 0; j < 2; ++j) put(at(target(scene+372+4*j),132),frame.side^j);
                }
                following->play(0x62e0);
                break;
            }
        }
        if (!menu.managed && menu.timerEnabled && menu.countdown > 0) --menu.countdown;
    }
    void stepVersus(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        if (!app.overlays || !app.overlays->menu) throw Error("Missing VS overlay");
        auto &menu = *app.overlays->menu;
        auto &frame = vs.frame;
        frame.age = vs.ticks++;
        if (frame.stampIndex >= 0) ++frame.stampAge;
        auto *callback = scene+72;
        commitVs(callback);
        const auto state = word(scene+112);
        auto *render = following->render.data;
        switch (word(scene+80)) {
        case 0x100b7280:
            if (!state) {
                following->stopVersusSound();
                queueVs(callback,0,1);
            } else if (state == 1) {
                if (!word(scene+128)) {
                    following->play(23320);
                    put(render+744,1);
                    put(render+748,40);
                    put(render+752,40);
                    put(render+756,0);
                }
                if (!word(render+748)) queueVs(callback,0x100b6c30,0);
            }
            break;
        case 0x100b6c30:
            switch (state) {
            case 0: queueVs(callback,0,1); break;
            case 1: stepVsOptions(scene,menu); break;
            case 2:
                following->finishVersus(frame);
                following->fadeVersusSound();
                queueVs(callback,0,3);
                break;
            case 3:
                enableVsButtons(scene,false);
                queueVs(callback,0x100b6990,0);
                break;
            }
            break;
        case 0x100b6990:
            if (word(scene+124) >= 30) {
                render[741] = 0;
                render[742] = 1;
                put(render+744,0);
                put(render+748,40);
                put(render+752,40);
                put(render+756,0);
                if (!router->pop(35,seq,0)) throw Error("VS return mailbox full");
            }
            break;
        default: throw Error("Unknown VS scene callback");
        }
        tickVsClock(callback);
        stepVsData(scene);
        stepVsInputs(scene);
        frame.ready = word(scene+80) == 0x100b6c30 && state == 1;
        frame.skip = at(target(scene+280))[12] != 0;
    }
    void stepStagePrompt(uint8_t *panel) {
        auto &live = stageRuntime;
        if (live.hint < 0) return;
        if (!following->stageHintFrame) throw Error("Missing stage prompt timeline");
        auto *button = at(target(panel+0xa8));
        if (live.skip.ready() && !live.hintClosing) {
            live.hintClosing = true;
            live.promptAge = 0;
            button[12] = 0;
            put(panel+172,UINT32_MAX);
            following->play(0x2000+219*80);
        }
        const auto area = following->stageHintFrame(unsigned(live.hint),live.promptAge++,live.hintClosing);
        updateMusicButton(live.skip,button,area,!live.hintClosing);
        if (following->tutorialPromptsDone()) {
            put(button+108,0);
            live.hint = -1;
            live.skip = {};
        }
    }
    void advanceStageClock() {
        auto &clock = following->tutorialClock;
        clock.increment();
        clock.previousBpm = clock.bpm;
        clock.previousRate = clock.rate;
        // 10148E20 selects tempo entries by their original 60 Hz tick.
        auto &cursor = stageRuntime.tempoCursor;
        const auto &commands = activeSheet->chart.commands;
        while (cursor < commands.size()) {
            const auto &command = commands[cursor];
            if (millisecondsToTicks(command.timeMs) > clock.tick) break;
            if (command.type == 3) {
                std::memcpy(&clock.bpm,&command.fields[2],4);
                if (!std::isfinite(clock.bpm) || clock.bpm <= 0) throw Error("Invalid stage tempo");
            }
            ++cursor;
        }
    }
    void runStageCallback(uint8_t *scene,uint8_t *game,bool tutorial,
                          bool reuseContacts,bool advanceChart) {
        auto *callback = at(target(game+4));
        auto *panel = at(target(game+0x58));
        auto *ready = at(target(panel+0x64));
        if (word(callback+0x10)) {
            put(callback+8,word(callback+4));
            put(callback+4,word(callback+0x10));
            put(callback+0x10,0);
            put(callback+0x20,0);
            put(callback+0x28,0);
        }
        if (callback[0x1c]) {
            put(callback+0x14,word(callback+0x18));
            callback[0x1c] = 0;
            put(callback+0x24,0);
            put(callback+0x2c,0);
        }
        const auto elapsed = word(scene+60);
        auto *render = following->render.data;
        auto next = [&](unsigned state) {
            put(callback+0x18,state);
            callback[0x1c] = 1;
        };
        if (word(callback+4) == 0x10160800) {
            switch (word(callback+0x14)) {
            case 0:
                if (!word(callback+0x24)) {
                    if (!tutorial) {
                        if (!following->stageHint) throw Error("Missing stage prompt selection");
                        stageRuntime.hint = following->stageHint();
                        put(game+188,uint32_t(stageRuntime.hint));
                    }
                    startStageEffects(panel);
                }
                if (word(callback+0x24) >= 30) {
                    put(render+744,1);
                    put(render+748,40);
                    put(render+752,40);
                    put(render+756,0);
                    next(1);
                }
                break;
            case 1:
                if (!word(render+748)) next(2);
                break;
            case 2:
                if (!tutorial && stageRuntime.hint >= 0 && !word(callback+36)) {
                    auto *skip = at(target(panel+168));
                    put(skip+108,3+stageRuntime.hint);
                    put(panel+172,uint32_t(stageRuntime.hint));
                    following->play(0x2000+214*80);
                } else if (following->tutorialPromptsDone()) next(3);
                break;
            case 3:
                game[0x68] = 1;
                put(callback+0x10,0x1015e6c0);
                next(0);
                break;
            default: throw Error("Unknown tutorial pre-roll state");
            }
        } else if (word(callback+4) == 0x1015fc60) {
            auto *bank = at(target(game+0x4c));
            for (unsigned off : {0x3c,0x48,0x50,0x58,0x60}) put(bank+off,0x2500);
            for (unsigned off : {0x44,0x4c,0x54,0x5c}) put(bank+off,word(bank+off)+1);
            playStageTick(game,reuseContacts,advanceChart);
            // 10160620 -> 10154B90 checks the selected life gauge.
            const auto gauge = word(game+184);
            if (!tutorial && activeController->battle.selectedGauge(gauge) <= 0) game[177] = 1;
        } else if (word(callback+4) == 0x1015ef50) {
            startStageTouch();
            put(callback+0x10,0x1015e6c0);
            next(0);
        } else if (word(callback+4) == 0x1015fb80 && !tutorial) {
            // 1015FB80 still advances both actor pools, the unscored
            // judgment pass, source launches, stage display and cleanup.
            const auto age = word(callback+32);
            if (following->stepRetirement(age,*activeController)) game[176] = 1;
            playStageTick(game,false,true);
            if (!following->updateShutter) throw Error("Missing failed stage movie service");
            following->updateShutter(age);
        } else if (word(callback+4) == 0x1015e9c0 && !tutorial) {
            render[741] = 0;
            render[742] = 1;
            put(render+744,0);
            put(render+748,40);
            put(render+752,40);
            put(render+756,0);
            game[105] = 1;
        } else if (word(callback+4) != 0x1015e6c0) throw Error("Unknown stage callback");
        if (word(game+12) != 2 && word(game+12) != 3) stepStageCombo(panel);
        updateStageDisplay(panel,elapsed);
        if (!tutorial && word(callback+4) == 0x10160800 && word(callback+20) == 2)
            stepStagePrompt(panel);
        if (word(game+12) == 1) {
            if (!following->advanceReady || !following->play)
                throw Error("Missing tutorial ready playback");
            const auto frame = following->advanceReady(word(ready+0x84)-1);
            if (!frame.count || frame.index >= frame.count) throw Error("Invalid ready movie frame");
            if (frame.index == 10) {
                following->play(0x2000+131*80);
                if (!tutorial) {
                    constexpr int cues[] = {16592,16672,16752};
                    following->play(cues[(following->tutorialRandom->next()&0x7fffffff)%3]);
                }
            }
            if (frame.index+1 == frame.count) {
                ready[0x14] = 0;
                ready[0x16] = 1;
            }
        }
        updateStageScore(panel,*activeController);
        stepStageEffects(panel);
        if ((word(game+12) == 2 && advanceChart) || word(game+12) == 3) advanceStageClock();
        put(callback+0x20,word(callback+0x20)+1);
        put(callback+0x24,word(callback+0x24)+1);
    }
    void stepStageMain(uint8_t *scene,uint8_t *game,bool tutorial) {
        auto *callback = at(target(game+4));
        auto *panel = at(target(game+0x58));
        auto *ready = at(target(panel+0x64));
        const auto requested = word(game+0x10);
        if (requested == 1 || requested == 2 || (!tutorial && (requested == 3 || requested == 4))) {
            // 1015EB20 queues both member callbacks before 101536F0.
            put(game+12,requested);
            put(game+16,UINT32_MAX);
            for (unsigned i = 0; i < 2; ++i) {
                auto *state = at(target(game+4+4*i));
                put(state+0x10,word(game+0x14+4*requested+20*i));
                put(state+0x18,0);
                state[0x1c] = 1;
            }
            if (requested == 3) {
                // 101536F0 -> 101532D0 -> 101504D0 -> 10150490.
                auto *shutter = at(target(panel+0x88));
                if (word(shutter+0x3c) == requested) shutter[0x14] = shutter[0x15] = 1;
            }
            if (requested == 4) {
                // 10161BF0 uses the live score owners before restoring
                // the dummy bank and publishing the result flag.
                if (!following->writeStageResult || !following->restoreStageBank)
                    throw Error("Missing stage result services");
                following->writeStageResult(*activeController,{word(game+92),word(game+96)},stageRecording(game));
                following->restoreStageBank();
                following->stageResultReady = true;
            } else if (requested == 1) {
                put(ready+0x74,0x1014bdb0);
                put(ready+0x7c,0);
                ready[0x80] = 1;
            } else if (requested == 2) {
                ready[0x14] = 0;
                auto *damage = at(target(panel+0x68));
                damage[0x14] = 1;
                for (unsigned offset : {0x70,0x78,0x7c}) {
                    auto *part = at(target(panel+offset));
                    put(part+0x74,offset == 0x70 ? 0x1014f400 :
                        offset == 0x78 ? 0x10152190 : 0x1014f920);
                    put(part+0x7c,0);
                    part[0x80] = 1;
                }
                // 10163B00 revisits duplicate variants without retriggering samples.
                if (!following->setTutorialLevel) throw Error("Missing tutorial volume control");
                const auto *bank = at(target(game+0x4c));
                const auto level = int16_t(std::clamp(int32_t(word(bank+0x38)),0,127));
                for (unsigned side = 0; side < 2; ++side) {
                    for (unsigned i = 0; i < 5; ++i)
                        following->setTutorialLevel(word(bank+8+20*side+4*i),level);
                    following->setTutorialLevel(word(bank+0x30+4*side),level);
                }
            }
        }
        // 10160510 evaluates both predicates before the first 10008D60
        // pass. A hold suppresses one chart increment, not actor updates.
        const auto &sample = following->tutorialClock;
        const int32_t phase = int32_t(word(game+12)), pending = int32_t(word(game+16));
        auto streamMs = 0u;
        if (phase == 2 && pending == -1 && sample.sampled && following->tutorialStreamMs)
            streamMs = following->tutorialStreamMs();
        StageClockCorrection correction{
            int32_t(word(game+128)),int32_t(word(game+156)),int32_t(word(game+168)),
            int32_t(word(game+172)),int32_t(word(game+216))};
        const auto decision = correction.decide(phase,pending,sample.tick,sample.timingOption,
                                                streamMs,sample.drift);
        put(game+128,uint32_t(correction.lastDrift));
        put(game+156,uint32_t(correction.delay));
        put(game+168,uint32_t(correction.positive));
        put(game+172,uint32_t(correction.negative));
        put(game+216,uint32_t(correction.hold));
        const auto run = [&](bool reuseContacts) {
            const bool advance = phase != 2 || correction.advanceClock();
            runStageCallback(scene,game,tutorial,reuseContacts,advance);
            put(game+216,uint32_t(correction.hold));
        };
        if (decision.second) {
            run(false);
            put(game+132,word(game+132)+1);
        }
        run(decision.second);
        if (!word(game+12) && word(callback+4) == 0x1015e6c0) put(game+0x10,1);
        if (word(game+12) == 1 && ready[0x16]) put(game+0x10,2);
        // 10160510 calls 1015E610 on the duration boundary before
        // checking for a result, even when the combo panel is still active.
        if (!tutorial && following->tutorialClock.tick >= int32_t(word(game+224)))
            game[124] = 1;
        if (!tutorial && word(game+12) == 2) {
            const auto *sheet = at(target(game+0x3c));
            const auto *combo = at(target(panel+0x6c));
            const auto &clock = following->tutorialClock;
            const PostCaution::StageEnd end{
                clock.tick,clock.end,int32_t(word(sheet+80)),int32_t(word(game+108)),
                int32_t(word(sheet+64)),game[177] != 0,combo[20] != 0,combo[22] != 0,
                game[101] != 0,game[136] != 0};
            if (end.ready()) put(game+16,game[177] ? 3 : 4);
        }
        if (!tutorial && word(game+12) == 3 && game[176]) put(game+16,4);
    }
    void bindSongCaptions(uint32_t owner,unsigned offset,unsigned listOffset,unsigned song,
                          unsigned level,float space,const std::array<std::u16string,2> &captions) {
        for (unsigned i = 0; i < 2; ++i) {
            const auto id = selectAllocate(180);
            auto *caption = at(id);
            put(caption,0x1028f514);
            caption[12] = caption[13] = 1;
            put(caption+20,2);
            const auto *name = i ? "main_art_name" : "main_music_name";
            std::memcpy(caption+24,name,std::strlen(name)+1);
            put(caption+88,song+1);
            put(caption+96,i);
            put(caption+100,1);
            put(caption+104,14);
            put(caption+124,level);
            put(caption+128,4);
            put(caption+152,UINT32_MAX);
            musicFloat(caption+164,space);
            auto *text = at(selectChild(id,92,0x4bc));
            put(text,0x102939c8);
            text[12] = text[13] = text[1200] = 1;
            put(text+16,level);
            put(text+20,14);
            put(text+24,4);
            put(text+1116,2);
            std::memcpy(text+1120,name,std::strlen(name)+1);
            const auto &s = captions[i];
            if (s.size() >= 512) throw Error("Invalid song caption");
            std::memcpy(text+28,s.c_str(),(s.size()+1)*2);
            link(owner,offset+i*4,id);
            appendPanelObject(owner,listOffset,id);
        }
    }
    PostCaution::ResultControls resultControls{};
    std::array<StartArea,2> resultAreas{};
    unsigned resultAge = 0, resultRankAge = 0;
    bool resultRankOut = false;
    Title::StartButton resultNext{};
    void stepResultContinuation(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        if (!app.overlays || !app.overlays->menu || !following->resetResultSession ||
            !following->resultContinueFrame || !following->leaveResult || !following->resultExtra)
            throw Error("Missing result continuation services");
        auto &menu = *app.overlays->menu;
        auto *callback = scene+72;
        const auto method = word(scene+80), state = word(scene+112), age = word(scene+128);
        auto *nextButton = at(target(scene+300));
        auto *awards = at(target(scene+344));
        auto next = [&](unsigned step) { queueVs(callback,0,step); };
        if (method == 0x100c2300) {
            switch (state) {
            case 0:
                // 1007FCA0 is false for both offline guests.
                following->resetResultSession();
                next(1);
                break;
            case 1:
                if (scene[394]) throw Error("Reflesia result animation unavailable");
                next(3);
                break;
            case 3:
                if (scene[396]) throw Error("Filtered result animation unavailable");
                next(4);
                break;
            case 4:
                if (!scene[393]) next(7);
                else if (age > 30) next(5);
                break;
            case 5:
                if (!age) {
                    put(scene+380,0);
                    musicFloat(scene+376,-8.466666f);
                } else if (age == 15) {
                    following->play(0x6740);
                    resultRankAge = 1;
                    next(6);
                }
                break;
            case 6:
                if (age >= 240 || lastInput.firstPanelPress()) {
                    musicFloat(scene+376,8.466666f);
                    put(scene+380,0);
                    resultRankAge = 1;
                    resultRankOut = true;
                    next(7);
                }
                break;
            case 7:
                if (!age && word(awards+276) == word(awards+272)) next(8);
                if (age == 60) {
                    put(awards+36,0x1012fe70);
                    put(awards+44,0);
                    awards[48] = 1;
                }
                if (age > 60 && awards[293]) next(8);
                if (age >= 60 && !awards[293]) stepUnlockPanel(awards);
                break;
            case 8:
                next(9);
                break;
            case 9:
                if (!age) {
                    menu.timerEnabled = !following->eventMode;
                    nextButton[12] = 1;
                    scene[391] = photoWindow && photoWindow->available();
                }
                // 100C11B0 samples the new contact after 100C2300.
                if (resultNext.ready() || (menu.timerEnabled && menu.countdown <= 0)) {
                    following->play(0x6470);
                    next(13);
                }
                break;
            case 13:
                menu.timerEnabled = false;
                if (photoWindow) photoWindow->leaveResult();
                at(target(scene+304))[12] = at(target(scene+304))[44] = 0;
                queueVs(callback,0x100c1830,0);
                break;
            default: throw Error("Unsupported guest result state");
            }
            float slope = 0;
            std::memcpy(&slope,scene+376,4);
            if (slope != 0) {
                auto tick = word(scene+380);
                int volume = int(double(tick)*slope+(slope > 0 ? 0 : 127));
                if ((slope > 0 && volume >= 127) || (slope < 0 && volume <= 0)) {
                    put(scene+376,0);
                    tick = 0;
                }
                following->setTutorialLevel(0x5b12,int16_t(std::clamp(volume,0,127)));
                put(scene+380,tick+1);
            }
        } else if (method == 0x100c1830) {
            if (!state) next(word(scene+364) == 3 && following->resultExtra() ? 1 : 2);
            else if (state == 1) throw Error("Extra stage announcement 100C18A8 unavailable");
            else queueVs(callback,0x100c16c0,0);
        } else if (method == 0x100c16c0) {
            auto *render = following->render.data;
            render[741] = 0;
            render[742] = 1;
            put(render+744,0);
            put(render+748,40);
            put(render+752,40);
            put(render+756,0);
            following->leaveResult();
            if (!router->pop(26,seq,0)) throw Error("Result return mailbox full");
        } else throw Error("Unknown result callback");
        updateMusicButton(resultNext,nextButton,resultControls.buttons[0],nextButton[12]);
        following->resultContinueFrame(nextButton[12] != 0,resultRankAge,resultRankOut);
        if (resultRankAge) ++resultRankAge;
        if (!menu.managed && menu.timerEnabled && menu.countdown > 0) --menu.countdown;
    }
    PostCaution::ResultNumbers resultNumbers{};
    void advanceResultNumbers(uint8_t *scene) {
        for (unsigned side = 0; side < 2; ++side) {
            const auto *panel = at(target(scene+320+4*side));
            for (unsigned i = 0; i < 23; ++i) {
                auto *n = at(target(panel+112+4*i));
                advanceNumber(n);
                auto &out = resultNumbers[side][i];
                out.marker = reinterpret_cast<const char *>(n+37);
                out.count = 0;
                if (!n[12]) continue;
                for (unsigned j = 0; j < word(n+24); ++j) {
                    const auto *digit = at(target(n+712+4*j));
                    if (!digit[12]) continue;
                    auto &draw = out.digits.at(out.count++);
                    draw.texture = reinterpret_cast<const char *>(digit+56);
                    draw.offset = int32_t(word(digit+148));
                    draw.alpha = float(word(digit+132))*.01f;
                }
            }
        }
        advanceNumber(at(target(scene+312)));
    }
    void finishResultScene(uint8_t *scene) {
        // 100C4A71 constructs two distinct CReleaseItemWindow owners.
        // 100C1BA0 only visits the first one on the guest route.
        if (!following->resultAwards || !following->resultGradeItems || !following->bindResultPlate)
            throw Error("Missing result award services");
        for (unsigned slot = 0; slot < 2; ++slot) {
            const auto id = create(0x134);
            link(followingOwner,344+4*slot,id);
            auto *p = at(id);
            put(p,0x1028f17c);
            p[12] = p[13] = p[49] = p[292] = 1;
            initPanelList(id,68);
            const auto proxy = create(4);
            link(id,260,proxy);
            link(proxy,0,id,260);
            put(p+296,UINT32_MAX);
            put(p+300,UINT32_MAX);
            bindUnlocks(id,slot);
            appendPanelObject(followingOwner,144,id);
            if (slot) continue;
            const auto awards = following->resultAwards();
            if (awards.empty()) continue;
            if (awards.size() > 65535/20) throw Error("Invalid result award count");
            const auto size = uint32_t(awards.size()*20);
            const auto entries = create(size);
            link(id,272,entries);
            std::memcpy(at(entries),awards.data(),size);
            put(p+276,word(p+272)+size);
            put(p+280,word(p+276));
        }
        // 1012D6A0 -> 1012D560 uses a hidden one-quad screen plate.
        const auto overlay = selectChild(followingOwner,356,72);
        auto *shade = at(overlay);
        put(shade,0x1028f1bc);
        shade[13] = 1;
        put(shade+16,32);
        put(shade+20,0x10293ecc);
        put(shade+24,0x3f800000);
        put(shade+32,0x3f800000);
        const auto primitive = selectChild(overlay,68,32);
        put(at(primitive),0x1018a0ec);
        put(at(primitive,12),1);
        const auto handle = following->bindResultPlate();
        if (!handle) throw Error("Missing result plate");
        put(at(primitive,4),handle);
        appendPanelObject(followingOwner,144,overlay);
        for (unsigned offset : {300,304,308}) {
            auto *button = at(target(scene+offset));
            button[12] = 0;
            if (offset != 300) button[44] = 0;
        }
        following->resultGradeItems();
        link(followingOwner,72,followingOwner);
        put(scene+80,0x100c2e50);
        scene[121] = 1;
    }
    void setupResultPlayer(unsigned side) {
        if (!following->resultPlayer || !following->bindResultPlayer || !following->bindResultPlayerLabels)
            throw Error("Missing result panel services");
        // 100C4755 -> 100F6540, with a private list and layer set per side.
        const auto panel = selectChild(followingOwner,320+4*side,248);
        auto *p = at(panel);
        put(p,0x102903bc);
        p[12] = p[13] = 1;
        selectList(panel,32);
        const auto data = following->resultPlayer(side);
        if (data.index != side || data.grade > 6 || data.color > 1)
            throw Error("Invalid result player");
        put(p+20,side);
        std::memcpy(p+224,data.tint.data(),16);
        put(p+240,data.opponent);
        const auto movies = selectChild(panel,24,20);
        put(p+28,5);
        const unsigned first = 26+5*side;
        for (unsigned i = 0; i < 5; ++i) put(at(movies,4*i),first+i);
        following->bindResultPlayer(data);
        const char *names[] = {side ? "score_rival" : "score_you_00",
                               side ? nullptr : "score_you_01","result_rank","newrecord"};
        for (unsigned i = 0; i < 4; ++i) {
            const auto id = selectComposition(i < 2 ? 1 : first,first+(i == 3 ? 4 : i),
                                              i != 3 || data.record,false);
            link(panel,64+4*i,id);
            if (names[i]) selectCompositionName(id,names[i]);
            selectAppend(panel,32,id);
        }
        const char *markers[] = {"you","friend_card_waku","characard_s","sc_jc_up","win_mark","sc_spd","sc_tspd"};
        const bool increase = !side && data.goals[22] > 0;
        const char *outcome = data.outcome == 0 ? "mark_win" : data.outcome == 1 ? "mark_lose" :
                              data.outcome == 2 ? "mark_draw" : nullptr;
        const char *keys[] = {data.badge.c_str(),"friend_card_waku_00",data.portrait.c_str(),
            increase ? (data.color ? "sc_jc_up_bl" : "sc_jc_up_r") : nullptr,outcome,
            data.skillUp ? "result_as_r_10" : "result_as_b_10",
            data.totalUp ? "result_as_r_10" : "result_as_b_10"};
        for (unsigned i = 0; i < 7; ++i) {
            const auto id = selectChild(panel,80+4*i,216);
            selectImage(at(id),first+unsigned(i == 3 || i >= 5),markers[i],keys[i],keys[i] != nullptr);
            selectAppend(panel,32,id);
        }
        auto *button = at(selectChild(panel,108,496));
        selectButton(button,first,"friend_bt",first+3);
        button[228] = 1;
        button[12] = 0;
        // 100F72B5 builds the target counters. Their initial display
        // is zero until the score animation advances the number owners.
        constexpr const char *paths[] = {
            "result_sc","sc_ju","sc_gr","sc_go","sc_ke","sc_mi","sc_jr_01","sc_jr_00",
            "sc_mc_01","sc_mc_00","sc_ar","sc_ars","sc_sp","sc_sps","sc_tsp","sc_tsps",
            "sc_jc_a_01","sc_jc_a_00","sc_jc_r_01","sc_jc_r_00","sc_jc_b_01","sc_jc_b_00","sc_jc_up_00"
        };
        for (unsigned i = 0; i < data.goals.size(); ++i) {
            const auto id = selectChild(panel,112+4*i,900);
            const unsigned width = i == 6 || i == 7 ? 2 : i == 10 || i == 12 ? 3 :
                                   i == 11 || i == 13 || i == 15 ? 1 : 4;
            const unsigned spacing = !i ? 36 : i < 16 ? 18 : (i&1) || i == 22 ? 13 : 16;
            const bool pad = i != 10 && i != 11 && i != 22;
            const char *color = "a";
            if (i == 12 || i == 13) color = data.skillUp ? "r" : "b";
            if (i == 14 || i == 15) color = data.totalUp ? "r" : "b";
            if ((i == 18 && !data.color) || (i == 20 && data.color) || i == 22)
                color = data.color ? "bl" : "r";
            const bool small = i >= 11 && ((i&1) || i == 22);
            const auto format = !i ? std::string("result_sc_%02d") :
                std::string("result_as_")+color+(small ? "_s_%02d" : "_%02d");
            initCommonNumber(id,first+unsigned(i >= 12),width,spacing,38,paths[i],format,pad,30,6,0,true);
            auto *q = at(id);
            q[897] = 0;
            if (i == 22 && !data.goals[i]) q[12] = 0;
            else {
                constexpr int maximum[] = {0,9,99,999,9999};
                const auto goal = std::clamp(data.goals[i],0,maximum[width]);
                put(q+772,goal);
                put(q+776,std::max(1,goal/10));
                if (goal) put(q+780,goal < 10 ? uint32_t(1.f/(float(goal)/10.f)) : 1);
                q[792] = 1;
            }
            selectAppend(panel,32,id);
        }
        // 100F8475 binds three CULFontString2 instances, then the
        // 10129C20 byword and the independent area hit target.
        const auto labels = following->bindResultPlayerLabels(data);
        const char *fields[] = {"name","shop","area","torina"};
        for (unsigned i = 0; i < 4; ++i) {
            const auto id = selectChild(panel,204+4*i,i == 3 ? 0x53c : 0x4bc);
            auto *label = at(id);
            put(label,i == 3 ? 0x1028f424 : 0x102939c8);
            label[12] = label[13] = label[1200] = 1;
            label[1201] = i == 1;
            put(label+16,38);
            put(label+20,i == 3 ? 16 : 8);
            put(label+24,i == 3 ? 0 : 5);
            for (unsigned off : {1060,1064,1196}) put(label+off,0x3f800000);
            const auto &color = i ? data.labelColor : data.tint;
            std::memcpy(label+1068,color.data(),16);
            put(label+1116,first);
            std::memcpy(label+1120,fields[i],std::strlen(fields[i])+1);
            const auto &text = labels.text[i];
            if (text.size() >= 512) throw Error("Result label exceeds CTxt capacity");
            std::memcpy(label+28,text.c_str(),(text.size()+1)*2);
            if (i == 3) std::memcpy(label+1212,data.labels[3].c_str(),data.labels[3].size()+1);
            selectAppend(panel,32,id);
        }
        auto *area = at(selectChild(panel,220,196));
        selectButton(area,first,"area");
        put(area+180,37);
        put(area+192,37);
        resultAreas[side] = labels.area;
        appendPanelObject(followingOwner,144,panel);
    }
    void setupResultMovies(uint8_t *scene) {
        if (!following->resultMusic || !following->bindResultImages || !following->bindResultMovies || !selectBlocks.empty())
            throw Error("Missing result movie services");
        if (word(scene+368) > 1 || scene[396]) throw Error("Unsupported result variant");
        const auto count = unsigned(PostCaution::resultMovies.size());
        const auto movies = selectChild(followingOwner,176,4*count);
        put(scene+180,count);
        for (unsigned i = 0; i < count; ++i) put(at(movies,4*i),i+1);
        const auto music = following->resultMusic();
        const unsigned bpm = music.variableBpm ? 3 : 2;
        const bool failed = word(scene+360) != 0;
        put(scene+316,failed ? 16 : 15);
        // 100C3C26 creates eight 92-byte CULComposition objects.
        // The third marker is replaced by main_dif_b before its first update.
        const PostCaution::ResultBindings links{{
            {0,1,"music"},{1,bpm,"bpm"},{1,9,"main_dif_b"},{9,10,"main_dif_select_eff"},
            {1,failed ? 13u : 12u,"clear"},{17,18,"rankup_te"},{19,20,"clear_te"},{4,6,"bt_cmp"}
        }};
        for (unsigned i = 0; i < links.size(); ++i) {
            const auto &binding = links[i];
            const auto id = selectComposition(binding.parent+1,binding.child+1,true,false);
            link(followingOwner,184+4*i,id);
            selectCompositionName(id,binding.marker);
            appendPanelObject(followingOwner,144,id);
        }
        following->bindResultMovies(links);
        // 100C3F90 appends the image records to the same list in order.
        struct Image { unsigned parent; const char *name; const char *key = nullptr; };
        const Image images[] = {
            {1,"mj"},{1,"main_mj_base"},{1,"main_dif"},
            {bpm,"bpma_001"},{bpm,"bpma_010"},{bpm,"bpma_100"},
            {bpm,"bpmb_001"},{bpm,"bpmb_010"},{bpm,"bpmb_100"},
            {1,"main_kazari_ball_up"},{1,"main_kazari_ball_down"},
            {9,"main_dif_base"},{9,"main_dif_title"},{9,"main_difas"},
            {17,"characard_rankup_as_00"},{17,"characard_rankup_as_10"},
            {17,"characard_rankup_base","characard_rankup_base_01"},
            {17,"characard"},{19,"characard"}
        };
        // 100C4026 selects the large jacket and seven difficulty textures.
        std::array<std::string,19> keys{};
        keys[0] = music.jacket;
        for (unsigned i = 0; i < 4; ++i)
            keys[i < 2 ? i+1 : i+7] = PostCaution::difficultyImage(i,music.difficulty);
        const std::string suffix = music.difficulty == 3 ? "wh" : music.difficulty == 2 ? "h" :
                                   music.difficulty == 1 ? "m" : "b";
        keys[11] = "main_dif_base_"+suffix;
        keys[12] = "main_dif_title_"+suffix;
        keys[13] = "main_difas_"+suffix+"_"+std::to_string(100+music.level).substr(1);
        for (unsigned i = 0; i < std::size(images); ++i) {
            const auto &image = images[i];
            const auto id = selectChild(followingOwner,216+4*i,216);
            if (keys[i].size() >= 32) throw Error("Result image name too long");
            selectImage(at(id),image.parent+1,image.name,keys[i].empty() ? image.key : keys[i].c_str(),true);
            if (!i) put(at(id,212),3);
            if (i == 13) { *at(id,180) = 1; put(at(id,16),34); }
            appendPanelObject(followingOwner,144,id);
        }
        following->bindResultImages(music,keys);
        // 100C427B uses one-based character levels in the rank-up art.
        auto updateImage = [&](unsigned i,const std::string &name,unsigned level) {
            auto *p = at(target(scene+216+4*i));
            if (name.size() >= 32) throw Error("Result image key too long");
            keys[i] = name;
            std::memcpy(p+56,name.c_str(),name.size()+1);
            if (level) { p[180] = 1; put(p+16,level); }
        };
        if (scene[393]) {
            const auto rank = music.characterLevel+1;
            if (rank < 10) *at(target(scene+276),12) = 0;
            else updateImage(15,"characard_rankup_as_01",25);
            updateImage(14,"characard_rankup_as_0"+std::to_string(rank%10),25);
            updateImage(16,"characard_rankup_base_01",26);
            updateImage(17,"characard_r_"+std::to_string(1000+word(scene+372)).substr(1),32);
        }
        if (!following->bindResultControls) throw Error("Missing result caption services");
        for (unsigned i = 0; i < 3; ++i) {
            keys[3+i] = PostCaution::bpmImage(music.low,i);
            keys[6+i] = PostCaution::bpmImage(music.high,i);
        }
        resultControls = following->bindResultControls(music,keys);
        bindSongCaptions(followingOwner,292,144,music.song,37,resultControls.space,resultControls.captions);
        // 100C44C5 allocates separate button owners outside the component list.
        constexpr unsigned buttons[] = {4,7,8};
        constexpr const char *names[] = {"result_next_bt","playshare","mylist_bt"};
        for (unsigned i = 0; i < 3; ++i) {
            auto *button = at(selectChild(followingOwner,300+4*i,496));
            selectButton(button,i == 1 ? 1 : 2,names[i],buttons[i]+1);
            button[228] = 1;
            updateImage(3+i,keys[3+i],0);
            updateImage(6+i,keys[6+i],0);
        }
    }
    unsigned guestEndAge = 0, gameOverAge = 0;
    void setupCardOut(uint8_t *scene) {
        if (scene[216]) throw Error("Signed-in card-out initialization unavailable");
        if (!selectBlocks.empty() || !following->cardOutText || !following->finishGuestPlay ||
            !following->displayTiming || !following->stopEndAudio || !following->resetGuest ||
            !following->recordGuestDuration || !following->gameOverVoice || !following->postCoinEnd ||
            !following->drawGameOver) throw Error("Missing card-out services");
        // 100BD560. Each bt copy owns a separate playhead.
        following->bind(31);
        const auto count = unsigned(PostCaution::cardOutMovies.size());
        const auto movies = selectChild(followingOwner,176,count*4);
        put(scene+180,count);
        for (unsigned i = 0; i < count; ++i) put(at(movies,4*i),i+1);
        for (unsigned i = 0; i < 2; ++i) {
            const auto id = selectComposition(6+i,8+i,true,false);
            selectCompositionName(id,"bt_cmp");
            link(followingOwner,184+4*i,id);
            appendPanelObject(followingOwner,144,id);
        }
        const auto labels = following->cardOutText();
        const char *markers[] = {"te_gameend","te_gameend","te_eapass","te_saving"};
        constexpr unsigned parents[] = {2,3,2,4};
        for (unsigned i = 0; i < labels.size(); ++i) {
            const auto &label = labels[i];
            if (label.text.size() >= 512) throw Error("Invalid card-out text length");
            const auto id = selectChild(followingOwner,192+4*i,0x4bc);
            auto *p = at(id);
            put(p,0x102939c8);
            p[12] = p[13] = p[1200] = 1;
            put(p+16,18);
            put(p+20,label.style);
            put(p+24,5);
            std::memcpy(p+28,label.text.c_str(),2*(label.text.size()+1));
            for (unsigned offset : {1060,1064,1080,1196}) put(p+offset,0x3f800000);
            put(p+1116,parents[i]);
            std::memcpy(p+1120,markers[i],std::strlen(markers[i])+1);
            appendPanelObject(followingOwner,144,id);
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto *button = at(selectChild(followingOwner,208+4*i,496));
            selectButton(button,5,i ? "bt_no" : "bt_yes",6+i);
            button[228] = 1;
        }
        following->finishGuestPlay();
        link(followingOwner,72,followingOwner);
        put(scene+80,0x100bd3c0);
        scene[121] = 1;
        following->displayTiming(5,140.);
    }
    void stepGameOver(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        auto *callback = scene+72;
        const auto age = word(scene+124);
        if (word(scene+80) == 0x100bcb40) {
            if (!age) {
                following->stopEndAudio();
                following->recordGuestDuration();
                if (scene[229]) {
                    queueVs(callback,0x100bc7f0,0);
                    return;
                }
                following->displayTiming(17,1.);
                if (app.cardEntry && app.cardEntry->releaseSessionOwner)
                    app.cardEntry->releaseSessionOwner();
                following->resetGuest();
                following->play(following->gameOverVoice());
                following->play(0x2000+194*80);
            } else if ((age >= 250 && lastInput.firstPanelPress()) || age >= 450) {
                queueVs(callback,0x100bc7f0,0);
            }
            return;
        }
        if (word(scene+80) != 0x100bc7f0) throw Error("Invalid guest exit callback");
        if (!age && scene[229]) {
            auto *render = following->render.data;
            render[741] = 0;
            render[742] = 1;
            put(render+744,0);
            put(render+748,40);
            put(render+752,40);
            put(render+756,0);
            if (!router->pop(31,seq,21)) throw Error("Card-out return mailbox full");
            return;
        }
        if (!fade || !fade->ready()) throw Error("Card-out switch layer unavailable");
        auto *p = at(fadeBlock);
        if (!age) {
            put(p+60,7);
            put(p+52,7);
            put(p+56,5);
            p[68] = 0;
            put(p+16,0x10076fa0);
            put(p+24,0);
            p[28] = 1;
        } else if (p[68] && !router->pop(31,seq,0)) {
            throw Error("Card-out return mailbox full");
        }
    }
    void stepFollowing(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        const auto phase = word(scene+44);
        if (followingId == 31) {
            if (phase == 1) setupCardOut(scene);
            if (phase == 3) {
                auto *callback = scene+72;
                commitVs(callback);
                if (word(scene+80) != 0x100bd3c0) {
                    stepGameOver(scene,seq,app);
                    if (guestEndAge) ++guestEndAge;
                    if (gameOverAge || (word(scene+80) == 0x100bcb40 && !scene[229])) ++gameOverAge;
                    tickVsClock(callback);
                    stepBaseScene(scene,seq);
                    return;
                }
                if (!following->stopVersusSound || !following->startEndMusic || !following->drawGuestEnd ||
                    !following->play || !app.overlays || !app.overlays->menu)
                    throw Error("Missing card-out playback services");
                switch (word(scene+112)) {
                case 0:
                    following->stopVersusSound();
                    queueVs(callback,0,1);
                    break;
                case 1:
                    if (!word(scene+128)) following->startEndMusic();
                    if (app.overlays->menu->ready) {
                        auto *render = following->render.data;
                        put(render+744,1);
                        put(render+748,40);
                        put(render+752,40);
                        put(render+756,0);
                        queueVs(callback,0,2);
                    }
                    break;
                case 2:
                    ++guestEndAge;
                    if (!word(scene+128)) following->play(0x2000+213*80);
                    else if (word(scene+124) >= 360 ||
                             (word(scene+124) >= 90 && lastInput.firstPanelPress()))
                        queueVs(callback,0x100bcb40,0);
                    break;
                default: throw Error("Invalid guest card-out state");
                }
                tickVsClock(callback);
            }
            stepBaseScene(scene,seq);
            return;
        }
        if (followingId == 26) {
            if (phase == 1) {
                if (!following->prepareResultSkill) throw Error("Missing result skill service");
                following->resultSkill = following->prepareResultSkill({scene,blocks.at(followingOwner).size});
                setupResultMovies(scene);
                for (unsigned side = 0; side < 2; ++side) setupResultPlayer(side);
                // 100C486E uses the shared ghost movie and the session count.
                const auto ghost = selectChild(followingOwner,312,900);
                initCommonNumber(ghost,25,4,20,32,"ghost_as","ghost_as_%02d",false,30,6,0,true);
                auto *q = at(ghost);
                const auto goal = std::clamp(int32_t(word(scene+384)),0,9999);
                put(q+772,goal);
                put(q+776,std::max(1,goal/10));
                if (goal) put(q+780,goal < 10 ? uint32_t(1.f/(float(goal)/10.f)) : 1);
                q[792] = 1;
                appendPanelObject(followingOwner,144,ghost);
                finishResultScene(scene);
                if (photoWindow) photoWindow->enterResult(app.runtime->photoInputs());
            }
            if (phase == 3) {
                commitVs(scene+72);
                const auto method = word(scene+80);
                if (method != 0x100c2e50 && method != 0x100c2d10) {
                    stepResultContinuation(scene,seq,app);
                    ++resultAge;
                    tickVsClock(scene+72);
                    advanceResultNumbers(scene);
                    stepBaseScene(scene,seq);
                    return;
                }
                auto *render = following->render.data;
                auto next = [&](unsigned state) {
                    put(scene+116,state);
                    scene[120] = 1;
                };
                if (method == 0x100c2d10) {
                    if (!following->advanceResultOutcome || !following->displayTiming ||
                        !following->tutorialRandom || !following->play)
                        throw Error("Missing result outcome service");
                    const auto state = word(scene+112);
                    if (!state) {
                        // 100A68A0 / 100A6850 use one 10065970 range draw.
                        const bool failed = word(scene+360) != 0;
                        following->displayTiming(19,140.);
                        const auto pick = following->tutorialRandom->next()&1u;
                        following->play((failed ? 0x4490 : 0x43a0)+80*pick);
                        following->play(0x2000+80*(failed ? 222 : 221));
                        next(1);
                    }
                    const bool skip = state == 1 && lastInput.firstPanelPress().has_value();
                    if (following->advanceResultOutcome(word(scene+124),skip) && state == 1) {
                        put(scene+104,0x100c2300);
                        put(scene+108,0);
                        next(0);
                    }
                } else switch (word(scene+112)) {
                case 0:
                    if (!following->stopVersusSound) throw Error("Missing result sound stop");
                    following->stopVersusSound();
                    next(1);
                    break;
                case 1:
                    if (!following->startResultSound || !following->drawResult)
                        throw Error("Missing result playback services");
                    following->startResultSound();
                    if (app.overlays && app.overlays->menu) {
                        auto &menu = *app.overlays->menu;
                        menu.requested = menu.current = 6;
                        menu.timerPending = false;
                        menu.ready = true;
                        menu.timerEnabled = false;
                        menu.countdown = following->eventMode ? 99*60 : 30*60;
                        if (menu.apply) menu.apply(6);
                        if (overlayOwner) overlayOwner->selectBackground();
                    }
                    put(render+744,1);
                    put(render+748,40);
                    put(render+752,40);
                    put(render+756,0);
                    next(2);
                    break;
                case 2:
                    if (!word(render+748)) next(3);
                    break;
                case 3:
                    if (word(scene+128) >= 60) {
                        put(scene+104,0x100c2d10);
                        put(scene+108,0);
                        next(0);
                    }
                    break;
                default: throw Error("Invalid result entry state");
                }
                if (method == 0x100c2d10 || word(scene+112)) ++resultAge;
                tickVsClock(scene+72);
                advanceResultNumbers(scene);
            }
            stepBaseScene(scene,seq);
            return;
        }
        if (followingId == 37) {
            if (phase == 1) {
                // 100E1880 uses the non-network CStageMain for both
                // offline branches. 1015EBE0 embeds a 96-byte input owner.
                const auto stage = create(0xe4);
                link(followingOwner,72,stage);
                auto *game = at(stage);
                put(game,0x1028d9c4);
                put(game+16,UINT32_MAX);
                put(game+92,1);
                put(game+96,1);
                put(game+188,UINT32_MAX);
                following->stageResultReady = false;
                bindStageMain(stage,false,0);
                resetStageMain(stage,false);
                if (word(at(stage,0x10)) != UINT32_MAX) throw Error("Invalid stage start state");
            }
            if (phase == 3) {
                // 100E1690 tests the previous callback's completion byte
                // before dispatching the current stage frame.
                auto *game = at(target(scene+72));
                if (game[105] && !router->pop(37,seq,0)) throw Error("Stage return mailbox full");
                stepStageMain(scene,game,false);
            }
            stepBaseScene(scene,seq);
            return;
        }
        if (followingId == 35) {
            if (phase == 1) {
                if (!following->prepareVersus) throw Error("Missing VS preparation service");
                vs.setup = following->prepareVersus({scene,blocks.at(followingOwner).size});
                following->bind(35);
                const auto count = unsigned(PostCaution::versusMovies.size());
                const auto movies = create(4*count);
                link(followingOwner,248,movies);
                put(scene+252,count);
                for (unsigned i = 0; i < count; ++i) put(at(movies,4*i),i+1);
                bindVsScene(scene);
            }
            if (phase == 3) stepVersus(scene,seq,app);
            stepBaseScene(scene,seq);
            return;
        }
        if (followingId == 25) {
            if (!phase && selectBlocks.empty()) {
                scene[0x201] = following->prepareMusicSelect();
                constructSelectChildren();
            }
            if (phase == 1) {
                // 100E7380 and 1010CE60 use two separate movie tables.
                following->bind(25);
                selectMovieTable(followingOwner,72,8,1);
                const auto matching = target(scene+240);
                put(at(matching,100),33);
                selectMovieTable(matching,112,3,9);
                const auto close = selectChild(matching,128,0x1f0);
                cardButton(at(close),true);
                attachCardButton(at(close),9,"match_close_bt",10);
                link(matching,0,matching);
                put(at(matching,4),0x1010c740);
                at(matching)[29] = 1;
                // 10120910 assigns the music package before the first panel pool.
                const auto catalog = target(scene+184);
                put(at(catalog),42);
                createMusicFolder(catalog);
                if (!following->buildMusicFolder) throw Error("Missing music folder builder");
                const auto folder = musicPanels.folder;
                // 101258B0 detaches the previous chart from every recycled view.
                for (unsigned i = 0; i < PostCaution::musicPanelCount; ++i)
                    put(at(musicPanels.array,panelOffset(i)+56),UINT32_MAX);
                following->buildMusicFolder({at(catalog),blocks.at(catalog).size},
                                            {at(folder),blocks.at(folder).size});
                // 10124720 clears the view assignments after sorting.
                resetMusicViews();
                bindMusicInfo(target(scene+188));
                bindMusicDetail(target(scene+192));
                bindMusicFriends(target(scene+196),word(scene+0x204));
                // 1011B120 queues the player information callback.
                const auto window = target(scene+200);
                put(at(window,16),29);
                link(window,132,window);
                put(at(window,136),0x1011af70);
                appendPanelObject(followingOwner,0x98,window);
                const auto firstSort = bindRecommendations(target(scene+248));
                bindMusicSortJump(target(scene+204),firstSort);
                bindMusicSortWindow(target(scene+208),firstSort+9);
                // 10110690 sets up the filter window's dormant callback.
                const auto filter = target(scene+212);
                put(at(filter,16),39);
                link(filter,132,filter);
                put(at(filter,136),0x100050e0);
                appendPanelObject(followingOwner,0x98,filter);
                bindMusicGenre(target(scene+228),firstSort+18);
                bindShopDifficulty(target(scene+232),firstSort+25);
                bindRivalWait(scene,firstSort+35);
                bindMusicMemory(scene,firstSort+44);
                selectInitialSong(scene);
                bindSelectedSong(scene,catalog,folder);
            }
            if (phase == 3) {
                stepMusicEntry(scene,seq,app);
                // 100E3540 latches completion. 100E26D0 only rebuilds the
                // matching list for a new publication or a forced refresh.
                if (!following->pollMusicSession) throw Error("Missing music session service");
                if (!scene[504]) scene[504] = following->pollMusicSession(scene[505] != 0);
                if (scene[460]) {
                    // 100E26D0 publishes the empty offline list even before
                    // the first response. A live list is rejected by the poll.
                    const auto matching = target(scene+240);
                    auto *slot = at(matching,120);
                    constexpr unsigned size = 4+0x3200+0x200+0x3b10;
                    const auto list = word(slot) ? target(slot) : selectChild(matching,120,size);
                    std::memset(at(list),0,size);
                    scene[460] = 0;
                }
                stepMusicComponents(scene);
            }
            stepBaseScene(scene,seq);
            if (word(scene+44) == 1) scene[0x203] = following->finishMusicSelect();
            return;
        }
        if (phase == 1) bindFollowing(scene,app);
        if (followingId == 23 && phase == 3) stepModeEntry(scene,seq,app);
        if (followingId == 27 && phase == 3) {
            if (!following->tutorialMovieEnded || !following->tutorialPromptsDone ||
                !following->tutorialCompletion || !following->updateStageEffect)
                throw Error("Missing tutorial pre-roll services");
            auto *tutorial = at(target(scene+0x48));
            auto *game = at(target(tutorial+0x44));
            updateTutorialTimeline(tutorial,game);
            put(tutorial+0x24,word(tutorial+0x24)+1);
            put(tutorial+0x28,word(tutorial+0x28)+1);
            put(game+0x5c,game[0xe4] != 0);
            stepStageMain(scene,game,true);
            auto *render = following->render.data;
            if (!tutorial[0x7a] && (following->tutorialMovieEnded() || tutorial[0x7d])) {
                tutorial[0x79] = following->tutorialCompletion(true);
                tutorial[0x7a] = 1;
                put(tutorial+0x68,word(tutorial+0x68)+1);
            }
            if (tutorial[0x7a] && !tutorial[0x79]) {
                put(tutorial+0x68,word(tutorial+0x68)+1);
                if (word(tutorial+0x68) >= 60) throw Error("Tutorial completion timeout 1013AA60 unavailable");
            }
            tutorial[0x79] = following->tutorialCompletion(false);
            if (tutorial[0x79] || word(scene+52) >= 18000) {
                if (tutorial[0x79] && !scene[0x4e]) {
                    if (!following->finishTutorial) throw Error("Missing tutorial sound teardown");
                    following->finishTutorial();
                    scene[0x4e] = 1;
                    put(render+744,0);
                    put(render+748,40);
                    put(render+752,40);
                    put(render+756,0);
                    render[741] = 0;
                    render[742] = 1;
                }
                if (!router->pop(27,seq,following->tutorialDestination))
                    throw Error("Tutorial return mailbox full");
            }
        }
        if (followingId == 24 && phase >= 1 && phase <= 3) {
            if (!word(scene+60)) seq[4] = 1;
            if (word(scene+0x68)) {
                put(scene+0x58,word(scene+0x50));
                put(scene+0x50,word(scene+0x68));
                put(scene+0x68,0);
                put(scene+0x7c,0);
                put(scene+0x84,0);
            }
            if (scene[0x78]) {
                put(scene+0x70,word(scene+0x74));
                scene[0x78] = 0;
                put(scene+0x80,0);
                put(scene+0x88,0);
            }
            auto queue = [&](uint32_t callback) {
                put(scene+0x68,callback);
                put(scene+0x74,0);
                scene[0x78] = 1;
            };
            switch (word(scene+0x50)) {
            case 0x100b4270: {
                auto *r = following->render.data;
                if (!word(scene+0x7c)) {
                    put(r+744,1);
                    put(r+748,40);
                    put(r+752,40);
                    put(r+756,0);
                }
                if (!word(r+748)) queue(0x100b41c0);
                break;
            }
            case 0x100b41c0:
                if (word(scene+0x70) == 1) queue(0x100b4010);
                else {
                    bool pressed = false;
                    for (const auto &point : lastInput.contacts)
                        if (point.active && point.pressed && !point.claimed) {
                            info.lastContact = point.id;
                            pressed = true;
                            break;
                        }
                    if (pressed || word(scene+0x80) > 300) {
                        if (!following->openingSelect) throw Error("Missing opening movie");
                        if (following->play) following->play(0x2000+195*80);
                        following->openingSelect();
                        put(scene+0x74,1);
                        scene[0x78] = 1;
                    }
                }
                break;
            case 0x100b4010: {
                if (!following->openingArea || !following->choose || !following->highlight)
                    throw Error("Missing opening controls");
                auto *m = app.overlays ? app.overlays->menu : nullptr;
                const auto index = word(scene+0xd4);
                if (word(scene+0x70) == 1) {
                    following->choose(index < 3 ? index : 0);
                    auto *r = following->render.data;
                    put(r+744,0);
                    put(r+748,40);
                    put(r+752,40);
                    put(r+756,0);
                    r[741] = 0;
                    r[742] = 1;
                    if (!router->pop(24,seq,0)) throw Error("Opening return mailbox full");
                    break;
                }
                if (!word(scene+0x80)) {
                    if (m) m->timerEnabled = !following->eventMode;
                    for (unsigned i = 0; i < 4; ++i) *at(target(scene+0xc0+4*i),12) = 1;
                }
                if ((m && m->timerEnabled && m->countdown <= 0) || openingButtons[3].ready()) {
                    if (following->play) following->play(0x2000+219*80);
                    put(scene+0x74,1);
                    scene[0x78] = 1;
                } else {
                    for (unsigned i = 0; i < 3; ++i) {
                        if (word(scene+0xd4) == i || !openingButtons[i].ready()) continue;
                        if (following->play) following->play(0x2000+217*80);
                        const auto effect = target(scene+0xbc);
                        const auto path = create(20);
                        const auto name = "characard_select_0"+std::to_string(i);
                        std::memcpy(at(path),name.c_str(),20);
                        release(target(at(effect,0x18)));
                        link(effect,0x18,path);
                        put(scene+0xd4,i);
                        following->highlight(i);
                    }
                }
                for (unsigned i = 0; i < 4; ++i) {
                    auto &button = openingButtons[i];
                    button.update(following->openingArea(i),lastInput.contacts);
                    auto *record = at(target(scene+(i == 3 ? 0xc0 : 0xc4+4*i)));
                    put(record+40,uint32_t(button.state));
                    if (button.ready()) info.lastContact = *button.captured;
                }
                if (m && !m->managed && m->timerEnabled && m->countdown > 0) {
                    --m->countdown;
                    if (m->countdown <= 600 && m->countdown >= 60 && !(m->countdown%60) && following->play)
                        following->play(0x5d90);
                }
                break;
            }
            default: throw Error("Unknown opening callback");
            }
            put(scene+0x7c,word(scene+0x7c)+1);
            put(scene+0x80,word(scene+0x80)+1);
        }
        stepBaseScene(scene,seq);
    }
    Caution *caution = nullptr;
    AppSelection *cautionSelection = nullptr;
    void startCaution(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        auto *c = app.caution;
        if (sceneTask || !c || !app.selection || !c->tasks || !c->render.data || c->render.size < 760 ||
            !c->load || !c->bind || !c->cue || !c->release || !c->setDisplayMode ||
            !c->incrementCounter || !c->extraCounter)
            throw Error("Caution services unavailable");
        // 100BE680 loads the two packages synchronously before the base task.
        interruptScene = c->release;
        seq[4] = 0;
        caution = c;
        cautionSelection = app.selection;
        sceneTasks = c->tasks;
        sceneLoadFailure = nullptr;
        try {
            for (unsigned row : {27,28})
                if (!c->load(row)) throw Error("Caution package failed: "+std::to_string(row));
            const auto owner = target(find(22)+12);
            const auto state = create(0x48);
            link(owner,0x48,state);
            link(state,0,owner);
            put(at(state,8),0x100be520);
            *at(state,0x31) = 1;
            const auto movies = create(4);
            link(owner,0x4c,movies);
            put(scene+0x50,1);
            put(at(movies),1);
            c->bind();
            c->setDisplayMode(18);
            c->incrementCounter(0);
            if (c->extraCounter()) c->incrementCounter(3);
        } catch (...) {
            for (unsigned off : {0x48,0x4c}) {
                if (word(scene+off)) release(target(scene+off));
                put(scene+off,0);
            }
            put(scene+0x50,0);
            caution = nullptr;
            cautionSelection = nullptr;
            interruptScene = {};
            c->release();
            throw;
        }
    }
    void stepCaution(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        // 100BE650 advances the member callback before 1006AA90.
        auto *state = at(target(scene+0x48));
        auto *r = caution->render.data;
        if (state[0x30]) {
            put(state+0x28,word(state+0x2c));
            state[0x30] = 0;
            put(state+0x38,0);
            put(state+0x40,0);
        }
        auto queue = [&](unsigned next) {
            put(state+0x2c,next);
            state[0x30] = 1;
        };
        switch (word(state+0x28)) {
        case 0:
            if (app.overlays && app.overlays->menu) {
                auto &m = *app.overlays->menu;
                m.requested = 0;
                if (m.current || !m.ready) {
                    if (!m.apply) throw Error("Missing caution overlay");
                    m.apply(0);
                    m.current = 0;
                    m.timerEnabled = m.timerPending = false;
                    m.callback = 0x101678f0;
                    m.ready = true;
                    m.ticks = 0;
                }
            } else if (find(71)) throw Error("Process 71 caution overlay unavailable");
            put(r+744,1);
            put(r+748,40);
            put(r+752,40);
            put(r+756,0);
            caution->cue(13);
            queue(1);
            break;
        case 1:
            if (!word(r+748)) queue(2);
            break;
        case 2:
            if (int32_t(word(state+0x38)) > 120) queue(3);
            break;
        case 3:
            put(r+744,0);
            put(r+748,40);
            put(r+752,40);
            put(r+756,0);
            r[741] = 0;
            r[742] = 1;
            if (!router->pop(22,seq,0)) throw Error("Caution return mailbox full");
            break;
        default: throw Error("Invalid caution substate");
        }
        for (unsigned off : {0x34,0x38}) put(state+off,word(state+off)+1);
        stepBaseScene(scene,seq);
    }
    std::function<bool(unsigned)> titleLoad;
    std::function<void()> interruptTitle, interruptCard, interruptScene;
    std::exception_ptr sceneLoadFailure;
    bool titleLoaded = false;
    static int32_t loadBaseScene(uintptr_t arg) {
        // 1006A8E0 invokes vtable +116 (1006A760, a bare return).
        auto &self = *reinterpret_cast<Impl *>(arg);
        // 100C5E60 runs only for CTitleScene. Publish after both reads.
        if (self.following) {
            try { self.loadFollowing(); }
            catch (...) { self.sceneLoadFailure = std::current_exception(); }
        } else if (self.cardEntry) {
            try {
                for (const auto row : CardEntry::rows)
                    if (!self.cardEntry->load(row)) throw Error("Card entry package failed: " + std::to_string(row));
            } catch (...) { self.sceneLoadFailure = std::current_exception(); }
        } else if (self.titleLoad) {
            try { self.titleLoaded = self.titleLoad(49) && self.titleLoad(50); }
            catch (...) { self.sceneLoadFailure = std::current_exception(); }
        }
        self.sceneReady.store(true, std::memory_order_release);
        return 0;
    }
    void joinBaseScene() {
        if (!sceneTask) return;
        sceneTasks->wait(sceneTask);
        sceneTasks->destroy(sceneTask);
        sceneTask = 0;
        sceneReady.store(false);
    }
    void stepBaseScene(uint8_t *scene, uint8_t *seq) {
        const auto phase = word(scene + 44);
        if (!phase) {
            if (!sceneTask && !scene[66]) {
                const auto token = sceneTasks->create(loadBaseScene, reinterpret_cast<uintptr_t>(this), 4096, 1);
                if (token > 0) {
                    sceneTask = uint32_t(token);
                    put(scene + 68, sceneTask);
                    scene[66] = 1;
                }
            }
            if (sceneReady.load(std::memory_order_acquire)) {
                if (sceneLoadFailure) std::rethrow_exception(sceneLoadFailure);
                if (cardEntry) createCardObjects(scene);
                if (title) {
                    if (!titleLoaded) throw Error("Title resources unavailable");
                    put(scene+72,word(find(16)+12));
                    put(scene+80,0x100c5c00);
                }
                scene[67] = 1;
                put(scene + 48, 1);
            }
        } else if (phase == 1 || phase == 2) {
            if (title && phase == 1) {
                static constexpr std::string_view movies[] = {
                    "title","start","start_bt_text_00","start_bt_text_01","start_bt_text_02"};
                for (unsigned i = 0; i < std::size(movies); ++i)
                    title->bind(i,movies[i],i == 0 ? 21 : i == 1 ? 19 : 18,i >= 2);
                put(scene+148,5);
            }
            put(scene + 48, 3);
        } else if (phase == 3 && !word(scene + 60)) {
            seq[4] = 1;
        } else if (phase == 4) {
            put(scene + 48, 5);
        }
        for (unsigned offset : {52u, 60u}) put(scene + offset, word(scene + offset) + 1);
        if (phase > 1) put(scene + 56, word(scene + 56) + 1);
        if (phase != word(scene + 48)) {
            put(scene + 44, word(scene + 48));
            put(scene + 60, 0);
        }
        // 1006AA90 reads the translated physical press after the phase
        // commit. Propagate to process 2 through every suspended parent.
        if (word(scene+44) >= 3 && devicesActive && activeSelection &&
            activeSelection->testEnabled && (word(at(devices[1],8)) & 0x4000u)) {
            activeSelection->testRequested = true;
            if (!router->unwind(word(scene+12),seq,2,0))
                throw Error("TEST return mailbox full");
        }
    }
    static BootLabel drawNetworkUpdate(uint8_t *scene) {
        // 100EA2C0 uses the current callback, never the pending target.
        static constexpr uint32_t stages[] = {
            0x100e9dc0, 0x100e9c70, 0x100e9a30, 0x100e9920, 0x100e97f0,
            0x100e96a0, 0x100e9670, 0x100e9470, 0x100e9350, 0x100e9290};
        auto tick = word(scene + 72) + 1;
        if (tick >= 280) tick = 0;
        put(scene + 72, tick);
        auto stage = std::find(std::begin(stages), std::end(stages), word(scene + 0x1058));
        if (stage == std::end(stages) || word(scene + 0x105c)) stage = stages;
        if (*stage == 0x100e9290) return {22,50,0xffffffff,"NETWORK DATA CHECK FINISHED", false, 3};
        return {22,50,0xffffffff,"NOW CHECKING NETWORK DATA (" +
            std::to_string(stage - stages + 1) + "/10) " + std::string(tick / 70, '.'), false, 3};
    }
    AppSelection *selection13 = nullptr;

    void stepNetworkUpdate(uint8_t *scene, uint8_t *seq) {
        // 100EA490 dispatches the embedded member callback before 1006AA90.
        auto *c = scene + 0x1050;
        if (word(c + 32)) {
            put(c + 16, word(c + 8));
            put(c + 20, word(c + 12));
            put(c + 8, word(c + 32));
            put(c + 12, word(c + 36));
            put(c + 32, 0);
            put(c + 36, 0);
            put(c + 52, 0);
            put(c + 60, 0);
        }
        if (c[48]) {
            put(c + 40, word(c + 44));
            c[48] = 0;
            put(c + 56, 0);
            put(c + 64, 0);
        }
        if (c[49] && word(c) && word(c + 8)) {
            const auto schedule = [&](uint32_t targetTag) {
                put(c + 32, targetTag);
                put(c + 36, 0);
                put(c + 44, 0);
                c[48] = 1;
            };
            switch (word(c + 8)) {
            case 0x100ea100:
                if (!word(c + 40)) {
                    auto *render = update13->render.data;
                    if (!word(c + 56) && word(render + 748)) {
                        put(render + 744, 1);
                        put(render + 748, 40);
                        put(render + 752, 40);
                        put(render + 756, 0);
                    }
                    if (!selection13->ownerState.value_or(0)) {
                        put(c + 44, 1);
                        c[48] = 1;
                    } else if (int32_t(word(c + 56)) > 180) {
                        schedule(0x100e9290);
                    }
                } else if (word(c + 40) == 1) {
                    const auto now = uint32_t(update13->milliseconds() / 1000);
                    schedule(now - update13->lastUpdateSeconds < 7200 ? 0x100e9290 : 0x100e9dc0);
                }
                break;
            case 0x100e9dc0:
            case 0x100e9c70: {
                // Offline 10098700 admission is unavailable. Never submit a
                // diagnostic or acknowledge a report that was not delivered.
                if (!update13->files) throw Error("Missing scene 13 file service");
                const bool exception = word(c + 8) == 0x100e9dc0;
                std::unique_ptr<AvsMountedFile> file;
                const char *path = exception ? "/exception.txt" : "/dev/raw/uae";
                bool present = update13->files->open(path, file, 1, 0644) == 0;
                if (present && exception) {
                    AvsFileStat stat{};
                    if (!file->stat(stat)) throw Error("Cannot inspect exception text");
                    auto *buffer = scene + 0x50;
                    if (!stat.size) {
                        std::memcpy(buffer, "no data.", 9);
                    } else if (stat.size > 4096) {
                        std::memcpy(buffer, "data size over.", 16);
                    } else {
                        std::array<uint8_t,4096> raw{};
                        const auto count = file->read(raw.data(), uint32_t(raw.size()));
                        present = count > 0;
                        // Mirror Windows text input without reading beyond
                        // a full 4096-byte file. Keep the text local.
                        int n = 0;
                        for (int i = 0; i < count && n < 4095 && raw[i] && raw[i] != 26; ++i) {
                            if (raw[i] == 13 && i+1 < count && raw[i+1] == 10) continue;
                            buffer[n++] = raw[i];
                        }
                        buffer[n] = 0;
                        if (raw[0] == 26) present = false;
                    }
                }
                file.reset();
                schedule(present ? 0x100e9290 : (exception ? 0x100e9c70 : 0x100e9a30));
                break;
            }
            case 0x100e9a30:
            case 0x100e9920: {
                const bool alternate = word(c + 8) == 0x100e9920;
                if (!alternate && update13->alternateRoute) {
                    schedule(0x100e9920);
                    break;
                }
                const auto phase = word(c + 40);
                if (phase == 0) {
                    const auto &begin = alternate ? update13->begin97FE0 : update13->begin98D00;
                    // No service owner follows the same branch as refused admission.
                    if (!begin || !begin()) {
                        schedule(0x100e9290);
                    } else {
                        put(c + 44, 1);
                        c[48] = 1;
                    }
                } else if (phase == 1) {
                    if (!update13->status9F1B0) throw Error("Missing network update status");
                    const auto status = update13->status9F1B0();
                    if (status == 3) break;
                    if (!alternate && status == 2) {
                        if (!update13->pendingAFFF0) throw Error("Missing 100AFFF0 decision");
                        if (update13->pendingAFFF0()) break;
                    }
                    if (!alternate && status == 4) {
                        auto &u = *update13;
                        u.alternateRoute = true;
                        if (!u.resultOwner) throw Error("Missing network result owner");
                        const auto result = NetworkUpdate::Result::read(u.resultOwner());
                        if (!result.enabled) {
                            if (!u.disabledResult) throw Error("Missing 100B0060 handler");
                            u.disabledResult();
                            put(c + 44, 2);
                            c[48] = 1;
                            break;
                        }
                        const std::string_view name(result.name.data());
                        if (!u.applyMinutes) throw Error("Missing cabinet time handler");
                        if (!name.empty() && name != "\x96\xa2\x90\xdd\x92\xe8") {
                            if (!u.setShopName) throw Error("Missing cabinet shop handler");
                            u.setShopName(name);
                        }
                        u.applyMinutes(60u * result.hour + result.minute);
                    }
                    schedule(status == 4 ? 0x100e97f0 : 0x100e9290);
                }
                break;
            }
            case 0x100e97f0:
            case 0x100e96a0: {
                auto &u = *update13;
                const bool second = word(c + 8) == 0x100e96a0;
                if (second && u.completed9A0D0) {
                    schedule(0x100e9670);
                    break;
                }
                if (!word(c + 40)) {
                    const auto &begin = second ? u.begin9A0D0 : u.begin9A260;
                    if (!begin || !begin()) schedule(0x100e9290);
                    else {
                        put(c + 44, 1);
                        c[48] = 1;
                    }
                } else if (word(c + 40) == 1) {
                    if (!u.followupStatus) throw Error("Missing follow-up status");
                    const auto status = u.followupStatus();
                    if (status == 3) break;
                    if (status != 4) schedule(0x100e9290);
                    else if (second) {
                        u.completed9A0D0 = true;
                        schedule(0x100e9670);
                    } else {
                        schedule(0x100e96a0);
                        u.lastUpdateSeconds = uint32_t(u.milliseconds() / 1000);
                    }
                }
                break;
            }
            case 0x100e9670:
                schedule(0x100e9470);
                break;
            case 0x100e9470: {
                auto &u = *update13;
                constexpr int32_t limit = 0x3b1;
                const auto count = u.batchSize;
                if (!word(c + 52)) {
                    if (u.cursor >= limit || count <= 0) {
                        schedule(0x100e9350);
                        break;
                    }
                    if (!u.reset81010) throw Error("Missing range initialization");
                    u.reset81010();
                }
                const auto phase = word(c + 40);
                if (phase == 0) {
                    u.rangeStart = uint16_t(u.cursor);
                    const int64_t end = int64_t(int16_t(u.rangeStart)) + count;
                    u.rangeEnd = uint16_t(std::min<int64_t>(end, limit));
                    // 10099E70 receives an inclusive last index.
                    if (!u.begin99E70 || !u.begin99E70(u.rangeStart, uint16_t(u.rangeEnd - 1))) {
                        schedule(0x100e9290);
                        break;
                    }
                    put(c + 44, 1);
                    c[48] = 1;
                } else if (phase == 1) {
                    if (!u.followupStatus) throw Error("Missing range status");
                    const auto status = u.followupStatus();
                    if (status == 3) break;
                    if (status != 4) {
                        schedule(0x100e9290);
                        break;
                    }
                    u.cursor = int16_t(u.rangeEnd);
                    put(c + 44, 2);
                    c[48] = 1;
                } else if (phase == 2) {
                    if (u.cursor >= limit) {
                        if (!u.finish811F0) throw Error("Missing range completion");
                        u.finish811F0();
                        schedule(0x100e9350);
                    } else {
                        put(c + 44, 0);
                        c[48] = 1;
                    }
                }
                break;
            }
            case 0x100e9350: {
                auto &u = *update13;
                const auto phase = word(c + 40);
                if (phase == 0 && u.requestFinal) {
                    put(c + 44, 1);
                    c[48] = 1;
                } else if (phase == 1 && u.begin98290 && u.begin98290()) {
                    put(c + 44, 2);
                    c[48] = 1;
                } else if (phase <= 2) {
                    if (phase == 2) {
                        if (!u.status9F1B0) throw Error("Missing final request status");
                        if (u.status9F1B0() == 3) break;
                    }
                    schedule(0x100e9290);
                }
                break;
            }
            case 0x100e9290:
                router->pop(13, seq, 0);
                break;
            default:
                throw Error("Unknown network data update callback");
            }
            put(c + 52, word(c + 52) + 1);
            put(c + 56, word(c + 56) + 1);
        }
        stepBaseScene(scene, seq);
    }
    void startNotice(uint8_t *scene,uint8_t *seq,const AppServices &app) {
        // 100C6910. Never convert a missing service provider into a ready state.
        auto *n = app.notice;
        auto *selection = app.selection;
        if (sceneTask || notice || !selection || !selection->gameStatus || !n || !n->tasks ||
            !n->prepare || !n->release || !n->alternate || !n->decode || !n->primitives ||
            !n->render.data || n->render.size < 760)
            throw Error("Incomplete service notice bindings");
        seq[4] = 0;
        sceneTasks = n->tasks;
        sceneLoadFailure = nullptr;
        n->prepare();
        put(n->render.data+736,0xff000000u);
        if (app.overlays) app.overlays->hide();
        if (fadeBlock != emptyId) {
            auto *p = at(fadeBlock);
            put(p+52,10);
            put(p+56,8);
            p[68] = 0;
            put(p+16,0x10077040);
            put(p+24,0);
            p[28] = 1;
        }
        if (app.runtime) app.runtime->coinBlocked = true;
        const bool machine = selection->machineNotice();
        // The second comparison performs a separate live status query.
        if (machine || selection->gameStatus() == 0 || selection->gameStatus() == 2) {
            link(target(find(20)+12),168,target(find(20)+12));
            put(scene+176,machine ? 0x100c66a0 : 0x100c66b0);
        } else if (!router->pop(20,seq,0)) throw Error("Service notice return mailbox full");
        const auto handles = n->primitives();
        for (unsigned i = 0; i < 2; ++i) {
            auto *primitive = scene+100+32*i;
            put(primitive+4,handles[i]);
            put(primitive+12,i ? 4096 : 1024);
            put(primitive+20,i+1);
        }
        put(scene+80,400);
        notice = *n;
        noticeSelection = selection;
        noticeRuntime = app.runtime;
    }
    void stepNotice(uint8_t *scene,uint8_t *seq) {
        // 100C68E0 steps the base loader first, including on the return frame.
        stepBaseScene(scene,seq);
        put(scene+92,word(scene+92)+1);
        auto *cb = scene+168;
        commitVs(cb);
        if (!word(cb+8)) return;
        if (word(cb+8) == 0x100c66b0) {
            if (noticeSelection->machineNotice()) queueVs(cb,0x100c66a0,0);
            else if (noticeSelection->gameStatus() == 3 && !router->pop(20,seq,0))
                throw Error("Service notice resume mailbox full");
        }
        tickVsClock(cb);
    }
    void drawNotice(uint8_t *scene,const OriginalBootText &text,Draw &out) {
        // 100C6770 fades both the dialog and its text on a 150-tick period.
        auto &s = *noticeSelection;
        const auto status = s.gameStatus();
        const auto phase = int(word(scene+52)%150);
        const float alpha = float((std::abs(phase-75)+25)/100.);
        std::memcpy(scene+96,&alpha,4);
        panel = errors.servicePanel(text,s.ownerCode,s.ownerDetail,!s.ownerCode && status != 3,
                                    notice->alternate(),s.mode == 3,alpha,notice->decode,out.labels);
        if (!panel.image.empty()) {
            std::memset(notice->render.data+744,0,16);
            out.sprites.push_back(panel);
        }
        for (unsigned off : {100,132}) put(scene+off+24,word(scene+off+16));
    }
    void enterApplication(const AppServices &app,uint32_t child) {
        if (app.runtime && devicesActive) {
            auto &runtime = *app.runtime;
            auto *coin = at(devices[0]);
            if (child == 4) {
                runtime.gate(coin,true);
            } else if (child == 1 || child == 28) {
                runtime.gate(coin,false);
            } else if (child == 3 || child == 38) {
                runtime.gate(coin,false);
                runtime.resetCoin(coin);
                runtime.shop.testing = true;
                auto *tower = at(devices[2]);
                put(tower+12,0);
                tower[16] = tower[18] = tower[19] = tower[20] = tower[36] = 0;
                auto *reader = at(devices[4]);
                reader[13] = reader[14] = 0;
                reader[15] = 1;
            } else if (child == 32) {
                *at(devices[2],36) = 0;
            }
        }
        app.enter(child);
    }
    void startScene4(Scene4 *flow) {
        if (!flow || !flow->reset || !flow->initializeData || !flow->sound)
            throw Error("Scene 4 services unavailable");
        flow->counterA = flow->counterB = 0;
        flow->reset();
        flow->initializeData();
        if (flow->state == 2) flow->state = 3;
        else flow->flag13 = true;
        flow->flag18 = true;
        flow->sound(std::clamp(flow->volume, 0, 10), true);
        flow4 = flow;
    }
    std::unique_ptr<OriginalPhotoService> photoService;
    uint32_t photoOwner = emptyId;
    std::optional<PhotoWindow> photoWindow;
    void startPhotoWindow() {
        if (photoWindow) throw Error("Duplicate photo window");
        const auto id = create(PhotoWindow::size);
        photoOwner = id;
        initPanelList(id,28);
        for (unsigned field : {60u,84u,108u}) {
            const auto proxy = create(4);
            link(id,field,proxy);
            link(proxy,0,id,field);
        }
        link(id,132,id);
        photoWindow.emplace(AvsArenaSpan{at(id),PhotoWindow::size});
        photoWindow->initialize();
        info.photoWindowTicks = 0;
        info.photoCaptureRequested = false;
    }
    void stopPhotoWindow() {
        if (!photoWindow) return;
        auto *p = at(photoOwner);
        for (unsigned field : {108u,84u,60u}) release(target(p+field));
        dropPanelList(p,28);
        photoWindow.reset();
        release(photoOwner);
        photoOwner = emptyId;
        info.photoCaptureRequested = false;
    }
    SceneOverlays *overlayOwner = nullptr;
    std::function<void()> releaseOverlay;
    Application *creditOwner = nullptr;
    AppServices::AuxiliaryCallback auxiliaryUpdate, auxiliaryDraw, auxiliaryExit;

    void startFade(const BootServices &services) {
        if (!services.createFade || !(fade = services.createFade()))
            throw Error("Screen fade AFP provider unavailable");
        // 1016AB80 -> 10077340 -> 100778D0. The controller is separate
        // from the 40-byte process. Native callbacks replace x86 pointers.
        fadeBlock = create(0x74);
        auto *p = at(fadeBlock);
        p[29] = p[68] = 1;
        put(p+4,0x10077040);
        put(p + 56, 8);
        if (fade->ready())
            throw Error("Expected a fresh screen fade layer");
        for (unsigned i = 0; i < 11; ++i)
            fade->bindMovie(i, 2, "switch_00", -2147483647);
        put(p + 112, 11);
        put(p + 48, 10);
        fade->createLayer(10, 3);
    }
    void updateFade(Application *app) {
        auto *p = at(fadeBlock);
        if (app && app->pendingFadeTicks) {
            put(p+52,app->pendingFadeTicks);
            put(p+56,app->fadeMode);
            put(p+16,app->fadeMode == 4 ? 0x100773a0 : 0x10077490);
            put(p+24,0);
            p[28] = 1;
            p[68] = 0;
            app->pendingFadeTicks = 0;
        }
        if (!p[29]) return;
        // 10008D60 commits the pending method before advancing either clock.
        if (word(p+16)) {
            put(p+8,word(p+4));
            put(p+4,word(p+16));
            put(p+16,0);
            put(p+32,0);
            put(p+40,0);
        }
        if (p[28]) {
            put(p+20,word(p+24));
            put(p+36,0);
            put(p+44,0);
            p[28] = 0;
        }
        if (word(p+4) == 0x10077490) {
            const auto age = word(p+32), duration = word(p+52);
            if (!age) {
                for (unsigned i = 0; i < word(p+112); ++i) {
                    fade->play(i,0);
                    fade->attribute(i,1,false);
                }
            }
            const auto alpha = FadeLayer::opacity(word(p+56),duration,age);
            std::memcpy(p+64,&alpha,sizeof(alpha));
            if (age >= duration) p[68] = 1;
        } else if (word(p+4) == 0x100773a0) {
            if (!word(p+32)) { p[68] = 0; p[69] = 1; }
            if (fade->reveal(word(p+60),word(p+32))) {
                p[68] = p[28] = 1;
                put(p+16,0x10077040);
                put(p+24,0);
            }
        } else if (word(p+4) == 0x10076fa0) {
            if (!word(p+32)) p[68] = p[69] = 0;
            if (fade->cover(word(p+60),word(p+32))) p[68] = 1;
        } else if (!word(p + 32)) {
            for (unsigned i = 0; i < word(p + 112); ++i) {
                fade->play(i, 0.0f);
                fade->attribute(i, 1, false);
            }
            put(p + 56, 8);
            p[68] = 1;
        }
        put(p + 32, word(p + 32) + 1);
        put(p + 36, word(p + 36) + 1);
        info.fadeMode = word(p+56);
        info.fadeOpacity = word(p+4)==0x10077490 ? musicFloat(p+64) : 0.f;
        if (app) {
            app->fadeDone = p[68] != 0;
            app->fadeMode = info.fadeMode;
        }
    }
    // Individual owners survive a dispatcher purge in layer/slot order,
    // including when the parent is removed before its last child.
    std::array<std::unique_ptr<OriginalTestIo>, OriginalTestIo::output - OriginalTestIo::menu + 1>
        io;
    uint32_t callback = 0;
    enum class Pass { update, draw, complete } pass = Pass::update;
    OriginalCabinetInput::Frame lastInput{};
    State info;
    uint32_t dispatcher = 0, access = 0, memory = 0, mail = 0, boot = 0, sequence = 0;
    std::array<uint32_t, 8> layers{};
    std::array<uint32_t, 2> messages{};
    bool closed = false;
    uint32_t create(uint32_t n) {
        auto data = allocate(n);
        if (!data)
            throw Error("Game process allocation failed");
        std::memset(data.get(), 0, n);
        uint32_t id = 0;
        while (id < blocks.size() && blocks[id].data)
            ++id;
        if (id == blocks.size())
            blocks.emplace_back();
        blocks[id] = {std::move(data), n};
        info.bytes += n;
        ++info.allocations;
        return id;
    }
    void release(uint32_t id) {
        auto &b = blocks.at(id);
        if (!b.data)
            throw Error("Retired game process allocation");
        info.bytes -= b.size;
        --info.allocations;
        b = {};
    }
    uint8_t *at(uint32_t id, uint32_t offset = 0) const {
        const auto &b = blocks.at(id);
        if (offset >= b.size)
            throw Error("Invalid process record offset");
        return b.data.get() + offset;
    }
    View view(uint32_t id) const {
        const auto &b = blocks.at(id);
        return {b.data.get(), b.size};
    }
    // One-based allocation number in the upper half and a byte offset in
    // the lower half. End iterators are allowed, dereferences are checked.
    void link(uint32_t from, uint32_t field, uint32_t to, uint32_t offset = 0) {
        if (field + 4 > blocks.at(from).size || to >= 65535 || offset > blocks.at(to).size ||
            offset > 65535)
            throw Error("Invalid process binding");
        put(at(from, field), ((to + 1) << 16) | offset);
    }
    uint32_t vector(uint32_t owner, uint32_t field, uint32_t stride) {
        const auto v = create(24);
        link(owner, field, v);
        const auto proxy = create(4);
        link(v, 0, proxy);
        link(proxy, 0, v);
        const auto data = create(16 * stride);
        link(v, 12, data);
        link(v, 16, data, 16 * stride);
        link(v, 20, data, 16 * stride);
        for (uint32_t j = 0; j < 16; ++j)
            put(at(data, j * stride + (stride == 12 ? 4 : 0)), emptyId);
        return data;
    }
    void construct(const Before &before) {
        dispatcher = create(20);
        put(at(dispatcher), 0x10293db0);
        const auto list = create(8);
        put(at(list), 0x10293db8);
        put(at(list, 4), 0x1036c438);
        link(dispatcher, 4, list);
        if (before)
            before(Part::access);
        access = create(48);
        put(at(access), 0x10293dc0);
        link(dispatcher, 8, access);
        for (uint32_t i = 0; i < 8; ++i) {
            layers[i] = vector(access, 4 + i * 4, 16);
            ++info.layers;
            info.slots += 16;
        }
        memory = create(4);
        put(at(memory), 0x10293de8);
        link(dispatcher, 12, memory);
        if (before)
            before(Part::mail);
        mail = create(16);
        put(at(mail), 0x10293dc8);
        link(dispatcher, 16, mail);
        for (uint32_t i = 0; i < 2; ++i) {
            const auto box = create(8);
            put(at(box), 0x10293de0);
            link(mail, 4 + i * 4, box);
            messages[i] = vector(box, 4, 12);
            ++info.mailboxes;
            info.messages += 16;
        }
        router = std::make_unique<OriginalProcessMail>(at(messages[0]), at(messages[1]));
    }
    uint8_t *find(uint32_t id, bool select = false) const {
        for (uint32_t i = 0; i < info.layers; ++i)
            for (uint32_t j = 0; j < 16; ++j) {
                auto *row = at(layers[i], 16 * j);
                if (word(row + 4) && word(row) == id) {
                    if (select) {
                        put(at(access, 40), j);
                        *at(access, 44) = uint8_t(i);
                    }
                    return row;
                }
            }
        if (select) {
            put(at(access, 40), 16);
            *at(access, 44) = 8;
        }
        return nullptr;
    }
    uint32_t createScene(uint32_t size, uint32_t tag) {
        // 100685C0: the original tags are data, never callable pointers.
        const auto owner = create(size);
        auto *p = at(owner);
        put(p, tag);
        put(p + 4, 0x10293e40);
        put(p + 8, 0x10293e20);
        const auto sequenceId = create(20);
        link(owner, 40, sequenceId);
        auto *seq = at(sequenceId);
        put(seq, 0x5345514d);
        seq[4] = 1;
        for (int j : {8, 12, 16})
            put(seq + j, emptyId);
        return owner;
    }
    static uint32_t target(const uint8_t *field) {
        const auto token = word(field);
        if (!token || (token & 65535))
            throw Error("Invalid game process reference");
        return (token >> 16) - 1;
    }
    static bool hasSequence(uint32_t id) {
        // Auxiliary owners 70..74 are not CProcessScene records.
        return id < 70 || id > 74;
    }
    void createBoot() {
        boot = createScene(0x308, 0x10290824);
        auto *p = at(boot);
        sequence = target(p + 40);
        auto *panel = p + 60;
        component(panel, 0x102926b4);
        for (unsigned i = 0; i < 3; ++i) {
            // 10075BC0 runs after 10188060 has set 1249F238 to white.
            auto *row = panel + 24 + 196 * i;
            put(row, 2);
            put(row + 144, 0x3f800000);
            put(row + 148, 0x3f800000);
            white(row + 152);
            row[194] = 1;
        }
        auto *progress = p + 684;
        component(progress, 0x1028f0b4);
        put(progress + 24, 0x3f800000);
        put(progress + 28, 0x1018a0ec);
        put(progress + 60, 0x1018a094);
    }
    bool admit(uint32_t id, const Before &before) {
        auto row = std::find_if(table.rows.begin(), table.rows.end(),
                                [&](const auto &r) { return r.id == id || r.id == emptyId; });
        if (row == table.rows.end() || row->id == emptyId || find(id, true))
            return false;
        const auto level = uint8_t(row->level);
        if (level >= layers.size())
            throw Error("Process layer outside native access table");
        uint32_t scene;
        if (!id && row->factory == OriginalProcessTable::bootFactory) {
            if (before)
                before(Part::bootScene);
            createBoot();
            scene = boot;
        } else if (level == 4 && ((id == 7 && row->factory == 0x10001600) ||
                   (id == 8 && row->factory == 0x10001680))) {
            scene = createScene(56,id == 7 ? 0x1028cfb4 : 0x1028d01c);
        } else if (level == 4 && id == 25 && row->factory == 0x100019e0) {
            scene = createScene(0x220,0x1029090c);
            createMusicSelect(scene);
        } else if (level == 4 && id == 31 && row->factory == 0x10001e90) {
            scene = createScene(232,0x102921a4);
            *at(scene,121) = 1;
            initPanelList(scene,144);
        } else if (level == 4 && id == 26 && row->factory == 0x10001bd0) {
            // 100C1290 constructs the 72-byte callback and component list
            // before its three result panel owners are assigned.
            scene = createScene(0x190,0x10291f24);
            auto *p = at(scene);
            p[72+49] = 1;
            initPanelList(scene,144);
            put(p+364,8);
            put(p+368,UINT32_MAX);
            put(p+372,UINT32_MAX);
        } else if (level == 4 && id == 37 && row->factory == 0x10002130) {
            scene = createScene(0x4c,0x10290a34);
        } else if (level == 4 && id == 35 && row->factory == 0x10002050) {
            // 100B6A70 constructs two callback owners and a component list.
            scene = createScene(0x1b8,0x10292324);
            auto *p = at(scene);
            p[72+49] = p[144+49] = 1;
            initPanelList(scene,216);
            for (unsigned field : {392,396,400}) put(p+field,UINT32_MAX);
            put(p+404,3);
            put(p+408,3);
            p[419] = p[420] = 1;
        } else if (level == 4 && ((id == 23 && row->factory == 0x10001900) ||
                   (id == 24 && row->factory == 0x10001970))) {
            scene = createScene(id == 23 ? 0x138 : 0xd8,id == 23 ? 0x102922a4 : 0x10292424);
            *at(scene,0x79) = 1;
            initPanelList(scene,id == 23 ? 0x98 : 0x90);
            if (id == 23) {
                put(at(scene,0x128),UINT32_MAX);
                *at(scene,0x130) = 1;
            }
        } else if (id == 27 && level == 4 && row->factory == 0x10001c40) {
            scene = createScene(0x50,0x10292124);
        } else if (id == 22 && level == 4 && row->factory == 0x100032b0) {
            scene = createScene(0x58,0x102920a4);
        } else if (id == 32 && level == 4 && row->factory == 0x10001f00) {
            scene = createScene(0x440,0x10292024);
            auto *p = at(scene);
            p[121] = 1;
            put(p+0x90,0x1028ed94);
            auto *panel = p+0x12c;
            put(panel,0x1028f13c);
            panel[12] = panel[13] = panel[49] = 1;
            put(panel+0x44,0x1028d6b4);
            put(panel+0x64,0x1028d6b4);
            panel[0x29e] = panel[0x29f] = 1;
        } else if (id == 16 && level == 4 && row->factory == 0x10003240) {
            scene = createScene(192, 0x10291ea4);
            *at(scene,121) = 1;
        } else if (id == 15 && level == 4 && row->factory == 0x10001af0) {
            scene = createScene(160, 0x10291d24);
            *at(scene,121) = 1;
        } else if (id == 14 && level == 4 && row->factory == 0x10001a50) {
            scene = createScene(92, 0x10291da4);
            link(scene, 80, scene, 72);
        } else if (id == 20 && level == 4 && row->factory == 0x100034d0) {
            scene = createScene(240,0x1028d42c);
            auto *progress = at(scene,72);
            component(progress,0x1028f0b4);
            put(progress+24,0x3f800000);
            put(progress+28,0x1018a0ec);
            put(progress+60,0x1018a094);
            *at(scene,217) = 1;
        } else if (id == 13 && level == 4 && row->factory == 0x10001310) {
            // 10001250 clears the embedded 4096-byte workspace.
            scene = createScene(0x1098, 0x1028cdb4);
            *at(scene, 0x1081) = 1;
        } else if (id == 4 && level == 4 && row->factory == 0x10001580) {
            scene = createScene(56, 0x1028cf54);
        } else if (id == 2 && level == 4 && row->factory == 0x10001380) {
            scene = createScene(64, 0x10290774);
        } else if (id >= 70 && id <= 74) {
            // These factories own no sequence at +40, including the larger
            // photo controller whose callback state occupies that region.
            struct Owner { uint32_t factory, tag, bytes, layer; };
            static constexpr Owner owners[] = {
                {0x100035d0, 0x1028d4a8, 44, 6}, {0x100036d0, 0x1028d520, 40, 6},
                {0x10003610, 0x1028d4d0, 40, 6}, {0x10003650, 0x1028d4f8, 40, 6},
                {0x10003690, 0x10294630, 128, 7}
            };
            const auto &owner = owners[id - 70];
            if (row->factory != owner.factory || level != owner.layer)
                throw Error("Unexpected application auxiliary registration");
            scene = create(owner.bytes);
            if (id == 74) *at(scene, 89) = 1;
            put(at(scene), owner.tag);
            put(at(scene, 4), 0x10293e40);
            put(at(scene, 8), 0x10293e20);
        } else if (id == OriginalTestFlow::id && level == 4 && testFlow &&
                   row->factory == OriginalProcessTable::testFlowFactory) {
            scene = createScene(56, 0x1028ce34);
        } else if (id == OriginalTestMain::processId && level == 4 && testFlow &&
                   row->factory == OriginalProcessTable::mainTestFactory) {
            scene = createScene(304, 0x10291204);
            testPage = testFlow->createMain();
        } else if (id == OriginalTestNetwork::id && level == 4 && testFlow && testPage &&
                   !testNetwork && row->factory == OriginalTestNetwork::factory) {
            auto &b = testFlow->bindings();
            if (!b.content || !b.content->network) throw Error("Missing TEST Network table");
            // The editable name is borrowed by scene 50. Only scene 48's
            // confirmed save can publish changes to cabinet storage.
            b.network.shopName = b.content->shopName ? &shopNameEdit : nullptr;
            b.network.networkCheck = bool(b.content->networkCheck);
            b.networkCheck.regionSetting = b.network.regionSetting;
            b.networkCheck.refresh = b.network.refresh;
            scene = createScene(OriginalTestNetwork::sceneSize, OriginalTestNetwork::tag);
            testNetwork = std::make_unique<OriginalTestNetwork>(*b.content->network, testPage->controls(),
                testPage->cabinetRecord(), b.network);
        } else if (id == OriginalTestNetworkCheck::id && level == 4 && testNetwork &&
                   !testNetworkCheck && row->factory == OriginalTestNetworkCheck::factory) {
            auto &b = testFlow->bindings();
            if (!b.content->networkCheck) throw Error("Missing NETWORK CHECK table");
            scene = createScene(OriginalTestNetworkCheck::sceneSize, OriginalTestNetworkCheck::tag);
            testNetworkCheck = std::make_unique<OriginalTestNetworkCheck>(*b.content->networkCheck,
                                                                           b.networkCheck);
        } else if (id == OriginalTestShopName::id && level == 4 && testNetwork &&
                   !testShopName && row->factory == OriginalTestShopName::factory) {
            auto &b = testFlow->bindings();
            if (!b.content->shopName || !b.network.shopName) throw Error("Missing SHOP NAME table");
            scene = createScene(OriginalTestShopName::sceneSize, OriginalTestShopName::tag);
            testShopName = std::make_unique<OriginalTestShopName>(*b.content->shopName,
                                                               testPage->controls(),shopNameEdit);
        } else if (id == OriginalTestGame::id && level == 4 && testFlow && testPage &&
                   !testGame && row->factory == OriginalTestGame::factory) {
            auto &b = testFlow->bindings();
            if (!b.content) throw Error("Missing TEST game table");
            scene = createScene(OriginalTestGame::sceneSize, OriginalTestGame::tag);
            testGame = std::make_unique<OriginalTestGame>(*b.content,testPage->controls(),
                testPage->cabinetRecord(),b.game);
        } else if (id == OriginalTestBookkeeping::id && level == 4 && testFlow && testPage &&
                   !testBookkeeping && row->factory == OriginalTestBookkeeping::factory) {
            auto &b = testFlow->bindings();
            if (!b.content || !b.content->bookkeeping) throw Error("Missing BOOKKEEPING table");
            scene = createScene(OriginalTestBookkeeping::sceneSize, OriginalTestBookkeeping::tag);
            testBookkeeping = std::make_unique<OriginalTestBookkeeping>(*b.content->bookkeeping,
                testPage->controls(),testPage->cabinetRecord(),b.bookkeeping);
        } else if (id == OriginalTestClock::id && level == 4 && testFlow && testPage &&
                   !testClock && row->factory == OriginalTestClock::factory) {
            auto &b = testFlow->bindings();
            if (!b.content || !b.content->clock) throw Error("Missing TEST Clock table");
            scene = createScene(OriginalTestClock::sceneSize, OriginalTestClock::tag);
            testClock = std::make_unique<OriginalTestClock>(*b.content->clock, testPage->controls(),
                testPage->cabinetRecord(), b.clock);
        } else if (id == OriginalTestSystemInfo::id && level == 4 && testFlow && testPage &&
                   !testSystemInfo && row->factory == OriginalTestSystemInfo::factory) {
            auto &b = testFlow->bindings();
            if (!b.content || !b.content->systemInfo) throw Error("Missing TEST SystemInfo table");
            scene = createScene(OriginalTestSystemInfo::sceneSize, OriginalTestSystemInfo::tag);
            testSystemInfo = std::make_unique<OriginalTestSystemInfo>(*b.content->systemInfo, testPage->controls(),
                testPage->cabinetRecord(), b.systemInfo);
        } else if (id == OriginalTestSound::id && level == 4 && testFlow && testPage &&
                   !testSound && row->factory == OriginalTestSound::factory) {
            scene = createScene(OriginalTestSound::sceneSize, OriginalTestSound::tag);
            testSound = testFlow->createSound(*testPage);
        } else if (const auto *factory = OriginalTestIo::lookup(id);
                   factory && level == 4 && testPage && row->factory == factory->address &&
                   (id == OriginalTestIo::menu || io.front())) {
            scene = createScene(factory->size, factory->tag);
            io[id - OriginalTestIo::menu] = std::make_unique<OriginalTestIo>(*testPage);
        } else if (level == 4 && testFlow && testPage && !displayCheck &&
                   ((id == OriginalTestDisplay::touchPanel && io.front() && row->factory == OriginalProcessTable::touchFactory) ||
                    (id == OriginalTestDisplay::screen && row->factory == OriginalProcessTable::screenFactory) ||
                    (id == OriginalTestDisplay::color && row->factory == OriginalProcessTable::colorFactory))) {
            const bool color = id == OriginalTestDisplay::color;
            const bool touch = id == OriginalTestDisplay::touchPanel;
            scene = createScene(touch ? 232 : color ? 192 : 160, touch ? 0x10291184 : color ? 0x1028d32c : 0x1028d2ac);
            put(at(scene, touch ? 160 : 128), 0x1018a0ec);
            if (touch) put(at(scene, 192), 0x1018a16c);
            if (color)
                put(at(scene, 160), 0x1018a16c);
            displayCheck = testFlow->createDisplay(id);
        } else {
            throw Error("Unbound game process factory for ID " + std::to_string(id));
        }
        if (before)
            before(Part::bind);
        // 1006A1A0 binds memory, mail, dispatcher, then inserts into the first
        // free entry. 10069340 sets state 1, 10069220 writes the flag byte.
        link(scene, 28, memory);
        link(scene, 32, mail);
        link(scene, 36, dispatcher);
        const auto layer = layers[level];
        uint32_t slot = 0;
        while (slot < 16 && word(at(layer, 16 * slot + 4)))
            ++slot;
        if (slot == 16) {
            if (id == OriginalTestNetwork::id) testNetwork.reset();
            if (id == OriginalTestNetworkCheck::id) testNetworkCheck.reset();
            if (id == OriginalTestShopName::id) testShopName.reset();
            if (id == OriginalTestBookkeeping::id) testBookkeeping.reset();
            if (id == OriginalTestClock::id) testClock.reset();
            if (id == OriginalTestGame::id) testGame.reset();
            if (id == OriginalTestSystemInfo::id) testSystemInfo.reset();
            if (id == OriginalTestSound::id) testSound.reset();
            if (OriginalTestIo::lookup(id))
                io[id - OriginalTestIo::menu].reset();
            if (id == OriginalTestDisplay::touchPanel || id == OriginalTestDisplay::screen || id == OriginalTestDisplay::color)
                displayCheck.reset();
            if (id == OriginalTestMain::processId)
                testPage.reset();
            if (hasSequence(id))
                release(target(at(scene, 40)));
            release(scene);
            return false;
        }
        auto *entry = at(layer, 16 * slot);
        put(entry, id);
        put(entry + 4, 1);
        link(layer, 16 * slot + 12, scene);
        if (find(id) != entry)
            throw Error("Lost game process registration");
        put(at(access, 40), slot);
        *at(access, 44) = level;
        entry[8] = 3;
        put(at(scene, 12), id);
        *at(scene, 16) = level;
        put(at(scene, 20), word(entry + 4));
        link(scene, 24, dispatcher);
        if (!id) {
            info.bootLayer = level;
            info.bootSlot = slot;
            info.bootFlags = entry[8];
            info.admitted = true;
        }
        ++info.active;
        return true;
    }
    void endPass() {
        put(at(access, 40), 0);
        *at(access, 44) = 8;
    }
    void initializeBoot(const BootServices &services) {
        if (!services.startUpdate || !services.resetDeadline || !services.createPrimitives)
            throw Error("Boot scene services unavailable");
        callback = create(72);
        link(boot, 44, callback);
        link(callback, 0, boot);
        put(at(callback, 8), 0x100eb320);
        *at(callback, 49) = 1;
        info.callbackBound = true;
        for (uint32_t i = 0; i < checks.size(); ++i)
            checks[i].id = int32_t(i);
        services.startUpdate();
        services.resetDeadline(3);
        services.resetDeadline(4);
        // 10136E40 creates the two primitives before hiding the progress
        // component. Its internal counter still advances on every update.
        const auto handles = services.createPrimitives();
        auto *progress = at(boot, 684);
        for (unsigned i = 0; i < 2; ++i) {
            if (!handles[i])
                throw Error("Invalid update primitive layer");
            auto *prim = progress + 28 + i * 32;
            put(prim + 4, handles[i]);
            put(prim + 12, i ? 4096 : 1024);
            put(prim + 20, i + 1); // indexed primitive storage on the BM2D owner
        }
        put(progress + 8, 400);
        progress[12] = 0;
    }
    bool stepBoot(const BootServices &services) {
        if (!info.callbackBound || (info.deviceTaskRequested && !services.startDevice))
            throw Error("Boot scene callback disabled");
        auto *progress = at(boot, 684);
        put(progress + 20, ++info.progressTicks);
        // 1000DEC0 consumes the pending substate before invoking 100EB320.
        auto *cb = at(callback);
        if (word(cb + 32)) {
            put(cb + 16, word(cb + 8));
            put(cb + 20, word(cb + 12));
            put(cb + 8, word(cb + 32));
            put(cb + 12, word(cb + 36));
            put(cb + 32, 0);
            put(cb + 36, 0);
            put(cb + 52, 0);
            put(cb + 60, 0);
        }
        if (cb[48]) {
            put(cb + 40, word(cb + 44));
            cb[48] = 0;
            put(cb + 56, 0);
            put(cb + 64, 0);
        }
        info.step = word(cb + 40);
        info.stepTicks = word(cb + 56);
        if (!cb[49] || word(cb + 12))
            throw Error("Invalid active boot handler");
        auto queue = [&](uint32_t step) {
            put(cb + 44, step);
            cb[48] = 1;
        };
        auto fail = [&] {
            queue(0);
            put(cb + 32, 0x100eac50);
            put(cb + 36, 0);
        };
        if (word(cb + 8) == 0x100eb320) {
            switch (info.step) {
            case 0:
                if (info.stepTicks > 3)
                    queue(1);
                break;
            case 1:
                info.deviceTaskRequested = true;
                if (!services.startDevice)
                    return false;
                if (services.startDevice())
                    queue(2);
                else
                    fail();
                break;
            case 2:
                // 102AEB94 clears only at the end of the join pass. It is
                // consumed by this switch on the *following* update.
                if (info.device.joined)
                    queue(4);
                break;
            case 4:
                if (info.stepTicks > 60)
                    queue(3);
                break;
            case 3:
                // 100EB399 queues replacement only after the join and delay.
                if (info.device.workerError)
                    fail();
                else
                    router->replace(0, at(sequence), info.currentScene, 2, 0);
                break;
            default:
                throw Error("Unexpected boot substate");
            }
            if (info.deviceTaskRequested) {
                if (!services.collectDevice)
                    throw Error("Device task owner missing");
                info.device = services.collectDevice();
                if (info.device.failed)
                    throw Error("Device task interrupted during startup");
                checks[0].status = info.device.status;
                checks[0].detail = info.device.detail;
                checks[1].status = info.device.securityStatus;
                checks[1].detail = info.device.securityDetail;
                checks[2].status = info.device.backupStatus;
                checks[2].detail = info.device.backupDetail;
                checks[3].status = info.device.gameDataStatus;
                checks[3].detail = info.device.gameDataDetail;
                checks[4].status = info.device.cardStatus;
                checks[4].detail = info.device.cardDetail;
                checks[5].status = info.device.lampStatus;
                checks[5].detail = info.device.lampDetail;
                checks[6].status = info.device.networkStatus;
                checks[6].detail = info.device.networkDetail;
            }
        } else if (word(cb + 8) == 0x100eac50) {
            info.errorHandler = true;
            bootError.mode3 = services.regionSetting == 3;
            if (!info.step) {
                auto row = std::find_if(checks.begin(), checks.end(),
                                        [](const auto &r) { return r.status == 3; });
                if (row != checks.end() && row->id >= 2) {
                    // 100EAC50 selects the first failed check. GAME DATA INITIALIZE
                    // (id 3) has no dialog and does not fall through to later checks.
                    switch (row->id) {
                    case 2: info.errorNumber = 4; break;
                    case 4: info.errorNumber = 5; break;
                    case 5: info.errorNumber = 6; break;
                    case 6:
                        info.errorNumber = serviceErrorRow(info.device.networkCode);
                        if (info.device.networkCode == 2014) progress[12] = 1; // 100EADE7
                        break;
                    default: info.errorNumber = 0; break;
                    }
                    if (info.errorNumber) {
                        bootError.decode = services.bootErrorDecode;
                        bootError.alternate = services.bootErrorAlternate;
                    }
                } else if (row != checks.end()) {
                    if (row->id == 0 && services.showUsbError) services.showUsbError(errors);
                    else if (row->id == 1 && services.showSecurityError) services.showSecurityError(errors);
                    else throw Error("Unsupported boot check error");
                    info.errorNumber = word(errors.image().data() + 24);
                }
                queue(1);
            } else if (info.step == 1) {
                // 100EAC8B consumes fresh driver edges. Only the original
                // per-error table may authorize the +36 scene request.
                info.errorPressed = services.pressed;
                if (services.controlTable)
                    info.errorRoute = services.controlTable->errorRoute(
                        info.errorNumber, services.regionSetting, info.errorPressed);
                if (info.errorRoute != OriginalControlTable::Route::none) {
                    router->replace(0, at(sequence), info.currentScene, 2, 0);
                    if (info.errorRoute == OriginalControlTable::Route::test) {
                        info.testRequested = true;
                        if (services.app.selection)
                            services.app.selection->startupTest = true; // 100EACEE
                    }
                }
                info.waitingForInput = info.errorRoute == OriginalControlTable::Route::none;
            } else
                throw Error("Unexpected boot error substate");
        } else
            throw Error("Unsupported boot handler");
        ++info.sceneUpdates;
        info.handlerTicks = word(cb + 52) + 1;
        put(cb + 52, info.handlerTicks);
        put(cb + 56, ++info.stepTicks);
        return true;
    }
    static std::string versionText(const OriginalEntryIdentity &identity) {
        const auto &id = identity.bytes;
        std::string version;
        for (unsigned pos : {0, 4, 6, 8, 10}) {
            if (pos)
                version += ':';
            const auto end = std::find(id.begin() + pos, id.end(), uint8_t(0));
            if (end == id.end())
                throw Error("Unterminated software identity");
            version.append(id.begin() + pos, end);
        }
        if (version.size() > 20)
            throw Error("Game version label too long");
        return version;
    }
    std::vector<BootLabel> drawBoot(const OriginalBootText &text,
                                    const OriginalEntryIdentity &identity) {
        const auto version = versionText(identity);
        constexpr std::array<uint32_t, 8> colors{0xffffffff, 0xff00ff00, 0xffffff00, 0xffff0000,
                                                 0xffffff00, 0xffffff00, 0xffffff00, 0xffffff00};
        std::vector<BootLabel> lines{{35, 35, 0xffffffff, version},
                                     {49, 57, 0xffffffff, text.title}};
        int y = 85;
        for (const auto &row : checks) {
            auto status = std::clamp(row.status, 0, 7);
            auto label = text.status[status];
            if (row.status == 2)
                label += text.animation[(word(at(boot, 48)) / 16) % 6];
            auto caption = text.captions[std::clamp(row.id, 0, 6)];
            if (row.id == 0 && info.device.nativeInput) caption = "iPad I/O";
            if (row.id == 4 && info.device.cardPanel) caption = "iPad CARD INPUT";
            if (row.id == 5 && info.device.lampPreview) caption = "iPad LAMP PREVIEW";
            lines.push_back({56, y, 0xffffffff, std::move(caption)});
            lines.push_back({269, y, 0xffffffff, text.separator});
            lines.push_back({276, y, colors[status], std::move(label)});
            auto end = std::find(row.message.begin(), row.message.end(), '\0');
            lines.push_back({339, y, colors[status], std::string(row.message.begin(), end)});
            y += 21;
        }
        put(at(boot, 48), ++info.sceneDraws);
        panel = {};
        if (info.errorHandler) {
            if (info.errorNumber >= 7)
                panel = errors.servicePanel(text,info.device.networkCode,info.device.networkDetail,false,
                                            bootError.alternate,bootError.mode3,1.f,bootError.decode,lines);
            else if (info.errorNumber >= 4)
                panel = errors.devicePanel(text,info.errorNumber,bootError.alternate,bootError.decode,lines);
            else if (info.errorNumber)
                panel = errors.draw(info.errorNumber == 2 ? text.security : text.usb, lines);
            if (!panel.image.empty())
                ++info.dialogDraws;
        }
        // 10136FD0 also publishes empty spans when 2014 shows the component
        // but there is no download owner at 12477E64 to supply progress.
        auto *progress = at(boot, 684);
        if (progress[12] && info.device.networkCode != 2014)
            throw Error("Update progress rendering not bound");
        for (unsigned offset : {28, 60})
            std::memcpy(progress + offset + 24, progress + offset + 16, 8);
        return lines;
    }
    // 10069090: selection is in layer/slot order. Admission and removal
    // happen only after the third walk, never in a running scene callback.
    template <typename F> bool walk(bool publish, F visit) {
        for (uint32_t layer = 0; layer < info.layers; ++layer) {
            for (uint32_t slot = 0; slot < 16; ++slot) {
                auto *row = at(layers[layer], slot * 16);
                const auto state = word(row + 4);
                if (!state)
                    continue;
                put(at(access, 40), slot);
                *at(access, 44) = uint8_t(layer);
                auto *scene = at(target(row + 12));
                if (publish) {
                    put(scene + 12, word(row));
                    scene[16] = uint8_t(layer);
                    put(scene + 20, state);
                    put(at(mail, 12), word(row));
                }
                if (!visit(row, scene, state))
                    return false;
            }
        }
        endPass();
        return true;
    }
    void initialize(uint32_t id, uint8_t *scene, uint8_t *seq, const BootServices &services) {
        // 100684A0 consumes exactly one addressed message. Only replacement
        // and push payloads establish the three sequence links.
        if (seq) {
            if (auto *m = router->receive(id); m && (m->mode == 1 || m->mode == 2)) {
                put(seq + 8, m->parent);
                put(seq + 12, m->child);
                put(seq + 16, m->previous);
            }
        }
        if (seq) {
            info.previousScene = info.currentScene;
            info.currentScene = id;
        }
        switch (id) {
        case 0:
            initializeBoot(services);
            break;
        case 7: case 8: {
            auto *s = services.app.postCaution;
            if (!s || battleServices || !s->beginBattle || !s->beforeBattleScene ||
                !s->nextBattleScene || (id == 7 && !s->endLocalBattle))
                throw Error("Missing battle flow services");
            s->beginBattle(id == 7);
            battleServices = s;
            put(scene+44,0);
            break;
        }
        case 23: case 24: case 25: case 26: case 27: case 31: case 35: case 37:
            startFollowing(id,scene,seq,services.app);
            break;
        case 22:
            startCaution(scene,seq,services.app);
            break;
        case 32: {
            auto *card = services.app.cardEntry;
            if (sceneTask || !card || !card->tasks || !card->timing || !card->milliseconds ||
                !card->configureCoin || !card->load || !card->release)
                throw Error("Card entry services unavailable");
            seq[4] = 0;
            guestButton = {};
            card->bypassed = false;
            card->timing(5,140.0);
            card->configureCoin(uint32_t(card->milliseconds()/1000));
            sceneTasks = card->tasks;
            cardEntry = card;
            interruptCard = card->release;
            sceneLoadFailure = nullptr;
            break;
        }
        case 16:
            if (overlayOwner) overlayOwner->hide();
            if (sceneTask || !services.app.title || !services.app.title->tasks ||
                !services.app.title->load || !services.app.title->bind || !services.app.title->release)
                throw Error("Title services unavailable");
            startButton = {};
            title = services.app.title;
            activeLogo = services.app.runtime ? services.app.logo : nullptr;
            titleLoad = title->load;
            interruptTitle = title->release;
            titleLoaded = false;
            sceneLoadFailure = nullptr;
            sceneTasks = title->tasks;
            seq[4] = 0;
            break;
        case 15: {
            const auto &app = services.app;
            auto *l = app.license;
            if (!l || !app.logo || !app.selection || !flow4 || !l->checkA5DF0 ||
                !app.logo->tasks || !app.logo->prepare || !app.logo->fade || !app.logo->exit ||
                !app.logo->checkA5EF0 || !app.logo->checkA5FF0 || !app.logo->advanceServices ||
                !app.logo->timeState || !flow4->checkA5E60 || (!l->skip && !l->load))
                throw Error("License scene services unavailable");
            seq[4] = 0;
            logo = app.logo;
            logoSelection = app.selection;
            sceneTasks = logo->tasks;
            if (!l->skip) {
                licensePages = l->load();
                scene[152] = !licensePages.empty();
                if (scene[152]) put(scene+144, uint32_t(licensePages.size()-1));
            }
            logo->prepare();
            const auto time = logo->timeState();
            if (time != 2 && time != 3 && (logoSelection->mode != 3 || logoSelection->cabinet248 == 1)
                && !logoSelection->ownerState.value_or(0) && !l->checkA5DF0()) {
                if (flow4->state == 2) flow4->state = 3;
                else flow4->flag13 = true;
                flow4->flag18 = true;
            }
            put(scene+72, word(find(id)+12));
            put(scene+80, 0x100c7cf0);
            break;
        }
        case 14:
            startLogo(scene, seq, services.app);
            break;
        case 20:
            startNotice(scene,seq,services.app);
            break;
        case 13: {
            // 100EA210 binds a member callback before base scene setup.
            if (!services.app.selection)
                throw Error("Network data update selection state unavailable");
            std::memset(scene + 0x48, 0, 0x1094 - 0x48);
            put(scene + 0x1050, word(find(id) + 12));
            put(scene + 0x1058, 0x100ea100);
            scene[0x1081] = 1;
            auto *binding = services.app.networkUpdate;
            if (!binding || !binding->render.data || binding->render.size < 760 ||
                !binding->milliseconds || !binding->tasks || !binding->exit)
                throw Error("Network data update services unavailable");
            sceneTasks = binding->tasks;
            update13 = binding;
            selection13 = services.app.selection;
            seq[4] = 0;
            selection13->testEnabled = false;
            break;
        }
        case 4:
            startScene4(services.app.scene4);
            put(scene + 44, 0);
            break;
        case 2:
            // 100EDBE0 posts bare creation requests between service phases.
            if (!services.app.prepare || !services.app.configure)
                throw Error("Application startup services unavailable");
            services.app.prepare();
            startTouch(services.app.calibration);
            try { startDevices(); }
            catch (...) { releaseTouch(); throw; }
            if (services.app.runtime) services.app.runtime->resetCoin(at(devices[0]));
            for (uint32_t child = 70; child <= 74; ++child)
                router->outgoing.append({2, child, 0});
            services.app.configure();
            auxiliaryUpdate = services.app.auxiliaryUpdate;
            auxiliaryDraw = services.app.auxiliaryDraw;
            auxiliaryExit = services.app.auxiliaryExit;
            break;
        case 70:
            creditOwner = services.app.runtime;
            if (creditOwner) creditOwner->creditMode = 2;
            // 101681F0 updates the credit mode and activates the 44-byte owner.
            put(scene + 40, 1);
            break;
        case 71:
        case 73:
        case 74:
            if (!services.app.auxiliaryInit)
                throw Error("Application auxiliary init provider unavailable for ID " + std::to_string(id));
            services.app.auxiliaryInit(id, scene, id == 74 ? 128 : 40);
            break;
        case OriginalTestFlow::id:
            testFlow->enter(scene);
            if (photoWindow) *at(photoOwner,12) = 0; // 100EBD2F -> 10166CC0
            if (overlayOwner) overlayOwner->hide();
            info.testActive = true;
            break;
        case OriginalTestMain::processId:
            testPage->initialize(testFlow->gates());
            break;
        case OriginalTestSystemInfo::id:
            testSystemInfo->initialize(scene,nullptr);
            break;
        case OriginalTestNetworkCheck::id: {
            const auto owner = target(find(id)+12);
            const auto handler = create(OriginalTestNetworkCheck::callbackSize);
            link(owner,544,handler);
            link(handler,0,owner);
            testNetworkCheck->initialize(scene,at(handler));
            break;
        }
        case OriginalTestShopName::id: {
            const auto owner = target(find(id)+12);
            const auto handler = create(OriginalTestShopName::callbackSize);
            link(owner,996,handler);
            link(handler,0,owner);
            testShopName->initialize(scene,at(handler));
            break;
        }
        case OriginalTestNetwork::id: {
            const auto owner = target(find(id)+12);
            const auto handler = create(OriginalTestNetwork::callbackSize);
            link(owner,192,handler);
            link(handler,0,owner);
            testNetwork->initialize(scene,at(handler));
            break;
        }
        case OriginalTestGame::id: {
            const auto owner = target(find(id)+12);
            const auto handler = create(OriginalTestGame::callbackSize);
            link(owner,224,handler);
            link(handler,0,owner);
            testGame->initialize(scene,at(handler));
            break;
        }
        case OriginalTestBookkeeping::id: {
            const auto owner = target(find(id)+12);
            // 100DC970 embeds the update and draw callbacks in the owner.
            link(owner,128,owner);
            link(owner,200,owner);
            testBookkeeping->initialize(scene);
            break;
        }
        case OriginalTestClock::id: {
            const auto owner = target(find(id)+12);
            const auto handler = create(OriginalTestClock::callbackSize);
            link(owner,128,handler);
            link(handler,0,owner);
            testClock->initialize(scene,at(handler));
            break;
        }
        case OriginalTestSound::id: {
            const auto owner = target(find(id)+12);
            const auto handler = create(OriginalTestSound::callbackSize);
            link(owner,152,handler);
            link(handler,0,owner);
            testSound->initialize(scene,at(handler));
            break;
        }
        case OriginalTestIo::menu:
        case OriginalTestIo::input:
        case OriginalTestIo::lamp:
        case OriginalTestIo::output:
            io[id - OriginalTestIo::menu]->initialize(id, scene, info);
            break;
        case OriginalTestDisplay::touchPanel:
        case OriginalTestDisplay::screen:
        case OriginalTestDisplay::color:
            displayCheck->initialize();
            if (id == OriginalTestDisplay::touchPanel) {
                info.ioPage = id;
                info.physicalIoUnavailable = true;
                put(scene + 152, UINT32_MAX);
                put(scene + 172, 1024);
                put(scene + 204, 1024);
                put(scene + 228, 1);
            } else put(scene + 140, 1024);
            if (id == OriginalTestDisplay::color)
                put(scene + 172, 1024);
            info.displayCheck = id;
            break;
        default:
            throw Error("Missing game initialization callback");
        }
    }
    bool step(uint32_t id, uint8_t *scene, uint8_t *seq, bool returning,
              const BootServices &services, const OriginalCabinetInput::Frame &frame) {
        // 10068000: state 4 alone is not a resume signal. A matching
        // message is also needed. Mode 4 propagates without invoking +60.
        const auto *m = returning ? router->receive(id) : nullptr;
        uint32_t argument = 0;
        if (m) {
            if (m->mode == 4) {
                router->unwind(id, seq, m->parent, m->argument);
                return true;
            }
            if (m->mode == 3) {
                put(seq + 12, 0);
                argument = m->argument;
            }
        }
        switch (id) {
        case 0:
            if (!stepBoot(services))
                return false;
            break;
        case 7: case 8:
            stepBattle(id,scene,seq,argument);
            break;
        case 23: case 24: case 25: case 26: case 27: case 31: case 35: case 37:
            try { stepFollowing(scene,seq,services.app); }
            catch (...) {
                joinBaseScene();
                releaseFollowing(id,scene);
                throw;
            }
            break;
        case 22:
            stepCaution(scene,seq,services.app);
            break;
        case 32:
            if (word(scene+44) == 1) {
                const auto *selection = services.app.selection;
                if (!selection) throw Error("Card entry selection unavailable");
                // 100BFA60 resets the entry context and binds font and panel owners.
                std::memset(scene+0x94,0,0x70);
                scene[0xeb] = (selection->mode != 3 || selection->cabinet248 == 1) &&
                              selection->ownerState.value_or(0) == 0;
                put(scene+0xfc,word(scene+0x104));
                link(target(find(id)+12),0x100,target(find(id)+12),0x12c);
                const auto *source = cardEntry->continuation;
                if (!source || cardEntry->continuationBytes < 44)
                    throw Error("Card entry continuation unavailable");
                if (source[4]) {
                    std::memcpy(scene+0x94,source+5,17);
                    std::memcpy(scene+0xb8,source+40,4);
                    std::memcpy(scene+0xa5,source+22,17);
                }
                setupCardFonts(scene);
                setupCardIntro(scene);
                setupNewCardMovies(scene);
                setupNewCardButtons(scene);
                setupCardKeypad(scene,false);
                const auto menu = target(scene+0x10c);
                setupCardLabel(menu,false);
                finishCardPanel(menu,false);
                setupSecondCardPanel(scene);
                setupNameEntry(scene);
                setupMatchPanel(scene,false);
                setupMatchPanel(scene,true);
                setupStartPanel(scene);
                setupCommonPanel(scene);
                link(target(find(32)+12),0x48,target(find(32)+12));
                put(scene+0x50,0x100bf940);
                std::memset(scene+0x54,0,0x38);
                scene[0x79] = 1;
                enterCardServices(services.app);
            }
            // 1006AAF4 falls through to 1006AB10 in the same pass.
            if (word(scene+44) >= 1 && word(scene+44) <= 3) {
                if (!word(scene+60)) seq[4] = 1;
                stepCard(scene,services.app);
            }
            stepBaseScene(scene,seq);
            break;
        case 16:
            if (word(scene+44) == 3) stepTitle(scene,seq,services.app);
            stepBaseScene(scene,seq);
            break;
        case 15: {
            if (flow4->checkA5E60()) router->pop(id, seq, 20);
            if (word(scene+104)) {
                put(scene+88, word(scene+80));
                put(scene+80, word(scene+104));
                put(scene+104, 0);
                put(scene+124, 0);
                put(scene+128, 0);
                scene[120] = 0;
            }
            const auto tick = word(scene+124);
            auto queue = [&](uint32_t callback) {
                put(scene+104,callback);
                scene[120] = 1;
            };
            switch (word(scene+80)) {
            case 0x100c7cf0:
                if (!tick) {
                    if (scene[152]) logo->fade(2,15);
                    else put(scene+48,4);
                }
                if (tick >= 15) queue(0x100c7820);
                break;
            case 0x100c7820:
                if (tick >= 60) queue(0x100c7df0);
                break;
            case 0x100c7df0: {
                const bool more = word(scene+148) < word(scene+144);
                if (!tick) logo->fade(more ? 3 : 1,15);
                if (tick >= 15) {
                    if (more) {
                        put(scene+148,word(scene+148)+1);
                        queue(0x100c7cf0);
                    } else router->pop(id,seq,0);
                }
                break;
            }
            }
            put(scene+124,tick+1);
            put(scene+128,word(scene+128)+1);
            if (logo->checkA5EF0()) router->pop(id,seq,0);
            if (logo->checkA5FF0()) router->pop(id,seq,21);
            logo->advanceServices();
            if (logo->timeState() == 3) router->pop(id,seq,19);
            stepBaseScene(scene,seq);
            break;
        }
        case 14:
            stepLogo(scene, seq);
            break;
        case 20:
            stepNotice(scene,seq);
            break;
        case 13:
            stepNetworkUpdate(scene, seq);
            break;
        case 4: {
            // 1006ABF0 and 1006AC90 share the TEST parent phase layout.
            const auto phase = word(scene + 44);
            if (!phase) {
                put(scene + 44, 1);
                break;
            }
            if (phase > 3) break;
            const auto child = phase == 1 ? flow4->first() :
                phase == 3 ? emptyId : argument ? argument : Scene4::next(word(scene + 48));
            if (phase != 3) put(scene + 48, child);
            if (child == emptyId) {
                router->pop(id, seq, 0);
                break;
            }
            if (child == 13) flow4->sound(std::clamp(flow4->volume, 0, 10), true);
            flow4->childFlag = false;
            router->push(id, seq, child, phase == 1 ? 0 : word(scene + 52), false);
            if (phase == 1) put(scene + 44, 2);
            else put(scene + 52, 0);
            break;
        }
        case 2: {
            // 100ED970 dispatches explicit targets once before the end
            // check and again in the common entry path.
            if (m) {
                if (m->mode != 3 || !services.app.enter)
                    throw Error("Application resume unavailable");
                uint32_t selected = argument;
                if (argument) {
                    put(scene + 44, selected);
                    enterApplication(services.app,selected);
                    if (selected == emptyId) {
                        router->unwind(id, seq, emptyId, 0);
                        break;
                    }
                } else {
                    if (!services.app.selection)
                        throw Error("Application return selector unavailable");
                    if (word(scene+44) == 3 && services.app.runtime && devicesActive &&
                        !(services.app.selection->testRequested && services.app.selection->testEnabled)) {
                        auto &runtime = *services.app.runtime;
                        runtime.resetCoin(at(devices[0]));
                        runtime.gate(at(devices[0]),true);
                        put(at(devices[2],32),0);
                        *at(devices[2],28) = 1;
                        *at(devices[4],15) = 0;
                    }
                    selected = services.app.selection->next(word(scene + 44), scene[60] != 0);
                    if (selected == 0x80000000u) selected = word(scene + 52);
                    put(scene + 44, selected);
                }
                enterApplication(services.app,selected);
                put(scene + 52, word(scene + 48));
                put(scene + 48, selected);
                router->push(id, seq, selected, 0, false);
                break;
            }
            const auto phase = word(scene + 56);
            if (phase < 2) {
                put(scene + 56, phase + 1);
            } else if (phase == 2) {
                if (!services.app.selection || !services.app.enter)
                    throw Error("Application scene selection unavailable");
                const auto child = services.app.selection->first();
                if (child == 28) scene[60] = 1;
                put(scene + 44, child);
                enterApplication(services.app,child);
                router->push(id, seq, child, 0, false);
                put(scene + 48, child);
                put(scene + 52, child);
                put(scene + 56, 3);
            } else {
                router->pop(id, seq, 0);
            }
            break;
        }
        case OriginalTestFlow::id:
            testFlow->step(scene, seq, *router, argument);
            break;
        case OriginalTestNetworkCheck::id:
        case OriginalTestShopName::id: {
            const bool checking = id == OriginalTestNetworkCheck::id;
            const auto request = checking ? testNetworkCheck->update(frame)
                                          : testShopName->update(frame,m != nullptr);
            if (checking && testNetworkCheck->exitContact())
                info.lastContact = *testNetworkCheck->exitContact();
            if (request.action == OriginalTestAction::exit) router->pop(id,seq,0);
            break;
        }
        case OriginalTestNetwork::id:
        case OriginalTestGame::id:
        case OriginalTestBookkeeping::id:
        case OriginalTestClock::id:
        case OriginalTestSystemInfo::id: {
            const auto request = id == OriginalTestNetwork::id ? testNetwork->update(frame,m != nullptr)
                : id == OriginalTestBookkeeping::id ? testBookkeeping->update(frame,m != nullptr)
                : id == OriginalTestClock::id ? testClock->update(frame,m != nullptr)
                : id == OriginalTestGame::id ? testGame->update(frame,m != nullptr)
                : testSystemInfo->update(frame,m != nullptr);
            if (id == OriginalTestSystemInfo::id && testSystemInfo->exitContact())
                info.lastContact = *testSystemInfo->exitContact();
            if (request.action == OriginalTestAction::exit) router->pop(id,seq,0);
            else if (request.action == OriginalTestAction::enterScene)
                router->push(id,seq,uint32_t(request.scene),0,false);
            break;
        }
        case OriginalTestSound::id:
            if (testSound->update(frame)) router->pop(id,seq,0);
            break;
        case OriginalTestDisplay::touchPanel:
        case OriginalTestDisplay::screen:
        case OriginalTestDisplay::color:
            put(scene + 52, word(scene + 52) + 1); // 100DCF60
            if (displayCheck->update(frame, info.lastContact))
                router->pop(id, seq, 0);
            if (id == OriginalTestDisplay::touchPanel) {
                put(scene + 152, displayCheck->trackedContact());
                put(scene + 224, (frame.testKeys(0).held & 0x40) ? word(scene + 224) + 1 : 0);
            }
            break;
        case OriginalTestIo::menu:
        case OriginalTestIo::input:
        case OriginalTestIo::lamp:
        case OriginalTestIo::output:
        case OriginalTestMain::processId: {
            const bool main = id == OriginalTestMain::processId;
            const auto request =
                main ? testPage->update(frame, testFlow->gates(), m != nullptr, [&](uint32_t child) {
                    const auto *text = testFlow->bindings().content;
                    switch (child) {
                    case OriginalTestIo::menu:
                    case OriginalTestDisplay::screen:
                    case OriginalTestDisplay::color:
                    case OriginalTestSound::id: return true;
                    case OriginalTestNetwork::id: return text && bool(text->network);
                    case OriginalTestBookkeeping::id: return text && bool(text->bookkeeping);
                    case OriginalTestClock::id: return text && bool(text->clock);
                    case OriginalTestGame::id: return text && !text->game.title.empty();
                    case OriginalTestSystemInfo::id: return text && bool(text->systemInfo);
                    default: return false;
                    }
                })
                     : io[id - OriginalTestIo::menu]->update(id, scene, frame, m != nullptr, info);
            if (main) {
                ++info.testUpdates;
                if (m)
                    ++info.testReturns;
            }
            if (request.action == OriginalTestAction::enterScene)
                router->push(id, seq, uint32_t(request.scene), 0, false);
            else if (request.action == OriginalTestAction::exit)
                router->pop(id, seq, 0);
            break;
        }
        default:
            throw Error("Missing game update callback");
        }
        router->incoming.discard(id); // 10067FA0
        return true;
    }
    bool update(const BootServices &services, const OriginalCabinetInput::Frame &frame) {
        if (closed || !router || pass != Pass::update || !info.active)
            throw Error("Invalid game update pass");
        info.lampRequestCount = 0;
        lastInput = frame;
        if (touchActive) {
            // Scene 37 owns the speed-adjusted 100A4A60 field from
            // bindStageMain through releaseFollowing. The next cabinet
            // sample must preserve it for the lanes and live judgments.
            if (followingId != 37) touchField = services.app.field;
            sampleTouch(lastInput.contacts, services.app.multiTouch || tutorialMultiTouch);
            advanceEffects(services.app.effectsEnabled && !tutorialMultiTouch);
        }
        sampleDevices(frame,services.app.runtime);
        activeSelection = services.app.selection;
        const bool ok = walk(true, [&](uint8_t *row, uint8_t *scene, uint32_t state) {
            if (word(row) == 72) {
                if (state == 1) startFade(services);
                if (state <= 4 && (row[8] & 1)) updateFade(services.app.runtime);
                return true;
            }
            if (word(row) == 70) {
                if (state == 1) initialize(70, scene, nullptr, services);
                return true;
            }
            if (word(row) == 74 && services.app.photoService) {
                if (state == 1) {
                    if (photoService) throw Error("Duplicate photo service");
                    photoService = std::make_unique<OriginalPhotoService>(*services.app.photoService);
                    // 10056660 initializes the 72-byte sequence in the 128-byte owner.
                    const auto owner = target(row+12);
                    link(owner,40,owner);
                    put(scene+48,0x10056630);
                    scene[89] = 1;
                    info.photoServiceTicks = 0;
                }
                if (state <= 4 && (row[8]&1)) {
                    info.photoService = photoService->state();
                    if (info.photoService.failed) throw Error("Uploader worker failed");
                    auto *cb = scene+40;
                    commitVs(cb);
                    if (word(cb+8) != 0x10056630)
                        throw Error("Photo transaction callback unavailable");
                    if (info.photoCaptureRequested) info.photoCaptureUnavailable = true;
                    tickVsClock(cb);
                    ++info.photoServiceTicks;
                }
                return true;
            }
            if (word(row) == 73 && services.app.runtime) {
                auto &runtime = *services.app.runtime;
                if (!runtime.photoInputs || !runtime.photoCue) throw Error("Missing photo window services");
                if (state == 1) startPhotoWindow();
                if (state <= 4 && (row[8]&1)) {
                    const auto cue = photoWindow->advance(runtime.photoInputs());
                    if (cue) runtime.photoCue(cue);
                    ++info.photoWindowTicks;
                    info.photoCaptureRequested = photoWindow->captureRequested();
                }
                return true;
            }
            if (word(row) == 71 && services.app.overlays && services.app.overlays->start) {
                auto *owner = services.app.overlays;
                if (state == 1) {
                    if (!owner->advance || !owner->submit || !owner->release || overlayOwner)
                        throw Error("Invalid scene overlay providers");
                    releaseOverlay = owner->release;
                    owner->start();
                    overlayOwner = owner;
                }
                if (state <= 4 && (row[8]&1)) owner->advance();
                return true;
            }
            if (word(row) == 71 || word(row) == 73 || word(row) == 74) {
                const auto id = word(row);
                if (state == 1) initialize(id, scene, nullptr, services);
                if (state <= 4 && (row[8] & 1)) {
                    if (!auxiliaryUpdate)
                        throw Error("Application auxiliary update provider unavailable for ID " + std::to_string(id));
                    auxiliaryUpdate(id, scene, id == 74 ? 128 : 40);
                }
                return true;
            }
            if (!hasSequence(word(row)))
                throw Error("Application auxiliary callbacks unavailable for ID " + std::to_string(word(row)));
            auto *seq = at(target(scene + 40));
            if (state == 1)
                initialize(word(row), scene, seq, services);
            return state > 4 || !(row[8] & 1) ||
                   step(word(row), scene, seq, state == 4, services, lastInput);
        });
        if (ok)
            pass = Pass::draw;
        return ok;
    }
    Draw draw(const OriginalBootText &text, const OriginalEntryIdentity &identity) {
        if (pass != Pass::draw)
            throw Error("Invalid game draw pass");
        Draw out;
        out.effects = effects;
        panel = {};
        walk(true, [&](uint8_t *row, uint8_t *scene, uint32_t state) {
            if (state > 4 || !(row[8] & 2)) return true;
            if (word(row) == 72) {
                // 10077220 sends modes 4, 5 and 8 through the AFP layer.
                const auto mode = fade ? word(at(fadeBlock,56)) : 0u;
                if (fade && fade->ready()) {
                    fade->begin();
                    if (mode < 4 || mode == 6 || mode == 7) fade->shade(mode,info.fadeOpacity);
                    fade->end();
                }
                return true;
            }
            // 10055F20 draws jacket replacements only for a real capture.
            if (word(row) == 74 && photoService) return true;
            if (word(row) == 73 && photoWindow) {
                photoWindow->draw(text,out.labels);
                return true;
            }
            if (word(row) == 71 && overlayOwner) {
                overlayOwner->submit();
                return true;
            }
            if (word(row) == 70 && creditOwner) {
                creditOwner->drawCredits(out.labels);
                return true;
            }
            if (word(row) == 70 || word(row) == 71 || word(row) == 73 || word(row) == 74) {
                if (!auxiliaryDraw)
                    throw Error("Application auxiliary draw provider unavailable for ID " + std::to_string(word(row)));
                auxiliaryDraw(word(row), scene, blocks.at(target(row + 12)).size);
                return true;
            }
            if (!hasSequence(word(row)) || !*at(target(scene + 40), 4))
                return true;
            switch (word(row)) {
            case 0:
                out.labels = drawBoot(text, identity);
                out.boot = true;
                out.dialog = panel;
                break;
            case 20:
                drawNotice(scene,text,out);
                break;
            case 13:
                out.labels.push_back(drawNetworkUpdate(scene));
                break;
            case 32:
                if (*at(target(scene+0x11c),13)) {
                    if (!cardEntry->drawPlayers) throw Error("Missing player panel draw");
                    CardEntry::Counters counters{};
                    for (unsigned i = 0; i < counters.size(); ++i)
                        counters[i] = word(at(target(scene+0x12c+0x1c0+4*i),0x300));
                    cardEntry->drawPlayers(out.labels,counters);
                }
                if (*at(target(scene+0x108),13)) {
                    if (!cardEntry->drawIntro) throw Error("Card intro draw unavailable");
                    cardEntry->drawIntro();
                    if (cardEntry->drawIntroLabel) {
                        const auto *intro = at(target(scene+0x108));
                        for (unsigned off : {0x5cu,0x60u}) {
                            const auto token = word(intro+off);
                            const auto *row = at((token>>16)-1,token&65535);
                            if (!row[12] || !row[13]) continue;
                            const auto slot = word(row+0x45c);
                            const auto style = word(row+20);
                            if (slot < 1 || slot > 2 || style > 255 || word(row+24) != 5)
                                throw Error("Invalid card intro label binding");
                            const char *name = reinterpret_cast<const char *>(row+0x460);
                            const auto end = std::find(name,name+64,'\0');
                            if (end == name+64) throw Error("Unterminated intro marker");
                            std::array<char16_t,512> buffer{};
                            std::memcpy(buffer.data(),row+28,1024);
                            const auto terminator = std::find(buffer.begin(),buffer.end(),char16_t(0));
                            if (terminator == buffer.end()) throw Error("Unterminated intro text");
                            if (terminator == buffer.begin()) continue;
                            auto channel = [&](unsigned index) {
                                return uint32_t(std::lround(std::clamp(musicFloat(row+0x42c+4*index),
                                                                       0.f,1.f)*255.f));
                            };
                            const auto color = (channel(3)<<24)|(channel(0)<<16)|(channel(1)<<8)|channel(2);
                            BootLabel label{0,0,color,"",true,uint8_t(style),true};
                            label.wideText.assign(buffer.begin(),terminator);
                            cardEntry->drawIntroLabel(slot-1,std::string_view(name,end-name),
                                                       std::move(label),out.labels);
                        }
                    }
                }
                break;
            case 16:
                if (title->indicators && title->applyIndicators)
                    title->applyIndicators(title->indicators());
                title->drawObjects();
                if (activeLogo) {
                    out.labels.push_back({19,12,0xffffffff,versionText(identity),false,3});
                    activeLogo->advanceServices();
                }
                break;
            case 15:
                if (scene[152]) {
                    const auto &page = licensePages.at(word(scene+148));
                    out.labels.insert(out.labels.end(), page.begin(), page.end());
                }
                break;
            case 35:
                following->drawVersus(vs.frame,out.labels);
                break;
            case 25:
                drawMusicGrid(scene,out.labels);
                break;
            case 27: case 37:
                if (following && following->drawTutorialLabels)
                    following->drawTutorialLabels(out.labels);
                break;
            case 23:
                if (following && following->drawUnlockLabels) following->drawUnlockLabels(out.labels);
                break;
            case 26:
                if (following && resultAge)
                    following->drawResult(resultAge-1,resultNumbers,out.labels);
                break;
            case 31:
                if (following && guestEndAge) following->drawGuestEnd(guestEndAge-1,out.labels);
                if (following && gameOverAge) following->drawGameOver(gameOverAge-1);
                break;
            case 24:
            case 22: // 100BE460. AFP layer submission is independent.
            case 14: // 100C6BE0 submits no immediate geometry.
            case 7: case 8:
            case 4: // 1006ABE0
            case 2: // 100ED4E0
            case OriginalTestFlow::id:
                break; // 1006ABE0 draws nothing.
            case OriginalTestIo::menu:
            case OriginalTestIo::input:
            case OriginalTestIo::lamp:
            case OriginalTestIo::output:
                io[word(row) - OriginalTestIo::menu]->draw(word(row), scene, out);
                break;
            case OriginalTestDisplay::touchPanel:
            case OriginalTestDisplay::screen:
            case OriginalTestDisplay::color:
                displayCheck->draw(lastInput, out.labels, out.sprites, out.geometry);
                if (word(row) == OriginalTestDisplay::touchPanel) {
                    put(scene + 176, uint32_t(out.geometry.triangles.size() / 6));
                    put(scene + 208, uint32_t(out.geometry.lines.size() / 2));
                    break;
                }
                put(scene + 144, uint32_t(out.geometry.triangles.size() / 6));
                if (word(row) == OriginalTestDisplay::color)
                    put(scene + 176, uint32_t(out.geometry.lines.size() / 2));
                break;
            case OriginalTestNetworkCheck::id:
                testNetworkCheck->draw(out);
                break;
            case OriginalTestShopName::id:
                testShopName->draw(out);
                break;
            case OriginalTestNetwork::id:
                testNetwork->draw(out);
                break;
            case OriginalTestGame::id:
                testGame->draw(out);
                break;
            case OriginalTestBookkeeping::id:
                testBookkeeping->draw(out);
                break;
            case OriginalTestClock::id:
                testClock->draw(out);
                break;
            case OriginalTestSystemInfo::id:
                testSystemInfo->draw(out);
                break;
            case OriginalTestSound::id:
                testSound->draw(out);
                break;
            case OriginalTestMain::processId: {
                auto page = testPage->draw(testFlow->gates(), testFlow->transferring());
                out.labels.insert(out.labels.end(), std::make_move_iterator(page.labels.begin()),
                                  std::make_move_iterator(page.labels.end()));
                out.sprites = std::move(page.sprites);
                ++info.testDraws;
                break;
            }
            default:
                throw Error("Missing game draw callback");
            }
            return true;
        });
        pass = Pass::complete;
        return out;
    }
    void retire(uint8_t *row) {
        // 1006A150: +4 first, then unregister, then the deleting destructor.
        const auto id = word(row), owner = target(row + 12);
        if (id == 0) {
            if (callback)
                release(callback);
            callback = 0;
            bootError = {};
            info.admitted = info.callbackBound = info.waitingForInput = false;
            info.bootFlags = 0;
        } else if ((id == 7 || id == 8) && battleServices) {
            if (id == 7) battleServices->endLocalBattle();
            battleServices = nullptr;
        } else if ((id == 23 || id == 24 || id == 25 || id == 26 || id == 27 || id == 31 || id == 35 || id == 37) && following) {
            joinBaseScene();
            releaseFollowing(id,at(owner),true);
        } else if (id == 22 && caution) {
            joinBaseScene();
            for (unsigned off : {0x48,0x4c}) {
                const auto *field = at(owner,off);
                if (word(field)) release(target(field));
            }
            cautionSelection->testEnabled = true;
            interruptScene = {};
            caution->release();
            caution = nullptr;
            cautionSelection = nullptr;
        } else if (id == 32 && cardEntry) {
            joinBaseScene();
            releaseCardObjects(at(owner));
            interruptCard = {};
            cardEntry->release();
            cardEntry = nullptr;
            if (activeSelection) activeSelection->testEnabled = true;
        } else if (id == 16 && title) {
            joinBaseScene();
            interruptTitle = {};
            title->release();
            titleLoad = {};
            title = nullptr;
            activeLogo = nullptr;
        } else if ((id == 14 || id == 15) && logo) {
            licensePages.clear();
            logo->exit();
            logoSelection->testEnabled = true;
            joinBaseScene();
            logo = nullptr;
            logoSelection = nullptr;
        } else if (id == 20 && notice) {
            // 100C6850 restores the logical coin gate. No physical device
            // acknowledgement is synthesized by the iPad adapter.
            put(notice->render.data+736,0xffffffffu);
            if (noticeRuntime) noticeRuntime->coinBlocked = false;
            noticeRuntime = nullptr;
            noticeSelection->testEnabled = true;
            notice->release();
            joinBaseScene();
            notice.reset();
            noticeSelection = nullptr;
        } else if (id == 13 && update13) {
            selection13->testEnabled = true;
            update13->exit();
            joinBaseScene();
            update13 = nullptr;
            selection13 = nullptr;
        } else if (id == 4 && flow4) {
            flow4->sound(std::clamp(flow4->volume, 0, 10), false);
            flow4 = nullptr;
        } else if (id == 2) {
            for (uint32_t child = 74; child >= 70; --child)
                router->outgoing.append({3, child, 0});
            releaseDevices();
            releaseTouch();
        } else if (id == 72) {
            fade.reset();
            if (fadeBlock != emptyId) release(fadeBlock);
            fadeBlock = emptyId;
        } else if (id == 74 && photoService) {
            photoService.reset();
            info.photoService = {};
        } else if (id == 73 && photoWindow) {
            stopPhotoWindow();
        } else if (id == 71 && overlayOwner) {
            releaseOverlay();
            releaseOverlay = {};
            overlayOwner = nullptr;
        } else if (id == 70 && creditOwner) {
            creditOwner = nullptr;
        } else if (id == 70 || id == 71 || id == 73 || id == 74) {
            if (auxiliaryExit) auxiliaryExit(id, at(owner), blocks.at(owner).size);
        } else if (id == OriginalTestFlow::id) {
            testFlow->leave();
            if (photoWindow) *at(photoOwner,12) = 1; // 100EBC37
            info.testActive = false;
        } else if (id == OriginalTestDisplay::touchPanel || id == OriginalTestDisplay::screen || id == OriginalTestDisplay::color) {
            if (id == OriginalTestDisplay::touchPanel) info.ioPage = 0;
            displayCheck->exit();
            displayCheck.reset();
            info.displayCheck = 0;
        } else if (id == OriginalTestGame::id) {
            testGame->exit();
            testGame.reset();
            if (word(at(owner,224))) release(target(at(owner,224)));
        } else if (id == OriginalTestBookkeeping::id) {
            testBookkeeping->exit();
            testBookkeeping.reset();
        } else if (id == OriginalTestClock::id) {
            testClock->exit();
            testClock.reset();
            if (word(at(owner,128))) release(target(at(owner,128)));
        } else if (id == OriginalTestNetworkCheck::id) {
            testNetworkCheck->exit();
            testNetworkCheck.reset();
            if (word(at(owner,544))) release(target(at(owner,544)));
        } else if (id == OriginalTestShopName::id) {
            testShopName->exit();
            testShopName.reset();
            if (word(at(owner,996))) release(target(at(owner,996)));
        } else if (id == OriginalTestNetwork::id) {
            testNetwork->exit();
            testNetwork.reset();
            if (word(at(owner,192))) release(target(at(owner,192)));
        } else if (id == OriginalTestSystemInfo::id) {
            testSystemInfo->exit();
            testSystemInfo.reset();
        } else if (id == OriginalTestSound::id) {
            testSound->exit();
            testSound.reset();
            if (word(at(owner,152))) release(target(at(owner,152)));
        } else if (OriginalTestIo::lookup(id)) {
            auto &page = io[id - OriginalTestIo::menu];
            page->exit(id, info);
            page.reset();
        } else if (id == OriginalTestMain::processId && testPage->state().started &&
                   !testPage->state().closed) {
            testPage->exit();
        }
        std::memset(row, 0, 16);
        put(row, emptyId);
        if (id == OriginalTestMain::processId)
            testPage.reset();
        if (hasSequence(id))
            release(target(at(owner, 40)));
        release(owner);
        --info.active;
    }
    void route() {
        // 1006A340 dispatches from the live queue. Removing a process also
        // purges later messages to that ID from *both* mailboxes.
        while (auto message = router->outgoing.next()) {
            const auto [kind, id, value] = *message;
            ++info.routed;
            if (kind == 10) {
                walk(false, [&](uint8_t *row, uint8_t *, uint32_t) {
                    retire(row);
                    return true;
                });
                router->outgoing.clear();
                router->incoming.clear();
                return;
            }
            if (id == emptyId || id == UINT32_MAX || id == UINT32_MAX - 1)
                continue;
            if (kind == 1) {
                router->incoming.append({kind, id, value});
            } else if (kind == 2) {
                admit(id, {});
            } else if (kind == 3) {
                if (auto *row = find(id, true))
                    retire(row);
                router->outgoing.discard(id);
                router->incoming.discard(id);
            } else if (kind >= 4 && kind <= 9) {
                auto *row = find(id, true);
                if (!row)
                    continue;
                auto &flags = row[8];
                switch (kind) {
                case 4:
                    put(row + 4, 3);
                    flags &= ~3u;
                    break;
                case 5:
                    if (word(row + 4) == 3) {
                        put(row + 4, 4);
                        flags |= 3;
                    }
                    break;
                case 6:
                    flags |= 1;
                    break;
                case 7:
                    flags |= 2;
                    break;
                case 8:
                    flags &= ~1u;
                    break;
                case 9:
                    flags &= ~2u;
                    break;
                }
                if (!id)
                    info.bootFlags = flags;
            }
        }
    }
    void complete() {
        if (pass != Pass::complete)
            throw Error("Incomplete game process pass");
        walk(false, [](uint8_t *row, uint8_t *, uint32_t state) {
            if (state == 1 || state == 4)
                put(row + 4, 2);
            return true;
        });
        route();
        if (followingId == 25 && following) following->preview.complete(musicPanels.preview);
        pass = Pass::update;
    }
    void close() noexcept {
        if (closed)
            return;
        closed = true;
        if (followingId == 25 && following) {
            try { following->preview.release(musicPanels.preview); } catch (...) {}
        }
        devicesActive = touchActive = tutorialMultiTouch = false;
        tutorialTouch.supplemental.clear();
        joinBaseScene();
        // An interrupted scene still owns its sheets. Join its loader before
        // releasing them and leave normal return and bookkeeping to retire().
        if (interruptScene) {
            try { interruptScene(); } catch (...) {}
            interruptScene = {};
        }
        if (interruptCard) {
            try { interruptCard(); } catch (...) {}
            interruptCard = {};
        }
        if (interruptTitle) {
            try { interruptTitle(); } catch (...) {}
            interruptTitle = {};
        }
        photoService.reset();
        if (photoWindow) {
            try { stopPhotoWindow(); } catch (...) { photoWindow.reset(); }
        }
        if (releaseOverlay) {
            try { releaseOverlay(); } catch (...) {}
            releaseOverlay = {};
            overlayOwner = nullptr;
        }
        if (notice) {
            try { notice->release(); } catch (...) {}
            notice.reset();
            noticeSelection = nullptr;
        }
        // Native interruption releases the dependent scene before its mailbox
        // and allocator. It does not synthesize a normal game exit callback.
        io = {};
        fade.reset();
        displayCheck.reset();
        testNetworkCheck.reset();
        testShopName.reset();
        testNetwork.reset();
        testBookkeeping.reset();
        testClock.reset();
        testGame.reset();
        testSystemInfo.reset();
        testSound.reset();
        testPage.reset();
        testFlow.reset();
        router.reset();
        while (!blocks.empty())
            blocks.pop_back();
        allocate = {};
        table = {};
        errors = OriginalErrorStatus{};
        checks = {};
        bootError = {};
        panel = {};
        pass = Pass::update;
        callback = 0;
        info = {};
    }
    ~Impl() {
        close();
    }
};
OriginalProcesses::OriginalProcesses() : impl_(std::make_unique<Impl>()) {}
OriginalProcesses::~OriginalProcesses() = default;
void OriginalProcesses::prepare(const OriginalProcessTable &table, Allocate allocate,
                                const Before &before) {
    auto &s = *impl_;
    if (s.closed || s.info.errorReady || !allocate)
        throw Error("Invalid game dispatcher lifetime");
    try {
        s.table = table;
        s.allocate = std::move(allocate);
        if (before)
            before(Part::errors);
        s.errors.initialize(0);
        s.info.errorReady = true;
        if (before)
            before(Part::show);
        s.errors.visible(true);
        s.info.errorVisible = true;
        if (before)
            before(Part::dispatcher);
        s.construct(before);
        if (before)
            before(Part::validate);
        s.info.registrations = uint32_t(table.rows.size());
        s.info.tableValid = table.valid();
    } catch (...) {
        s.close();
        throw;
    }
}
bool OriginalProcesses::admit(uint32_t id, const Before &before) {
    if (!impl_->info.tableValid)
        return false;
    try {
        if (before)
            before(Part::admit);
        return impl_->admit(id, before);
    } catch (...) {
        impl_->close();
        throw;
    }
}
void OriginalProcesses::start(const OriginalProcessTable &table, Allocate allocate,
                              const Before &before) {
    prepare(table, std::move(allocate), before);
    admit(0, before);
}
void OriginalProcesses::bindTest(OriginalTestBindings bindings) {
    if (!impl_->info.tableValid || impl_->testFlow || impl_->pass != Impl::Pass::update)
        throw Error("Invalid TEST registration lifetime");
    impl_->testFlow = std::make_unique<OriginalTestFlow>(std::move(bindings));
}
bool OriginalProcesses::update(const BootServices &services,
                               const OriginalCabinetInput::Frame &frame) {
    return impl_->update(services, frame);
}
OriginalProcesses::Draw OriginalProcesses::draw(const OriginalBootText &text,
                                                const OriginalEntryIdentity &id) {
    return impl_->draw(text, id);
}
void OriginalProcesses::finishFrame() {
    try {
        impl_->complete();
    } catch (...) {
        if (impl_->pass == Impl::Pass::complete)
            impl_->close();
        throw;
    }
}
void OriginalProcesses::sampleStageClock() {
    // The previous finishFrame can retire the stage. Sample stream zero
    // only if the same process owner still has a live stage.
    if (!impl_->activeSession || !impl_->following ||
        (impl_->followingId != 27 && impl_->followingId != 37)) return;
    auto &post = *impl_->following;
    auto &clock = post.tutorialClock;
    uint32_t ms = 0;
    if (clock.tick > 0 && clock.correctionFrames <= 0) {
        if (!post.tutorialStreamMs) throw Error("Missing stage music clock");
        ms = post.tutorialStreamMs();
    }
    clock.drift = StageClockCorrection::measure(clock.tick,clock.timingOption,ms,clock.correctionFrames);
    clock.sampled = true;
}
BootPanel OriginalProcesses::panel() const {
    return impl_->panel;
}
const std::array<BootCheck, 7> &OriginalProcesses::checks() const {
    return impl_->checks;
}
void OriginalProcesses::stop() noexcept {
    impl_->close();
}
const OriginalProcesses::State &OriginalProcesses::state() const {
    return impl_->info;
}
const OriginalErrorStatus &OriginalProcesses::errors() const {
    return impl_->errors;
}
OriginalProcesses::View OriginalProcesses::block(uint32_t index) const {
    return impl_->view(index);
}
OriginalProcesses::View OriginalProcesses::bootScene() const {
    if (!impl_->info.admitted)
        throw Error("No boot scene");
    return impl_->view(impl_->boot);
}
OriginalProcesses::View OriginalProcesses::sequence() const {
    if (!impl_->info.admitted)
        throw Error("No boot sequence");
    return impl_->view(impl_->sequence);
}
bool OriginalProcesses::contains(uint32_t id) const {
    return impl_->find(id) != nullptr;
}
bool OriginalProcesses::returnProcess(uint32_t id, uint32_t argument) {
    if (impl_->closed || impl_->pass != Impl::Pass::draw || !impl_->router)
        throw Error("Process return outside an active frame");
    auto *row = impl_->find(id, true);
    if (!row || !(row[8] & 1) || !impl_->hasSequence(id)) return false;
    auto *scene = impl_->at(impl_->target(row + 12));
    auto *sequence = impl_->at(impl_->target(scene + 40));
    return impl_->router->pop(id, sequence, argument);
}
} // namespace rb
