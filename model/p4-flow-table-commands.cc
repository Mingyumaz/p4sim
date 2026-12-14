/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "p4-flow-table-internal.h"

#include <algorithm>

namespace ns3::flowtable
{

/// ports_to_port_map_str() of m_args[first, end)
Status
LineParser::ParsePortMap(size_t first, size_t end, const std::string& description, std::string* map)
{
    std::vector<int64_t> ports;
    for (size_t i = first; i < end; i++)
    {
        PyInteger v;
        if (!ParsePyInt(m_args[i], 10, &v) || v.negative)
        {
            return Error("'" + m_args[i] + "' is not a valid " + description + " number");
        }
        int64_t port = 0;
        if (!FitsThrift(v, 32, &port))
        {
            return Unsupported("the " + description + " number " + m_args[i] + " is too large");
        }
        ports.push_back(port);
    }
    std::sort(ports.begin(), ports.end());
    int64_t last = 0;
    map->clear();
    for (int64_t port : ports)
    {
        if (port == last - 1)
        {
            return Error("Found duplicate " + description + " number '" + std::to_string(port) +
                         "'");
        }
        if (port >= 65536)
        {
            return Unsupported("the " + description + " number " + std::to_string(port) +
                               " is too large");
        }
        map->append(static_cast<size_t>(port - last), '0');
        map->push_back('1');
        last = port + 1;
    }
    std::reverse(map->begin(), map->end());
    return Status::OK;
}

Status
LineParser::McMgrpCreate()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    Status s = Int(m_args[0], 32, "Bad format for multicast group id");
    if (s == Status::OK)
    {
        m_command->op = Op::MC_MGRP_CREATE;
    }
    return s;
}

Status
LineParser::McNodeCreate()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!AtLeast(1))
    {
        return Status::ERROR;
    }
    PyInteger rid;
    if (!ParsePyInt(m_args[0], 10, &rid))
    {
        return Error("Bad format for rid");
    }
    Status s = ParsePortsAndLags();
    if (s != Status::OK)
    {
        return s;
    }
    int64_t value = 0;
    if (!FitsThrift(rid, 32, &value))
    {
        return Unsupported("the rid " + m_args[0] + " does not fit the CLI's Thrift call");
    }
    m_command->op = Op::MC_NODE_CREATE;
    m_command->numbers = {value};
    return Status::OK;
}

/// parse_ports_and_lags() of the PRE with LAGs: the ports from m_args[1] up to
/// "|", then the LAGs
Status
LineParser::ParsePortsAndLags()
{
    size_t bar = 1;
    while (bar < m_args.size() && m_args[bar] != "|")
    {
        bar++;
    }
    Status s = ParsePortMap(1, bar, "port", &m_command->ports);
    if (s == Status::OK)
    {
        s = ParsePortMap(std::min(bar + 1, m_args.size()), m_args.size(), "lag", &m_command->lags);
    }
    return s;
}

Status
LineParser::McMgrpDestroy()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    Status s = Int(m_args[0], 32, "Bad format for multicast group id");
    if (s == Status::OK)
    {
        m_command->op = Op::MC_MGRP_DESTROY;
    }
    return s;
}

Status
LineParser::McNodeUpdate()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!AtLeast(2))
    {
        return Status::ERROR;
    }
    PyInteger node;
    if (!ParsePyInt(m_args[0], 10, &node))
    {
        return Error("Bad format for node handle");
    }
    Status s = ParsePortsAndLags();
    if (s != Status::OK)
    {
        return s;
    }
    int64_t value = 0;
    if (!FitsThrift(node, 32, &value))
    {
        return Unsupported("the node handle " + m_args[0] + " does not fit the CLI's Thrift call");
    }
    m_command->op = Op::MC_NODE_UPDATE;
    m_command->numbers = {value};
    return Status::OK;
}

