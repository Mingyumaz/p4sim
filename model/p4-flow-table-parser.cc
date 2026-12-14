/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "p4-flow-table-internal.h"

#include <cctype>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace ns3::flowtable
{

Status
LineParser::Parse(const std::string& text, std::string* name, std::string* why)
{
    for (char c : text)
    {
        if ((c < 0x20 && c != '\t') || c > 0x7e)
        {
            *name = "the line";
            *why = "it holds characters other than printable ASCII";
            return Status::UNSUPPORTED;
        }
    }
    // cmd.Cmd.parseline(): the command is the leading identifier characters
    std::string line = Strip(text);
    size_t i = 0;
    while (i < line.size() && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '_'))
    {
        i++;
    }
    std::string cmd = line.substr(0, i);
    m_args = SplitWords(Strip(line.substr(i)));
    *name = cmd.empty() ? line : cmd;
    for (const std::string& arg : m_args)
    {
        // Python's int() refuses decimal numbers of more than 4300 digits
        if (arg.size() > 4000)
        {
            *why = "it has an argument of more than 4000 characters";
            return Status::UNSUPPORTED;
        }
    }

    // cmd.Cmd: "?" and "!" stand for help and shell
    if (!line.empty() && (line[0] == '?' || line[0] == '!'))
    {
        *why = "only the CLI runs help and shell commands";
        return Status::UNSUPPORTED;
    }
    // cmd.Cmd.default(): the CLI has no do_<command>
    static const std::set<std::string> runtimeCommands = {
        // runtime_CLI.py (RuntimeAPI), and help of cmd.Cmd
        "act_prof_add_member_to_group",
        "act_prof_create_group",
        "act_prof_create_member",
        "act_prof_delete_group",
        "act_prof_delete_member",
        "act_prof_dump",
        "act_prof_dump_group",
        "act_prof_dump_member",
        "act_prof_modify_member",
        "act_prof_remove_member_from_group",
        "counter_read",
        "counter_reset",
        "counter_write",
        "EOF",
        "greet",
        "help",
        "load_new_config_file",
        "mc_dump",
        "mc_mgrp_create",
        "mc_mgrp_destroy",
        "mc_node_associate",
        "mc_node_create",
        "mc_node_destroy",
        "mc_node_dissociate",
        "mc_node_update",
        "mc_set_lag_membership",
        "meter_array_set_rates",
        "meter_get_rates",
        "meter_set_rates",
        "port_add",
        "port_remove",
        "pvs_add",
        "pvs_clear",
        "pvs_get",
        "pvs_remove",
        "register_read",
        "register_reset",
        "register_write",
        "reset_state",
        "serialize_state",
        "set_crc16_parameters",
        "set_crc32_parameters",
        "set_toeplitz_hash_key",
        "shell",
        "show_actions",
        "show_ports",
        "show_pvs",
        "show_tables",
        "swap_configs",
        "switch_info",
        "table_add",
        "table_clear",
        "table_delete",
        "table_dump",
        "table_dump_entry",
        "table_dump_entry_from_key",
        "table_dump_group",
        "table_dump_member",
        "table_indirect_add",
        "table_indirect_add_member_to_group",
        "table_indirect_add_with_group",
        "table_indirect_create_group",
        "table_indirect_create_member",
        "table_indirect_delete",
        "table_indirect_delete_group",
        "table_indirect_delete_member",
        "table_indirect_modify_member",
        "table_indirect_remove_member_from_group",
        "table_indirect_reset_default",
        "table_indirect_set_default",
        "table_indirect_set_default_with_group",
        "table_info",
        "table_modify",
        "table_num_entries",
        "table_reset_default",
        "table_set_default",
        "table_set_timeout",
        "table_show_actions",
        "write_config_to_file",
    };
    // sswitch_CLI.py and pswitch_CLI.py add these; bm_CLI does not have them
    static const std::set<std::string> serviceCommands = {"get_time_elapsed",
                                                          "get_time_since_epoch",
                                                          "mirroring_add",
                                                          "mirroring_add_mc",
                                                          "mirroring_delete",
                                                          "mirroring_get",
                                                          "set_queue_depth",
                                                          "set_queue_rate"};
    // P4sim's own commands, which no runtime CLI has: the buckets and limits of
    // a PIFO tree (P4PifoTreeScheduler::SetNodeRates() and SetNodeLimits())
    if (cmd == "set_node_rate" || cmd == "set_node_limit")
    {
        return NodeSettings(cmd == "set_node_rate" ? Op::NODE_RATES : Op::NODE_LIMITS);
    }
    if (runtimeCommands.count(cmd) == 0 &&
        (m_target.cli == P4FlowTableLoader::Cli::BM || serviceCommands.count(cmd) == 0))
    {
        return Fail("*** Unknown syntax: " + line);
    }

    using Handler = std::function<Status(LineParser&)>;
    static const std::map<std::string, Handler> commands = {
        {"table_add", &LineParser::TableAdd},
        {"table_set_default", &LineParser::TableSetDefault},
        {"table_set_timeout", &LineParser::TableSetTimeout},
        {"table_modify", &LineParser::TableModify},
        {"table_delete", &LineParser::TableDelete},
        {"table_clear", &LineParser::TableClear},
        {"table_reset_default", &LineParser::TableResetDefault},
        {"act_prof_create_member", &LineParser::ActProfCreateMember},
        {"act_prof_delete_member", &LineParser::ActProfDeleteMember},
        {"act_prof_modify_member", &LineParser::ActProfModifyMember},
        {"act_prof_create_group", &LineParser::ActProfCreateGroup},
        {"act_prof_delete_group", &LineParser::ActProfDeleteGroup},
        {"table_indirect_delete", &LineParser::IndirectDelete},
        {"table_indirect_reset_default", &LineParser::IndirectResetDefault},
        {"mc_mgrp_create", &LineParser::McMgrpCreate},
        {"mc_mgrp_destroy", &LineParser::McMgrpDestroy},
        {"mc_node_create", &LineParser::McNodeCreate},
        {"mc_node_update", &LineParser::McNodeUpdate},
        {"mc_node_associate", &LineParser::McNodeAssociate},
        {"mc_node_dissociate", &LineParser::McNodeDissociate},
        {"mc_node_destroy", &LineParser::McNodeDestroy},
        {"mc_set_lag_membership", &LineParser::McSetLagMembership},
        {"mirroring_delete", &LineParser::MirroringDelete},
        {"meter_array_set_rates", &LineParser::MeterArraySetRates},
        {"meter_set_rates", &LineParser::MeterSetRates},
        {"register_write", &LineParser::RegisterWrite},
        {"register_reset", &LineParser::RegisterReset},
        {"counter_write", &LineParser::CounterWrite},
        {"counter_reset", &LineParser::CounterReset},
        {"act_prof_add_member_to_group", [](LineParser& p) { return p.ActProfGroupMember(true); }},
        {"act_prof_remove_member_from_group",
         [](LineParser& p) { return p.ActProfGroupMember(false); }},
        {"table_indirect_add", [](LineParser& p) { return p.IndirectAdd(false); }},
        {"table_indirect_add_with_group", [](LineParser& p) { return p.IndirectAdd(true); }},
        {"table_indirect_set_default", [](LineParser& p) { return p.IndirectSetDefault(false); }},
        {"table_indirect_set_default_with_group",
         [](LineParser& p) { return p.IndirectSetDefault(true); }},
        {"mirroring_add", [](LineParser& p) { return p.MirroringAdd(false); }},
        {"mirroring_add_mc", [](LineParser& p) { return p.MirroringAdd(true); }},
        {"set_queue_depth", [](LineParser& p) { return p.SetQueue(false); }},
        {"set_queue_rate", [](LineParser& p) { return p.SetQueue(true); }},
        {"reset_state", &LineParser::ResetState},
        {"pvs_add", [](LineParser& p) { return p.ParseVset(Op::PVS_ADD); }},
        {"pvs_remove", [](LineParser& p) { return p.ParseVset(Op::PVS_REMOVE); }},
        {"pvs_get", [](LineParser& p) { return p.ParseVset(Op::PVS_GET); }},
        {"pvs_clear", [](LineParser& p) { return p.ParseVset(Op::PVS_CLEAR); }},
        {"set_crc16_parameters", [](LineParser& p) { return p.SetCrcParameters(16); }},
        {"set_crc32_parameters", [](LineParser& p) { return p.SetCrcParameters(32); }},
        // The deprecated forms with a table instead of its action profile
        {"table_indirect_create_member",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfCreateMember, false, true); }},
        {"table_indirect_delete_member",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfDeleteMember, false, true); }},
        {"table_indirect_modify_member",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfModifyMember, false, true); }},
        {"table_indirect_create_group",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfCreateGroup, true, true); }},
        {"table_indirect_delete_group",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfDeleteGroup, true, true); }},
        {"table_indirect_add_member_to_group",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfAddToGroup, true, true); }},
        {"table_indirect_remove_member_from_group",
         [](LineParser& p) {
             return p.Deprecated(&LineParser::ActProfRemoveFromGroup, true, true);
         }},
        {"table_dump_member",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfDumpMember, false, false); }},
        {"table_dump_group",
         [](LineParser& p) { return p.Deprecated(&LineParser::ActProfDumpGroup, false, false); }},
        // Commands that only read and print
        {"greet", &LineParser::Prints},
        {"show_tables", &LineParser::NoArguments},
        {"show_actions", &LineParser::NoArguments},
        {"show_pvs", &LineParser::NoArguments},
        {"show_ports", &LineParser::NoArguments},
        {"switch_info", &LineParser::NoArguments},
        {"table_show_actions", &LineParser::TableInfo},
        {"table_info", &LineParser::TableInfo},
        {"table_num_entries", &LineParser::TableNumEntries},
        {"table_dump", &LineParser::TableDump},
        {"table_dump_entry", &LineParser::TableDumpEntry},
        {"table_dump_entry_from_key", &LineParser::TableDumpEntryFromKey},
        {"act_prof_dump", &LineParser::ActProfDump},
        {"act_prof_dump_member", &LineParser::ActProfDumpMember},
        {"act_prof_dump_group", &LineParser::ActProfDumpGroup},
        {"counter_read", &LineParser::CounterRead},
        {"register_read", &LineParser::RegisterRead},
        {"meter_get_rates", &LineParser::MeterGetRates},
        {"mirroring_get", &LineParser::MirroringGet},
        {"get_time_elapsed", &LineParser::SwitchTime},
        {"get_time_since_epoch", &LineParser::SwitchTime},
    };
    Status status = Status::UNSUPPORTED;
    m_why = "it is not supported in the process";
    auto it = commands.find(cmd);
    if (it != commands.end())
    {
        status = it->second(*this);
    }
    if (status == Status::UNSUPPORTED)
    {
        *why = m_why;
    }
    return status;
}

