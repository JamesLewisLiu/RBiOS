#include "rb/OriginalTestMenu.hpp"
#include "rb/Assets.hpp"
#include <iostream>
#include <stdexcept>
using namespace rb;
namespace {
void checkSound(Bytes module) {
    const auto content = OriginalTestContent::read(module);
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
    // Damage only the in-memory copy. Exercise a CRT pointer, a percentage
    // pointer, a button flag and the prompt's final null pointer.
    for (auto rva : {0x186a62, 0x376f8f, 0x367664, 0x36767c}) {
        auto &byte = module.at(gameTableOffset(module, rva, 1));
        const auto original = byte;
        byte = 0xff;
        try {
            OriginalTestContent::read(module);
        } catch (const Error &) {
            byte = original;
            continue;
        }
        throw Error("Malformed SOUND OPTIONS data accepted");
    }
}
} // namespace
int main(int argc,char **argv) {try {
    if (argc > 1 && std::string(argv[1]) == "--reference") {
        if (argc != 3)
            throw Error("Expected --reference <module>");
        checkSound(readFile(argv[2]));
        std::cout << "PASS original SOUND OPTIONS text, controls and table bounds\n";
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
    updateOriginalTestExitFlags(rows,true,1);require(rows[16].flags==2&&rows[17].flags==2);
    index=14;updateOriginalTestMenu(rows,index,0,0x43);require(index==0);
    updateOriginalTestExitFlags(rows,false,1);require(rows[16].flags==0&&rows[17].flags==0);
    updateOriginalTestExitFlags(rows,false,0);require(rows[16].flags==2&&rows[17].flags==0);
    rows[0].flags=1;index=17;updateOriginalTestMenu(rows,index,0,2);require(index==1);
    bool rejected=false;try {originalTestEntries(4);}catch(const std::invalid_argument&){rejected=true;}require(rejected);
    for(auto &r:rows)r.flags=3;rejected=false;try{updateOriginalTestMenu(rows,index,0,2);}catch(const std::invalid_argument&){rejected=true;}require(rejected);
    std::cout<<"PASS original TEST tables, navigation, flags, confirmation and failure boundary\n";
} catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