Status
LineParser::McNodeDissociate()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    Status s = Int(m_args[0], 32, "Bad format for multicast group id");
    if (s == Status::OK)
    {
        s = Int(m_args[1], 32, "Bad format for node handle");
    }
    if (s == Status::OK)
    {
        m_command->op = Op::MC_NODE_DISSOCIATE;
    }
    return s;
}

Status
LineParser::McNodeDestroy()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    // The CLI reads the handle without catching a bad format
    int64_t value = 0;
    if (ThriftInt(m_args[0], 32, &value) != Status::OK)
    {
        return Unsupported("the node handle " + m_args[0] + " ends the CLI");
    }
    m_command->op = Op::MC_NODE_DESTROY;
    m_command->numbers = {value};
    return Status::OK;
}

Status
LineParser::McNodeAssociate()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    Status s = Int(m_args[0], 32, "Bad format for multicast group id");
    if (s == Status::OK)
    {
        s = Int(m_args[1], 32, "Bad format for node handle");
    }
    if (s == Status::OK)
    {
        m_command->op = Op::MC_NODE_ASSOCIATE;
    }
    return s;
}

Status
LineParser::McSetLagMembership()
{
    if (!m_target.pre)
    {
        return Unsupported("this switch has no packet replication engine for the CLI");
    }
    if (!AtLeast(2))
    {
        return Status::ERROR;
    }
    PyInteger lag;
    if (!ParsePyInt(m_args[0], 10, &lag))
    {
        return Error("Bad format for lag index");
    }
    Status s = ParsePortMap(1, m_args.size(), "lag", &m_command->ports);
    if (s != Status::OK)
    {
        return s;
    }
    int64_t value = 0;
    if (!FitsThrift(lag, 16, &value))
    {
        return Unsupported("the lag index " + m_args[0] + " does not fit the CLI's Thrift call");
    }
    m_command->op = Op::MC_SET_LAG_MEMBERSHIP;
    m_command->numbers = {value};
    return Status::OK;
}

Status
LineParser::MirroringAdd(bool multicast)
{
    if (!m_target.service)
    {
        return Unsupported("this switch has no Thrift service for it");
    }
    if (m_target.cli == P4FlowTableLoader::Cli::PSA_SWITCH)
    {
        // psa_switch_CLI ends at any error of its own commands (its error
        // handler names an exception that it does not import), and its
        // mirroring_add reads two arguments without checking their number
        if (m_args.size() != 2)
        {
            return Unsupported("psa_switch_CLI stops at it");
        }
    }
    else if (!Exactly(2))
    {
        return Status::ERROR;
    }
    Status s = ParseInt(m_args[0], "mirror_id", 32);
    if (s == Status::OK)
    {
        s = ParseInt(m_args[1], multicast ? "mgrp" : "egress_port", 32);
    }
    if (s == Status::ERROR && m_target.cli == P4FlowTableLoader::Cli::PSA_SWITCH)
    {
        return Unsupported("psa_switch_CLI stops at it");
    }
    if (s == Status::OK)
    {
        m_command->op = multicast ? Op::MIRRORING_ADD_MC : Op::MIRRORING_ADD;
    }
    return s;
}

Status
LineParser::MirroringDelete()
{
    // psa_switch_CLI calls an RPC that the "psa_switch" service does not have
    if (!m_target.service || m_target.cli != P4FlowTableLoader::Cli::SIMPLE_SWITCH)
    {
        return Unsupported("only simple_switch_CLI runs it on this switch");
    }
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    Status s = ParseInt(m_args[0], "mirror_id", 32);
    if (s == Status::OK)
    {
        m_command->op = Op::MIRRORING_DELETE;
    }
    return s;
}

