// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 TU Dresden. Author: Mingyu Ma <mingyu.ma@tu-dresden.de>

#ifndef P4SIM_FLOW_TABLE_DUMP_H
#define P4SIM_FLOW_TABLE_DUMP_H

/*
 * Everything that the commands of a flow table can change on a switch, as
 * text, for the p4-flow-table-loader suite: two switches that ran the same
 * commands in the same order give the same text.
 */

#include "ns3/p4-core-psa.h"
#include "ns3/p4-core-v1model.h"
#include "ns3/p4-switch-core.h"

#include <algorithm>
#include <bm/bm_sim/simple_pre_lag.h>
#include <cstdio>
#include <json/json.h>
#include <sstream>
#include <string>

namespace ns3
{
namespace flowtabledump
{

/// Bytes in hex
inline std::string
Hex(const std::string& bytes)
{
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (unsigned char c : bytes)
    {
        out += digits[c >> 4];
        out += digits[c & 0xf];
    }
    return out;
}

/// A rate exactly, as a hexadecimal floating-point number
inline std::string
Rates(const std::vector<bm::Meter::rate_config_t>& rates)
{
    std::ostringstream out;
    for (const auto& rate : rates)
    {
        char text[64];
        std::snprintf(text, sizeof(text), " %a:%zu", rate.info_rate, rate.burst_size);
        out << text;
    }
    return out.str();
}

/// A match key
inline std::string
Key(const std::vector<bm::MatchKeyParam>& key)
{
    std::ostringstream out;
    for (const bm::MatchKeyParam& p : key)
    {
        out << " " << bm::MatchKeyParam::type_to_string(p.type) << ":" << Hex(p.key) << ":"
            << Hex(p.mask) << ":" << p.prefix_length;
    }
    return out.str();
}

/// An action and its data
inline std::string
Action(const bm::ActionFn* action, const bm::ActionData& data)
{
    std::ostringstream out;
    out << " action " << (action ? action->get_name() : std::string("-"));
    for (size_t i = 0; i < data.size(); i++)
    {
        out << " " << data.get(static_cast<int>(i));
    }
    return out.str();
}

/// The direct counter of a table entry, or the error code
inline std::string
Counters(P4SwitchCore& core, const std::string& table, bm::entry_handle_t handle)
{
    bm::MatchTableAbstract::counter_value_t bytes = 0;
    bm::MatchTableAbstract::counter_value_t packets = 0;
    auto rc = core.mt_read_counters(0, table, handle, &bytes, &packets);
    std::ostringstream out;
    out << " counters " << static_cast<int>(rc) << ":" << bytes << ":" << packets;
    return out.str();
}

/// The size of an extern from its attribute (e.g. n_meters "0x00000004")
inline size_t
ExternSize(const Json::Value& instance, const std::string& attribute)
{
    for (const Json::Value& a : instance["attribute_values"])
    {
        if (a["name"].asString() == attribute)
        {
            return a["value"].isString() ? std::stoul(a["value"].asString(), nullptr, 0)
                                         : a["value"].asUInt();
        }
    }
    return 0;
}

/**
 * Table entries (key, priority, timeout, action and data or member and group,
 * direct counter and meter), default entries, the members and groups of action
 * profiles, multicast groups and nodes, mirroring sessions,
 * egress queue depths and rates (ports 0 to 15), registers, counter and meter
 * arrays (PSA: also the Counter and Meter externs) of \p core
 */
inline std::string
DumpSwitch(P4SwitchCore& core)
{
    std::ostringstream out;
    Json::Value root;
    Json::CharReaderBuilder builder;
    std::string errors;
    std::istringstream config(core.get_config());
    if (!Json::parseFromStream(builder, config, &root, &errors))
    {
        return "unreadable program: " + errors;
    }
    for (const Json::Value& pipeline : root["pipelines"])
    {
        for (const Json::Value& t : pipeline["tables"])
        {
            const std::string name = t["name"].asString();
            out << "table " << name << "\n";
            if (t["type"].asString() == "simple")
            {
                std::vector<bm::MatchTable::Entry> entries = core.mt_get_entries(0, name);
                std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                    return a.handle < b.handle;
                });
                for (const bm::MatchTable::Entry& e : entries)
                {
                    out << "  entry " << e.handle << " priority " << e.priority << " timeout "
                        << e.timeout_ms << " key" << Key(e.match_key)
                        << Action(e.action_fn, e.action_data) << Counters(core, name, e.handle);
                    std::vector<bm::Meter::rate_config_t> rates;
                    auto rc = core.mt_get_meter_rates(0, name, e.handle, &rates);
                    out << " meter " << static_cast<int>(rc) << Rates(rates) << "\n";
                }
                bm::MatchTable::Entry entry;
                auto rc = core.mt_get_default_entry(0, name, &entry);
                out << "  default " << static_cast<int>(rc);
                if (rc == bm::MatchErrorCode::SUCCESS)
                {
                    out << Action(entry.action_fn, entry.action_data);
                }
                out << "\n";
            }
            else if (t["type"].asString() == "indirect")
            {
                auto entries = core.mt_indirect_get_entries(0, name);
                std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                    return a.handle < b.handle;
                });
                for (const auto& e : entries)
                {
                    out << "  entry " << e.handle << " priority " << e.priority << " timeout "
                        << e.timeout_ms << " key" << Key(e.match_key) << " member " << e.mbr
                        << Counters(core, name, e.handle) << "\n";
                }
                bm::MatchTableIndirect::Entry entry{};
                auto rc = core.mt_indirect_get_default_entry(0, name, &entry);
                out << "  default " << static_cast<int>(rc);
                if (rc == bm::MatchErrorCode::SUCCESS)
                {
                    out << " member " << entry.mbr;
                }
                out << "\n";
            }
            else
            {
                auto entries = core.mt_indirect_ws_get_entries(0, name);
                std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                    return a.handle < b.handle;
                });
                for (const auto& e : entries)
                {
                    out << "  entry " << e.handle << " priority " << e.priority << " timeout "
                        << e.timeout_ms << " key" << Key(e.match_key) << " member " << e.mbr
                        << " group " << e.grp << Counters(core, name, e.handle) << "\n";
                }
                bm::MatchTableIndirectWS::Entry entry{};
                auto rc = core.mt_indirect_ws_get_default_entry(0, name, &entry);
                out << "  default " << static_cast<int>(rc);
                if (rc == bm::MatchErrorCode::SUCCESS)
                {
                    out << " member " << entry.mbr << " group " << entry.grp;
                }
                out << "\n";
            }
        }
        for (const Json::Value& p : pipeline["action_profiles"])
        {
            const std::string name = p["name"].asString();
            out << "action profile " << name << "\n";
            auto members = core.mt_act_prof_get_members(0, name);
            std::sort(members.begin(), members.end(), [](const auto& a, const auto& b) {
                return a.mbr < b.mbr;
            });
            for (const auto& m : members)
            {
                out << "  member " << m.mbr << Action(m.action_fn, m.action_data) << "\n";
            }
            auto groups = core.mt_act_prof_get_groups(0, name);
            std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) {
                return a.grp < b.grp;
            });
            for (const auto& g : groups)
            {
                out << "  group " << g.grp << " members";
                for (auto m : g.mbr_handles)
                {
                    out << " " << m;
                }
                out << "\n";
            }
        }
    }

    if (auto pre = core.get_cxt_component<bm::McSimplePreLAG>(0))
    {
        out << "multicast " << pre->mc_get_entries() << "\n";
    }
    for (int id = 0; id < 32768; id++)
    {
        P4SwitchCore::MirroringSessionConfig session{};
        if (core.GetMirroringSession(id, &session))
        {
            out << "mirroring " << id << " port " << session.egress_port_valid << ":"
                << session.egress_port << " mgid " << session.mgid_valid << ":" << session.mgid
                << "\n";
        }
    }
    auto queues = [&](auto* target) {
        for (size_t port = 0; port < 16; port++)
        {
            out << "queues " << port;
            for (size_t priority = 0; priority < target->GetNQueuesPerPort(); priority++)
            {
                out << " " << target->GetEgressPriorityQueueDepth(port, priority) << ":"
                    << target->GetEgressPriorityQueueRate(port, priority);
            }
            out << "\n";
        }
    };
    if (auto* v1model = dynamic_cast<P4CoreV1model*>(&core))
    {
        queues(v1model);
    }
    if (auto* psa = dynamic_cast<P4CorePsa*>(&core))
    {
        queues(psa);
    }

    for (const Json::Value& r : root["register_arrays"])
    {
        out << "register " << r["name"].asString();
        for (const bm::Data& value : core.register_read_all(0, r["name"].asString()))
        {
            out << " " << value;
        }
        out << "\n";
    }
    auto counters = [&](const std::string& name, size_t size) {
        out << "counter " << name;
        for (size_t i = 0; i < size; i++)
        {
            bm::MatchTableAbstract::counter_value_t bytes = 0;
            bm::MatchTableAbstract::counter_value_t packets = 0;
            auto rc = core.read_counters(0, name, i, &bytes, &packets);
            out << " " << static_cast<int>(rc) << ":" << bytes << ":" << packets;
        }
        out << "\n";
    };
    auto meters = [&](const std::string& name, size_t size) {
        out << "meter " << name;
        for (size_t i = 0; i < size; i++)
        {
            std::vector<bm::Meter::rate_config_t> rates;
            auto rc = core.meter_get_rates(0, name, i, &rates);
            out << " [" << static_cast<int>(rc) << Rates(rates) << "]";
        }
        out << "\n";
    };
    for (const Json::Value& c : root["counter_arrays"])
    {
        if (!c["is_direct"].asBool())
        {
            counters(c["name"].asString(), c["size"].asUInt());
        }
    }
    for (const Json::Value& m : root["meter_arrays"])
    {
        if (!m["is_direct"].asBool())
        {
            meters(m["name"].asString(), m["size"].asUInt());
        }
    }
    for (const Json::Value& e : root["extern_instances"])
    {
        if (e["type"].asString() == "Counter")
        {
            counters(e["name"].asString(), ExternSize(e, "n_counters"));
        }
        if (e["type"].asString() == "Meter")
        {
            meters(e["name"].asString(), ExternSize(e, "n_meters"));
        }
    }
    // The values of the parser value sets, sorted (BMv2 keeps no order)
    for (const Json::Value& v : root["parse_vsets"])
    {
        std::vector<bm::ByteContainer> values;
        auto rc = core.parse_vset_get(0, v["name"].asString(), &values);
        std::vector<std::string> hex;
        for (const bm::ByteContainer& value : values)
        {
            hex.push_back(Hex(std::string(value.data(), value.size())));
        }
        std::sort(hex.begin(), hex.end());
        out << "parser value set " << v["name"].asString() << " " << static_cast<int>(rc);
        for (const std::string& h : hex)
        {
            out << " " << h;
        }
        out << "\n";
    }
    return out.str();
}

/// The first line where \p a and \p b differ, with its number; empty if they are equal
inline std::string
FirstDifference(const std::string& a, const std::string& b)
{
    std::istringstream ia(a);
    std::istringstream ib(b);
    std::string la;
    std::string lb;
    for (int n = 1;; n++)
    {
        bool ga = static_cast<bool>(std::getline(ia, la));
        bool gb = static_cast<bool>(std::getline(ib, lb));
        if (!ga && !gb)
        {
            return "";
        }
        if (!ga || !gb || la != lb)
        {
            return "line " + std::to_string(n) + ":\n  CLI:        " + (ga ? la : "(end)") +
                   "\n  in process: " + (gb ? lb : "(end)");
        }
    }
}

} // namespace flowtabledump
} // namespace ns3

#endif // P4SIM_FLOW_TABLE_DUMP_H
