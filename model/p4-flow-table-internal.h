/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#ifndef P4_FLOW_TABLE_INTERNAL_H
#define P4_FLOW_TABLE_INTERNAL_H

/**
 * @file
 * @ingroup p4sim
 * @brief Internal declarations for the flow-table loader. This header is not installed.
 */

#include "ns3/p4-flow-table-loader.h"

#include <json/json.h>
#include <set>
#include <unordered_map>

namespace ns3
{

namespace flowtable
{

/// The outcome of parsing a value or a command
enum class Status
{
    OK,          //!< it runs
    ERROR,       //!< the CLI prints an error and goes on with the next line
    UNSUPPORTED, //!< only the CLI can run it (or it ends the CLI)
};

/// A Python int: its sign and magnitude, least significant byte first, without
/// leading zero bytes
struct PyInteger
{
    bool negative{false};           //!< below zero
    std::vector<uint8_t> magnitude; //!< |value|, empty for 0
};

bool ParsePyInt(const std::string& text, int base, PyInteger* value);
bool FitsThrift(const PyInteger& v, int bits, int64_t* out);
Status ThriftInt(const std::string& text, int bits, int64_t* out);
bool ParsePyFloat(const std::string& text, double* value);
std::vector<std::string> SplitPy(const std::string& text, const std::string& separator);
std::vector<std::string> SplitWords(const std::string& text);
std::string Strip(const std::string& text);
Status ParseParam(const std::string& text, int width, std::string* out, std::string* message);
std::string TableError(bm::MatchErrorCode code);
std::string MeterError(int code);
std::string CounterError(int code);
std::string RegisterError(int code);
std::string PreError(int code);
std::string ParseVSetError(int code);
std::string CrcError(int code);
std::string Str(size_t n);

} // namespace flowtable

// ---------------------------------------------------------------------------
// The P4 program, as the CLI's load_json_str() reads it
// ---------------------------------------------------------------------------

struct P4FlowTableLoader::Program
{
    /// MatchType of runtime_CLI.py
    enum class MatchType
    {
        EXACT,
        LPM,
        TERNARY,
        VALID,
        RANGE,
    };

    /// An action and the widths of its parameters
    struct Action
    {
        std::string name;        //!< full name
        std::vector<int> widths; //!< bits of each parameter
    };

    /// A key field
    struct KeyField
    {
        MatchType type; //!< match kind
        int width;      //!< bits
    };

    /// TableType of runtime_CLI.py
    enum class TableType
    {
        SIMPLE,      //!< the actions are in the table entries
        INDIRECT,    //!< the entries point to members of an action profile
        INDIRECT_WS, //!< also to groups of members (an action selector)
    };

    /// A match table
    struct Table
    {
        std::string name;                       //!< full name
        MatchType type{MatchType::EXACT};       //!< match type of the table
        TableType tableType{TableType::SIMPLE}; //!< simple or indirect
        bool timeout{false};                    //!< support_timeout
        std::vector<KeyField> key;              //!< key fields
        std::set<std::string> actions;          //!< full names of its actions
        std::string profile;                    //!< indirect: the name of its action profile
        int profileSerial{-1};                  //!< indirect: ActionProfile::serial of it
    };

    /// An action profile (ActionProf of runtime_CLI.py)
    struct ActionProfile
    {
        std::string name;              //!< full name
        bool selector{false};          //!< with_selection: it has groups
        std::set<std::string> actions; //!< full names of the actions of its tables
        int serial{-1};                //!< the CLI's object: an index into profileRefs
    };

    /// A meter array (meter_arrays; PSA: also the Meter externs)
    struct Meter
    {
        std::string name;    //!< full name
        bool direct{false};  //!< is_direct
        bool binding{false}; //!< has a table (direct)
        std::string table;   //!< the table of a direct meter
        int rateCount{-1};   //!< rate_count; -1 = none
    };

    /// A counter array
    struct Counter
    {
        std::string name;   //!< full name
        bool direct{false}; //!< is_direct
        std::string table;  //!< the table of a direct counter
    };

    bool usable{true}; //!< the CLI can read the program
    std::map<std::string, Action> actions;
    std::map<std::string, Table> tables;
    std::map<std::string, ActionProfile> profiles;
    std::map<std::string, Meter> meters;
    std::map<std::string, Counter> counters;
    std::set<std::string> registers;
    /// The tables of each ActionProf object of the CLI (ref_cnt), by ActionProfile::serial.
    /// A profile that a later pipeline (or, in the old JSON format, a later table)
    /// gives again is a new object; the tables of the old one keep it.
    std::vector<int> profileRefs;
    /// Parser value sets: the compressed bit width (-1 if it is no integer)
    std::map<std::string, int> parseVsets;
    /// Custom CRC calculations (CUSTOM_CRC_CALCS): their width, 16 or 32
    std::map<std::string, int> crcCalcs;