Status
LineParser::SetQueue(bool rate)
{
    if (!m_target.service)
    {
        return Unsupported("this switch has no Thrift service for it");
    }
    if (!m_target.queues)
    {
        // The CLI's call changes nothing on this switch
        return Unsupported("this switch has no egress queues");
    }
    const bool psa = (m_target.cli == P4FlowTableLoader::Cli::PSA_SWITCH);
    if (m_args.empty())
    {
        if (psa)
        {
            return Unsupported("psa_switch_CLI stops at it");
        }
        return Error("Insufficient number of args");
    }
    // simple_switch_CLI: <value> [<port> [<priority>]]; psa_switch_CLI: <value> [<port>]
    const size_t used = std::min(m_args.size(), psa ? size_t{2} : size_t{3});
    Status s = ParseInt(m_args[0], rate ? "rate_pps" : "nb_pkts", rate ? 64 : 32);
    if (s == Status::OK && used >= 2)
    {
        s = ParseInt(m_args[1], "egress_port", 32);
    }
    if (s == Status::OK && used == 3)
    {
        s = ParseInt(m_args[2], "priority", 32);
    }
    if (s == Status::ERROR && psa)
    {
        return Unsupported("psa_switch_CLI stops at it");
    }
    if (s != Status::OK)
    {
        return s;
    }
    if (used == 3 && (m_command->numbers[2] < 0 ||
                      static_cast<uint64_t>(m_command->numbers[2]) >= m_target.priorities))
    {
        // The queues throw std::out_of_range, which ends the CLI
        return Unsupported("priority " + m_args[2] + " is not a queue of the switch");
    }
    m_command->op = rate ? Op::QUEUE_RATE : Op::QUEUE_DEPTH;
    return Status::OK;
}

/// set_node_rate and set_node_limit: the entries of NodeRates or NodeLimits,
/// separated by spaces or commas; the scheduler checks them when they run
Status
LineParser::NodeSettings(Op op)
{
    if (!AtLeast(1))
    {
        return Status::ERROR;
    }
    std::string text;
    for (const std::string& arg : m_args)
    {
        const size_t first = arg.find_first_not_of(',');
        if (first != std::string::npos)
        {
            text += (text.empty() ? "" : ",") +
                    arg.substr(first, arg.find_last_not_of(',') - first + 1);
        }
    }
    if (text.empty())
    {
        return Error("Insufficient number of args");
    }
    m_command->name = text;
    m_command->op = op;
    return Status::OK;
}

/// The rates <rate>:<burst> of m_args from \p first
Status
LineParser::ParseRates(size_t first)
{
    bool tooLarge = false;
    for (size_t i = first; i < m_args.size(); i++)
    {
        std::vector<std::string> parts = SplitPy(m_args[i], ":");
        double rate = 0;
        PyInteger burst;
        if (parts.size() != 2 || !ParsePyFloat(parts[0], &rate) ||
            !ParsePyInt(parts[1], 10, &burst))
        {
            return Error("Error while parsing rates");
        }
        int64_t value = 0;
        tooLarge = tooLarge || !FitsThrift(burst, 32, &value);
        // The handler casts the i32 to size_t
        m_command->rates.push_back(
            bm::Meter::rate_config_t::make(rate, static_cast<size_t>(static_cast<int32_t>(value))));
    }
    if (tooLarge)
    {
        return Unsupported("a burst size does not fit the CLI's Thrift call");
    }
    return Status::OK;
}

Status
LineParser::MeterArraySetRates()
{
    if (!AtLeast(1))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.meterSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid meter name (" + m_args[0] + ")");
    }
    const Program::Meter& meter = m_program.meters.at(full);
    if (meter.rateCount < 0)
    {
        return Unsupported("the meter has no rate_count (the CLI ends)");
    }
    if (m_args.size() - 1 != static_cast<size_t>(meter.rateCount))
    {
        return Error("Invalid number of rates, expected " + std::to_string(meter.rateCount) +
                     " but got " + Str(m_args.size() - 1));
    }
    Status s = ParseRates(1);
    if (s == Status::OK)
    {
        m_command->op = Op::METER_ARRAY_SET_RATES;
        m_command->name = meter.name;
    }
    return s;
}

