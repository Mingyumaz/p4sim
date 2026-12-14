/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

// The commands follow BMv2 1.15.9: runtime_CLI.py (table, multicast, meter,
// counter and register commands), sswitch_CLI.py and pswitch_CLI.py (mirroring
// and queues), and the Thrift handlers that run their calls
// (src/bm_runtime/Standard_server.cpp, SimplePreLAG_server.cpp, and P4sim's
// p4-core-v1model-thrift.cc and p4-core-psa-thrift.cc). Each Python check comes
// in the CLI's order, with its message. The values cross Thrift as i16, i32 or
// i64 and the handlers convert them to BMv2's types; the loader converts them
// the same way. Where the CLI would end with a Python exception (and skip the
// rest of the file), Parse() hands the file to the CLI.

#include "p4-flow-table-internal.h"

#include "ns3/log.h"
#include "ns3/p4-core-psa.h"
#include "ns3/p4-core-v1model.h"
#include "ns3/p4-nic-pna.h"
#include "ns3/p4-pifo-tree-scheduler.h"
#include "ns3/p4-switch-core.h"

#include <bm/bm_sim/simple_pre.h>
#include <bm/bm_sim/simple_pre_lag.h>
#include <stdexcept>
#include <type_traits>

NS_LOG_COMPONENT_DEFINE("P4FlowTableLoader");