    /// A unique suffix (or the full name) -> the full name, for one kind of resource
    using Suffixes = std::unordered_map<std::string, std::string>;
    Suffixes tableSuffixes;
    Suffixes profileSuffixes;
    Suffixes actionSuffixes;
    Suffixes meterSuffixes;
    Suffixes counterSuffixes;
    Suffixes registerSuffixes;
    Suffixes parseVsetSuffixes;

    /// A new ActionProf object of the CLI
    ActionProfile NewProfile(const std::string& name, bool selector)
    {
        profileRefs.push_back(0);
        return {name, selector, {}, static_cast<int>(profileRefs.size()) - 1};
    }

    /// Fill \p suffixes from the full names: the CLI accepts every suffix of
    /// dot-separated parts that only one resource of the kind has
    static void BuildSuffixes(const std::vector<std::string>& names, Suffixes* suffixes)
    {
        std::unordered_map<std::string, int> count;
        for (const std::string& name : names)
        {
            size_t start = name.size();
            while (true)
            {
                size_t dot = (start == 0) ? std::string::npos : name.rfind('.', start - 1);
                start = (dot == std::string::npos) ? 0 : dot + 1;
                std::string suffix = name.substr(start);
                (*suffixes)[suffix] = name;
                count[suffix]++;
                if (start == 0)
                {
                    break;
                }
                start = dot;
            }
        }
        for (const auto& [suffix, n] : count)
        {
            if (n > 1)
            {
                suffixes->erase(suffix);
            }
        }
    }

    /// The full name for a name given in a command, or empty
    static std::string Lookup(const Suffixes& suffixes, const std::string& name)
    {
        auto it = suffixes.find(name);
        return it == suffixes.end() ? "" : it->second;
    }

    static bool MatchTypeFrom(const Json::Value& value, MatchType* type)
    {
        static const std::map<std::string, MatchType> types = {{"exact", MatchType::EXACT},
                                                               {"lpm", MatchType::LPM},
                                                               {"ternary", MatchType::TERNARY},
                                                               {"valid", MatchType::VALID},
                                                               {"range", MatchType::RANGE}};
        auto it = value.isString() ? types.find(value.asString()) : types.end();
        if (it == types.end())
        {
            return false;
        }
        *type = it->second;
        return true;
    }

    /// Read \p json; usable stays true only if load_json_str() would succeed
    void Read(const std::string& json, Cli cli);
};

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

struct P4FlowTableLoader::Command
{
    /// What the command does
    enum class Op
    {
        ERROR, //!< nothing: the CLI prints an error
        TABLE_ADD,
        TABLE_SET_DEFAULT,
        TABLE_SET_TIMEOUT,
        TABLE_MODIFY,
        TABLE_DELETE,
        TABLE_CLEAR,
        TABLE_RESET_DEFAULT,
        ACT_PROF_ADD_MEMBER,
        ACT_PROF_DELETE_MEMBER,
        ACT_PROF_MODIFY_MEMBER,
        ACT_PROF_CREATE_GROUP,
        ACT_PROF_DELETE_GROUP,
        ACT_PROF_ADD_MEMBER_TO_GROUP,
        ACT_PROF_REMOVE_MEMBER_FROM_GROUP,
        INDIRECT_ADD,
        INDIRECT_WS_ADD,
        INDIRECT_DELETE,
        INDIRECT_SET_DEFAULT_MEMBER,
        INDIRECT_WS_SET_DEFAULT_GROUP,
        INDIRECT_RESET_DEFAULT,
        MC_MGRP_CREATE,
        MC_MGRP_DESTROY,
        MC_NODE_CREATE,
        MC_NODE_UPDATE,
        MC_NODE_ASSOCIATE,
        MC_NODE_DISSOCIATE,
        MC_NODE_DESTROY,
        MC_SET_LAG_MEMBERSHIP,
        MIRRORING_ADD,
        MIRRORING_ADD_MC,
        MIRRORING_DELETE,
        QUEUE_DEPTH,
        QUEUE_RATE,
        METER_ARRAY_SET_RATES,
        METER_SET_RATES,
        TABLE_METER_SET_RATES,
        REGISTER_WRITE,
        REGISTER_RESET,
        COUNTER_WRITE,
        TABLE_COUNTER_WRITE,
        COUNTER_RESET,
        TABLE_COUNTER_RESET,
        RESET_STATE,
        PVS_ADD,
        PVS_REMOVE,
        PVS_CLEAR,
        CRC16_PARAMETERS,
        CRC32_PARAMETERS,
        NODE_RATES,  //!< P4sim's own: set_node_rate
        NODE_LIMITS, //!< P4sim's own: set_node_limit
        // The commands that only read and print: the CLI's output is not kept,
        // only its errors, so the loader makes the calls that can fail
        NONE, //!< nothing that can fail: the CLI only prints
        TABLE_NUM_ENTRIES,
        TABLE_DUMP,
        TABLE_GET_ENTRY,
        TABLE_GET_ENTRY_FROM_KEY,
        ACT_PROF_GET_MEMBER,
        ACT_PROF_GET_GROUP,
        COUNTER_READ,
        TABLE_COUNTER_READ,
        REGISTER_READ,
        REGISTER_READ_ALL,
        METER_GET_RATES,
        TABLE_METER_GET_RATES,
        MIRRORING_GET,
        PVS_GET,
    };