Status
LineParser::MeterSetRates()
{
    if (!AtLeast(2))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.meterSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid meter name (" + m_args[0] + ")");
    }
    const Program::Meter& meter = m_program.meters.at(full);
    PyInteger index;
    if (!ParsePyInt(m_args[1], 10, &index))
    {
        return Error("Bad format for index");
    }
    if (meter.rateCount < 0)
    {
        return Unsupported("the meter has no rate_count (the CLI ends)");
    }
    if (m_args.size() - 2 != static_cast<size_t>(meter.rateCount))
    {
        return Error("Invalid number of rates, expected " + std::to_string(meter.rateCount) +
                     " but got " + Str(m_args.size() - 2));
    }
    Status s = ParseRates(2);
    if (s != Status::OK)
    {
        return s;
    }
    if (meter.direct && !meter.binding)
    {
        return Unsupported("the direct meter has no table");
    }
    int64_t value = 0;
    if (!FitsThrift(index, 32, &value))
    {
        return Unsupported("the index " + m_args[1] + " does not fit the CLI's Thrift call");
    }
    m_command->op = meter.direct ? Op::TABLE_METER_SET_RATES : Op::METER_SET_RATES;
    m_command->name = meter.direct ? meter.table : meter.name;
    m_command->numbers = {value};
    return Status::OK;
}

Status
LineParser::RegisterWrite()
{
    if (!Exactly(3))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.registerSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid register name (" + m_args[0] + ")");
    }
    PyInteger index;
    PyInteger value;
    if (!ParsePyInt(m_args[1], 10, &index))
    {
        return Error("Bad format for index");
    }
    if (!ParsePyInt(m_args[2], 10, &value))
    {
        return Error("Bad format for value, must be an integer");
    }
    int64_t i = 0;
    int64_t v = 0;
    if (!FitsThrift(index, 32, &i) || !FitsThrift(value, 64, &v))
    {
        return Unsupported("a number does not fit the CLI's Thrift call");
    }
    m_command->op = Op::REGISTER_WRITE;
    m_command->name = full;
    m_command->numbers = {i, v};
    return Status::OK;
}

Status
LineParser::RegisterReset()
{
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.registerSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid register name (" + m_args[0] + ")");
    }
    m_command->op = Op::REGISTER_RESET;
    m_command->name = full;
    return Status::OK;
}

Status
LineParser::CounterReset()
{
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.counterSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid counter name (" + m_args[0] + ")");
    }
    const Program::Counter& counter = m_program.counters.at(full);
    // Unlike counter_write, it gives a counter array by its full name
    m_command->op = counter.direct ? Op::TABLE_COUNTER_RESET : Op::COUNTER_RESET;
    m_command->name = counter.direct ? counter.table : counter.name;
    return Status::OK;
}

Status
LineParser::CounterWrite()
{
    if (!Exactly(4))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.counterSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid counter name (" + m_args[0] + ")");
    }
    const Program::Counter& counter = m_program.counters.at(full);
    PyInteger numbers[3];
    const char* what[3] = {"index", "packets", "bytes"};
    for (size_t i = 0; i < 3; i++)
    {
        if (!ParsePyInt(m_args[i + 1], 10, &numbers[i]))
        {
            return Error(std::string("Bad format for ") + what[i]);
        }
    }
    int64_t values[3] = {0, 0, 0};
    if (!FitsThrift(numbers[0], 32, &values[0]) || !FitsThrift(numbers[1], 64, &values[1]) ||
        !FitsThrift(numbers[2], 64, &values[2]))
    {
        return Unsupported("a number does not fit the CLI's Thrift call");
    }
    m_command->op = counter.direct ? Op::TABLE_COUNTER_WRITE : Op::COUNTER_WRITE;
    // A counter array goes by the name as the line gives it, a direct counter by its table
    m_command->name = counter.direct ? counter.table : m_args[0];
    m_command->numbers = {values[0], values[1], values[2]};
    return Status::OK;
}