Status
LineParser::ParseKeyValue(const std::string& text, int width, std::string* out)
{
    std::string message;
    Status s = ParseParam(text, width, out, &message);
    if (s == Status::ERROR)
    {
        return Fail("Invalid match key: Error while parsing " + text + " - " + message);
    }
    if (s == Status::UNSUPPORTED)
    {
        return Unsupported("the value " + text + " ends the CLI");
    }
    return Status::OK;
}

/// parse_runtime_data(): the action data in m_args[first, first + count)
Status
LineParser::ParseRuntimeData(const Program::Action& action, size_t first, size_t count)
{
    for (size_t i = 0; i < count; i++)
    {
        const std::string& text = m_args[first + i];
        std::string bytes;
        std::string message;
        Status s = ParseParam(text, action.widths[i], &bytes, &message);
        if (s == Status::ERROR)
        {
            return Fail("Invalid runtime data: Error while parsing " + text + " - " + message);
        }
        if (s == Status::UNSUPPORTED)
        {
            return Unsupported("the value " + text + " ends the CLI");
        }
        m_command->data.push_back(std::move(bytes));
    }
    return Status::OK;
}

/// parse_match_key(): the key fields from m_args[first]
Status
LineParser::ParseMatchKey(const Program::Table& table, size_t first)
{
    using Type = bm::MatchKeyParam::Type;
    for (size_t i = 0; i < table.key.size(); i++)
    {
        const std::string& field = m_args[first + i];
        const int width = table.key[i].width;
        std::string key;
        std::string mask;
        Status s = Status::OK;
        switch (table.key[i].type)
        {
        case Program::MatchType::EXACT:
            if ((s = ParseKeyValue(field, width, &key)) == Status::OK)
            {
                m_command->key.emplace_back(Type::EXACT, key);
            }
            break;
        case Program::MatchType::LPM: {
            std::vector<std::string> parts = SplitPy(field, "/");
            if (parts.size() != 2)
            {
                return Fail("Invalid match key: Invalid LPM value " + field +
                            ", use '/' to separate prefix and length");
            }
            if ((s = ParseKeyValue(parts[0], width, &key)) != Status::OK)
            {
                return s;
            }
            int64_t length = 0;
            if (ThriftInt(parts[1], 32, &length) != Status::OK)
            {
                return Unsupported("the prefix length of " + field + " ends the CLI");
            }
            m_command->key.emplace_back(Type::LPM, key, static_cast<int>(length));
            break;
        }
        case Program::MatchType::TERNARY: {
            std::vector<std::string> parts = SplitPy(field, "&&&");
            if (parts.size() != 2)
            {
                return Fail("Invalid match key: Invalid ternary value " + field +
                            ", use '&&&' to separate key and mask");
            }
            if ((s = ParseKeyValue(parts[0], width, &key)) == Status::OK &&
                (s = ParseKeyValue(parts[1], width, &mask)) == Status::OK)
            {
                m_command->key.emplace_back(Type::TERNARY, key, mask);
            }
            break;
        }
        case Program::MatchType::VALID: {
            PyInteger v;
            if (!ParsePyInt(field, 10, &v))
            {
                return Unsupported("the valid key " + field + " ends the CLI");
            }
            m_command->key.emplace_back(Type::VALID,
                                        std::string(1, v.magnitude.empty() ? '\0' : '\1'));
            break;
        }
        case Program::MatchType::RANGE: {
            std::vector<std::string> parts = SplitPy(field, "->");
            if (parts.size() != 2)
            {
                return Fail("Invalid match key: Invalid range value " + field +
                            ", use '->' to separate range start and range end");
            }
            if ((s = ParseKeyValue(parts[0], width, &key)) != Status::OK ||
                (s = ParseKeyValue(parts[1], width, &mask)) != Status::OK)
            {
                return s;
            }
            if (key > mask)
            {
                return Fail("Invalid match key: start is less than end in expression " + field);
            }
            m_command->key.emplace_back(Type::RANGE, key, mask);
            break;
        }
        }
        if (s != Status::OK)
        {
            return s;
        }
    }
    return Status::OK;
}

