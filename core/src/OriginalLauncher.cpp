#include "rb/OriginalLauncher.hpp"
#include "rb/AvsPropertyPath.hpp"
#include "rb/MbrSecurityPlug.hpp"
#include <algorithm>

namespace rb {
namespace {
namespace fs = std::filesystem;
constexpr int32_t missing = int32_t(0x80070002u);
constexpr size_t maxDocument = 16 * 1024 * 1024;

std::string stringField(const Property &parent, const char *key, size_t capacity) {
    const auto *node = parent.child(key);
    if (!node) return {};
    if (node->type != 11 || node->value.empty() || node->value.size() > capacity ||
        node->value.back() || std::find(node->value.begin(),node->value.end()-1,0) != node->value.end()-1)
        throw Error(std::string("Invalid EA3 string field: ") + key);
    return node->string();
}
void requireRoot(const PropertyDocument &doc, const char *root) {
    if (doc.root.name != root) throw Error(std::string("Expected configuration root: ") + root);
}
void appendText(Property &node, const char *name, std::string_view value) {
    auto &leaf = node.children.emplace_back();
    leaf.name = name;
    leaf.type = 11;
    leaf.value.assign(value.begin(),value.end());
    leaf.value.push_back(0);
}
void removeField(Property &node, std::string_view name) {
    auto &children = node.children;
    children.erase(std::remove_if(children.begin(),children.end(),[&](const auto &v) {
        return v.name == name;
    }),children.end());
}
} // namespace

OriginalLauncher::OriginalLauncher(AvsNativeFilesystem &files, AvsBootEnvironment &env,
                                   const LauncherPlatform &platform, fs::path backupRoot)
    : files_(files), env_(env), platform_(platform), backupRoot_(std::move(backupRoot)) {}

std::optional<Bytes> OriginalLauncher::read(std::string_view path) const {
    std::unique_ptr<AvsMountedFile> file;
    const auto opened = files_.registry().open(path,file,1,0644);
    if (opened == missing) return std::nullopt;
    if (opened < 0 || !file) throw Error("Cannot open mounted cabinet file: " + std::string(path));
    Bytes bytes;
    std::array<uint8_t,4096> buffer;
    for (;;) {
        const auto n = file->read(buffer.data(),uint32_t(buffer.size()));
        if (n < 0) throw Error("Cabinet configuration read failed");
        if (!n) break;
        if (size_t(n) > maxDocument - bytes.size()) throw Error("Cabinet configuration too large");
        bytes.insert(bytes.end(),buffer.begin(),buffer.begin()+n);
    }
    if (file->close() < 0) throw Error("Cabinet configuration close failed");
    return bytes;
}
PropertyDocument OriginalLauncher::parse(const Bytes &bytes) const {
    if (bytes.empty()) throw Error("Empty launcher configuration");
    if (bytes.front() == 0xa0) return PropertyDocument::decode(bytes);
    if (!platform_.decodeXml) throw Error("No native XML tokenizer for launcher configuration");
    return platform_.decodeXml(bytes);
}
bool OriginalLauncher::save(const std::string &name, const Bytes &bytes, bool onlyMissing) {
    const fs::path relative = fs::path("dev/nvram") / name;
    std::string host;
    if (backupRoot_.empty() || files_.registry().convertPath("/dev/nvram/"+name,host) < 0 ||
        fs::path(host) != files_.root()/relative)
        throw Error("Cabinet write requires its original destination and a separate backup root");
    if (!store_) store_ = std::make_unique<CabinetConfigStore>(files_.root(),backupRoot_);
    if (onlyMissing) return store_->createMissing(relative,bytes);
    store_->replace(relative,bytes);
    return true;
}
void OriginalLauncher::copyDefaults() {
    // Launcher copy_defaults: never refresh an existing file here. The game
    // entry has a separate, marker-driven replacement policy below.
    struct Rule { const char *source, *destination; };
    constexpr Rule rules[] = {{"ea3-config.xml","ea3-config.xml"},{"eamuse-config.xml","ea3-config.xml"},
                              {"ea3-cfg.xml","ea3-config.xml"},{"eacoin.xml","eacoin.xml"},
                              {"coin.xml","coin.xml"},{"testmode-v.xml","testmode-v.xml"}};
    for (auto rule : rules) {
        if (read(std::string("/dev/nvram/")+rule.destination)) continue;
        auto source = read(std::string("/prop/defaults/")+rule.source);
        if (!source) source = read(std::string("/prop/")+rule.source);
        if (source && save(rule.destination,*source,true)) ++results_.installedDefaults;
    }
}
void OriginalLauncher::loadConfiguration() {
    std::optional<Bytes> config;
    for (const char *name : {"/prop/ea3-config.xml","/prop/ea3-cfg.xml","/prop/eamuse-config.xml"}) {
        config = read(name);
        if (config) break;
    }
    if (!config) throw Error("Missing EA3 launcher configuration under prop");
    ea3_ = parse(*config);
    requireRoot(ea3_,"ea3");
    if (!ea3_.root.child("network")) throw Error("EA3 network node is missing");
    if (auto app = read("/prop/app-config.xml")) {
        app_ = parse(*app);
        requireRoot(app_,"param");
    } else {
        app_.root.name = "param";
        results_.appFallback = true;
    }
    for (auto &node : ea3_.root.children) if (node.name == "debug") removeField(node,"verbose");
    if (!ea3_.root.child("soft")) {
        auto ident = read("/prop/ea3-ident.xml");
        if (!ident) throw Error("Missing EA3 software identity");
        auto document = parse(*ident);
        requireRoot(document,"ea3_conf");
        const auto *soft = document.root.child("soft");
        if (!soft) throw Error("No software identity in ea3-ident.xml");
        ea3_.root.children.push_back(*soft);
        results_.identFallback = true;
    }
    const auto &soft = *ea3_.root.child("soft");
    const auto model = stringField(soft,"model",4);
    const auto dest = stringField(soft,"dest",2);
    const auto spec = stringField(soft,"spec",2);
    const auto rev = stringField(soft,"rev",2);
    auto ext = stringField(soft,"ext",11);
    if (auto bootstrap = read("/prop/bootstrap.xml")) {
        auto doc = parse(*bootstrap);
        requireRoot(doc,"config");
        const auto release = stringField(doc.root,"release_code",11);
        if (release.size() == 10 && release > ext) ext = release;
    }
    const auto build = model+":"+dest+":"+spec+":"+rev+":"+ext;
    if (build != sourceBuild) throw Error("EA3 software identity does not match the supported original build");
    const auto plug = mbrSecurityPlugProfile(build);
    code_ = plug.initCode;
    for (const auto &field : plug.profile.children)
        env_.addString("profile", field.name, field.string());
    // The supplied MBR launcher applies these fixed cabinet defaults only
    // when the corresponding property is absent. Never generate a PCB ID,
    // insert a player/card identity or persist/transmit these working nodes.
    for (auto &ids : ea3_.root.children) if (ids.name == "id") {
        if (ids.child("pcbid")) {
            const auto missing = [&](const char *key,const char *value) {
                if (!ids.child(key)) {
                    appendText(ids,key,value);
                    results_.usedOfflineCabinetDefaults = true;
                }
            };
            missing("hardid","0100DEADBEEF");
            missing("softid","012199999999");
            missing("accountid","012018008135");
        }
        break;
    }
    if (const auto *ids = ea3_.root.child("id")) {
        const auto add = [&](const char *source, const char *key) {
            auto value = stringField(*ids,source,21);
            if (!value.empty()) env_.addString("profile",key,value);
        };
        add("pcbid","system_id"); add("hardid","hardware_id");
        add("softid","license_id"); add("softid","software_id"); add("accountid","account_id");
    }
}
void OriginalLauncher::initializeIdentity() {
    if (app_.root.name != "param" || !code_[0]) throw Error("Game init requires launcher configuration");
    korea_ = identity_.apply(code_);
    // 1005B580 only populates the account field while it is empty. The
    // original missing-value display is not an authentication credential.
    if (account_.empty()) {
        const auto *id = referAvsProperty(env_.root(),"/env/profile/account_id").node;
        results_.accountFound = id && id->type == 11 && id->value.size() <= 32;
        account_ = results_.accountFound ? id->string() : std::string(24,'-');
    }
}
bool OriginalLauncher::repair(const char *name, const char *root, const char *marker) {
    auto data = read(std::string("/dev/nvram/")+name);
    if (!data) return false;
    auto doc = parse(*data);
    requireRoot(doc,root);
    if (referAvsProperty(doc.root,marker).node) return true;
    auto defaults = read(std::string("/prop/defaults/")+name);
    if (!defaults) return false;
    auto replacement = parse(*defaults);
    requireRoot(replacement,root);
    if (!referAvsProperty(replacement.root,marker).node)
        throw Error("Cabinet default is missing its required game marker");
    save(name,*defaults,false);
    ++results_.rebuiltFiles;
    return true;
}
void OriginalLauncher::rebuildNvram() {
    const bool ea3 = repair("ea3-config.xml","ea3","pos/coin/mode_reflesia");
    const bool coin = repair("eacoin.xml","opt","eacoin/game/nstart");
    results_.rebuildSucceeded = ea3 && coin;
}
bool OriginalLauncher::cabinetServiceEnabled(uint32_t regionSetting) const {
    // 1005C390 defaults to enabled and reads one typed byte only in mode 3.
    if (regionSetting!=3) return true;
    try {
        const auto bytes=read("/dev/nvram/ea3-config.xml");
        if (!bytes) return true;
        const auto doc=parse(*bytes);
        const auto *flag=referAvsProperty(doc.root,"option/service").node;
        if (doc.root.name=="ea3" && flag && flag->type==3 && !flag->array && flag->value.size()==1)
            return flag->value.front()!=0;
    } catch (const Error &) {
        // A failed optional read leaves the original default unchanged.
    }
    return true;
}
bool OriginalLauncher::checkApsManager() {
    const auto data = read("/dev/nvram/ea3-config.xml");
    if (!data) return false;
    auto doc = parse(*data);
    requireRoot(doc,"ea3");
    const auto *aps = referAvsProperty(doc.root,"option/apsmanager").node;
    if (!aps || aps->type != 3 || aps->value.size() != 1) return false;
    results_.apsMatched = aps->value.front() == uint8_t(korea_);
    return results_.apsMatched;
}
Property &OriginalLauncher::prepareOfflineEa3() {
    if (!results_.apsMatched) throw Error("EA3 preparation requires the game entry checks");
    auto &root = ea3_.root;
    auto soft = std::find_if(root.children.begin(),root.children.end(),[](const Property &node) {
        return node.name == "soft";
    });
    if (soft == root.children.end()) throw Error("EA3 software node missing after game entry");
    const std::string_view code(reinterpret_cast<const char *>(code_.data()),code_.size());
    const char *names[] = {"model","dest","spec","rev","ext"};
    const std::string_view parts[] = {code.substr(0,3),code.substr(3,1),code.substr(4,1),
                                      code.substr(5,1),code.substr(6)};
    for (auto name : names) removeField(*soft,name);
    std::string label;
    for (size_t i = 0; i < 5; ++i) {
        appendText(*soft,names[i],parts[i]);
        if (i) label.push_back(':');
        label.append(parts[i]);
    }
    env_.setProfileString("soft_id_code",label);
    // The offline profile does not launch SmartEA or override the service URL.
    // Parsing a configured endpoint is separate from contacting it.
    return root;
}
void OriginalLauncher::releaseBootDocuments() {
    // Launcher EA3 wrapper: retire the application property before the EA3 property.
    app_ = {};
    ea3_ = {};
}
std::optional<PropertyDocument> OriginalLauncher::readUploader() const {
    auto bytes = read("/prop/uploader.xml");
    if (!bytes) return std::nullopt;
    if (bytes->size() > 0x100000) throw Error("Uploader configuration exceeds AVS workspace");
    return parse(*bytes);
}
std::optional<PropertyDocument> OriginalLauncher::readShareConfig(std::string_view path) const {
    auto data = read(path);
    if (!data) return std::nullopt;
    return parse(*data);
}
std::optional<Bytes> OriginalLauncher::readBookkeeping(unsigned bank) const {
    if (bank >= 3) throw Error("Invalid bookkeeping bank");
    return read("/dev/nvram/bookkeep" + std::to_string(bank) + ".xml");
}
std::optional<PropertyDocument> OriginalLauncher::readEacoinOptions(AvsArenaSpan work) const {
    if (!work.data || work.size < 848 || work.size > INT32_MAX) return std::nullopt;
    auto data = read("/dev/nvram/eacoin.xml");
    if (!data) return std::nullopt;
    return parse(*data);
}
std::optional<PropertyDocument> OriginalLauncher::readGameRecord(OriginalCabinet::Record key) const {
    const auto data=read(std::string("/dev/nvram/rb_")+OriginalCabinet::key(key)+".xml");
    if(!data)return std::nullopt;
    return parse(*data);
}
bool OriginalLauncher::writeGameOptions(OriginalCabinet::Prices prices) {
    // No backup root means read-only verification. Never substitute a cached
    // copy or feed the requested bytes directly into the reload path.
    if(backupRoot_.empty())return false;
    return save("eacoin.xml",prices.xml(),false);
}
bool OriginalLauncher::writeTestBook(const OriginalCabinet::BookRecord &record) {
    if (backupRoot_.empty())
        return false;
    return save("rb_book.xml", OriginalCabinet::encodeBook(record), false);
}
bool OriginalLauncher::writeTestGame(const OriginalCabinet::GameRecord &record) {
    if (backupRoot_.empty())
        return false;
    return save("rb_game.xml", OriginalCabinet::encodeGame(record), false);
}
bool OriginalLauncher::writeTestSound(const OriginalCabinet::SoundRecord &record) {
    if (backupRoot_.empty())
        return false;
    return save("rb_sound.xml", OriginalCabinet::encodeSound(record), false);
}
bool OriginalLauncher::writeTestClock(const OriginalCabinet::ClockRecord &record) {
    if (backupRoot_.empty())
        return false;
    return save("rb_clock.xml", OriginalCabinet::encodeClock(record), false);
}
bool OriginalLauncher::writeTestNetwork(const OriginalCabinet::NetworkRecord &record) {
    if (backupRoot_.empty())
        return false;
    return save("rb_net.xml", OriginalCabinet::encodeNetwork(record), false);
}
std::optional<PropertyDocument> OriginalLauncher::readCoinOptions(AvsArenaSpan work) const {
    // The POS arena bounds the decoded tree, not the byte count of a
    // whitespace-padded XML stream. read() retains the launcher input cap.
    if (!work.data || !work.size || work.size>INT32_MAX) throw Error("Invalid POS option workspace");
    auto data=read("/dev/nvram/coin.xml");
    if (!data) return std::nullopt;
    return parse(*data);
}
std::optional<PropertyDocument> OriginalLauncher::readKeepalive(AvsArenaSpan work) const {
    std::unique_ptr<AvsMountedFile> file;
    if (!work.data || work.size!=1456) throw Error("Invalid keepalive property workspace");
    if (files_.registry().open("/dev/nvram/keepalive.xml",file,1,0644)<0 || !file) return std::nullopt;
    size_t size=0;
    while (size < work.size) {
        const auto n=file->read(work.data+size,uint32_t(work.size-size));
        if(n<0) return std::nullopt;
        if(!n) break;
        size+=size_t(n);
    }
    uint8_t extra;
    if((size==work.size && file->read(&extra,1)!=0) || file->close()<0) return std::nullopt;
    return parse(Bytes(work.data,work.data+size));
}
} // namespace rb