Status
LineParser::ResetState()
{
    if (!Exactly(0))
    {
        return Status::ERROR;
    }
    m_command->op = Op::RESET_STATE;
    return Status::OK;
}

/// pvs_add, pvs_remove (with parse_pvs_value()), pvs_get, pvs_clear
Status
LineParser::ParseVset(Op op)
{
    const bool hasValue = (op == Op::PVS_ADD || op == Op::PVS_REMOVE);
    if (!Exactly(hasValue ? 2 : 1))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.parseVsetSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid parser value set name (" + m_args[0] + ")");
    }
    // The CLI sends the name as the line gives it, not the full name
    m_command->op = op;
    m_command->name = m_args[0];
    if (!hasValue)
    {
        return Status::OK;
    }
    PyInteger v;
    if (!ParsePyInt(m_args[1], 0, &v))
    {
        return Error("Invalid input, could not cast to integer, try in hex with 0x prefix");
    }
    const int width = m_program.parseVsets.at(full);
    if (width < 0)
    {
        return Unsupported("the parser value set has no integer width (the CLI ends)");
    }
    // input_ > (1 << bitwidth) - 1: more bits than the width
    size_t bits = 0;
    if (!v.negative && !v.magnitude.empty())
    {
        bits = (v.magnitude.size() - 1) * 8;
        for (unsigned top = v.magnitude.back(); top != 0; top >>= 1)
        {
            bits++;
        }
    }
    if (bits > static_cast<size_t>(width))
    {
        return Error("Input is too large, it should fit within " + std::to_string(width) + " bits");
    }
    // int_to_bytes(input_, (bitwidth + 7) / 8): the value in (bitwidth + 7) / 8
    // bytes, zeros if it is below zero. Python 3 divides as floats there, so
    // BMv2 1.15.9's CLI sends a byte more unless the width is 8n+1, and BMv2
    // stops on an assertion (ParseVSetCommon::add()); the loader sends the
    // bytes that BMv2 expects.
    const size_t n = v.negative ? 0 : v.magnitude.size();
    std::string bytes(static_cast<size_t>((width + 7) / 8) - n, '\0');
    for (size_t i = n; i-- > 0;)
    {
        bytes.push_back(static_cast<char>(v.magnitude[i]));
    }
    m_command->data = {bytes};
    return Status::OK;
}

/// set_crc16_parameters, set_crc32_parameters (set_crc_parameters_common())
Status
LineParser::SetCrcParameters(int width)
{
    if (!Exactly(6))
    {
        return Status::ERROR;
    }
    // The name exactly, no suffix
    auto it = m_program.crcCalcs.find(m_args[0]);
    if (it == m_program.crcCalcs.end() || it->second != width)
    {
        return Error("Invalid crc" + std::to_string(width) + "_custom name (" + m_args[0] + ")");
    }
    // hex_to_i16() and hex_to_i32(): int(h, 0), at most 0xffff (0xffffffff),
    // the upper half as negative numbers; a number below the Thrift type's
    // range ends the CLI only at the call
    const int64_t max = (int64_t{1} << width) - 1;
    bool fits = true;
    for (size_t i = 1; i <= 3; i++)
    {
        PyInteger v;
        if (!ParsePyInt(m_args[i], 0, &v))
        {
            return Unsupported("the value " + m_args[i] + " ends the CLI");
        }
        int64_t x = 0;
        const bool inInt64 = FitsThrift(v, 64, &x);
        if ((inInt64 && x > max) || (!inInt64 && !v.negative))
        {
            return Error("Integer cannot fit within " + std::to_string(width) + " bits");
        }
        if (!inInt64 || x < -(max / 2) - 1)
        {
            fits = false;
            x = 0;
        }
        else if (x > max / 2)
        {
            x -= max + 1;
        }
        m_command->numbers.push_back(x);
    }
    for (size_t i = 4; i <= 5; i++)
    {
        // parse_bool()
        const std::string& text = m_args[i];
        PyInteger v;
        bool value = false;
        if (text == "true" || text == "True")
        {
            value = true;
        }
        else if (text == "false" || text == "False")
        {
            value = false;
        }
        else if (ParsePyInt(text, 0, &v))
        {
            value = !v.magnitude.empty();
        }
        else
        {
            return Error("Invalid bool parameter");
        }
        m_command->numbers.push_back(value ? 1 : 0);
    }
    if (!fits)
    {
        return Unsupported("a value does not fit the CLI's Thrift call");
    }
    m_command->op = (width == 16) ? Op::CRC16_PARAMETERS : Op::CRC32_PARAMETERS;
    m_command->name = m_args[0];
    return Status::OK;
}

