#include "rb/OriginalGameMain.hpp"
#include "rb/OriginalLauncher.hpp"
#include "rb/MusicSheet.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsBootClock.hpp"
#include "rb/Ea3Eacoin.hpp"
#include "rb/Ea3EventLoop.hpp"
#include "rb/Ea3Keepalive.hpp"
#include "rb/Ea3Pos.hpp"
#include "rb/AvsMount.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/Binary.hpp"
#include "rb/OriginalTestFlow.hpp"
#include <chrono>
#include <cstring>
#include <thread>
#include <utility>

namespace rb {
void OriginalProcesses::Application::bind(AppServices &app,OriginalGameData &data,
        const OriginalGameTables &tables,OriginalGameNetwork &network,OriginalSystemSound &audio,
        AvsArenaSpan display,unsigned region,std::function<uint64_t(unsigned)> clock,
        OriginalGameData::Location location,std::function<void(unsigned)> clearDeadline,
        std::function<void(std::string_view)> post,std::function<void(unsigned,double)> timing) {
    if (!app.selection || !app.selection->gameStatus || !display.data || display.size < 760 ||
        !clock || !location || !clearDeadline || !post || !timing)
        throw Error("Incomplete application services");
    auto &selection = *app.selection;
    const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
    if (cabinet.size < 252) throw Error("Missing application cabinet fields");
    const auto field = [cabinet](unsigned offset) {
        uint32_t value;
        std::memcpy(&value,cabinet.bytes+offset,4);
        return value;
    };
    app.runtime = this;
    event = std::move(post);
    coinSound = [&audio] { audio.play(0x2000); };
    photoInputs = [&data,region] {
        using Kind = OriginalGameData::Kind;
        const auto phase = data.block(data.owner(Kind::phase));
        const auto account = data.block(data.owner(Kind::account));
        const auto player = data.block(data.owner(Kind::playerInfo));
        int32_t count;
        std::memcpy(&count,player.bytes+224,4);
        return PhotoWindow::Inputs{phase.bytes[196]!=0,phase.bytes[208]!=0,
                                   account.bytes[24]!=0,region,count};
    };
    photoCue = [&audio](unsigned id) { audio.play(int32_t(0x2000+80*id)); };
    ratio = [field] { return field(64); };
    creditSettings = [field] {
        return std::array<bool,2>{field(4)==1,uint16_t(field(60))==1};
    };
    refreshClock = [this,field,clock] { shop.sample(uint32_t(clock(0)/1000),field(56)); };
    app.prepare = [this,&network] {
        // 100837F0 is idempotent for the application lifetime.
        if (!prepared) network.resetAuxiliary();
        prepared = true;
    };
    app.configure = [this,&selection,&audio,field,display,clock] {
        if (!prepared) throw Error("Application devices not prepared");
        shop.configure(uint32_t(clock(0)/1000),field(56),field(44),field(40)==1);
        // 100A6EE0 samples before publishing the enable flag. 100A6FD0
        // samples again and supplies the live closing state.
        refreshClock();
        refreshClock();
        audio.configureCabinet(int32_t(field(204)),int32_t(field(208)));
        const uint32_t white = 0xffffffffu;
        std::memcpy(display.data+736,&white,4);
        started = uint32_t(clock(1)/1000);
        selection.testRequested = false;
        selection.testEnabled = true;
        configured = true;
    };
    selection.afterTest = [this] { shop.testing = false; };
    selection.checkAF000 = [&selection,field] { return selection.mode != 3 || field(248) == 1; };
    selection.checkA08F0 = [&selection] { return selection.ownerState == 6 && selection.enable28; };
    if (app.logo) app.logo->timeState = [this] { return shop.state; };
    app.enter = [this,&app,&selection,&data,&tables,&network,&audio,region,clock,location,
                 clearDeadline,timing](unsigned child) {
        if (!configured) throw Error("Application entry before configuration");
        // 100ED7F0 only assigns work to these seven jump-table entries.
        switch (child) {
        case 1: case 28:
            creditMode = 2;
            break;
        case 4:
            clearDeadline(3);
            clearDeadline(4);
            creditMode = 0;
            started = uint32_t(clock(1)/1000);
            data.setAlternateMode(selection.serviceNotice() && region == 2);
            break;
        case 32:
            data.setAlternateMode(selection.serviceNotice() && region == 2);
            data.resetSession(tables,[clock] { return clock(1); },location);
            break;
        case 3: case 38:
            network.resetAuxiliary();
            if (app.cardEntry && app.cardEntry->releaseSessionOwner)
                app.cardEntry->releaseSessionOwner();
            timing(20,1.);
            data.cancelCardSession();
            creditMode = 2;
            audio.stopSceneVoices();
            break;
        case 31: {
            const auto account = data.block(data.owner(OriginalGameData::Kind::account));
            const auto common = data.block(data.owner(OriginalGameData::Kind::common));
            if (selection.mode == 3 || common.bytes[4] || account.bytes[28]) break;
            const bool premium = account.bytes[23] != 0;
            // 100A0660, ordinal 34 with count one. The local POS provider
            // owns the result and has no score submission transport.
            if (!selection.mode)
                event(premium ? "/coin/pp_event_p_play" :
                      account.bytes[22] ? "/coin/pp_event_p_n_play" : "/coin/pp_event_play");
            else if (selection.mode == 1)
                event(premium ? "/coin/pp_a_event_p_play" : "/coin/pp_a_event_play");
            else if (selection.mode == 2)
                event(premium ? "/coin/pt_event_p_play" : "/coin/pt_event_play");
            break;
        }
        }
    };
}
void OriginalProcesses::Application::bindAttract(AppServices &app,NetworkUpdate &update,
        OriginalGameData &data,const OriginalGameTables &tables,OriginalBm2d &graphics,
        OriginalSystemSound &audio,AvsNativeFilesystem &files,AvsTasks &tasks,OriginalRandom &random,
        unsigned region,unsigned language,AvsArenaSpan display,OriginalGameData::Clock clock,
        std::function<void(unsigned,double)> timing) {
    if (!app.logo || !app.title || !app.license || !app.scene4 || !app.selection ||
        !slotBalance || !timing || !clock) throw Error("Incomplete attract bindings");
    auto &logo = *app.logo;
    auto &license = *app.license;
    auto &title = *app.title;
    auto &selection = *app.selection;
    auto &flow = *app.scene4;
    update.files = &files.registry();
    update.render = display;
    update.milliseconds = clock;
    update.tasks = &tasks;
    // The offline branch has no online request owner. Its admission
    // failure is handled by 100E9A30 without inventing a response.
    update.exit = [&graphics] { graphics.clearTemporarySprites(); };
    app.networkUpdate = &update;
    const auto phase = data.block(data.owner(OriginalGameData::Kind::phase));
    std::memcpy(&logo.variant,phase.bytes+52,4);
    logo.tasks = &tasks;
    logo.region = region;
    graphics.bindLogoGraphics(logo,tables,files);
    auto releaseLogo = logo.exit;
    logo.exit = [releaseLogo,&audio,&graphics] {
        audio.stopSceneVoices();
        releaseLogo();
        graphics.clearTemporarySprites();
    };
    logo.prepare = [&app,timing] {
        timing(20,1.);
        if (app.overlays) app.overlays->hide();
    };
    logo.finishWarning = [&audio] { audio.play(0x2000+3*80); };
    logo.fade = [this,timing](unsigned mode,unsigned frames) {
        if (!frames) throw Error("Empty attract fade");
        pendingFadeTicks = frames;
        fadeMode = mode;
        fadeDone = false;
        // 10077600 only reverses a fade during title entry. Keep the
        // independent 70 BPM title display mode in that case.
        if (frames != 10) timing((mode&1) ? 2 : 1,frames);
    };
    logo.checkA5FA0 = [this,&selection] {
        return shop.state != 2 && shop.state != 3 && selection.checkAF000() &&
               !selection.ownerState.value_or(0) && !selection.serviceNotice();
    };
    logo.checkA5FF0 = [this,&logo] { return logo.checkA5FA0() && readerActive; };
    logo.checkA5EF0 = [this,&flow] {
        return flow.eventMode || flow.freePlay ? panelHeld : flow.startCoins().value_or(0)>0;
    };
    logo.advanceServices = [this,&flow,&logo,clock] {
        // 100EB5D0 retains separate gesture and inactivity counters.
        auto &state = flow.counterA;
        auto &ticks = flow.counterB;
        if (state == 0 && panelPressed) {
            if (ticks >= 180 && slotBalance() == std::array<int32_t,2>{0,0}) state = 1;
            ticks = 1;
        } else if (state == 1 || state == 2) {
            if (ticks >= 60) state = 0;
            else if (panelPressed) ++state;
            ++ticks;
        } else if (state == 3 && (!panelHeld || ticks >= 120)) {
            state = panelHeld ? 4 : 0;
            ticks = 1;
        } else if (state == 4 && (panelPressed || ticks >= 1200)) {
            state = 0;
            ticks = 181;
        } else ++ticks;
        if (coinActive || logo.checkA5FF0() || panelPressed) started = uint32_t(clock()/1000);
    };
    license.checkA5DF0 = [&selection] { return selection.serviceNotice(); };
    license.load = [&data,&tables,&files] {
        const auto common = data.block(data.owner(OriginalGameData::Kind::common));
        const auto music = data.block(data.owner(OriginalGameData::Kind::musicInfo));
        return License::read(files,tables,[&](uint32_t id) {
            uint32_t value;
            std::memcpy(&value,music.bytes+0x1ebe30+144*id,4);
            return value;
        },common.bytes[6]!=0);
    };
    title.tasks = &tasks;
    title.render = display;
    title.random = &random;
    title.timing = timing;
    title.sound = [&audio](unsigned slot) { audio.play(int32_t(0x2000+slot*80)); };
    title.stopSound = [&audio] { audio.stopSceneVoices(); };
    title.touchSound = [&audio] { audio.setAttractVolume(0,false); };
    title.coinActive = [this] { return coinActive; };
    title.fadeDone = [this] { return fadeDone; };
    title.indicators = [this,&logo,&data,&flow,region] {
        const auto phase = data.block(data.owner(OriginalGameData::Kind::phase));
        const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
        uint16_t flag;
        std::memcpy(&flag,cabinet.bytes+62,2);
        const bool free = !flag && (region == 0 ? phase.bytes[160] : region == 1 ? phase.bytes[172] : 0);
        const bool allowed = logo.checkA5FA0();
        return Title::Indicators::select(allowed,region,shop.state,free,flow.eventMode,flow.freePlay,
                                        allowed && walletAvailability ? walletAvailability() : 2);
    };
    title.startCost = [this,&data,&flow] {
        const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
        uint32_t index;
        std::memcpy(&index,cabinet.bytes+68,4);
        const auto value = slotBalance();
        return Title::Prompt::price(index,ratio(),value[0],value[1],flow.eventMode,flow.freePlay);
    };
    graphics.bindTitleGraphics(title,tables,files,language);
}
void OriginalProcesses::ServiceNotice::bind(OriginalGameData &data,OriginalSystemSound &audio,
        OriginalBm2d &graphics,AvsTasks &worker,AvsArenaSpan display,
        std::function<void(unsigned,double)> timing) {
    if (!timing || !display.data || display.size < 760) throw Error("Invalid service notice bindings");
    tasks = &worker;
    render = display;
    prepare = [&audio,timing] {
        audio.stopSceneVoices();
        timing(20,1.);
    };
    decode = [&graphics](std::string_view text) { return graphics.fonts().decode932(text); };
    alternate = [&data] {
        const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
        if (cabinet.size < 16) throw Error("Missing service notice language");
        uint32_t language;
        std::memcpy(&language,cabinet.bytes+12,4);
        return language != 0;
    };
    primitives = [&graphics] {
        graphics.setProgressEnabled(true);
        return graphics.state().progressLayers;
    };
    release = [&graphics] { graphics.setProgressEnabled(false); };
}
void OriginalProcesses::Scene4::bind(OriginalGameData &data,const OriginalGameTables &tables,
        OriginalSystemSound &audio,AppSelection &selection,unsigned region,
        OriginalGameData::Clock clock,OriginalGameData::Location location,
        std::function<std::optional<int32_t>()> credits) {
    if (!clock || !location || !credits) throw Error("Missing attract flow services");
    reset = [&data,&tables,clock,location] { data.resetSession(tables,clock,location); };
    initializeData = [this,&data] {
        data.resetContinuation();
        const auto cabinet = data.block(data.owner(OriginalGameData::Kind::cabinet));
        if (cabinet.size < 204) throw Error("Short attract cabinet record");
        uint32_t mode;
        uint16_t free;
        std::memcpy(&mode,cabinet.bytes+4,4);
        std::memcpy(&free,cabinet.bytes+60,2);
        std::memcpy(&volume,cabinet.bytes+200,4);
        eventMode = mode == 1;
        freePlay = free == 1;
    };
    sound = [&audio](int level,bool enabled) { audio.setAttractVolume(level,enabled); };
    checkA5E60 = [&selection,region] { return selection.attractNotice(region); };
    startCoins = std::move(credits);
}
void OriginalProcesses::PostCaution::bindModeSession(OriginalGameData &data,const OriginalGameTables &tables,
                                                     OriginalGameNetwork &network,OriginalSystemSound &audio,
                                                     OriginalRandom &stream,
                                                     std::function<uint64_t()> clock,
                                                     std::function<void(std::string_view)> event,
                                                     std::function<uint32_t()> area,
                                                     OriginalGameData::Location location,
                                                     std::function<void(uint32_t)> duration) {
    if (!clock || !event || !area || !location || !duration) throw Error("Missing mode services");
    networkMode = [&network] { return network.modeFlag(); };
    alternate = [&data] {
        return data.block(data.owner(OriginalGameData::Kind::common)).bytes[4] != 0;
    };
    equipModeItem = [&data,&tables](unsigned group,unsigned id) {
        data.equipModeItem(tables,group,id);
    };
    prepareMode = [&data,&tables] { data.prepareMode(tables); };
    beginBattle = [&data,&tables](bool local) { data.beginBattle(tables,local); };
    beforeBattleScene = [&data,&tables](unsigned id) { data.beforeBattleScene(tables,id); };
    nextBattleScene = [&data](unsigned id) { return data.nextBattleScene(id); };
    endLocalBattle = [&network] { network.resetSession(); };
    cardOutSignedIn = [&data] {
        return data.block(data.owner(OriginalGameData::Kind::account)).bytes[24] != 0;
    };
    finishGuestPlay = [&data,&network,clock] {
        data.finishGuestPlay(clock);
        network.resetAuxiliary();
    };
    startEndMusic = [&audio] { audio.loopEffect(0x5b14); };
    stopEndAudio = [&audio] { audio.stopSceneVoices(); };
    recordGuestDuration = [&data,duration] { duration(data.guestDuration()); };
    resetGuest = [&data,&tables,clock,location] {
        // 100BCB40, no signed-in session owner on the guest path.
        data.cancelCardSession();
        data.resetSession(tables,clock,location);
    };
    gameOverVoice = [&stream] {
        // 100A6690 selects one of the four commands at 10292614.
        return int32_t(0x2000+80*(127+(stream.next()&3)));
    };
    postCoinEnd = [event] { event("/coin/end"); };
    enterMusicSelect = [&data,&tables,clock] { return data.enterMusicSelect(tables,clock); };
    prepareMusicSelect = [&data] { return data.prepareMusicSelect(); };
    musicPanelRecords = [&data](uint8_t *p,size_t n) { data.musicPanelRecords(p,n); };
    musicFriends = [&data,&tables,clock] { return data.musicFriends(tables,clock); };
    friendRecommendations = [&data] { return data.friendRecommendations(); };
    musicMemory = [&data,&tables](bool enabled) { return data.musicMemory(tables,enabled); };
    beginMusicSession = [&data,&network,&stream](bool levels) {
        const auto &setup = data.battle().setup;
        uint32_t mode, side;
        std::memcpy(&mode,setup.data(),4);
        std::memcpy(&side,setup.data()+0xd8,4);
        network.beginMusicSession(mode,side,stream);
        data.setMusicLevelDisplay(levels);
    };
    pollMusicSession = [&data,&network](bool cancel) {
        const auto account = data.block(data.owner(OriginalGameData::Kind::account));
        const auto profile = data.block(data.owner(OriginalGameData::Kind::playerInfo));
        return network.pollMusicSession(cancel,account.bytes,account.size,profile.bytes,profile.size);
    };
    musicBaseAnimated = [&data](unsigned song,unsigned difficulty) {
        const auto records = data.block(data.owner(OriginalGameData::Kind::musicRecord));
        if (song >= 945 || difficulty >= 4) throw Error("Invalid card score index");
        const auto offset = 4+148*(song+945*difficulty);
        if (offset+48 > records.size) throw Error("Missing card score record");
        int32_t values[2];
        std::memcpy(values,records.bytes+offset+40,sizeof(values));
        return values[0] >= 10000 && values[1] >= 10000;
    };
    preview.busy = [&audio] { return audio.musicPending(); };
    preview.stop = [&audio] { audio.stopFirstStream(); };
    preview.request = [&tables,&audio](unsigned song) {
        const auto &name = tables.unlockSongs.at(song).previewStem;
        if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
                            std::string::npos) throw Error("Invalid music preview name");
        return audio.requestMusic("/data/sound/2dx2/"+name+"_pre.2dx",true) == 0;
    };
    preview.play = [&audio] {
        const auto state = audio.state();
        return !state.musicPending && state.musicResult == 0 && state.musicEntries && audio.play(1,50) == 0;
    };
    musicEntry = [&data] {
        const auto *setup = data.battle().setup.data();
        const auto *account = data.block(data.owner(OriginalGameData::Kind::account)).bytes;
        const auto *stage = data.block(data.owner(OriginalGameData::Kind::stageResult)).bytes;
        auto read = [](const uint8_t *p) {
            uint32_t value;
            std::memcpy(&value,p,4);
            return value;
        };
        return MusicEntry{read(setup+0x64),setup[16] != 0,
                          !read(stage+10684) && (!account[24] || int32_t(read(account+32)) <= 1),
                          read(data.block(data.owner(OriginalGameData::Kind::cabinet)).bytes+4) == 1,
                          read(setup) == 1,account[24] != 0};
    };
    describeMusic = [&data,&tables](unsigned song,unsigned difficulty,bool levels) {
        return data.describeMusic(tables,song,difficulty,levels);
    };
    changeMusicDifficulty = [&data,&tables,clock](AvsArenaSpan catalog,AvsArenaSpan folder,unsigned difficulty) {
        data.changeMusicDifficulty(tables,clock,catalog,folder,difficulty);
    };
    changeMusicDisplay = [&data](bool levels) { data.setMusicLevelDisplay(levels); };
    confirmMusic = [&data](unsigned song,unsigned difficulty,unsigned reason) {
        return data.confirmMusic(song,difficulty,reason);
    };
    initialMusicChoice = [&data,&tables] { return data.initialMusicChoice(tables); };
    restoreMusicFolder = [&data,&tables,clock](AvsArenaSpan catalog,AvsArenaSpan folder) {
        return data.restoreMusicFolder(tables,clock,catalog,folder);
    };
    buildMusicFolder = [&data,&tables,clock](AvsArenaSpan catalog,AvsArenaSpan folder) {
        data.buildMusicFolder(tables,clock,catalog,folder);
    };
    finishMusicSelect = [&data,&tables,&network] { return data.finishMusicSelect(tables,network.modeFlag()); };
    matchingAvailable = [&network] { return network.matchingAvailable(); };
    submitLocalSelection = [&network] { network.submitLocalSelection(); };
    finishLocalSelection = [&network] { return network.finishLocalSelection(); };
    singleBattleEvent = [&data,event](bool local,unsigned difficulty) {
        if (!local) data.setSingleBattleDifficulty(difficulty);
        event(local ? "/coin/single_local" : "/coin/single_online");
    };
    prepareBattleStage = [&data,&tables,&network,&stream,clock,area](const StageChoice &choice) {
        data.prepareBattleStage(tables,clock,stream,choice,network.battleSide(),area());
    };
    prepareVersus = [&data,&tables](AvsArenaSpan scene) {
        // 100B7EA0 snapshots the selected stage and current player options.
        if (!scene.data || scene.size < 0x1b8) throw Error("Missing VS owner");
        using Kind = OriginalGameData::Kind;
        const auto *stages = data.block(data.owner(Kind::stageResult)).bytes;
        const auto *config = data.block(data.owner(Kind::playerConfig)).bytes;
        auto read = [](const uint8_t *p) {
            uint32_t value;
            std::memcpy(&value,p,4);
            return value;
        };
        auto write = [&](unsigned field,uint32_t value) { std::memcpy(scene.data+field,&value,4); };
        const auto index = read(stages+10684);
        const auto *row = stages+4+1780*(index <= 5 ? index : 0);
        write(396,read(row+8));
        write(400,read(row+12));
        scene.data[419] = !(read(row+284)&4);
        scene.data[420] = !read(row+284);
        write(380,scene.data[419] ? read(config+196) : 0);
        write(384,read(config+204));
        write(388,read(config+200));
        scene.data[421] = scene.data[420] ? config[224] : 0;
        const auto filter = read(row+288);
        write(392,row[28] ? UINT32_MAX : filter);
        if (filter != UINT32_MAX && !row[28]) write(388,0);
        scene.data[417] = !row[28];
        scene.data[418] = !row[28] && read(row) != 3 && read(scene.data+392) == UINT32_MAX;
        if (!read(row) && read(row+4) <= 3 && read(scene.data+392) &&
            read(data.block(data.owner(Kind::playerParam)).bytes+32))
            throw Error("Profile VS parameter 10084D10 unavailable");
        return data.versusSetup(tables);
    };
    prepareStageNotes = [&data,clock] { data.prepareStageNotes(clock); };
    finishVersus = [&data,&stream](const VersusFrame &frame) { data.finishVersus(frame,stream); };
    stagePackages = [&data] { return data.stagePackages(); };
    resultAwards = [&data,&tables] { return data.resultAwards(tables); };
    resultGradeItems = [&data,&tables,clock] { data.resultGradeItems(tables,clock); };
    resultPlayer = [&data,&tables,&network](unsigned side) {
        const auto &record = network.record();
        return data.resultPlayer(tables,side,record.size() > 12865 && !record[12865]);
    };
    resultMusic = [&data,&tables] { return data.resultMusic(tables); };
    prepareResultSkill = [&data,&tables](AvsArenaSpan scene) { return data.prepareResultSkill(tables,scene); };
    loadStageResultPackages = [&data](const auto &load) { data.loadStageResultPackages(load); };
    stageRequest = [&data,&tables,clock] { return data.stageRequest(tables,clock); };
    supplementalTouch = [&data] {
        const auto phase = data.block(data.owner(OriginalGameData::Kind::phase));
        if (phase.size <= 184) throw Error("Missing supplemental touch setting");
        return phase.bytes[184] != 0;
    };
    stageHint = [&data,&tables] { return data.takeStageHint(tables); };
    writeStageResult = [&data,&tables,clock](const auto &stage,auto modes,StageRecording recording) {
        data.writeStageResult(stage,modes,recording,clock);
        data.updateStageRecord(stage,clock);
        data.updateGuestStageCounters(tables,stage,clock);
        data.collectStageUnlocks(tables,clock);
    };
    stageController = [&data,&tables,&stream](const MusicSheet &sheet) {
        return data.startBattleController(tables,sheet,stream);
    };
    stopVersusSound = [&audio] { audio.stopEffect(189); };
    resetResultSession = [&network] { network.resetSession(); };
    leaveResult = [&network] { network.leaveResult(); };
    resultExtra = [&data] {
        return data.block(data.owner(OriginalGameData::Kind::playerInfo)).bytes[212] != 0;
    };
    startResultSound = [&audio] {
        // 10051CF0 and 10053820 select variation two after stopping slot 189.
        audio.setVariationVolume(0x5b12,127);
        audio.loopEffect(0x5b12);
    };
    fadeVersusSound = [&audio] { audio.fadeEffect(189,498); };
    modeInfoSeen = [&data](unsigned id) { return data.modeInfoSeen(id); };
    markModeInfo = [&data](unsigned id) { data.markModeInfo(id); };
    resetModeSession = [&network] { network.resetSceneCompletion(); };
    collectUnlocks = [&data,&tables,clock] { return data.collectModeUnlocks(tables,clock); };
    beginModeChoice = [&network] { return network.beginModeChoice(); };
    submitModeChoice = [&network](unsigned mode) { network.submitModeChoice(mode); };
    takeModeChoice = [&network] { return network.takeModeChoice(); };
    confirmMode = [&audio,event](unsigned mode) {
        constexpr const char *events[] = {
            "/coin/mode_online","/coin/mode_local","/coin/mode_reflesia","/coin/mode_dojo"
        };
        constexpr int voices[] = {97,100,98,99};
        if (mode >= 4) throw Error("Mode event out of range");
        event(events[mode]);
        audio.stopSceneVoices();
        audio.play(0x2000+191*80);
        audio.play(0x2000+voices[mode]*80);
    };
    modePhases = [&data] {
        auto *p = data.block(data.owner(OriginalGameData::Kind::phase)).bytes;
        std::array<unsigned,4> values{};
        for (unsigned i = 0; i < 4; ++i) std::memcpy(&values[i],p+0x54+16*i,4);
        return values;
    };
    character = [&data] {
        const auto block = data.block(data.owner(OriginalGameData::Kind::playerConfig));
        uint32_t value;
        std::memcpy(&value,block.bytes+8,4);
        return value;
    };
}