Status
LineParser::TableAdd()
{
    if (!AtLeast(3))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    const Program::Action* action = GetAction(*table, m_args[1]);
    if (!action)
    {
        return Error("Table " + m_args[0] + " has no action " + m_args[1]);
    }
    int64_t priority = 0;
    if (table->type == Program::MatchType::TERNARY || table->type == Program::MatchType::RANGE)
    {
        std::string last = m_args.back();
        m_args.pop_back();
        Status s = ThriftInt(last, 32, &priority);
        if (s == Status::ERROR)
        {
            return Error("Table is ternary, but could not extract a valid priority from args");
        }
        if (s == Status::UNSUPPORTED)
        {
            return Unsupported("the priority " + last + " does not fit the CLI's Thrift call");
        }
        if (m_args.size() == 2)
        {
            return Unsupported("it has no match key (the CLI ends)");
        }
    }
    // The match key ends at "=>"; without one, at the last argument
    size_t arrow = 2;
    while (arrow + 1 < m_args.size() && m_args[arrow] != "=>")
    {
        arrow++;
    }
    const size_t keyFields = arrow - 2;
    const size_t params = (m_args[arrow] == "=>") ? m_args.size() - arrow - 1 : 0;
    if (keyFields != table->key.size())
    {
        return Error("Table " + m_args[0] + " needs " + Str(table->key.size()) + " key fields");
    }
    if (params != action->widths.size())
    {
        return Error("Action " + action->name + " needs " + Str(action->widths.size()) +
                     " parameters");
    }
    Status s = ParseRuntimeData(*action, arrow + 1, params);
    if (s != Status::OK)
    {
        return s;
    }
    if ((s = ParseMatchKey(*table, 2)) != Status::OK)
    {
        return s;
    }
    m_command->op = Op::TABLE_ADD;
    m_command->name = table->name;
    m_command->action = action->name;
    m_command->numbers = {priority};
    return Status::OK;
}