/// deprecated_act_prof(): \p substitute on the action profile of an indirect
/// table, which the line names. \p selector: the table must have a selector;
/// \p strict: not for an action profile of more tables.
Status
LineParser::Deprecated(Status (LineParser::*substitute)(), bool selector, bool strict)
{
    if (!AtLeast(1))
    {
        return Status::ERROR;
    }
    const Program::Table* table = GetTable(m_args[0]);
    if (!table)
    {
        return Status::ERROR;
    }
    Status s = CheckIndirect(*table, selector);
    if (s != Status::OK)
    {
        return s;
    }
    if (strict && m_program.profileRefs.at(table->profileSerial) > 1)
    {
        return Error("Legacy command does not work with shared action profiles");
    }
    // The substitute looks the action profile up by its name
    m_args[0] = table->profile;
    return (this->*substitute)();
}

/// show_tables, show_actions, show_pvs, show_ports, switch_info
Status
LineParser::NoArguments()
{
    return Exactly(0) ? Prints() : Status::ERROR;
}

/// table_info, table_show_actions
Status
LineParser::TableInfo()
{
    if (!Exactly(1) || !GetTable(m_args[0]))
    {
        return Status::ERROR;
    }
    return Prints();
}

Status
LineParser::TableNumEntries()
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
    m_command->op = Op::TABLE_NUM_ENTRIES;
    m_command->name = table->name;
    return Status::OK;
}

/// table_dump: of its calls, only the one for the default entry can fail
Status
LineParser::TableDump()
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
    m_command->op = Op::TABLE_DUMP;
    m_command->name = table->name;
    return Status::OK;
}

Status
LineParser::TableDumpEntry()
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
        m_command->op = Op::TABLE_GET_ENTRY;
        m_command->name = table->name;
    }
    return s;
}

Status
LineParser::TableDumpEntryFromKey()
{
    if (!AtLeast(1))
    {
        return Status::ERROR;
    }
    const std::string tableName = m_args[0];
    const Program::Table* table = GetTable(tableName);
    if (!table)
    {
        return Status::ERROR;
    }
    int64_t priority = 0;
    if (table->type == Program::MatchType::TERNARY || table->type == Program::MatchType::RANGE)
    {
        // The last argument, even if it is the table's name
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
    }
    const size_t keyFields = m_args.empty() ? 0 : m_args.size() - 1;
    if (keyFields != table->key.size())
    {
        return Error("Table " + tableName + " needs " + Str(table->key.size()) + " key fields");
    }
    if (table->key.empty())
    {
        // BMv2 returns the default entry, which the CLI cannot print
        return Unsupported("the CLI ends at the entry of a keyless table");
    }
    Status s = ParseMatchKey(*table, 1);
    if (s == Status::OK)
    {
        m_command->op = Op::TABLE_GET_ENTRY_FROM_KEY;
        m_command->name = table->name;
        m_command->numbers = {priority};
    }
    return s;
}

/// act_prof_dump: its calls cannot fail
Status
LineParser::ActProfDump()
{
    if (!Exactly(1) || !GetProfile(m_args[0]))
    {
        return Status::ERROR;
    }
    return Prints();
}