namespace ns3
{

using flowtable::CounterError;
using flowtable::CrcError;
using flowtable::LineParser;
using flowtable::MeterError;
using flowtable::Op;
using flowtable::ParseVSetError;
using flowtable::PreError;
using flowtable::RegisterError;
using flowtable::Status;
using flowtable::TableError;

// ---------------------------------------------------------------------------
// P4FlowTableLoader
// ---------------------------------------------------------------------------

P4FlowTableLoader::P4FlowTableLoader(const std::string& programJson, const Target& target)
    : m_target(target),
      m_program(std::make_unique<Program>())
{
    try
    {
        m_program->Read(programJson, target.cli);
    }
    catch (const std::exception&)
    {
        // jsoncpp throws on a value of an unexpected type
        m_program->usable = false;
    }
}

P4FlowTableLoader::~P4FlowTableLoader() = default;

P4FlowTableLoader::Target
P4FlowTableLoader::TargetOf(P4SwitchCore& core)
{
    Target target;
    const bool lagPre = core.get_cxt_component<bm::McSimplePreLAG>(0) != nullptr;
    if (auto* v1model = dynamic_cast<P4CoreV1model*>(&core))
    {
        target.cli = Cli::SIMPLE_SWITCH;
        target.pre = lagPre;
        target.service = true;
        target.queues = true;
        target.priorities = v1model->GetNQueuesPerPort();
    }
    else if (auto* psa = dynamic_cast<P4CorePsa*>(&core))
    {
        target.cli = Cli::PSA_SWITCH;
        target.pre = lagPre;
        target.service = true;
        target.queues = true;
        target.priorities = psa->GetNQueuesPerPort();
    }
    else if (dynamic_cast<P4PnaNic*>(&core))
    {
        // bm_CLI uses the "simple_pre" service, which the loader does not run
        target.cli = Cli::BM;
    }
    else
    {
        // The pipeline core: simple_switch_CLI; the "simple_switch" service
        // without egress queues
        target.cli = Cli::SIMPLE_SWITCH;
        target.pre = lagPre;
        target.service = true;
    }
    return target;
}

std::string
P4FlowTableLoader::CliName(Cli cli)
{
    switch (cli)
    {
    case Cli::SIMPLE_SWITCH:
        return "simple_switch_CLI";
    case Cli::PSA_SWITCH:
        return "psa_switch_CLI";
    case Cli::BM:
        return "bm_CLI";
    }
    return "";
}

std::string
P4FlowTableLoader::Parse(const std::vector<Line>& lines, std::string* command)
{
    m_commands.clear();
    if (lines.empty())
    {
        return "";
    }
    if (!m_program->usable)
    {
        if (command)
        {
            *command = "the P4 program";
        }
        return "the runtime CLI does not read this P4 program as P4sim expects";
    }
    m_commands.reserve(lines.size());
    for (const Line& line : lines)
    {
        Command parsed;
        parsed.line = line;
        std::string name;
        std::string why;
        if (LineParser(*m_program, m_target, &parsed).Parse(line.second, &name, &why) ==
            Status::UNSUPPORTED)
        {
            m_commands.clear();
            if (command)
            {
                *command = name;
            }
            return "line " + std::to_string(line.first) + ": " + name + ": " + why;
        }
        m_commands.push_back(std::move(parsed));
    }
    return "";
}

bool
P4FlowTableLoader::Apply(P4SwitchCore& core, const Report& report) const
{
    // The calls of the Thrift handlers, on the switch as they see it
    bm::SwitchWContexts& sw = core;
    std::shared_ptr<bm::McSimplePreLAG> pre = core.get_cxt_component<bm::McSimplePreLAG>(0);
    auto* v1model = dynamic_cast<P4CoreV1model*>(&core);
    auto* psa = dynamic_cast<P4CorePsa*>(&core);
    bool failed = false;
    auto fail = [&](const Command& c, const std::string& error) {
        failed = true;
        report(c.line, error);
    };
    // Thrift carries these numbers as i32; the handlers convert them
    auto i32 = [](int64_t n) { return static_cast<int32_t>(n); };
    auto size = [&](int64_t n) { return static_cast<size_t>(i32(n)); };
    auto entry = [&](int64_t n) { return static_cast<bm::entry_handle_t>(i32(n)); };
    auto member = [&](int64_t n) { return static_cast<bm::RuntimeInterface::mbr_hdl_t>(i32(n)); };
    auto group = [&](int64_t n) { return static_cast<bm::RuntimeInterface::grp_hdl_t>(i32(n)); };
    auto actionData = [](const Command& c) {
        bm::ActionData data;
        for (const std::string& d : c.data)
        {
            data.push_back_action_data(d.data(), static_cast<int>(d.size()));
        }
        return data;
    };
    auto table = [&](const Command& c, bm::MatchErrorCode rc) {
        if (rc != bm::MatchErrorCode::SUCCESS)
        {
            fail(c, TableError(rc));
        }
    };
    auto multicast = [&](const Command& c, bm::McSimplePre::McReturnCode rc) {
        if (rc != bm::McSimplePre::SUCCESS)
        {
            fail(c, PreError(rc));
        }
    };

    for (const Command& c : m_commands)
    {
        switch (c.op)
        {
        case Op::ERROR:
            fail(c, c.error);
            break;
        case Op::TABLE_MODIFY:
            table(c, sw.mt_modify_entry(0, c.name, entry(c.numbers[0]), c.action, actionData(c)));
            break;
        case Op::TABLE_DELETE:
            table(c, sw.mt_delete_entry(0, c.name, entry(c.numbers[0])));
            break;
        case Op::TABLE_CLEAR:
            table(c, sw.mt_clear_entries(0, c.name, false));
            break;
        case Op::TABLE_RESET_DEFAULT:
            table(c, sw.mt_reset_default_entry(0, c.name));
            break;
        case Op::ACT_PROF_ADD_MEMBER: {
            bm::RuntimeInterface::mbr_hdl_t handle = 0;
            table(c, sw.mt_act_prof_add_member(0, c.name, c.action, actionData(c), &handle));
            break;
        }
        case Op::ACT_PROF_DELETE_MEMBER:
            table(c, sw.mt_act_prof_delete_member(0, c.name, member(c.numbers[0])));
            break;
        case Op::ACT_PROF_MODIFY_MEMBER:
            table(c,
                  sw.mt_act_prof_modify_member(0,
                                               c.name,
                                               member(c.numbers[0]),
                                               c.action,
                                               actionData(c)));
            break;
        case Op::ACT_PROF_CREATE_GROUP: {
            bm::RuntimeInterface::grp_hdl_t handle = 0;
            table(c, sw.mt_act_prof_create_group(0, c.name, &handle));
            break;
        }
        case Op::ACT_PROF_DELETE_GROUP:
            table(c, sw.mt_act_prof_delete_group(0, c.name, group(c.numbers[0])));
            break;
        case Op::ACT_PROF_ADD_MEMBER_TO_GROUP:
            table(c,
                  sw.mt_act_prof_add_member_to_group(0,
                                                     c.name,
                                                     member(c.numbers[0]),
                                                     group(c.numbers[1])));
            break;
        case Op::ACT_PROF_REMOVE_MEMBER_FROM_GROUP:
            table(c,
                  sw.mt_act_prof_remove_member_from_group(0,
                                                          c.name,
                                                          member(c.numbers[0]),
                                                          group(c.numbers[1])));
            break;
        case Op::INDIRECT_ADD: {
            bm::entry_handle_t handle = 0;
            table(c,
                  sw.mt_indirect_add_entry(0,
                                           c.name,
                                           c.key,
                                           member(c.numbers[0]),
                                           &handle,
                                           i32(c.numbers[1])));
            break;
        }
        case Op::INDIRECT_WS_ADD: {
            bm::entry_handle_t handle = 0;
            table(c,
                  sw.mt_indirect_ws_add_entry(0,
                                              c.name,
                                              c.key,
                                              group(c.numbers[0]),
                                              &handle,
                                              i32(c.numbers[1])));
            break;
        }
        case Op::INDIRECT_DELETE:
            table(c, sw.mt_indirect_delete_entry(0, c.name, entry(c.numbers[0])));
            break;
        case Op::INDIRECT_SET_DEFAULT_MEMBER:
            table(c, sw.mt_indirect_set_default_member(0, c.name, member(c.numbers[0])));
            break;
        case Op::INDIRECT_WS_SET_DEFAULT_GROUP:
            table(c, sw.mt_indirect_ws_set_default_group(0, c.name, group(c.numbers[0])));
            break;
        case Op::INDIRECT_RESET_DEFAULT:
            table(c, sw.mt_indirect_reset_default_entry(0, c.name));
            break;
        case Op::MC_MGRP_DESTROY:
            multicast(
                c,
                pre->mc_mgrp_destroy(static_cast<bm::McSimplePre::mgrp_hdl_t>(i32(c.numbers[0]))));
            break;
        case Op::MC_NODE_UPDATE:
            multicast(c,
                      pre->mc_node_update(static_cast<bm::McSimplePre::l1_hdl_t>(i32(c.numbers[0])),
                                          bm::McSimplePre::PortMap(c.ports),
                                          bm::McSimplePre::LagMap(c.lags)));
            break;
        case Op::MC_NODE_DISSOCIATE:
            multicast(
                c,
                pre->mc_node_dissociate(static_cast<bm::McSimplePre::mgrp_hdl_t>(i32(c.numbers[0])),
                                        static_cast<bm::McSimplePre::l1_hdl_t>(i32(c.numbers[1]))));
            break;
        case Op::MC_NODE_DESTROY:
            try
            {
                multicast(c,
                          pre->mc_node_destroy(
                              static_cast<bm::McSimplePre::l1_hdl_t>(i32(c.numbers[0]))));
            }
            catch (const std::exception& e)
            {
                // BMv2 1.15.9 throws std::out_of_range for a node whose group
                // mc_mgrp_destroy removed (the node stays associated with it),
                // and changes nothing. The Thrift call then fails with this
                // message, and the CLI ends here, as P4SwitchCore reports.
                report(c.line,
                       CliName(m_target.cli) +
                           " stopped here, the rest of the file is skipped: "
                           "thrift.Thrift.TApplicationException: " +
                           e.what());
                return true;
            }
            break;
        case Op::REGISTER_RESET: {
            auto rc = sw.register_reset(0, c.name);
            if (rc != bm::Register::RegisterErrorCode::SUCCESS)
            {
                fail(c, RegisterError(rc));
            }
            break;
        }
        case Op::COUNTER_RESET: {
            auto rc = sw.reset_counters(0, c.name);
            if (rc != bm::Counter::CounterErrorCode::SUCCESS)
            {
                fail(c, CounterError(rc));
            }
            break;
        }
        case Op::TABLE_COUNTER_RESET:
            table(c, sw.mt_reset_counters(0, c.name));
            break;
        case Op::TABLE_ADD: {
            bm::ActionData data;
            for (const std::string& d : c.data)
            {
                data.push_back_action_data(d.data(), static_cast<int>(d.size()));
            }
            bm::entry_handle_t handle = 0;
            bm::MatchErrorCode rc = sw.mt_add_entry(0,
                                                    c.name,
                                                    c.key,
                                                    c.action,
                                                    std::move(data),
                                                    &handle,
                                                    i32(c.numbers[0]));
            if (rc != bm::MatchErrorCode::SUCCESS)
            {
                fail(c, TableError(rc));
            }
            break;
        }
        case Op::TABLE_SET_DEFAULT: {
            bm::ActionData data;
            for (const std::string& d : c.data)
            {
                data.push_back_action_data(d.data(), static_cast<int>(d.size()));
            }
            bm::MatchErrorCode rc = sw.mt_set_default_action(0, c.name, c.action, std::move(data));
            if (rc != bm::MatchErrorCode::SUCCESS)
            {
                fail(c, TableError(rc));
            }
            break;
        }
        case Op::TABLE_SET_TIMEOUT: {
            bm::MatchErrorCode rc =
                sw.mt_set_entry_ttl(0,
                                    c.name,
                                    static_cast<bm::entry_handle_t>(i32(c.numbers[0])),
                                    static_cast<unsigned int>(i32(c.numbers[1])));
            if (rc != bm::MatchErrorCode::SUCCESS)
            {
                fail(c, TableError(rc));
            }
            break;
        }
        case Op::MC_MGRP_CREATE: {
            bm::McSimplePre::mgrp_hdl_t handle = 0;
            auto rc = pre->mc_mgrp_create(static_cast<bm::McSimplePre::mgrp_t>(i32(c.numbers[0])),
                                          &handle);
            if (rc != bm::McSimplePre::SUCCESS)
            {
                fail(c, PreError(rc));
            }
            break;
        }
        case Op::MC_NODE_CREATE: {
            bm::McSimplePre::l1_hdl_t handle = 0;
            auto rc = pre->mc_node_create(static_cast<bm::McSimplePre::rid_t>(i32(c.numbers[0])),
                                          bm::McSimplePre::PortMap(c.ports),
                                          bm::McSimplePre::PortMap(c.lags),
                                          &handle);
            if (rc != bm::McSimplePre::SUCCESS)
            {
                fail(c, PreError(rc));
            }
            break;
        }
        case Op::MC_NODE_ASSOCIATE: {
            auto rc =
                pre->mc_node_associate(static_cast<bm::McSimplePre::mgrp_hdl_t>(i32(c.numbers[0])),
                                       static_cast<bm::McSimplePre::l1_hdl_t>(i32(c.numbers[1])));
            if (rc != bm::McSimplePre::SUCCESS)
            {
                fail(c, PreError(rc));
            }
            break;
        }
        case Op::MC_SET_LAG_MEMBERSHIP: {
            auto rc = pre->mc_set_lag_membership(
                static_cast<bm::McSimplePreLAG::lag_id_t>(static_cast<int16_t>(c.numbers[0])),
                bm::McSimplePre::PortMap(c.ports));
            if (rc != bm::McSimplePre::SUCCESS)
            {
                fail(c, PreError(rc));
            }
            break;
        }
        case Op::MIRRORING_ADD:
        case Op::MIRRORING_ADD_MC: {
            P4SwitchCore::MirroringSessionConfig session{};
            if (c.op == Op::MIRRORING_ADD)
            {
                session.egress_port = static_cast<uint32_t>(i32(c.numbers[1]));
                session.egress_port_valid = true;
            }
            else
            {
                session.mgid = static_cast<unsigned int>(i32(c.numbers[1]));
                session.mgid_valid = true;
            }
            // As in the handlers, an ID out of range adds no session and no error
            core.AddMirroringSession(i32(c.numbers[0]), session);
            break;
        }
        case Op::MIRRORING_DELETE:
            if (!core.DeleteMirroringSession(i32(c.numbers[0])))
            {
                fail(c, "Invalid mirroring operation (SESSION_NOT_FOUND)");
            }
            break;
        case Op::QUEUE_DEPTH:
        case Op::QUEUE_RATE: {
            auto set = [&](auto* target) {
                const size_t n = c.numbers.size();
                const bool rate = (c.op == Op::QUEUE_RATE);
                const uint64_t pps = static_cast<uint64_t>(c.numbers[0]);
                const size_t depth = static_cast<uint32_t>(i32(c.numbers[0]));
                if (n == 3)
                {
                    rate ? target->SetEgressPriorityQueueRate(size(c.numbers[1]),
                                                              size(c.numbers[2]),
                                                              pps)
                         : target->SetEgressPriorityQueueDepth(size(c.numbers[1]),
                                                               size(c.numbers[2]),
                                                               depth);
                }
                else if (n == 2)
                {
                    rate ? target->SetEgressQueueRate(size(c.numbers[1]), pps)
                         : target->SetEgressQueueDepth(size(c.numbers[1]), depth);
                }
                else
                {
                    rate ? target->SetAllEgressQueueRates(pps)
                         : target->SetAllEgressQueueDepths(depth);
                }
            };
            if (v1model)
            {
                set(v1model);
            }
            else if (psa)
            {
                set(psa);
            }
            break;
        }
        case Op::METER_ARRAY_SET_RATES: {
            auto rc = sw.meter_array_set_rates(0, c.name, c.rates);
            if (rc != bm::Meter::MeterErrorCode::SUCCESS)
            {
                fail(c, MeterError(rc));
            }
            break;
        }
        case Op::METER_SET_RATES: {
            auto rc = sw.meter_set_rates(0, c.name, size(c.numbers[0]), c.rates);
            if (rc != bm::Meter::MeterErrorCode::SUCCESS)
            {
                fail(c, MeterError(rc));
            }
            break;
        }
        case Op::TABLE_METER_SET_RATES: {
            bm::MatchErrorCode rc =
                sw.mt_set_meter_rates(0,
                                      c.name,
                                      static_cast<bm::entry_handle_t>(i32(c.numbers[0])),
                                      c.rates);
            if (rc != bm::MatchErrorCode::SUCCESS)
            {
                fail(c, TableError(rc));
            }
            break;
        }
        case Op::REGISTER_WRITE: {
            auto rc = sw.register_write(0, c.name, size(c.numbers[0]), bm::Data(c.numbers[1]));
            if (rc != bm::Register::RegisterErrorCode::SUCCESS)
            {
                fail(c, RegisterError(rc));
            }
            break;
        }
        case Op::COUNTER_WRITE: {
            auto rc = sw.write_counters(0,
                                        c.name,
                                        size(c.numbers[0]),
                                        static_cast<uint64_t>(c.numbers[2]),
                                        static_cast<uint64_t>(c.numbers[1]));
            if (rc != bm::Counter::CounterErrorCode::SUCCESS)
            {
                fail(c, CounterError(rc));
            }
            break;
        }
        case Op::TABLE_COUNTER_WRITE: {
            bm::MatchErrorCode rc =
                sw.mt_write_counters(0,
                                     c.name,
                                     static_cast<bm::entry_handle_t>(i32(c.numbers[0])),
                                     static_cast<uint64_t>(c.numbers[2]),
                                     static_cast<uint64_t>(c.numbers[1]));
            if (rc != bm::MatchErrorCode::SUCCESS)
            {
                fail(c, TableError(rc));
            }
            break;
        }
        case Op::RESET_STATE:
            // P4SwitchCore's, as the Thrift handler calls it
            sw.reset_state();
            break;
        case Op::PVS_ADD:
        case Op::PVS_REMOVE: {
            const std::string& value = c.data.at(0);
            bm::ByteContainer bytes(value.data(), value.size());
            auto rc = (c.op == Op::PVS_ADD) ? sw.parse_vset_add(0, c.name, bytes)
                                            : sw.parse_vset_remove(0, c.name, bytes);
            if (rc != bm::ParseVSet::ErrorCode::SUCCESS)
            {
                fail(c, ParseVSetError(rc));
            }
            break;
        }
        case Op::PVS_GET:
        case Op::PVS_CLEAR: {
            std::vector<bm::ByteContainer> values;
            auto rc = (c.op == Op::PVS_GET) ? sw.parse_vset_get(0, c.name, &values)
                                            : sw.parse_vset_clear(0, c.name);
            if (rc != bm::ParseVSet::ErrorCode::SUCCESS)
            {
                fail(c, ParseVSetError(rc));
            }
            break;
        }
        case Op::CRC16_PARAMETERS:
        case Op::CRC32_PARAMETERS: {
            // The handlers cast the i16 (i32) of the call to the unsigned type
            auto config = [&c](auto* crc) {
                using T = std::remove_reference_t<decltype(crc->polynomial)>;
                using Signed = std::make_signed_t<T>;
                crc->polynomial = static_cast<T>(static_cast<Signed>(c.numbers[0]));
                crc->initial_remainder = static_cast<T>(static_cast<Signed>(c.numbers[1]));
                crc->final_xor_value = static_cast<T>(static_cast<Signed>(c.numbers[2]));
                crc->data_reflected = c.numbers[3] != 0;
                crc->remainder_reflected = c.numbers[4] != 0;
            };
            bm::CustomCrcErrorCode rc;
            if (c.op == Op::CRC16_PARAMETERS)
            {
                bm::CustomCrcMgr<uint16_t>::crc_config_t crc{};
                config(&crc);
                rc = sw.set_crc16_custom_parameters(0, c.name, crc);
            }
            else
            {
                bm::CustomCrcMgr<uint32_t>::crc_config_t crc{};
                config(&crc);
                rc = sw.set_crc32_custom_parameters(0, c.name, crc);
            }
            if (rc != bm::CustomCrcErrorCode::SUCCESS)
            {
                fail(c, CrcError(static_cast<int>(rc)));
            }
            break;
        }
        case Op::NODE_RATES:
        case Op::NODE_LIMITS: {
            Ptr<P4PifoTreeScheduler> tree =
                DynamicCast<P4PifoTreeScheduler>(core.GetQueueScheduler());
            if (!tree)
            {
                fail(c, "Error: the switch has no PIFO tree (QueueScheduler P4PifoTreeScheduler)");
                break;
            }
            const std::string error =
                (c.op == Op::NODE_RATES) ? tree->SetNodeRates(c.name) : tree->SetNodeLimits(c.name);
            if (!error.empty())
            {
                fail(c, "Error: " + error);
            }
            break;
        }
        case Op::NONE:
            break;
        case Op::TABLE_NUM_ENTRIES: {
            size_t entries = 0;
            table(c, sw.mt_get_num_entries(0, c.name, &entries));
            break;
        }
        case Op::TABLE_DUMP: {
            // bm_mt_get_default_entry(): no default entry is no error
            bm::MatchErrorCode rc = bm::MatchErrorCode::SUCCESS;
            switch (sw.mt_get_type(0, c.name))
            {
            case bm::MatchTableType::NONE:
                break;
            case bm::MatchTableType::SIMPLE: {
                bm::MatchTable::Entry e;
                rc = sw.mt_get_default_entry(0, c.name, &e);
                break;
            }
            case bm::MatchTableType::INDIRECT: {
                bm::MatchTableIndirect::Entry e;
                rc = sw.mt_indirect_get_default_entry(0, c.name, &e);
                break;
            }
            case bm::MatchTableType::INDIRECT_WS: {
                bm::MatchTableIndirectWS::Entry e;
                rc = sw.mt_indirect_ws_get_default_entry(0, c.name, &e);
                break;
            }
            }
            if (rc != bm::MatchErrorCode::NO_DEFAULT_ENTRY)
            {
                table(c, rc);
            }
            break;
        }
        case Op::TABLE_GET_ENTRY:
        case Op::TABLE_GET_ENTRY_FROM_KEY: {
            // bm_mt_get_entry(), bm_mt_get_entry_from_key()
            const bool key = (c.op == Op::TABLE_GET_ENTRY_FROM_KEY);
            const int priority = key ? i32(c.numbers[0]) : 0;
            bm::MatchErrorCode rc = bm::MatchErrorCode::SUCCESS;
            switch (sw.mt_get_type(0, c.name))
            {
            case bm::MatchTableType::NONE:
                break;
            case bm::MatchTableType::SIMPLE: {
                bm::MatchTable::Entry e;
                rc = key ? sw.mt_get_entry_from_key(0, c.name, c.key, &e, priority)
                         : sw.mt_get_entry(0, c.name, entry(c.numbers[0]), &e);
                break;
            }
            case bm::MatchTableType::INDIRECT: {
                bm::MatchTableIndirect::Entry e;
                rc = key ? sw.mt_indirect_get_entry_from_key(0, c.name, c.key, &e, priority)
                         : sw.mt_indirect_get_entry(0, c.name, entry(c.numbers[0]), &e);
                break;
            }
            case bm::MatchTableType::INDIRECT_WS: {
                bm::MatchTableIndirectWS::Entry e;
                rc = key ? sw.mt_indirect_ws_get_entry_from_key(0, c.name, c.key, &e, priority)
                         : sw.mt_indirect_ws_get_entry(0, c.name, entry(c.numbers[0]), &e);
                break;
            }
            }
            table(c, rc);
            break;
        }
        case Op::ACT_PROF_GET_MEMBER: {
            bm::ActionProfile::Member m;
            table(c, sw.mt_act_prof_get_member(0, c.name, member(c.numbers[0]), &m));
            break;
        }
        case Op::ACT_PROF_GET_GROUP: {
            bm::ActionProfile::Group g;
            table(c, sw.mt_act_prof_get_group(0, c.name, group(c.numbers[0]), &g));
            break;
        }
        case Op::COUNTER_READ: {
            bm::MatchTableAbstract::counter_value_t bytes = 0;
            bm::MatchTableAbstract::counter_value_t packets = 0;
            auto rc = sw.read_counters(0, c.name, size(c.numbers[0]), &bytes, &packets);
            if (rc != bm::Counter::CounterErrorCode::SUCCESS)
            {
                fail(c, CounterError(rc));
            }
            break;
        }
        case Op::TABLE_COUNTER_READ: {
            bm::MatchTableAbstract::counter_value_t bytes = 0;
            bm::MatchTableAbstract::counter_value_t packets = 0;
            table(c, sw.mt_read_counters(0, c.name, entry(c.numbers[0]), &bytes, &packets));
            break;
        }
        case Op::REGISTER_READ: {
            bm::Data value;
            auto rc = sw.register_read(0, c.name, size(c.numbers[0]), &value);
            if (rc != bm::Register::RegisterErrorCode::SUCCESS)
            {
                fail(c, RegisterError(rc));
            }
            break;
        }
        case Op::REGISTER_READ_ALL:
            // The handler takes an empty array for an unknown name
            if (sw.register_read_all(0, c.name).empty())
            {
                fail(c, RegisterError(bm::Register::RegisterErrorCode::INVALID_REGISTER_NAME));
            }
            break;
        case Op::METER_GET_RATES: {
            std::vector<bm::Meter::rate_config_t> rates;
            auto rc = sw.meter_get_rates(0, c.name, size(c.numbers[0]), &rates);
            if (rc != bm::Meter::MeterErrorCode::SUCCESS)
            {
                fail(c, MeterError(rc));
            }
            break;
        }
        case Op::TABLE_METER_GET_RATES: {
            std::vector<bm::Meter::rate_config_t> rates;
            table(c, sw.mt_get_meter_rates(0, c.name, entry(c.numbers[0]), &rates));
            break;
        }
        case Op::MIRRORING_GET: {
            P4SwitchCore::MirroringSessionConfig session{};
            if (!core.GetMirroringSession(i32(c.numbers[0]), &session))
            {
                fail(c, "Invalid mirroring operation (SESSION_NOT_FOUND)");
            }
            break;
        }
        }
    }
    return failed;
}

} // namespace ns3
