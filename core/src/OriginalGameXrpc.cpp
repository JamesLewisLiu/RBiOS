#include "rb/OriginalGameXrpc.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
OriginalGameXrpc::Table::Table(std::string_view module,std::string_view service,
                               std::initializer_list<Definition> definitions)
    : methods(definitions), route{module,false,nullptr,0,false,service} {
    // 1009EF30 asks each method for its four flags. The fourth excludes
    // methods provided by the system. Keep one empty terminator per table.
    entries.reserve(methods.size()+1);
    for (const auto &method : methods) {
        if (!method.excluded)
            entries.push_back({method.name,Ea3Xrpc::Binding::game,method.field16,
                               1,method.field21,method.field22,0});
    }
    entries.push_back({{},Ea3Xrpc::Binding{},0,0,0,0,0});
    route.methods=entries.data();
    route.count=entries.size()-1;
}

const OriginalGameXrpc::Tables &OriginalGameXrpc::tables() {
    // 10187C30 and the seven virtual +8 constructors, in module and
    // method index order. The slot index is zero for every module.
    static const Tables definitions{{
        {"services","services",{
            {"rb4get",576,true}
        }},
        {"cardmng","cardmng",{
            {"inquire",760,true},
            {"getrefid",720,true},
            {"authpass",608,true},
            {"bindmodel",648,true},
            {"getdatalist",2132,true}
        }},
        {"info","local2",{
            {"rb6_info_read",560},
            {"rb6_info_read_hit_chart",556},
            {"rb6_info_read_avg_ar",592},
            {"rb6_info_read_shop_ranking",564},
            {"rb6pzlcmt_read",660},
            {"rb6pzlcmt_write",632}
        }},
        {"player","local2",{
            {"rb6_player_read",596},
            {"rb6_player_write",552},
            {"rb6_player_delete",568},
            {"rb6_player_start",608},
            {"rb6_player_end",568},
            {"rb6_player_succeed",600},
            {"rb6_player_read_score",568},
            {"rb6_player_read_episode",556},
            {"rb6_player_read_param",3656},
            {"rb6_player_read_dojo_rank",572},
            {"rb6_player_read_rank",636},
            {"rbsvLinkageSave",584},
            {"rb6_player_read_rival_score",596},
            {"rb6_player_read_rival_ranking_data",556},
            {"rb6_player_read_mycourse_rank",564},
            {"rb6_player_read_jc",560},
            {"rb6_player_read_gs",572}
        }},
        {"lobby","lobby2",{
            {"rb6_lobby_read",13484},
            {"rb6_lobby_entry",868},
            {"rb6_lobby_delete_entry",556}
        }},
        {"shop","local2",{
            {"rb6_shop_read_info",608},
            {"rb6_shop_write_info",600},
            {"rb6_shop_write_setting",648}
        }},
        {"pcb","local2",{
            {"rb6_pcb_boot",640},
            {"rb6_pcb_error",4720},
            {"rb6_pcb_health",584},
            {"rb6_pcb_dl_status",564},
            {"rb6_pcb_update",564}
        }},
    }};
    return definitions;
}

OriginalGameXrpc::OriginalGameXrpc(const Context &c)
    : client_(c.descriptors,c.mutexes,c.events,c.tasks,c.heap,capacity,"SHIFT_JIS") {
    const auto worker=client_.state();
    if (!worker.workerEntered || !worker.worker)
        throw Error("Game XRPC worker unavailable");
    state_.task=worker.worker;
    state_.bufferCapacity=worker.bufferCapacity;
    state_.format=worker.format;
    // The native worker and vectors own all pointers. The two inline
    // 256-byte names and the ready byte use the original scalar offsets.
    for (size_t i=0;i<modules_.size();++i) {
        const auto &table=tables()[i];
        auto &owner=modules_[i];
        const auto copyName=[](uint8_t *destination,std::string_view name) {
            if (name.empty() || name.size()>=256) throw Error("Invalid game XRPC name");
            std::memcpy(destination,name.data(),name.size());
        };
        copyName(owner.record.data()+4,table.route.service);
        copyName(owner.record.data()+260,table.route.name);
        owner.methods.reserve(table.methods.size());
        for (const auto &spec : table.methods) {
            owner.methods.push_back({Bytes(spec.bytes),{}});
            copyName(owner.methods.back().record.data()+4,spec.name);
            ++state_.methods;
        }
        state_.published+=unsigned(table.route.count);
    }
    c.registry.registerGameModules();
    for (auto &owner : modules_) {
        owner.record[568]=1;
        ++state_.modules;
    }
}
XrpcCallbackState &OriginalGameXrpc::playerStart() {
    // 100B1610 addresses the fourth method in the player module.
    return modules_[3].methods.at(3).callback;
}
} // namespace rb