Status
LineParser::ActProfDumpMember()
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
        m_command->op = Op::ACT_PROF_GET_MEMBER;
        m_command->name = profile->name;
    }
    return s;
}

Status
LineParser::ActProfDumpGroup()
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
    Status s = Int(m_args[1], 32, "Bad format for group handle");
    if (s == Status::OK)
    {
        m_command->op = Op::ACT_PROF_GET_GROUP;
        m_command->name = profile->name;
    }
    return s;
}

Status
LineParser::CounterRead()
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.counterSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid counter name (" + m_args[0] + ")");
    }
    const Program::Counter& counter = m_program.counters.at(full);
    PyInteger index;
    if (!ParsePyInt(m_args[1], 10, &index))
    {
        return Error("Bad format for index");
    }
    int64_t value = 0;
    if (!FitsThrift(index, 32, &value))
    {
        return Unsupported("the index " + m_args[1] + " does not fit the CLI's Thrift call");
    }
    // A direct counter goes by its table and the entry handle
    m_command->op = counter.direct ? Op::TABLE_COUNTER_READ : Op::COUNTER_READ;
    m_command->name = counter.direct ? counter.table : counter.name;
    m_command->numbers = {value};
    return Status::OK;
}

/// register_read <name> [<index>]: without an index, the whole array
Status
LineParser::RegisterRead()
{
    if (!AtLeast(1))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.registerSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid register name (" + m_args[0] + ")");
    }
    m_command->name = full;
    if (m_args.size() == 1)
    {
        m_command->op = Op::REGISTER_READ_ALL;
        return Status::OK;
    }
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    PyInteger index;
    if (!ParsePyInt(m_args[1], 10, &index))
    {
        return Error("Bad format for index");
    }
    int64_t value = 0;
    if (!FitsThrift(index, 32, &value))
    {
        return Unsupported("the index " + m_args[1] + " does not fit the CLI's Thrift call");
    }
    m_command->op = Op::REGISTER_READ;
    m_command->numbers = {value};
    return Status::OK;
}

Status
LineParser::MeterGetRates()
{
    if (!Exactly(2))
    {
        return Status::ERROR;
    }
    std::string full = Program::Lookup(m_program.meterSuffixes, m_args[0]);
    if (full.empty())
    {
        return Error("Invalid meter name (" + m_args[0] + ")");
    }
    const Program::Meter& meter = m_program.meters.at(full);
    PyInteger index;
    if (!ParsePyInt(m_args[1], 10, &index))
    {
        return Error("Bad format for index");
    }
    if (meter.direct && !meter.binding)
    {
        return Unsupported("the direct meter has no table");
    }
    int64_t value = 0;
    if (!FitsThrift(index, 32, &value))
    {
        return Unsupported("the index " + m_args[1] + " does not fit the CLI's Thrift call");
    }
    m_command->op = meter.direct ? Op::TABLE_METER_GET_RATES : Op::METER_GET_RATES;
    m_command->name = meter.direct ? meter.table : meter.name;
    m_command->numbers = {value};
    return Status::OK;
}

Status
LineParser::MirroringGet()
{
    // psa_switch_CLI stops at a session that does not exist, as at any failed
    // mirroring command, and the loader cannot know the sessions in advance
    if (!m_target.service || m_target.cli != P4FlowTableLoader::Cli::SIMPLE_SWITCH)
    {
        return Unsupported("only simple_switch_CLI runs it on this switch");
    }
    if (!Exactly(1))
    {
        return Status::ERROR;
    }
    Status s = ParseInt(m_args[0], "mirror_id", 32);
    if (s == Status::OK)
    {
        m_command->op = Op::MIRRORING_GET;
    }
    return s;
}

/// get_time_elapsed, get_time_since_epoch: they take no arguments and ignore any
Status
LineParser::SwitchTime()
{
    if (!m_target.service)
    {
        return Unsupported("this switch has no Thrift service for it");
    }
    return Prints();
}

} // namespace ns3::flowtable
