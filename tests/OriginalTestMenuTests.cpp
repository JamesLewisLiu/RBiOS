#include "rb/OriginalTestMenu.hpp"
#include "rb/Assets.hpp"
#include <iostream>
#include <stdexcept>
using namespace rb;
namespace {
void checkSound(const OriginalTestContent &content, const Bytes &module) {
    const auto &s = content.sound;
    for (const auto &menu : content.menus)
        if (menu.at(5).scene != 63 || menu[5].label != s.title)
            throw Error("Missing SOUND OPTIONS destination");
    if (s.title != "SOUND OPTIONS" || s.saving != "NOW SAVING" || s.unchanged != "NO MODIFICATION" ||
        s.question != "YOU HAVE NOT SAVED YET. SAVE CHANGES NOW?" || s.yes != "YES" ||
        s.no != "NO" || s.slash != "/")
        throw Error("Unexpected SOUND OPTIONS prompt");
    const std::array<std::string, 9> rows = {
        "SOUND VOLUME IN ATTRACT MODE", "SOUND SCALE CHECK", "SOUND PHASE CHECK", "SOUND VOLUME",
        "SOUND VOLUME(WOOFER)", "", "FACTORY SETTINGS", "SAVE AND EXIT", "EXIT"};
    if (s.rows != rows || s.scale != std::array<std::string, 2>{"LEFT", "RIGHT"} ||
        s.phase != std::array<std::string, 2>{"LOUD", "SOFT"})
        throw Error("Unexpected SOUND OPTIONS labels");
    for (size_t i = 0; i < s.percent.size(); ++i)
        if (s.percent[i] != std::to_string(i * 10) + "%")
            throw Error("Unexpected attract percentage");
    if (s.masks != std::array<uint8_t, 5>{15, 3, 15, 19, 28})
        throw Error("Unexpected SOUND OPTIONS controls");
    // Check each line against its literal independently of the pointer tables.
    const std::array<std::vector<uint32_t>, 5> instructions = {{
        {0x253da0, 0x253db8, 0x253dd4, 0x253df0},
        {0x253e10, 0x253e28},
        {0x253eac, 0x253ec4, 0x253ee0, 0x253efc, 0x253f20},
        {0x253e44, 0x253e5c, 0x253e74, 0x253e90},
        {0x2560cc, 0x2560e4, 0x2560fc, 0x256118},
    }};
    for (size_t i = 0; i < instructions.size(); ++i) {
        std::vector<std::string> expected;
        for (auto rva : instructions[i])
            expected.push_back(cstring(module, gameTableOffset(module, rva, 128), 128));
        if (s.help[i] != expected)
            throw Error("Unexpected SOUND OPTIONS instructions");
    }
}
void checkGame(const OriginalTestContent &content, const Bytes &module) {
    const auto &g = content.game;
    for (const auto &menu : content.menus)
        if (menu.at(6).scene != 64 || menu[6].label != g.title)
            throw Error("Missing GAME OPTIONS destination");
    if (g.title != "GAME OPTIONS" ||
        g.clockWarning != "FIRST, SET THE CLOCK. \"CLOCK\" ITEM IS IN MAIN MENU.")
        throw Error("Unexpected GAME OPTIONS text");
    const std::array<std::string, 12> rows = {
        "MAX ROUND( NORMAL MODE )", "MAX ROUND( LOCAL MODE )", "MAX ROUND( NORMAL MODE PREMIUM )",
        "MAX ROUND( LOCAL MODE PREMIUM )", "MAX CONTINUATION", "SHOP CLOSE SETTING",
        "SHOP CLOSE TIME", "GAME LANGUAGE SETTING", "", "FACTORY SETTINGS", "SAVE AND EXIT",
        "EXIT"};
    const std::array<std::string, 5> rounds = {
        "1 ROUND", "2 ROUNDS", "3 ROUNDS", "4 ROUNDS", "5 ROUNDS"};
    const std::array<std::string, 7> continuations = {
        "OFF", "1 TIME", "2 TIMES", "3 TIMES", "4 TIMES", "5 TIMES", "INFINITE"};
    const std::array<std::string, 5> languages = {
        "JAPANESE", "ENGLISH", "KOREAN", "TRADITIONAL CHINESE", "SIMPLIFIED CHINESE"};
    if (g.rows != rows || g.rounds != rounds || g.continuations != continuations ||
        g.onOff != std::array<std::string, 2>{"OFF", "ON"} || g.languages != languages)
        throw Error("Unexpected GAME OPTIONS labels");
    if (g.masks != std::array<uint8_t, 2>{15, 19} || g.help[0] != content.sound.help[0] ||
        g.help[1] != content.sound.help[3])
        throw Error("Unexpected GAME OPTIONS controls or instructions");
    // 100D7ACE calls 10092950 with minutes. The format includes a CP932 24-hour suffix.
    Reader format(module, gameTableOffset(module, 0x92973, 4));
    if (format.u32() != 0x10235628 ||
        cstring(module, gameTableOffset(module, 0x235628, 128), 128) !=
            "%02d:%02d (24\x8e\x9e\x8a\xd4\x95\x5c\x8b\x4c)")
        throw Error("Unexpected shop close time format");
}
void checkOptions(Bytes module) {
    const auto content = OriginalTestContent::read(module);
    checkSound(content, module);
    checkGame(content, module);
    // Damage only the in-memory copy. Exercise row and value pointers, button
    // flags and help terminators, including the separate GAME OPTIONS tables.
    for (auto rva : {0x186a62, 0x376f8f, 0x367664, 0x36767c,
                     0x37231f, 0x185e79, 0x376ec3, 0x376edf, 0x376ee7, 0x377d53,
                     0x367478, 0x367480, 0x367498, 0x3674ac}) {
        auto &byte = module.at(gameTableOffset(module, rva, 1));
        const auto original = byte;
        byte = 0xff;
        try {
            OriginalTestContent::read(module);
        } catch (const Error &) {
            byte = original;
            continue;
        }
        throw Error("Malformed TEST option data accepted at RVA " + std::to_string(rva));
    }
}
} // namespace
int main(int argc,char **argv) {try {
    if (argc > 1 && std::string(argv[1]) == "--reference") {
        if (argc != 3)
            throw Error("Expected --reference <module>");
        checkOptions(readFile(argv[2]));
        std::cout << "PASS original SOUND OPTIONS text, controls and table bounds\n";
        std::cout << "PASS original GAME OPTIONS text, values, controls and table bounds\n";
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--table") {
        for (const auto &row:originalTestEntries(unsigned(std::stoul(argv[2]))))
            std::cout<<row.scene<<'|'<<row.flags<<'|'<<row.label<<'\n';
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--batch") {
        unsigned region,pressed,repeated,blocked,mode; int32_t selected;
        while(std::cin>>region>>selected>>pressed>>repeated>>blocked>>mode) {
            auto rows=originalTestEntries(region);updateOriginalTestExitFlags(rows,blocked,mode);
            const auto r=updateOriginalTestMenu(rows,selected,pressed,repeated);
            std::cout<<selected<<' '<<int(r.action)<<' '<<r.scene<<' '<<r.requestEventMode<<'\n';
        } return 0;
    }
    auto require=[](bool v){if(!v)throw std::runtime_error("original TEST regression");};
    auto rows=originalTestEntries(0);require(rows.size()==18);require(originalTestEntries(3).size()==16);
    int32_t index=14;updateOriginalTestMenu(rows,index,0,2);require(index==16);
    updateOriginalTestMenu(rows,index,0,1);require(index==14);
    index=0;updateOriginalTestMenu(rows,index,0,1);require(index==17);
    auto result=updateOriginalTestMenu(rows,index,0x10,2);require(result.action==OriginalTestAction::exit&&!result.requestEventMode&&index==17);
    index=16;result=updateOriginalTestMenu(rows,index,0x20,1);require(result.requestEventMode);
    index=0;result=updateOriginalTestMenu(rows,index,0x10,2);require(result.action==OriginalTestAction::enterScene&&result.scene==39&&index==0);
    index = 5;
    result = updateOriginalTestMenu(rows, index, 0x10, 0);
    require(result.action == OriginalTestAction::enterScene && result.scene == 63 && index == 5);
    index = 6;
    result = updateOriginalTestMenu(rows, index, 0x10, 0);
    require(result.action == OriginalTestAction::enterScene && result.scene == 64 && index == 6);
    updateOriginalTestExitFlags(rows,true,1);require(rows[16].flags==2&&rows[17].flags==2);
    index=14;updateOriginalTestMenu(rows,index,0,0x43);require(index==0);
    updateOriginalTestExitFlags(rows,false,1);require(rows[16].flags==0&&rows[17].flags==0);
    updateOriginalTestExitFlags(rows,false,0);require(rows[16].flags==2&&rows[17].flags==0);
    rows[0].flags=1;index=17;updateOriginalTestMenu(rows,index,0,2);require(index==1);
    bool rejected=false;try {originalTestEntries(4);}catch(const std::invalid_argument&){rejected=true;}require(rejected);
    for(auto &r:rows)r.flags=3;rejected=false;try{updateOriginalTestMenu(rows,index,0,2);}catch(const std::invalid_argument&){rejected=true;}require(rejected);
    std::cout<<"PASS original TEST tables, navigation, flags, confirmation and failure boundary\n";
} catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