    Line line;                          //!< its line
    Op op{Op::ERROR};                   //!< what it does
    std::string error;                  //!< ERROR: the CLI's message
    std::string name;                   //!< the table, action profile, meter, counter or register
    std::string action;                 //!< the action
    std::vector<bm::MatchKeyParam> key; //!< the match key
    std::vector<std::string> data;      //!< the action data, a byte string per parameter;
                                        //!< pvs_add, pvs_remove: the value
    std::vector<int64_t> numbers;       //!< the numbers that the Thrift call carries
    std::string ports;                  //!< mc_*: the port map, as the CLI sends it
    std::string lags;                   //!< mc_node_create, mc_node_update: the LAG map
    std::vector<bm::Meter::rate_config_t> rates; //!< meter rates
};

namespace flowtable
{

using Program = P4FlowTableLoader::Program;
using Command = P4FlowTableLoader::Command;
using Op = P4FlowTableLoader::Command::Op;

/// Parses one command line, as the CLI's RuntimeAPI (cmd.Cmd) does
class LineParser
{
  public:
    LineParser(const Program& program, const P4FlowTableLoader::Target& target, Command* command)
        : m_program(program),
          m_target(target),
          m_command(command)
    {
    }

    /// Parse \p text; UNSUPPORTED sets \p why
    Status Parse(const std::string& text, std::string* name, std::string* why);

  private:
    /// An error that the CLI prints, continuing with the next line
    Status Fail(const std::string& error)
    {
        m_command->op = Op::ERROR;
        m_command->error = error;
        return Status::ERROR;
    }

    /// UIn_Error
    Status Error(const std::string& info)
    {
        return Fail("Error: " + info);
    }

    /// Only the CLI can run this line
    Status Unsupported(const std::string& why)
    {
        m_why = why;
        return Status::UNSUPPORTED;
    }

    /// at_least_n_args()
    bool AtLeast(size_t n)
    {
        if (m_args.size() < n)
        {
            Error("Insufficient number of args");
            return false;
        }
        return true;
    }

    /// exactly_n_args()
    bool Exactly(size_t n)
    {
        if (m_args.size() != n)
        {
            Error("Wrong number of args, expected " + Str(n) + " but got " + Str(m_args.size()));
            return false;
        }
        return true;
    }

    /// An integer that the CLI reads with int() and sends in \p bits bits; on
    /// ERROR it prints UIn_Error(\p message)
    Status Int(const std::string& text, int bits, const std::string& message)
    {
        int64_t value = 0;
        Status s = ThriftInt(text, bits, &value);
        if (s == Status::ERROR)
        {
            return Error(message);
        }
        if (s == Status::UNSUPPORTED)
        {
            return Unsupported("the number " + text + " does not fit the CLI's Thrift call");
        }
        m_command->numbers.push_back(value);
        return Status::OK;
    }

    /// parse_int() of sswitch_CLI.py and pswitch_CLI.py
    Status ParseInt(const std::string& text, const std::string& what, int bits)
    {
        return Int(text, bits, "Bad format for " + what + ", expected integer");
    }

    /// The table of a command (get_res()), or nullptr after an error
    const Program::Table* GetTable(const std::string& name)
    {
        std::string full = Program::Lookup(m_program.tableSuffixes, name);
        if (full.empty())
        {
            Error("Invalid table name (" + name + ")");
            return nullptr;
        }
        return &m_program.tables.at(full);
    }

