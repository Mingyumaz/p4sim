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

} // namespace ns3

#endif // P4_FLOW_TABLE_INTERNAL_H