Status
LineParser::TableSetDefault()
{
    if (!AtLeast(2))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    const Program::Action* action = GetAction(*table, m_args[1]);
    if (!action)
    {
        return Error("Table " + m_args[0] + " has no action " + m_args[1]);
    }
    if (m_args.size() - 2 != action->widths.size())
    {
        return Error("Action " + m_args[1] + " needs " + Str(action->widths.size()) +
                     " parameters");
    }
    Status s = ParseRuntimeData(*action, 2, m_args.size() - 2);
    if (s != Status::OK)
    {
        return s;
    }
    m_command->op = Op::TABLE_SET_DEFAULT;
    m_command->name = table->name;
    m_command->action = action->name;
    return Status::OK;
}

Status
LineParser::TableSetTimeout()
{
    if (!Exactly(3))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    if (!table->timeout)
    {
        return Error("Table " + m_args[0] + " does not support entry timeouts");
    }
    Status s = Int(m_args[1], 32, "Bad format for entry handle");
    if (s == Status::OK)
    {
        s = Int(m_args[2], 32, "Bad format for timeout");
    }
    if (s != Status::OK)
    {
        return s;
    }
    m_command->op = Op::TABLE_SET_TIMEOUT;
    m_command->name = table->name;
    return Status::OK;
}

Status
LineParser::TableModify()
{
    if (!AtLeast(3))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    const Program::Action* action = GetAction(*table, m_args[1]);
    if (!action)
    {
        return Error("Table " + m_args[0] + " has no action " + m_args[1]);
    }
    Status s = Int(m_args[2], 32, "Bad format for entry handle");
    if (s != Status::OK)
    {
        return s;
    }
    if (m_args.size() == 3)
    {
        // It reads args[3] to look for "=>"
        return Unsupported("it has no action data (the CLI ends)");
    }
    if ((s = ParseActionData(*action, m_args[3] == "=>" ? 4 : 3)) != Status::OK)
    {
        return s;
    }
    m_command->op = Op::TABLE_MODIFY;
    m_command->name = table->name;
    m_command->action = action->name;
    return Status::OK;
}