    /// Table.get_action() and ActionProf.get_action(): an action of \p owner, or nullptr
    template <typename T>
    const Program::Action* GetAction(const T& owner, const std::string& name) const
    {
        std::string full = Program::Lookup(m_program.actionSuffixes, name);
        if (full.empty() || owner.actions.count(full) == 0)
        {
            return nullptr;
        }
        return &m_program.actions.at(full);
    }

    /// The action profile of a command (get_res()), or nullptr after an error
    const Program::ActionProfile* GetProfile(const std::string& name)
    {
        std::string full = Program::Lookup(m_program.profileSuffixes, name);
        if (full.empty())
        {
            Error("Invalid action profile name (" + name + ")");
            return nullptr;
        }
        return &m_program.profiles.at(full);
    }

    /// check_indirect(), or check_indirect_ws() if \p ws
    Status CheckIndirect(const Program::Table& table, bool ws)
    {
        if (ws ? table.tableType != Program::TableType::INDIRECT_WS
               : table.tableType == Program::TableType::SIMPLE)
        {
            return Error(ws ? "Cannot run this command on non-indirect table, or on indirect "
                              "table with no selector"
                            : "Cannot run this command on non-indirect table");
        }
        return Status::OK;
    }

    /// check_act_prof_ws()
    Status CheckSelector(const Program::ActionProfile& profile)
    {
        if (!profile.selector)
        {
            return Error("Cannot run this command on an action profile without selector");
        }
        return Status::OK;
    }

    /// RuntimeAPI.parse_runtime_data(): the number of parameters, then their values
    Status ParseActionData(const Program::Action& action, size_t first)
    {
        const size_t count = m_args.size() - first;
        if (count != action.widths.size())
        {
            return Error("Action " + action.name + " needs " + Str(action.widths.size()) +
                         " parameters");
        }
        return ParseRuntimeData(action, first, count);
    }

    Status ParseRuntimeData(const Program::Action& action, size_t first, size_t count);
    Status ParseMatchKey(const Program::Table& table, size_t first);
    Status ParseKeyValue(const std::string& text, int width, std::string* out);
    Status ParseRates(size_t first);
    Status ParsePortMap(size_t first, size_t end, const std::string& description, std::string* map);
    Status ParsePortsAndLags();

    Status TableAdd();
    Status TableSetDefault();
    Status TableSetTimeout();
    Status TableModify();
    Status TableDelete();
    Status TableClear();
    Status TableResetDefault();
    Status ActProfCreateMember();
    Status ActProfDeleteMember();
    Status ActProfModifyMember();
    Status ActProfCreateGroup();
    Status ActProfDeleteGroup();
    Status ActProfGroupMember(bool add);

    Status ActProfAddToGroup()
    {
        return ActProfGroupMember(true);
    }

    Status ActProfRemoveFromGroup()
    {
        return ActProfGroupMember(false);
    }

    Status IndirectAdd(bool ws);
    Status IndirectDelete();
    Status IndirectSetDefault(bool ws);
    Status IndirectResetDefault();
    Status McMgrpCreate();
    Status McMgrpDestroy();
    Status McNodeCreate();
    Status McNodeUpdate();
    Status McNodeAssociate();
    Status McNodeDissociate();
    Status McNodeDestroy();
    Status McSetLagMembership();
    Status MirroringAdd(bool multicast);
    Status MirroringDelete();
    Status SetQueue(bool rate);
    Status NodeSettings(Op op);
    Status MeterArraySetRates();
    Status MeterSetRates();
    Status RegisterWrite();
    Status RegisterReset();
    Status CounterWrite();
    Status CounterReset();
    Status ResetState();
    Status ParseVset(Op op);
    Status SetCrcParameters(int width);
    Status Deprecated(Status (LineParser::*substitute)(), bool selector, bool strict);

    // Commands that only read and print
    Status NoArguments();
    Status TableInfo();
    Status TableNumEntries();
    Status TableDump();
    Status TableDumpEntry();
    Status TableDumpEntryFromKey();
    Status ActProfDump();
    Status ActProfDumpMember();
    Status ActProfDumpGroup();
    Status CounterRead();
    Status RegisterRead();
    Status MeterGetRates();
    Status MirroringGet();
    Status SwitchTime();

    /// Only print, nothing that can fail
    Status Prints()
    {
        m_command->op = Op::NONE;
        return Status::OK;
    }

    const Program& m_program;                  //!< the P4 program
    const P4FlowTableLoader::Target& m_target; //!< the switch
    Command* m_command;                        //!< the command being parsed
    std::vector<std::string> m_args;           //!< its arguments (line.split())
    std::string m_why;                         //!< why only the CLI can run it
};

} // namespace flowtable

} // namespace ns3

#endif // P4_FLOW_TABLE_INTERNAL_H