void OriginalProcesses::PostCaution::bindStageFiles(AvsMountRegistry &files,OriginalSystemSound &audio,
                                                    std::function<void()> cancel) {
    loadStageSheet = [&files](const StageRequest &request) { return readStageSheet(files,request); };
    restoreStageBank = [&audio] {
        // 10161BF0 calls 1006BA30 with a zero asynchronous flag.
        // The original retains the music service result and continues.
        audio.requestMusic("/data/sound/2dx2/sounddummy.2dx",false);
    };
    requestStageMusic = [&audio,cancel](const std::string &path) {
        // 100A6570 waits for the AVS music worker before the sheet read.
        if (audio.requestMusic(path,true) != 0) return false;
        while (audio.musicPending()) {
            if (cancel) cancel();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto state = audio.state();
        return !state.musicResult && state.musicEntries != 0;
    };
}
void OriginalProcesses::PostCaution::bindTutorialAudio(OriginalSystemSound &audio,
                                                       std::function<void()> cancel) {
    stopTutorialStream = [&audio] { audio.stopFirstStream(); };
    playTutorialStream = [&audio] { return audio.play(1,50) == 0; };
    tutorialStreamMs = [&audio] { return audio.firstStreamMilliseconds(); };
    cleanupTutorial = [&audio](bool completed) {
        audio.stopSceneVoices();
        if (completed) audio.loopEffect(0x2000+189*80+1); // 100BE230
    };
    tutorialHoldSound = [&audio](bool active) {
        constexpr unsigned id = 0x3950;
        if (active) audio.loopEffect(id);
        else audio.stopEffect((id-0x2000)/80);
    };
    finishTutorial = [&audio] {
        audio.stopSceneVoices();
        if (audio.requestMusic("/data/sound/2dx2/sounddummy.2dx",false) ||
            audio.state().musicResult != 0)
            throw Error("Tutorial dummy bank unavailable");
    };
    setTutorialLevel = [&audio](uint32_t id,int16_t level) {
        audio.setVariationVolume(id,level);
    };
    primeTutorialEffect = [&audio](uint32_t id) {
        // 10163DE0 continues even when an individual voice cannot play.
        audio.primeEffect(id);
    };
    requestTutorialMusic = [&audio,cancel] {
        // 1015E180 requests the mounted original bank and waits for its worker.
        if (audio.requestMusic("/data/sound/2dx2/4k02_radetzky.2dx",true)) return false;
        while (audio.state().musicPending) {
            if (cancel) cancel();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto sound = audio.state();
        return sound.musicResult == 0 && sound.musicEntries != 0;
    };
}


OriginalWindow OriginalWindow::forMode(uint32_t mode) {
    const uint32_t scale = mode == 2 ? 2 : mode == 3 ? 4 : 1;
    return {768 / scale, 1360 / scale, mode == 0, mode == 4};
}
namespace {
OriginalDeviceSetup::Quad quad(bool invert) {
    constexpr float left = -0.5f, top = -0.5f, right = 767.5f, bottom = 1359.5f;
    const float a = invert ? 1.0f : 0.0f, b = 1.0f - a;
    return {{{left, top, 0, 1, 0xffffffffu, a, a},
             {right, top, 0, 1, 0xffffffffu, b, a},
             {right, bottom, 0, 1, 0xffffffffu, b, b},
             {left, bottom, 0, 1, 0xffffffffu, a, b}}};
}
class DefaultMemory {
  public:
    using Block = std::unique_ptr<uint8_t[]>;
    Block allocate(size_t size) const {
        return std::make_unique<uint8_t[]>(size);
    }
};
void write(uint8_t *ptr, uint32_t value) {
    std::memcpy(ptr, &value, 4);
}
void scalar(uint8_t *ptr, float value) {
    std::memcpy(ptr, &value, 4);
}
// 10078940 sets the two-dimensional sprite defaults before the caller
// supplies a texture binding, rectangle, tint and transformed vertices.
void prepareQuad(uint8_t *base, const OriginalDeviceSetup::Quad &vertices, uint32_t texture) {
    const bool target = texture != 0;
    scalar(base, target ? 383.5f : 30.0f);
    scalar(base + 4, target ? 679.5f : 30.0f);
    scalar(base + 8, target ? 768.0f : 64.0f);
    scalar(base + 12, target ? 1360.0f : 64.0f);
    scalar(base + 16, 1);
    scalar(base + 20, 1);
    scalar(base + 24, target ? 3.1415927f : 0.0f);
    scalar(base + 28, 384);
    scalar(base + 32, 680);
    for (unsigned i = 0; i < 4; ++i) {
        scalar(base + 36 + 12 * i, i & 1 ? (target ? 1.0f : 192.0f) : 0.0f);
        scalar(base + 40 + 12 * i, i & 2 ? (target ? 1.0f : 144.0f) : 0.0f);
        write(base + 44 + 12 * i, UINT32_MAX);
    }
    write(base + 100, texture);
    write(base + 104, 3);
    write(base + 124, 1);
    static_assert(sizeof(OriginalDeviceSetup::Vertex) == 28, "Original XYZRHW vertex layout");
    std::memcpy(base + 128, vertices.data(), sizeof(vertices));
}
} // namespace
OriginalDeviceSetup OriginalDeviceSetup::prepare(bool fullscreen, uint32_t region) {
    OriginalDeviceSetup out;
    // +28 is the local window binding. The rendering dimensions do not
    // change for the smaller desktop window modes.
    out.presentation = {width, height, 21, 1, 0, 0, 1, 1, uint32_t(!fullscreen), 1, 75, 0, 0, 1};
    out.inverted = region == 2;
    out.textures[0] = quad(out.inverted);
    out.textures[1] = quad(out.inverted);
    out.white = quad(false);
    return out;
}
struct OriginalGameMain::Impl {
    struct Application {
        std::array<uint8_t, 48> windowClass{};
        std::array<uint8_t, 64> windowData{};
        std::array<uint8_t, 1024> scratch{};
        DefaultMemory memory;
        DefaultMemory *activeMemory = nullptr;
        DefaultMemory::Block textures, white, network;
        OriginalDeviceSetup setup;
        std::unique_ptr<OriginalGameData> gameData;
        std::unique_ptr<OriginalProcesses> processes; // CApp +128
        bool initialized = false; // +149
        std::array<uint8_t, 2> flags{};
        OriginalRandom stream{};
        Tick ticks;
        OriginalEntryIdentity identity;
        OriginalDeviceBoot::OpenPort cabinetPort;
        OriginalDeviceBoot::ReadSecuritySlots readSecuritySlots = nullptr;
        OriginalControlTable controlTable;
        OriginalProcesses::AppSelection selection;
        OriginalCabinetInput input;
        OriginalGameData::Location location;
        OriginalTestMain::Gates testGates;
        std::array<uint32_t, 256> keyCounters{};
        std::array<uint32_t, 10> frameFlags{};
        uint32_t crt = 0;
        std::string modulePath;
        std::array<std::string, 3> diagnosticPaths;
    };
    State info;
    OriginalGameNetwork localNetwork;
    OriginalGameNetwork::Inputs queries;
    std::unique_ptr<OriginalUpdate> update;
    std::unique_ptr<OriginalDeviceBoot> deviceBoot;
    OriginalBm2d graphics;
    std::unique_ptr<OriginalSystemSound> sound;
    OriginalWordFilter filter;
    std::unique_ptr<Application> app;
    std::shared_ptr<OriginalDisplay> display;
    DefaultMemory *published = nullptr;
    bool entered = false;
    void seed(const OriginalEntryIdentity &identity, const Tick &tick) {
        app->stream = OriginalRandom::seeded(tick());
        // The original samples timeGetTime twice. Never reseed the process-
        // global system RNG or merge this with the chart's local stream.
        app->crt = tick();
        switch (identity.bytes[4]) {
        case 'A':
            info.region = info.regionSetting = 1;
            break;
        case 'K':
            info.region = info.regionSetting = 2;
            break;
        case 'C':
            info.region = info.regionSetting = 3;
            break;
        case 'J':
            info.region = info.regionSetting = 0;
            break;
        default:
            info.region = 0;
            break;
        }
        info.seeded = true;
    }
    void targets() {
        auto &setup = app->setup;
        app->textures = published->allocate(0x2f8);
        auto *render = app->textures.get();
        write(render + 736, setup.clearColor);
        render[740] = setup.inverted;
        for (uint32_t i = 0; i < 2; ++i) {
            auto *record = render + 4 + 32 * i;
            write(record + 8, i + 1);
            write(record + 16, 768);
            write(record + 20, 1360);
            write(record + 24, 768);
            write(record + 28, 1360);
            prepareQuad(render + 68 + 320 * i, setup.textures[i], i + 1);
        }
        app->white = published->allocate(0x14c);
        prepareQuad(app->white.get() + 4, setup.white, 0);
        display->createTargets(setup);
        info.targetsReady = true;
    }
    void close() noexcept {
        if (display)
            display->controls()->retire();
        deviceBoot.reset();
        update.reset();
        info.frames = {};
        queries = {};
        if (app) {
            app->initialized = false;
            app->processes.reset();
        }
        info.mainTestBound = false;
        info.processes = {};
        info.frameClock = {};
        info.cabinetIo = CabinetIo::notRequested;
        info.initializationComplete = info.loopEntered = false;
        filter = {};
        info.filter = {};
        sound.reset();
        info.sound = {};
        graphics.stop();
        info.fonts = {};
        info.resident = {};
        info.graphics = {};
        localNetwork.stop();
        info.network = {};
        if (app) {
            app->network.reset();
            app->gameData.reset();
        }
        info.networkAllocated = false;
        info.data = {};
        if (display) {
            display->close();
            display.reset();
        }
        info.windowOpen = info.deviceReady = info.applicationBound = info.targetsReady = false;
        if (app)
            app->activeMemory = nullptr;
        info.timerActive = false;
        published = nullptr;
        info.allocatorBound = info.allocatorPublished = false;
    }
    Outcome fail(uint32_t error) {
        // 101689E0 does not enter the main loop or call the successful
        // application teardown on an initialization failure.
        info.error = error;
        close();
        info.returnCode = int32_t(1100 + error);
        return Outcome::returned;
    }
    Outcome run(const OriginalEntryIdentity &identity, Input in, const BeforePart &before) {
        if (entered)
            throw Error("Game main already entered");
        entered = true;
        const auto enter = [&](Part part) {
            if (before)
                before(part);
        };
        enter(Part::wrapper);
        // A millisecond-resolution monotonic source replaces the Windows
        // timer period request; no system-wide timer settings are changed.
        using NativeClock = std::chrono::steady_clock;
        static_assert(std::ratio_less_equal<NativeClock::period, std::milli>::value,
                      "Game timer needs millisecond resolution");
        if (!in.tick)
            in.tick = [] {
                return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    NativeClock::now().time_since_epoch())
                                    .count());
            };
        if (!in.delay)
            throw Error("Missing game startup wait adapter");
        info.timerActive = true;
        enter(Part::construct);
        app = std::make_unique<Application>();
        published = &app->memory;
        info.allocatorPublished = info.constructed = true;
        enter(Part::initialize);
        enter(Part::seed);
        seed(identity, in.tick);
        app->identity = identity;
        app->cabinetPort = std::move(in.cabinetPort);
        app->readSecuritySlots = in.readSecuritySlots;
        app->ticks = std::move(in.tick);
        info.window = OriginalWindow::forMode(in.windowMode);
        enter(Part::delay);
        if (!in.delay(3000))
            throw Error("Game startup cancelled during the original delay");
        enter(Part::window);
        if (!in.display)
            return Outcome::missingDisplay;
        display = std::move(in.display);
        if (!display->openWindow(info.window))
            return fail(0);
        info.windowOpen = true;
        enter(Part::device);
        if (!display->openGraphics())
            return fail(1);
        app->setup = OriginalDeviceSetup::prepare(info.window.fullscreen, info.region);
        for (const auto request : OriginalDeviceSetup::attempts) {
            ++info.deviceAttempts;
            if (display->createDevice(app->setup, request)) {
                info.deviceReady = true;
                break;
            }
        }
        if (!info.deviceReady)
            return fail(2);
        enter(Part::present);
        display->clearAndPresent(app->setup);
        info.presented = true;
        enter(Part::targets);
        targets();
        enter(Part::bind);
        display->bindApplication();
        info.applicationBound = true;
        enter(Part::paths);
        if (!info.pathsReady) {
            // Original path names are metadata only. The Windows exception
            // handler must not create diagnostic files in the cabinet root.
            app->diagnosticPaths = {"./exception.txt", "./exception_long.txt", "./cache.dat"};
            app->modulePath = ".;modules";
            info.pathsReady = true;
        }
        enter(Part::gameBoot);
        app->activeMemory = published;
        info.allocatorBound = true;
        enter(Part::data);
        return Outcome::awaitingGameData;
    }
    ~Impl() {
        close();
    }
};
OriginalGameMain::OriginalGameMain() : impl_(std::make_unique<Impl>()) {}
OriginalGameMain::~OriginalGameMain() = default;
OriginalGameMain::Outcome OriginalGameMain::enter(const OriginalEntryIdentity &identity, Input in,
                                                  const BeforePart &before) {
    try {
        return impl_->run(identity, std::move(in), before);
    } catch (...) {
        impl_->close();
        throw;
    }
}
void OriginalGameMain::prepareGameData(const OriginalGameTables &tables,
                                       const OriginalGameData::Clock &clock,
                                       const OriginalGameData::Location &location,
                                       const OriginalGameData::Before &before,
                                       const OriginalCabinet::Services *cabinet,
                                       const OriginalGameData::BeforeAuxiliary &beforeAux) {
    auto *app = impl_->app.get();
    if (!app || !app->activeMemory || app->gameData)
        throw Error("Invalid CApp game data lifetime");
    try {
        app->gameData = std::make_unique<OriginalGameData>(
            [memory = app->activeMemory](size_t n) { return memory->allocate(n); });
        app->gameData->construct(tables, impl_->info.region, clock);
        app->controlTable = tables.controls;
        app->location = location;
        app->gameData->initialize(tables, clock, location, before, cabinet);
        if (cabinet)
            app->gameData->finish(tables, app->stream, before, beforeAux);
        impl_->info.data = app->gameData->progress();
    } catch (...) {
        impl_->close();
        throw;
    }
}
OriginalGameMain::Outcome OriginalGameMain::startStorage(AvsFilesystemBackend &files,
                                                         const BeforeStorage &before) {
    auto &d = *impl_;
    if (!d.app || !d.app->activeMemory || d.info.data.initialized != OriginalGameData::count ||
        d.info.data.auxiliaries != size_t(OriginalGameData::Auxiliary::count) ||
        d.info.driveResult > 0)
        throw Error("Game storage is out of order");
    try {
        // 1016A214: the game does not branch on addfs. It does require a
        // strictly positive mount handle from 1016A25C before creating the
        // network owner. Neither marker is a successful service connection.
        if (before)
            before(StorageStep::fileCache);
        d.info.fileCacheResult = files.addFilesystem(files.createFilesystem({"ramfs", 0x10027ff0}));
        if (before)
            before(StorageStep::mount);
        d.info.driveResult = files.mount({"/e_drive", "e:/", "fs", ""});
        if (d.info.driveResult <= 0)
            return d.fail(3);
        // 1016A29F: even the null branch still invokes 1007DC80 before
        // testing the outer owner at 1016A2BF.
        try {
            d.app->network = d.app->activeMemory->allocate(4);
        } catch (const std::bad_alloc &) {
            d.app->network.reset();
        }
        d.info.networkAllocated = bool(d.app->network);
        if (before)
            before(StorageStep::network);
        return Outcome::awaitingNetwork;
    } catch (...) {
        d.close();
        throw;
    }
}
OriginalGameMain::Outcome
OriginalGameMain::startNetwork(OriginalGameNetwork::Inputs inputs,
                               const OriginalGameNetwork::Before &before) {
    auto &d = *impl_;
    if (!d.app || !d.app->activeMemory || d.info.driveResult <= 0 || d.info.network.attempted)
        throw Error("Game network initialization is out of order");
    try {
        if (!inputs.ticks)
            inputs.ticks = d.app->ticks;
        d.queries.interfaces = inputs.interfaces;
        d.queries.facility = inputs.facility;
        d.queries.service = inputs.service;
        d.queries.createRpc = std::move(inputs.createRpc);
        d.queries.ticks = inputs.ticks;
        d.localNetwork.start(std::move(inputs), before);
        d.info.network = d.localNetwork.state();
        // The caller checks 12477E80, NOT the return in AL. In particular,
        // offline interface absence must remain observable past this point.
        if (!d.app->network)
            return d.fail(4);
        return Outcome::awaitingBM2D;
    } catch (...) {
        d.close();
        throw;
    }
}
void OriginalGameMain::startBm2d(AvsDescriptors &descriptors, AvsMutexes &mutexes,
                                 const OriginalBm2d::Log &log, const OriginalBm2d::Before &before) {
    auto &d = *impl_;
    if (!d.app || !d.display || !d.info.networkAllocated || !d.info.network.attempted ||
        d.info.graphics.initialized)
        throw Error("BM2D initialization is out of order");
    try {
        d.graphics.start(descriptors, mutexes, *d.display, log, before);
        d.info.graphics = d.graphics.state();
        // 1016A35E restores opaque black in both the device and the retained
        // two-target render record after the first manager reset.
        d.app->setup.clearColor = 0xff000000u;
        write(d.app->textures.get() + 736, d.app->setup.clearColor);
    } catch (...) {
        d.close();
        throw;
    }
}
void OriginalGameMain::startResidents(const OriginalGameTables &tables, AvsNativeFilesystem &files,
                                     AvsTasks &tasks, const OriginalResident::Before &before,
                                     const std::function<void()> &cancel) {
    auto &s = *impl_;
    if (!s.app || !s.info.graphics.reset || s.info.resident.listReady)
        throw Error("Game resident dispatch is out of order");
    try {
        s.graphics.startResidents(tables, files, tasks, before, cancel);
        s.info.resident = s.graphics.residents().state();
    } catch (...) {
        s.close();
        throw;
    }
}
void OriginalGameMain::startSound(const OriginalSoundTable &table, AvsMountRegistry &files,
                                  AvsTasks &tasks, std::shared_ptr<OriginalSoundOutput> output,
                                  const OriginalSystemSound::Before &before,
                                  const OriginalSystemSound::Cancel &cancel) {
    auto &s = *impl_;
    if (!s.app || !s.info.resident.listReady || s.sound)
        throw Error("System sound initialization is out of order");
    try {
        s.sound = std::make_unique<OriginalSystemSound>();
        s.sound->start(table, files, tasks, std::move(output), before, cancel);
        s.info.sound = s.sound->state();
    } catch (...) {
        s.close();
        throw;
    }
}
bool OriginalGameMain::loadWordFilter(AvsMountRegistry &files,
                                      const OriginalWordFilter::Removals &removals,
                                      const OriginalWordFilter::Before &before) {
    auto &s = *impl_;
    if (!s.app || !s.sound) throw Error("Game word filter initialization is out of order");
    try {
        const auto rc = s.filter.load(files, removals, before);
        s.info.filter = s.filter.state();
        return rc;
    } catch (...) {
        s.close();
        throw;
    }
}
bool OriginalGameMain::matchesFilteredName(std::string_view cp932) const {
    if (!impl_->info.filter.ready()) throw Error("Game word filter is not ready");
    return impl_->filter.matches(cp932);
}
void OriginalGameMain::startFonts(const OriginalFontTables &tables, AvsMountRegistry &files,
                                  std::shared_ptr<OriginalFontDevice> device,
                                  const OriginalFonts::Before &before, const OriginalFonts::Cancel &cancel) {
    auto &s = *impl_;
    if (!s.app || s.info.filter.result == OriginalWordFilter::Result::idle || s.info.fonts.entered)
        throw Error("Game font initialization is out of order");
    try {
        s.graphics.startFonts(tables, files, std::move(device), before, cancel);
        s.info.fonts = s.graphics.fonts().state();
    } catch (...) {
        s.close();
        throw;
    }
}
void OriginalGameMain::finishBoot(const OriginalProcessTable &table, const WriteLog &log,
                                  const OriginalProcesses::Before &before, const BeforeFinal &final) {
    auto &s = *impl_;
    if (!s.app || !s.app->activeMemory || !s.info.fonts.entered || s.app->processes || !log)
        throw Error("Invalid game boot finalization");
    const auto enter = [&](FinalStep step) { if (final) final(step); };
    try {
        auto &app = *s.app;
        app.processes = std::make_unique<OriginalProcesses>();
        app.processes->start(table, [&app](size_t n) { return app.activeMemory->allocate(n); }, before);
        s.info.processes = app.processes->state();
        // 1016A510: neither list validation nor admission is the caller's AL.
        enter(FinalStep::flags);
        app.flags.fill(0);
        enter(FinalStep::log);
        log(3,"app: LOG_INFO test\n");
        log(2,"app: LOG_WARNING test\n");
        enter(FinalStep::frequency);
        s.info.frameClock.reset(1000000000ull);
        enter(FinalStep::hardware);
        // 1016A5C6 ignores InitializeWinIo's result. There is no physical
        // cabinet driver on iPadOS. This must not be a successful I/O probe.
        s.info.cabinetIo = CabinetIo::unavailable;
        enter(FinalStep::initialized);
        app.initialized = true;
        s.info.initializationComplete = app.initialized;
        enter(FinalStep::loop);
        s.info.loopEntered = true;
        s.info.frameClock.arm(app.ticks());
        enter(FinalStep::counter);
        const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
        s.info.frameClock.sample(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()));
    } catch (...) {
        s.close();
        throw;
    }
}
OriginalGameMain::CreditBindings::CreditBindings(Ea3Pos &pos) {
    canConsume = [&pos](std::string_view path) { return pos.canConsume(path); };
    post = [&pos](std::string_view path) { return pos.postLocal(path); };
    start = [&pos]() -> std::optional<int32_t> {
        const auto available = pos.canConsume("/coin/start");
        if (!available) return std::nullopt;
        return *available ? 1 : 0;
    };
    balance = [&pos] {
        const auto value = pos.balance("/coin/slot1");
        if (!value) return std::array<int32_t,2>{-1,-1};
        return std::array<int32_t,2>{int32_t(value->credits),int32_t(value->coins)};
    };
}
void OriginalGameMain::bindCardEntry(OriginalProcesses::CardEntry &card,OriginalGameData &data,
        const OriginalGameTables &tables,const OriginalCabinet::Services &cabinet,OriginalGameNetwork &network,
        OriginalSystemSound &audio,OriginalBm2d &graphics,AvsNativeFilesystem &files,
        AvsTasks &tasks,unsigned region,AvsArenaSpan display,std::function<uint32_t()> area) {
    if (!cabinet.clock || !area) throw Error("Missing card-entry providers");
    using Kind = OriginalGameData::Kind;
    const auto record = data.block(data.owner(Kind::cabinet));
    if (record.size != OriginalCabinet::size) throw Error("Missing cabinet for card scene");
    auto field = [record](unsigned off) {
        uint32_t value;
        std::memcpy(&value,record.bytes+off,4);
        return value;
    };
    card.tasks = &tasks;
    card.fonts = &tables.cardFonts;
    card.language = field(36);
    card.region = region;
    card.render = display;
    card.eventMode = field(4)==1;
    card.freePlay = uint16_t(field(60))==1;
    card.milliseconds = cabinet.clock;
    // 100BEA50 samples AVS clock 1 at scene attachment. Preserve the
    // active cabinet record and its existing write/backup policy.
    card.configureCoin = [&card,&data,&cabinet,field](uint32_t seconds) {
        card.eventMode = field(4)==1;
        card.freePlay = uint16_t(field(60))==1;
        data.refreshCoinOptions(seconds,cabinet);
    };
    card.summary = [&data,&graphics,&tables](bool signedIn) {
        return data.cardSummary(tables,signedIn,[&graphics](std::string_view value) {
            return graphics.fonts().decode932(value);
        });
    };
    card.beginGuest = [&network] { network.beginGuest(); };
    card.guestStatus = [&network] { return network.guestStatus(); };
    card.guestResult = [&network] { return network.guestResult(); };
    card.beginGuestSession = [&data,&tables,clock=cabinet.clock](uint16_t start,uint16_t extra,bool premium) {
        data.beginGuestSession(tables,start,extra,premium,clock);
    };
    card.guestRegion = [&data,area] { data.recordGuestRegion(area()); };
    card.completeGuest = [&data](bool route) { data.completeGuestSession(route); };
    card.resetMatching = [&network] { network.resetSession(); };
    card.stopSessionAudio = [&audio] { audio.stopSceneVoices(); };
    card.cancelSession = [&data] { data.cancelCardSession(); };
    card.prepareGuestStart = [&data,&tables](uint32_t result) { data.prepareGuestStart(tables,result); };
    card.prepareSummary = [&data] { data.prepareCardSummary(); };
    card.playCommand = [&audio](int32_t command) { audio.play(command); };
    card.skippedResult = [field] {
        return OriginalProcesses::CardEntry::guestCost(field(4),uint16_t(field(60)),field(64),field(68));
    };
    card.playIntroSound = [&audio] { audio.play(0x5b11); };
    card.stopIntroSound = [&audio] { audio.stopEffect(189); };
    const auto continuation = data.block(data.owner(Kind::continuation));
    card.continuation = continuation.bytes;
    card.continuationBytes = continuation.size;
    graphics.bindCardGraphics(card,tables,files,card.language);
}
void OriginalGameMain::runBootFrames(const OriginalGameTables &tables, AvsNativeFilesystem &files,
                                     AvsTasks &tasks, Ea3Packages &packages, AvsBootClock &avsClock,
                                     Ea3Bookkeeping &books, Ea3Eacoin &coin, Ea3Pos &pos, const Ea3ClientSetup &facility,
                                     OriginalLauncher &launcher,
                                     const OriginalPhotoService::Context &photoService,
                                     const OriginalCabinet::Services &cabinet, Ea3EventLoop &eventLoop,
                                     Ea3Keepalive &keepalive,
                                     const std::function<int32_t()> &gameStatus,
                                     const std::function<void(unsigned)> &resetDeadline,
                                     const BeforeFrame &before, const std::function<void()> &cancel,
                                     const std::function<bool(const State &)> &publish) {
    auto &s = *impl_;
    if (!s.info.loopEntered || !s.app || !s.app->initialized || s.info.frames.polls || !s.sound ||
        !publish)
        throw Error("Invalid boot frame lifetime");
    auto &app = *s.app;
    auto &frames = s.info.frames;
    const auto &text = tables.bootText;
    OriginalProcesses::Application application{};
    OriginalProcesses::Title title{};
    OriginalProcesses::CardEntry cardEntry{};
    const auto currentArea = [&] {
        const auto country = facility.facilityString("location/country",3).value_or("");
        const auto area = country == "JP" ? facility.facilityString("location/region",7).value_or("") : "";
        return OriginalGameData::guestRegion(s.info.region,country,area);
    };
    // Bind the parent and page without running either initializer. The
    // dispatcher admits scenes only from original transition messages.
    auto mainTest = OriginalTestMain::bind(tables, s.info.region, *app.gameData, avsClock, books,
                                           coin, launcher, s.graphics);
    if (mainTest) {
        OriginalTestBindings pages{std::move(mainTest),
                                 [&] {
                                     app.gameData->resetSession(
                                         tables, [&] { return avsClock.milliseconds(1); },
                                         app.location);
                                     s.info.data = app.gameData->progress();
                                 },
                                 [&] { s.localNetwork.resetSession(); },
                                 app.ticks,
                                 [&] { return app.testGates; },
                                 [&] { return s.update && s.update->state().transferRequested; },
                                 {app.textures.get(), 0x2f8},
                                 &tables.test,
                                 [&s](uint32_t id) { s.graphics.setDisplayCheck(id); },
                                 {s.sound.get(),
                                  [&launcher](const OriginalCabinet::SoundRecord &record) {
                                      return launcher.writeTestSound(record);
                                  },
                                  [&s] { return s.localNetwork.state().serviceState == 0; }}};
        pages.clock.milliseconds = [&avsClock] { return avsClock.milliseconds(0); };
        pages.bookkeeping.milliseconds = pages.clock.milliseconds;
        pages.bookkeeping.activeMilliseconds = [&avsClock] { return avsClock.milliseconds(1); };
        pages.bookkeeping.timer = &app.gameData->testCabinet().timer;
        pages.bookkeeping.region = s.info.region;
        pages.bookkeeping.command = [&books](auto cmd,uint32_t a,uint32_t b) {
            return books.command(cmd,a,b);
        };
        pages.clock.save = [&launcher](const auto &record) { return launcher.writeTestClock(record); };
        pages.clock.bookkeeping = [&books](auto command,uint32_t a,uint32_t b) { books.command(command,a,b); };
        pages.game.region = s.info.region;
        pages.game.save = [&launcher](const auto &record) { return launcher.writeTestGame(record); };
        pages.game.resetContinuation = [&app] { app.gameData->resetContinuation(); };
        pages.game.refreshClosing = [&] {
            const auto *record = app.gameData->testCabinet().record.data;
            auto field = [record](unsigned offset) {
                uint32_t value;
                std::memcpy(&value,record+offset,4);
                return value;
            };
            application.shop.configure(uint32_t(avsClock.milliseconds(0)/1000),field(56),field(44),field(40)==1);
            application.refreshClock();
        };
        pages.game.languageChanged = [&] {
            // The next title and card package loads must observe the committed
            // language. Neither package is active while TEST owns the screen.
            std::memcpy(&cardEntry.language,app.gameData->testCabinet().record.data+36,4);
            s.graphics.bindTitleGraphics(title,tables,files,cardEntry.language);
            s.graphics.bindCardGraphics(cardEntry,tables,files,cardEntry.language);
        };
        pages.network.save = [&launcher](const auto &record) { return launcher.writeTestNetwork(record); };
        pages.network.area = currentArea;
        pages.network.regionSetting = s.info.regionSetting;
        pages.network.discovery = [&eventLoop] {
            const auto state = eventLoop.state();
            if (state.refreshing) return std::string("Requesting services.get...");
            if (state.discoverySummary.empty()) return std::string("Offline. Set Service URL and retry.");
            return state.discoverySummary;
        };
        pages.network.refresh = [&eventLoop] { eventLoop.refreshDiscovery(); };
        using Check = OriginalTestNetworkCheck;
        pages.networkCheck.participation = gameStatus;
        pages.networkCheck.seconds = [&avsClock] { return uint32_t(avsClock.milliseconds(0)/1000); };
        pages.networkCheck.peers = [&keepalive] {
            Check::Peers result;
            const auto state = keepalive.state();
            for (const auto &p : state.peers) {
                const unsigned slot = p.name == "router" ? 0 : p.name == "center" ? 1 : 2;
                if (slot == 2 && p.name != "server") continue;
                if (p.token) result[slot] = Check::Peer{p.status,p.sent,p.received};
            }
            return result;
        };
        pages.networkCheck.adapter = [&s,&avsClock,last=std::optional<uint64_t>{}]() mutable {
            Check::Adapter out;
            if (!s.queries.interfaces) return out;
            const auto second = avsClock.milliseconds(0)/1000;
            if (last != second) {
                uint32_t ignored = 0;
                s.queries.interfaces(10,{reinterpret_cast<uint8_t *>(&ignored),4});
                last = second;
            }
            // No hardware ID, DNS lookup or host domain is requested. A
            // missing address retains the original 0.0.0.0 display.
            constexpr unsigned selectors[] = {0,3,4,5,8,9};
            for (unsigned i=0; i<out.addresses.size(); ++i) {
                std::array<uint8_t,16> data{};
                if (s.queries.interfaces(selectors[i],{data.data(),data.size()}) >= 4)
                    std::memcpy(&out.addresses[i],data.data(),4);
            }
            return out;
        };
        const auto &code = launcher.softwareId();
        for (size_t i=0; i<code.size(); ++i) {
            if (i >= 3 && i <= 6) pages.systemInfo.softIdCode.push_back(':');
            pages.systemInfo.softIdCode.push_back(char(code[i]));
        }
        pages.systemInfo.avs2Version = "2.15.8 r6631";
        app.processes->bindTest(std::move(pages));
        s.info.mainTestBound = true;
    }
    auto &clock = s.info.frameClock;
    const auto enter = [&](FramePart part) {
        if (before)
            before(part);
    };
    bool collecting = false, publishing = false;
    OriginalProcesses::BootServices services;
    services.controlTable = &app.controlTable;
    OriginalProcesses::Logo logo{};
    OriginalProcesses::License license{};
    OriginalProcesses::NetworkUpdate update{};
    services.app.logo = &logo;
    services.app.license = &license;
    services.app.title = &title;
    services.app.selection = &app.selection;
    title.render = {app.textures.get(),0x2f8};
    app.selection.mode = s.info.regionSetting;
    app.selection.gameStatus = gameStatus;
    OriginalProcesses::Scene4 attract{};
    CreditBindings credits(pos);
    attract.bind(*app.gameData,tables,*s.sound,app.selection,s.info.region,
        [&] { return avsClock.milliseconds(1); },app.location,credits.start);
    services.app.scene4 = &attract;
    const auto cabinetBlock = app.gameData->block(app.gameData->owner(OriginalGameData::Kind::cabinet));
    if (cabinetBlock.size < 252) throw Error("Missing cabinet startup fields");
    uint32_t language;
    std::memcpy(&language, cabinetBlock.bytes + 36, 4);
    bindCardEntry(cardEntry,*app.gameData,tables,cabinet,s.localNetwork,*s.sound,s.graphics,
                  files,tasks,s.info.region,title.render,currentArea);
    cardEntry.canConsume = credits.canConsume;
    cardEntry.postCoin = credits.post;
    cardEntry.slotState = [&coin] { return coin.playerSlotState("/opt/eacoin/slot1/player"); };
    cardEntry.price = [&coin](const std::string &path) { return coin.price(path); };
    services.app.cardEntry = &cardEntry;
    OriginalProcesses::Caution caution{};
    caution.tasks = &tasks;
    caution.render = title.render;
    // 10096190 reads the floating parameter only for the speed-bearing modes.
    cardEntry.timing = [&](unsigned mode,double rate) {
        cardEntry.displayMode = mode;
        cardEntry.displaySpeed = (!mode || (mode >= 4 && mode <= 11) ||
                                  mode == 13 || mode == 14 || mode == 19) ? rate : 1.;
        cardEntry.displayStarted = app.ticks();
    };
    title.timing = cardEntry.timing;
    application.bind(services.app,*app.gameData,tables,s.localNetwork,*s.sound,title.render,
        s.info.region,[&avsClock](unsigned selector) { return avsClock.milliseconds(selector); },
        app.location,resetDeadline,credits.post,cardEntry.timing);
    // The offline owner has no tracker grant at +320. Leave the
    // wallet provider absent so the title follows ordinal 68 status 2.
    application.slotBalance = credits.balance;
    application.bindAttract(services.app,update,*app.gameData,tables,s.graphics,*s.sound,
        files,tasks,app.stream,s.info.region,language,title.render,
        [&] { return avsClock.milliseconds(1); },cardEntry.timing);
    OriginalProcesses::ServiceNotice notice{};
    notice.bind(*app.gameData,*s.sound,s.graphics,tasks,title.render,cardEntry.timing);
    services.app.notice = &notice;
    services.app.photoService = &photoService;
    caution.setDisplayMode = [&](unsigned mode) { cardEntry.timing(mode,1.); };
    caution.incrementCounter = [&books](unsigned index) {
        using Command = Ea3BookkeepingData::Command;
        const auto n = books.command(Command::variableSum,1u<<index).value;
        books.command(Command::setVariable,index,n+1);
    };
    caution.extraCounter = [&app] {
        return app.gameData->block(app.gameData->owner(OriginalGameData::Kind::account)).bytes[28] != 0;
    };
    s.graphics.bindCautionGraphics(caution,tables,files);
    services.app.caution = &caution;
    app.selection.before27 = [&s] { s.sound->stopSceneVoices(); };
    OriginalProcesses::PostCaution following{};
    following.tasks = &tasks;
    following.eventMode = cardEntry.eventMode;
    following.choose = [&](unsigned id) { app.gameData->chooseOpeningCharacter(tables,id); };
    following.render = title.render;
    following.displayMode = caution.setDisplayMode;
    following.displayTiming = cardEntry.timing;
    following.play = cardEntry.playCommand;
    following.tutorialCompletion = [&s](bool request) { return s.localNetwork.tutorialCompletion(request); };
    following.bindModeSession(*app.gameData,tables,s.localNetwork,*s.sound,app.stream,
        [&] { return avsClock.milliseconds(1); },credits.post,currentArea,
        app.location,[&books](uint32_t seconds) {
            books.command(Ea3BookkeepingData::Command::duration,seconds);
        });
    following.tutorialTiming = tables.tutorialTiming;
    following.tutorialTicks = [&] { return uint32_t(avsClock.milliseconds(1)); };
    following.tutorialSounds = [&] {
        const auto stages = app.gameData->block(app.gameData->owner(OriginalGameData::Kind::stageResult));
        return OriginalProcesses::PostCaution::selectSounds(stages.bytes,stages.size);
    };
    following.prepareTutorial = [&] {
        s.localNetwork.resetSceneCompletion();
        if (cardEntry.followingScene == 23 || cardEntry.followingScene == 24)
            following.tutorialDestination = cardEntry.followingScene;
        const auto stamp = app.gameData->prepareTutorialStage(
            tables,[&] { return avsClock.milliseconds(1); },app.stream,currentArea());
        return stamp ? stamp : uint32_t(avsClock.milliseconds(1));
    };
    following.tutorialController = [&](const MusicSheet &sheet) {
        return app.gameData->startTutorialController(tables,sheet,app.stream);
    };
    following.tutorialRandom = &app.stream;
    following.bindTutorialAudio(*s.sound,cancel);
    following.bindStageFiles(files.registry(),*s.sound,cancel);
    following.tutorialSheet = [&](uint32_t seed) {
        return OriginalProcesses::PostCaution::readTutorial(files.registry(),seed);
    };
    following.region = s.info.region;
    s.graphics.bindPostCautionGraphics(following,tables,files);
    services.app.postCaution = &following;
    OriginalProcesses::SceneOverlays overlays{};
    OriginalProcesses::SceneOverlays::Menu menu{};
    OriginalProcesses::SceneOverlays::Background background{};
    overlays.menu = &menu;
    overlays.background = &background;
    s.graphics.bindSceneOverlays(overlays,tables,*app.gameData,*s.sound,files);
    services.app.overlays = &overlays;
    std::memcpy(services.app.calibration.data(), cabinetBlock.bytes + 212, 32);
    std::memcpy(&app.selection.cabinet248, cabinetBlock.bytes + 248, 4);
    services.regionSetting = s.info.regionSetting;
    const auto controls = s.display->controls();
    services.startUpdate = [&] {
        enter(FramePart::update);
        s.update = std::make_unique<OriginalUpdate>(files.registry(), tasks, packages);
    };
    services.resetDeadline = resetDeadline;
    services.createFade = [&] { return s.graphics.createFade(tables,files); };
    services.createPrimitives = [&] {
        enter(FramePart::progress);
        return s.graphics.createProgressLayers();
    };
    services.bootErrorDecode = [&](std::string_view value) { return s.graphics.fonts().decode932(value); };
    uint32_t errorLanguage=0;
    std::memcpy(&errorLanguage,cabinetBlock.bytes+12,4);
    services.bootErrorAlternate = errorLanguage!=0;
    services.startDevice = [&] {
        enter(FramePart::deviceTask);
        OriginalDeviceBoot::Services devices;
        devices.loadData = [&] {
            if (cancel) cancel();
            s.graphics.loadSmallJackets(files);
            if (cancel) cancel();
            s.graphics.loadSmallPortraits(files);
            const auto repair=app.gameData->repairCharts(tables,[&](unsigned song,unsigned difficulty) {
                if (cancel) cancel();
                Song source{};
                source.chartPrefix=tables.unlockSongs.at(song).chartStem;
                OriginalProcesses::PostCaution::StageRequest request{};
                request.song=song;
                request.difficulty=difficulty;
                request.chartPath="/"+source.chartPath(difficulty);
                return OriginalProcesses::PostCaution::readStageSheet(files.registry(),request)->counts;
            });
            if (!repair.uncovered.empty()) throw Error("Boot chart statistics are incomplete");
            return OriginalDeviceBoot::DataResult{repair.eligible,repair.repaired};
        };
        devices.startNetwork = [&] {
            const bool enabled=launcher.cabinetServiceEnabled(s.info.regionSetting);
            OriginalGameNetwork::ServiceInit init{};
            init.wait=[&] {
                if (cancel) cancel();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            };
            // A live request owner must bind all game modules before success.
            const bool ready=s.localNetwork.startService(s.queries,enabled,init);
            const auto network=s.localNetwork.state();
            return OriginalDeviceBoot::NetworkResult{ready,network.serviceState,network.serviceCode,
                                                      int32_t(network.serviceDetail)};
        };
        s.deviceBoot =
            std::make_unique<OriginalDeviceBoot>(files, tasks, std::move(app.cabinetPort),
                                                 controls, app.readSecuritySlots, std::move(devices));
        return s.deviceBoot->start();
    };
    services.collectDevice = [&] {
        if (!collecting) {
            enter(FramePart::deviceCollect);
            collecting = true;
        }
        return s.deviceBoot->collect();
    };
    auto showDeviceError = [&](OriginalErrorStatus &errors,unsigned code) {
        enter(FramePart::deviceError);
        // 10A71078+12 is the initialized cabinet's language flag, not the
        // language of the iPad and not just the software region byte.
        const auto cabinet =
            app.gameData->block(app.gameData->owner(OriginalGameData::Kind::cabinet));
        if (cabinet.size < 16)
            throw Error("Cabinet language field unavailable");
        uint32_t alternate;
        std::memcpy(&alternate, cabinet.bytes + 12, 4);
        errors.usbError(code == 2 ? text.security : text.usb, alternate != 0, [&](std::string_view value) {
            return s.graphics.fonts().decode932(value);
        },code);
    };
    services.showUsbError = [&](OriginalErrorStatus &errors) { showDeviceError(errors,1); };
    services.showSecurityError = [&](OriginalErrorStatus &errors) { showDeviceError(errors,2); };
    bool previewActive=false;
    try {
        for (;;) {
            if (cancel)
                cancel();
            const bool first = frames.polls == 0;
            if (!first) {
                const auto now = std::chrono::steady_clock::now().time_since_epoch();
                clock.sample(
                    uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count()));
            }
            if (!s.display->pollGameEvents())
                throw Error("Game window closed during startup");
            ++frames.polls;
            if (first)
                enter(FramePart::errors);
            if (s.info.resident.error)
                throw Error("Game resident failure requires the original error loop");
            if (first)
                enter(FramePart::network);
            s.localNetwork.pollOffline(s.queries);
            const auto network = s.localNetwork.state();
            app.selection.ownerState = network.serviceState;
            app.selection.ownerCode = network.serviceCode;
            app.selection.ownerDetail = int32_t(network.serviceDetail);
            // 10169D00: read one coherent input sample in the original
            // device-update slot. The panel cannot set hardware readiness,
            // submit a payment, alter a check or choose a scene.
            frames.input = app.input.advance(controls->sample());
            services.pressed = frames.input.cabinet.pressed;
            license.skip = app.gameData->block(app.gameData->owner(OriginalGameData::Kind::common)).bytes[4] != 0;
            if (first)
                enter(FramePart::graphics);
            s.graphics.advanceBootFrame(0.016676668f);
            // 10067E80 is the independent Windows keyboard counter bank.
            for (auto &ticks : app.keyCounters)
                if (ticks && ticks <= INT32_MAX)
                    ++ticks;
            if (first)
                enter(FramePart::processes);
            if (first)
                enter(FramePart::boot);
            if (!app.processes->update(services, frames.input))
                throw Error("Missing device boot service");
            frames.dispatched = true;
            std::this_thread::yield();
            if (first)
                enter(FramePart::display);
            if (first)
                enter(FramePart::labels);
            const auto &process = app.processes->state();
            if (process.errorHandler && process.errorNumber>=4 && !process.dialogDraws)
                enter(FramePart::deviceError);
            if (process.errorNumber && !process.dialogDraws)
                enter(FramePart::devicePanel);
            const auto commands = app.processes->draw(text, app.identity);
            auto frame = s.graphics.composeGameFrame(commands,title.render);
            frames.labels = uint32_t(commands.labels.size());
            frames.vertices = uint32_t(frame.glyphs.size());
            std::this_thread::yield();
            frame.advanceTransition(title.render);
            s.display->retainFrameSheets(frame);
            app.processes->finishFrame();
            // 100D68F0 appends the all-off sequence while retiring the
            // page. Capture the complete command batch after retirement.
            if (controls && (process.lampRequestCount || previewActive)) {
                for (size_t i=0; i<process.lampRequestCount; ++i) {
                    const auto &item=process.lampRequests.at(i);
                    controls->previewLamp(item.group,item.poleMask,item.rgb);
                }
                previewActive=process.ioPage==41;
                if (!previewActive) controls->clearLampPreview();
            }
            // 10169670: signed, wrapping timeGetTime delta; allow two ms
            // for presentation and never sleep more than ten ms here.
            const auto left = int32_t(clock.deadline - app.ticks());
            if (left > 2)
                std::this_thread::sleep_for(std::chrono::milliseconds(std::min(left, 12) - 2));
            if (cancel)
                cancel();
            if (first)
                enter(FramePart::present);
            s.display->presentGameFrame(frame);
            ++frames.presented;
            app.processes->sampleStageClock();
            clock.arm(app.ticks());
            if (first)
                enter(FramePart::sound);
            s.sound->updateFrame(text.volumeIds,text.volumeCurve);
            ++frames.soundTicks;
            app.frameFlags.fill(0);
            frames.update = s.update->state();
            if (frames.update.failed || frames.update.transferRequested)
                throw Error("Game package watcher cannot continue on this mount");
            // finishFrame routes the scene replacement after the worker joins
            // and the boot callback observes its delay. Publish that handoff,
            // not just the error wait, and keep reporting subsequent frames.
            if (!publishing) {
                if (process.waitingForInput)
                    enter(FramePart::deviceWait);
                else if (process.device.joined && !process.device.workerError && !process.callbackBound) {
                    if (!app.processes->contains(2))
                        throw Error("Boot could not admit application scene 2");
                    enter(FramePart::deviceReady);
                } else
                    continue;
                publishing = true;
            }
            s.info.processes = process;
            s.info.graphics = s.graphics.state();
            s.info.network = s.localNetwork.state();
            if (!publish(s.info)) {
                app.processes->stop();
                s.info.mainTestBound = false;
                return;
            }
        }
    } catch (...) {
        s.close();
        throw;
    }
}
void OriginalGameMain::stop() noexcept {
    impl_->close();
}
const OriginalGameMain::State &OriginalGameMain::state() const {
    return impl_->info;
}
OriginalUpdate::State OriginalGameMain::updateState() const {
    return impl_->update ? impl_->update->state() : OriginalUpdate::State{};
}
const OriginalRandom &OriginalGameMain::random() const {
    if (!impl_->info.seeded)
        throw Error("Game random stream is not initialized");
    return impl_->app->stream;
}
uint32_t OriginalGameMain::crtState() const {
    if (!impl_->info.seeded)
        throw Error("Game CRT stream is not initialized");
    return impl_->app->crt;
}
const std::string &OriginalGameMain::moduleSearchPath() const {
    if (!impl_->info.pathsReady)
        throw Error("Game module path is not initialized");
    return impl_->app->modulePath;
}
const std::array<std::string, 3> &OriginalGameMain::diagnosticNames() const {
    if (!impl_->info.pathsReady)
        throw Error("Game diagnostic names are not initialized");
    return impl_->app->diagnosticPaths;
}
} // namespace rb