Status
LineParser::TableDelete()
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    Status s = Int(m_args[1], 32, "Bad format for entry handle");
    if (s == Status::OK)
    {
        m_command->op = Op::TABLE_DELETE;
        m_command->name = table->name;
    }
    return s;
}

Status
LineParser::TableClear()
{
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    m_command->op = Op::TABLE_CLEAR;
    m_command->name = table->name;
    return Status::OK;
}

Status
LineParser::TableResetDefault()
{
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    m_command->op = Op::TABLE_RESET_DEFAULT;
    m_command->name = table->name;
    return Status::OK;
}

Status
LineParser::ActProfCreateMember()
{
    if (!AtLeast(2))
    {
        return Status::ERROR;
    }
    const Program::ActionProfile* profile = GetProfile(m_args[0]);
    if (!profile)
    {
        return Status::ERROR;
    }
    const Program::Action* action = GetAction(*profile, m_args[1]);
    if (!action)
    {
        return Error("Action profile '" + m_args[0] + "' has no action '" + m_args[1] + "'");
    }
    Status s = ParseActionData(*action, 2);
    if (s == Status::OK)
    {
        m_command->op = Op::ACT_PROF_ADD_MEMBER;
        m_command->name = profile->name;
        m_command->action = action->name;
    }
    return s;
}

Status
LineParser::ActProfDeleteMember()
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    const Program::ActionProfile* profile = GetProfile(m_args[0]);
    if (!profile)
    {
        return Status::ERROR;
    }
    Status s = Int(m_args[1], 32, "Bad format for member handle");
    if (s == Status::OK)
    {
        m_command->op = Op::ACT_PROF_DELETE_MEMBER;
        m_command->name = profile->name;
    }
    return s;
}

Status
LineParser::ActProfModifyMember()
{
    if (!AtLeast(3))
    {
        return Status::ERROR;
    }
    const Program::ActionProfile* profile = GetProfile(m_args[0]);
    if (!profile)
    {
        return Status::ERROR;
    }
    const Program::Action* action = GetAction(*profile, m_args[1]);
    if (!action)
    {
        return Error("Action profile '" + m_args[0] + "' has no action '" + m_args[1] + "'");
    }
    Status s = Int(m_args[2], 32, "Bad format for member handle");
    if (s != Status::OK)
    {
        return s;
    }
    if (m_args.size() == 3)
    {
        // It reads args[3] to look for "=>"
        return Unsupported("it has no action data (the CLI ends)");
    }
    if ((s = ParseActionData(*action, m_args[3] == "=>" ? 4 : 3)) != Status::OK)
    {
        return s;
    }
    m_command->op = Op::ACT_PROF_MODIFY_MEMBER;
    m_command->name = profile->name;
    m_command->action = action->name;
    return Status::OK;
}

Status
LineParser::ActProfCreateGroup()
{
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    const Program::ActionProfile* profile = GetProfile(m_args[0]);
    if (!profile)
    {
        return Status::ERROR;
    }
    Status s = CheckSelector(*profile);
    if (s == Status::OK)
    {
        m_command->op = Op::ACT_PROF_CREATE_GROUP;
        m_command->name = profile->name;
    }
    return s;
}

Status
LineParser::ActProfDeleteGroup()
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    const Program::ActionProfile* profile = GetProfile(m_args[0]);
    if (!profile)
    {
        return Status::ERROR;
    }
    Status s = CheckSelector(*profile);
    if (s == Status::OK)
    {
        s = Int(m_args[1], 32, "Bad format for group handle");
    }
    if (s == Status::OK)
    {
        m_command->op = Op::ACT_PROF_DELETE_GROUP;
        m_command->name = profile->name;
    }
    return s;
}

/// act_prof_add_member_to_group and act_prof_remove_member_from_group
Status
LineParser::ActProfGroupMember(bool add)
{
    if (!Exactly(3))
    {
        return Status::ERROR;
    }
    const Program::ActionProfile* profile = GetProfile(m_args[0]);
    if (!profile)
    {
        return Status::ERROR;
    }
    Status s = CheckSelector(*profile);
    if (s == Status::OK)
    {
        s = Int(m_args[1], 32, "Bad format for member handle");
    }
    if (s == Status::OK)
    {
        s = Int(m_args[2], 32, "Bad format for group handle");
    }
    if (s == Status::OK)
    {
        m_command->op =
            add ? Op::ACT_PROF_ADD_MEMBER_TO_GROUP : Op::ACT_PROF_REMOVE_MEMBER_FROM_GROUP;
        m_command->name = profile->name;
    }
    return s;
}

/// indirect_add_common(): table_indirect_add, or table_indirect_add_with_group if \p ws
Status
LineParser::IndirectAdd(bool ws)
{
    if (!AtLeast(2))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    Status s = CheckIndirect(*table, ws);
    if (s != Status::OK)
    {
        return s;
    }
    int64_t priority = 0;
    if (table->type == Program::MatchType::TERNARY || table->type == Program::MatchType::RANGE)
    {
        std::string last = m_args.back();
        m_args.pop_back();
        s = ThriftInt(last, 32, &priority);
        if (s == Status::ERROR)
        {
            return Error("Table is ternary, but could not extract a valid priority from args");
        }
        if (s == Status::UNSUPPORTED)
        {
            return Unsupported("the priority " + last + " does not fit the CLI's Thrift call");
        }
        if (m_args.size() == 1)
        {
            return Unsupported("it has no match key (the CLI ends)");
        }
    }
    // The match key ends at "=>"; without one, at the last argument
    size_t arrow = 1;
    while (arrow + 1 < m_args.size() && m_args[arrow] != "=>")
    {
        arrow++;
    }
    if (m_args.size() != arrow + 2)
    {
        return Error("Invalid arguments, could not find handle");
    }
    if ((s = Int(m_args[arrow + 1], 32, "Bad format for handle")) != Status::OK)
    {
        return s;
    }
    if (arrow - 1 != table->key.size())
    {
        // The CLI does not count the key fields: with more it ends, with fewer
        // it sends a shorter key
        return Unsupported("it has " + Str(arrow - 1) + " key fields, the table " +
                           Str(table->key.size()));
    }
    if ((s = ParseMatchKey(*table, 1)) != Status::OK)
    {
        return s;
    }
    m_command->op = ws ? Op::INDIRECT_WS_ADD : Op::INDIRECT_ADD;
    m_command->name = table->name;
    m_command->numbers.push_back(priority);
    return Status::OK;
}

Status
LineParser::IndirectDelete()
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    Status s = CheckIndirect(*table, false);
    if (s == Status::OK)
    {
        s = Int(m_args[1], 32, "Bad format for entry handle");
    }
    if (s == Status::OK)
    {
        m_command->op = Op::INDIRECT_DELETE;
        m_command->name = table->name;
    }
    return s;
}

/// indirect_set_default_common(): table_indirect_set_default, or
/// table_indirect_set_default_with_group if \p ws
Status
LineParser::IndirectSetDefault(bool ws)
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    Status s = CheckIndirect(*table, ws);
    if (s == Status::OK)
    {
        s = Int(m_args[1], 32, "Bad format for handle");
    }
    if (s == Status::OK)
    {
        m_command->op = ws ? Op::INDIRECT_WS_SET_DEFAULT_GROUP : Op::INDIRECT_SET_DEFAULT_MEMBER;
        m_command->name = table->name;
    }
    return s;
}

Status
LineParser::IndirectResetDefault()
{
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    // The CLI does not check that the table is indirect
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    m_command->op = Op::INDIRECT_RESET_DEFAULT;
    m_command->name = table->name;
    return Status::OK;
}

} // namespace ns3::flowtable
