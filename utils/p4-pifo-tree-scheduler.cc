/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "p4-pifo-tree-scheduler.h"

#include "ns3/abort.h"
#include "ns3/data-rate.h"
#include "ns3/log.h"
#include "ns3/string.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <sstream>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("P4PifoTreeScheduler");

NS_OBJECT_ENSURE_REGISTERED(P4PifoTreeScheduler);

namespace
{

/// The names of a comma-separated list, without spaces around them; an empty
/// list (only spaces) has none, an empty entry stays empty
std::vector<std::string>
SplitFields(const std::string& text)
{
    std::vector<std::string> names;
    if (text.find_first_not_of(" \t") == std::string::npos)
    {
        return names;
    }
    size_t start = 0;
    while (true)
    {
        size_t comma = text.find(',', start);
        std::string name = text.substr(start, comma - start);
        size_t first = name.find_first_not_of(" \t");
        size_t last = name.find_last_not_of(" \t");
        names.push_back(first == std::string::npos ? "" : name.substr(first, last - first + 1));
        if (comma == std::string::npos)
        {
            return names;
        }
        start = comma + 1;
    }
}

} // namespace

TypeId
P4PifoTreeScheduler::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::P4PifoTreeScheduler")
            .SetParent<P4QueueScheduler>()
            .SetGroupName("P4sim")
            .AddConstructor<P4PifoTreeScheduler>()
            .AddAttribute("Tree",
                          "The shape of the tree of each port: a node is a name of letters, "
                          "digits and '_', followed by its children in parentheses, separated "
                          "by commas, such as root(a(f0,f1),b); the leaves are numbered in the "
                          "order of the text (f0 = 0, f1 = 1, b = 2). At most 4 levels. In an "
                          "attribute string of QueueScheduler, without spaces.",
                          StringValue("root"),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_treeText),
                          MakeStringChecker())
            .AddAttribute("LeafField",
                          "The field of the P4 program's user metadata that holds the leaf of "
                          "a packet, by its name or its full name in the BMv2 JSON. Empty "
                          "(SetAttribute only: an attribute string of QueueScheduler cannot "
                          "give an empty value): every packet goes to leaf 0. A tree of one "
                          "leaf reads no field: the program needs none.",
                          StringValue("leaf"),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_leafField),
                          MakeStringChecker())
            .AddAttribute("RankFields",
                          "The fields of the user metadata with the ranks of a packet, one per "
                          "level from the root down, separated by commas; the tree uses as "
                          "many as it has levels. Up to 64 bits each, compared as unsigned "
                          "numbers; smaller ranks leave first.",
                          StringValue("rank0,rank1,rank2,rank3"),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_rankFieldsText),
                          MakeStringChecker())
            .AddAttribute("DequeueRankFields",
                          "Fields of the user metadata into which the switch writes, before "
                          "the egress, the rank that each level gave out for the packet, from "
                          "the root down, separated by commas (at most one per level; an "
                          "empty name skips its level; a level below the packet's leaf gets "
                          "0). Empty: none.",
                          StringValue(""),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_dequeueRankFieldsText),
                          MakeStringChecker())
            .AddAttribute("ShapingFields",
                          "Shaping: fields of the user metadata with a time for each level "
                          "from the root down, separated by commas (at most one per level; an "
                          "empty name skips its level): the element of that level (the "
                          "packet in its leaf, a reference to the child on its path above) "
                          "enters its node no earlier, so a node is not scheduled before "
                          "then. In the switch's clock, nanoseconds as "
                          "ingress_global_timestamp (PSA: ingress_timestamp); a time not "
                          "after the packet's arrival in the queues (0 too) does not hold "
                          "it. Empty: no shaping.",
                          StringValue(""),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_shapingFieldsText),
                          MakeStringChecker())
            .AddAttribute("NodeRates",
                          "Token buckets: node:rate[:burst], separated by commas, such as "
                          "a:30Mbps:3000,b:10Mbps. The rate (bit/s, as ns-3's DataRate) limits "
                          "how fast references to the node enter its parent: one enters once "
                          "the bucket holds the bytes of its packet. The bucket fills at the "
                          "rate up to burst bytes (at least the packet; default 0: no burst, "
                          "the references spaced by their packets' lengths at the rate). The "
                          "parent then schedules them by rank: references that wait there "
                          "behind a sibling leave back to back once it is served, so the rate "
                          "holds over time, and exactly at the output when the node has "
                          "priority. The root's rate shapes the port: it sends a packet once "
                          "the root's bucket holds its bytes. The bytes are those of the frame "
                          "as it entered the switch (packet_length in v1model). Each port's "
                          "tree has its own buckets. A port before the node, as in "
                          "2/a:50Mbps, gives the node at that port its own bucket, in place "
                          "of the one for all ports. SetNodeRate() and the flow-table command "
                          "set_node_rate change them during the simulation. Empty: none.",
                          StringValue(""),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_nodeRatesText),
                          MakeStringChecker())
            .AddAttribute("NodeLimits",
                          "Backlog limits: node:packets, separated by commas, such as "
                          "a:32,b:32. A packet whose path passes a node whose subtree holds "
                          "that many packets (the waiting ones too) is dropped when it "
                          "arrives, counted in GetDrops() and GetNodeDrops(). Each port's "
                          "tree has its own. A port before the node, as in 2/a:8, gives the "
                          "node at that port its own limit, in place of the one for all "
                          "ports. SetNodeLimit() and the flow-table command set_node_limit "
                          "change them during the simulation. Empty: none.",
                          StringValue(""),
                          MakeStringAccessor(&P4PifoTreeScheduler::m_nodeLimitsText),
                          MakeStringChecker());
    return tid;
}

namespace
{

/// \param text a number of decimal digits, without a sign
/// \param value gets it
/// \return false if \p text is no such number or too large
bool
ParseCount(const std::string& text, uint64_t* value)
{
    if (text.empty() || text.size() > 19 ||
        text.find_first_not_of("0123456789") != std::string::npos)
    {
        return false;
    }
    *value = std::stoull(text);
    return true;
}

/// \param text "x:y:z"
/// \return its parts, without spaces around them
std::vector<std::string>
SplitColons(const std::string& text)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (true)
    {
        size_t colon = text.find(':', start);
        std::string part = text.substr(start, colon - start);
        size_t first = part.find_first_not_of(" \t");
        size_t last = part.find_last_not_of(" \t");
        parts.push_back(first == std::string::npos ? "" : part.substr(first, last - first + 1));
        if (colon == std::string::npos)
        {
            return parts;
        }
        start = colon + 1;
    }
}

/// \param text "port/node" or "node"
/// \param port gets the port; -1 (every port) without one
/// \param node gets the node's name
/// \return false if the port is no number of a port
bool
SplitPort(const std::string& text, int64_t* port, std::string* node)
{
    size_t slash = text.find('/');
    if (slash == std::string::npos)
    {
        *port = -1;
        *node = text;
        return true;
    }
    std::string portText = text.substr(0, slash);
    portText.erase(portText.find_last_not_of(" \t") + 1);
    *node = text.substr(slash + 1);
    node->erase(0, node->find_first_not_of(" \t"));
    uint64_t value = 0;
    if (!ParseCount(portText, &value) || value > UINT32_MAX)
    {
        return false;
    }
    *port = static_cast<int64_t>(value);
    return true;
}

} // namespace

std::string
P4PifoTreeScheduler::ParseNodeRates(const std::string& text,
                                    bool zero,
                                    std::vector<NodeRate>* rates) const
{
    rates->clear();
    std::set<std::pair<int64_t, uint32_t>> seen;
    std::ostringstream error;
    for (const std::string& entry : SplitFields(text))
    {
        std::vector<std::string> parts = SplitColons(entry);
        if (parts.size() < 2 || parts.size() > 3)
        {
            error << "\"" << entry << "\" is not [port/]node:rate or [port/]node:rate:burst";
            break;
        }
        int64_t port = ALL_PORTS;
        std::string name;
        if (!SplitPort(parts[0], &port, &name))
        {
            error << "\"" << parts[0] << "\" has no port number before the '/'";
            break;
        }
        int node = m_shape.FindNode(name);
        if (node < 0)
        {
            error << "the tree " << m_shape.ToString() << " has no node \"" << name << "\"";
            break;
        }
        if (!seen.insert({port, static_cast<uint32_t>(node)}).second)
        {
            error << parts[0] << " twice";
            break;
        }
        // One word: DataRate reads up to a space, so "30 Mbps" would be 30 bit/s
        DataRate rate;
        std::string rest;
        std::istringstream is(parts[1]);
        const bool read = static_cast<bool>(is >> rate) && !(is >> rest);
        if (!read || (rate.GetBitRate() == 0 && !zero))
        {
            error << "\"" << parts[1] << "\" is no rate"
                  << (zero ? ", such as 30Mbps or 0" : " above 0, such as 30Mbps");
            break;
        }
        uint64_t burst = 0;
        if (parts.size() == 3 && !ParseCount(parts[2], &burst))
        {
            error << "the burst \"" << parts[2] << "\" is no number of bytes";
            break;
        }
        rates->push_back({port, static_cast<uint32_t>(node), rate.GetBitRate(), burst});
    }
    return error.str();
}

std::string
P4PifoTreeScheduler::ParseNodeLimits(const std::string& text,
                                     bool zero,
                                     std::vector<NodeLimit>* limits) const
{
    limits->clear();
    std::set<std::pair<int64_t, uint32_t>> seen;
    std::ostringstream error;
    for (const std::string& entry : SplitFields(text))
    {
        std::vector<std::string> parts = SplitColons(entry);
        if (parts.size() != 2)
        {
            error << "\"" << entry << "\" is not [port/]node:packets";
            break;
        }
        int64_t port = ALL_PORTS;
        std::string name;
        if (!SplitPort(parts[0], &port, &name))
        {
            error << "\"" << parts[0] << "\" has no port number before the '/'";
            break;
        }
        int node = m_shape.FindNode(name);
        if (node < 0)
        {
            error << "the tree " << m_shape.ToString() << " has no node \"" << name << "\"";
            break;
        }
        if (!seen.insert({port, static_cast<uint32_t>(node)}).second)
        {
            error << parts[0] << " twice";
            break;
        }
        uint64_t packets = 0;
        if (!ParseCount(parts[1], &packets) || (packets == 0 && !zero))
        {
            error << "\"" << parts[1] << "\" is no number of packets" << (zero ? "" : " above 0");
            break;
        }
        limits->push_back({port, static_cast<uint32_t>(node), static_cast<size_t>(packets)});
    }
    return error.str();
}

void
P4PifoTreeScheduler::Configure(uint32_t switchId, size_t capacity, size_t nbPriorities)
{
    NS_LOG_FUNCTION(this << switchId << capacity << nbPriorities);
    m_switchId = switchId;
    m_capacity = capacity;
    const std::string where = "Switch " + std::to_string(switchId) + ": P4PifoTreeScheduler: ";
    std::string error;
    NS_ABORT_MSG_IF(!PifoTreeShape::Parse(m_treeText, &m_shape, &error),
                    where << "Tree \"" << m_treeText << "\": " << error);
    const size_t levels = m_shape.GetLevels();
    m_rankFields = SplitFields(m_rankFieldsText);
    NS_ABORT_MSG_IF(m_rankFields.size() < levels,
                    where << "RankFields \"" << m_rankFieldsText << "\" names "
                          << m_rankFields.size() << " fields; the tree " << m_shape.ToString()
                          << " has " << levels << " levels, each needs one");
    m_rankFields.resize(levels);
    for (size_t i = 0; i < levels; i++)
    {
        NS_ABORT_MSG_IF(m_rankFields[i].empty(),
                        where << "RankFields \"" << m_rankFieldsText << "\": level " << i
                              << " has no field");
    }
    m_dequeueRankFields = SplitFields(m_dequeueRankFieldsText);
    NS_ABORT_MSG_IF(m_dequeueRankFields.size() > levels,
                    where << "DequeueRankFields \"" << m_dequeueRankFieldsText << "\" names "
                          << m_dequeueRankFields.size() << " fields; the tree "
                          << m_shape.ToString() << " has " << levels << " levels");
    m_shapingFields = SplitFields(m_shapingFieldsText);
    NS_ABORT_MSG_IF(m_shapingFields.size() > levels,
                    where << "ShapingFields \"" << m_shapingFieldsText << "\" names "
                          << m_shapingFields.size() << " fields; the tree " << m_shape.ToString()
                          << " has " << levels << " levels");
    error = ParseNodeRates(m_nodeRatesText, false, &m_nodeRates);
    NS_ABORT_MSG_IF(!error.empty(), where << "NodeRates \"" << m_nodeRatesText << "\": " << error);
    error = ParseNodeLimits(m_nodeLimitsText, false, &m_nodeLimits);
    NS_ABORT_MSG_IF(!error.empty(),
                    where << "NodeLimits \"" << m_nodeLimitsText << "\": " << error);
    m_trees.clear();
    NS_LOG_INFO(where << "tree " << m_shape.ToString() << ", " << m_shape.GetLeaves() << " leaves, "
                      << levels << " levels");
}

std::vector<P4SchedulerField>
P4PifoTreeScheduler::GetInputFields() const
{
    // A tree of one leaf needs no leaf: the program may have no such field
    std::vector<P4SchedulerField> fields = {
        {"LeafField", m_shape.GetLeaves() > 1 ? m_leafField : ""}};
    for (const std::string& name : m_rankFields)
    {
        fields.push_back({"RankFields", name});
    }
    for (const std::string& name : m_shapingFields)
    {
        fields.push_back({"ShapingFields", name});
    }
    return fields;
}

std::vector<P4SchedulerField>
P4PifoTreeScheduler::GetOutputFields() const
{
    std::vector<P4SchedulerField> fields;
    for (const std::string& name : m_dequeueRankFields)
    {
        fields.push_back({"DequeueRankFields", name});
    }
    return fields;
}

size_t
P4PifoTreeScheduler::GetEnqueueDepth(uint32_t port, const P4QueueMetadata& meta) const
{
    auto lock = LockTrees();
    const Tree* tree = FindTree(port);
    uint64_t leaf = meta.fields[0]; // LeafField
    return tree && leaf < m_shape.GetLeaves() ? tree->LeafSize(static_cast<uint32_t>(leaf)) : 0;
}

bool
P4PifoTreeScheduler::Enqueue(uint32_t port,
                             const P4QueueMetadata& meta,
                             PacketPtr& packet,
                             PacketPtr* /* pushedOut */)
{
    auto lock = LockTrees();
    uint64_t leaf = meta.fields[0]; // LeafField
    if (leaf >= m_shape.GetLeaves())
    {
        if (m_leafDrops++ == 0)
        {
            std::cerr << "P4sim warning: switch " << m_switchId << ": P4PifoTreeScheduler: a "
                      << "packet for leaf " << leaf << ", but the tree " << m_shape.ToString()
                      << " has " << m_shape.GetLeaves()
                      << " leaves; such packets are dropped (warned once)" << std::endl;
        }
        return false;
    }
    Tree::Ranks ranks{};
    for (size_t i = 0; i < m_rankFields.size(); i++)
    {
        ranks[i] = meta.fields[1 + i]; // RankFields
    }
    // ShapingFields: from the switch's clock to simulation time in ns; the two
    // differ by the time the switch started
    const uint64_t now = Now();
    const uint64_t maxTime = MaxTime();
    Tree::Times times{};
    for (size_t i = 0; i < m_shapingFields.size(); i++)
    {
        uint64_t time = meta.fields[1 + m_rankFields.size() + i];
        if (time > meta.timestamp)
        {
            uint64_t wait = time - meta.timestamp;
            times[i] = wait < maxTime - now ? now + wait : maxTime;
            if (times[i] == maxTime && !m_warnedNever)
            {
                m_warnedNever = true;
                std::cerr << "P4sim warning: switch " << m_switchId << ": P4PifoTreeScheduler: "
                          << "the shaping time " << time << " (level " << i << ") lies beyond "
                          << "the end of ns-3's time and is never reached, so a packet stays "
                          << "in the queues (warned once)" << std::endl;
            }
        }
    }
    if (meta.bytes == 0 && !m_warnedNoBytes &&
        std::any_of(m_nodeRates.begin(), m_nodeRates.end(), [](const NodeRate& r) {
            return r.rate > 0;
        }))
    {
        m_warnedNoBytes = true;
        std::cerr << "P4sim warning: switch " << m_switchId << ": P4PifoTreeScheduler: a "
                  << "packet without its length (P4QueueMetadata::bytes is 0), so NodeRates "
                  << "does not hold it back (warned once)" << std::endl;
    }
    bool queued =
        GetTree(port).Push(static_cast<uint32_t>(leaf), ranks, packet, times, now, meta.bytes);
    NS_LOG_DEBUG("Switch " << m_switchId << ", port " << port << ": leaf " << leaf << ", rank0 "
                           << ranks[0]
                           << (queued ? " queued" : " dropped (full tree or node limit)"));
    return queued;
}

bool
P4PifoTreeScheduler::Dequeue(uint32_t port, PacketPtr* packet, P4DequeueInfo* info)
{
    auto lock = LockTrees();
    auto it = m_trees.find(port);
    uint32_t leaf = 0;
    Tree::Ranks popped{};
    if (it == m_trees.end() || !it->second.Pop(packet, &leaf, &popped, Now()))
    {
        return false;
    }
    info->queueId = leaf;
    info->depth = it->second.LeafSize(leaf);
    for (size_t i = 0; i < m_dequeueRankFields.size(); i++)
    {
        info->fields[i] = popped[i]; // DequeueRankFields
    }
    return true;
}

Time
P4PifoTreeScheduler::GetNextDequeueTime(uint32_t port)
{
    auto lock = LockTrees();
    auto it = m_trees.find(port);
    if (it == m_trees.end())
    {
        return Time::Max();
    }
    const uint64_t now = Now();
    uint64_t next = it->second.NextDequeueTime(now);
    if (next == Tree::NEVER || next >= MaxTime())
    {
        return Time::Max();
    }
    // Not after now: a packet may leave now
    return next <= now ? Time(0) : NanoSeconds(static_cast<int64_t>(next));
}

uint64_t
P4PifoTreeScheduler::Now() const
{
    return static_cast<uint64_t>(SimulationNow().GetNanoSeconds());
}

uint64_t
P4PifoTreeScheduler::MaxTime()
{
    return static_cast<uint64_t>(Time::Max().GetNanoSeconds());
}

size_t
P4PifoTreeScheduler::GetSize(uint32_t port) const
{
    auto lock = LockTrees();
    const Tree* tree = FindTree(port);
    return tree ? tree->Size() : 0;
}

uint64_t
P4PifoTreeScheduler::GetDrops() const
{
    auto lock = LockTrees();
    uint64_t drops = m_leafDrops;
    for (const auto& kv : m_trees)
    {
        drops += kv.second.GetDrops();
    }
    return drops;
}

int
P4PifoTreeScheduler::SetCapacity(size_t /* port */, size_t /* priority */, size_t /* packets */)
{
    WarnIgnored("set_queue_depth for one priority");
    return 1;
}

int
P4PifoTreeScheduler::SetPortCapacity(size_t port, size_t packets)
{
    auto lock = LockTrees();
    GetTree(port).SetCapacity(packets);
    return 0;
}

int
P4PifoTreeScheduler::SetAllCapacities(size_t packets)
{
    auto lock = LockTrees();
    m_capacity = packets;
    for (auto& kv : m_trees)
    {
        kv.second.SetCapacity(packets);
    }
    return 0;
}

int
P4PifoTreeScheduler::SetRate(size_t /* port */, size_t /* priority */, uint64_t /* pps */)
{
    WarnIgnored("set_queue_rate");
    return 1;
}

int
P4PifoTreeScheduler::SetPortRate(size_t /* port */, uint64_t /* pps */)
{
    WarnIgnored("set_queue_rate");
    return 1;
}

int
P4PifoTreeScheduler::SetAllRates(uint64_t /* pps */)
{
    WarnIgnored("set_queue_rate");
    return 1;
}

size_t
P4PifoTreeScheduler::GetCapacity(size_t port, size_t /* priority */) const
{
    auto lock = LockTrees();
    const Tree* tree = FindTree(port);
    return tree ? tree->GetCapacity() : m_capacity;
}

uint64_t
P4PifoTreeScheduler::GetRate(size_t /* port */, size_t /* priority */) const
{
    return 0;
}

const PifoTreeShape&
P4PifoTreeScheduler::GetShape() const
{
    return m_shape;
}

uint64_t
P4PifoTreeScheduler::GetLeafDrops() const
{
    auto lock = LockTrees();
    return m_leafDrops;
}

uint64_t
P4PifoTreeScheduler::GetNodeDrops(const std::string& node) const
{
    auto lock = LockTrees();
    uint32_t n = NodeIndex(node, "GetNodeDrops");
    uint64_t drops = 0;
    for (const auto& kv : m_trees)
    {
        drops += kv.second.GetLimitDrops(n);
    }
    return drops;
}

void
P4PifoTreeScheduler::SetNodeRate(uint32_t port,
                                 const std::string& node,
                                 DataRate rate,
                                 uint64_t burst)
{
    auto lock = LockTrees();
    NS_LOG_FUNCTION(this << port << node << rate << burst);
    uint32_t n = NodeIndex(node, "SetNodeRate");
    const uint64_t bitRate = rate.GetBitRate();
    auto it = std::find_if(m_nodeRates.begin(), m_nodeRates.end(), [&](const NodeRate& r) {
        return r.port == port && r.node == n;
    });
    // Rate 0 stays as an entry: the port then has no bucket, whatever all ports have
    if (it == m_nodeRates.end())
    {
        m_nodeRates.push_back({port, n, bitRate, burst});
    }
    else
    {
        it->rate = bitRate;
        it->burst = burst;
    }
    auto tree = m_trees.find(port);
    if (tree != m_trees.end())
    {
        tree->second.SetRate(n, bitRate, burst, Now());
        Wake(port);
    }
}

void
P4PifoTreeScheduler::SetNodeRate(const std::string& node, DataRate rate, uint64_t burst)
{
    NS_LOG_FUNCTION(this << node << rate << burst);
    SetAllPortsRate(NodeIndex(node, "SetNodeRate"), rate.GetBitRate(), burst, {});
}

void
P4PifoTreeScheduler::SetAllPortsRate(uint32_t node,
                                     uint64_t bitRate,
                                     uint64_t burst,
                                     const std::set<size_t>& except)
{
    auto lock = LockTrees();
    m_nodeRates.erase(std::remove_if(m_nodeRates.begin(),
                                     m_nodeRates.end(),
                                     [node](const NodeRate& r) { return r.node == node; }),
                      m_nodeRates.end());
    if (bitRate > 0)
    {
        m_nodeRates.push_back({ALL_PORTS, node, bitRate, burst});
    }
    for (auto& kv : m_trees)
    {
        if (except.count(kv.first) == 0)
        {
            kv.second.SetRate(node, bitRate, burst, Now());
        }
    }
    WakeAll();
}

std::pair<DataRate, uint64_t>
P4PifoTreeScheduler::GetNodeRate(uint32_t port, const std::string& node) const
{
    auto lock = LockTrees();
    uint32_t n = NodeIndex(node, "GetNodeRate");
    if (const Tree* tree = FindTree(port))
    {
        std::pair<uint64_t, uint64_t> bucket = tree->GetRate(n);
        return {DataRate(bucket.first), bucket.second};
    }
    if (const NodeRate* r = FindNodeRate(port, n))
    {
        return {DataRate(r->rate), r->burst};
    }
    return {DataRate(), 0};
}

void
P4PifoTreeScheduler::SetNodeLimit(uint32_t port, const std::string& node, size_t packets)
{
    auto lock = LockTrees();
    NS_LOG_FUNCTION(this << port << node << packets);
    uint32_t n = NodeIndex(node, "SetNodeLimit");
    const size_t limit = packets > 0 ? packets : SIZE_MAX;
    auto it = std::find_if(m_nodeLimits.begin(), m_nodeLimits.end(), [&](const NodeLimit& l) {
        return l.port == port && l.node == n;
    });
    // No limit stays as an entry: the port then has none, whatever all ports have
    if (it == m_nodeLimits.end())
    {
        m_nodeLimits.push_back({port, n, limit});
    }
    else
    {
        it->packets = limit;
    }
    auto tree = m_trees.find(port);
    if (tree != m_trees.end())
    {
        tree->second.SetLimit(n, limit); // when the next packet leaves stays as it is
    }
}

void
P4PifoTreeScheduler::SetNodeLimit(const std::string& node, size_t packets)
{
    auto lock = LockTrees();
    NS_LOG_FUNCTION(this << node << packets);
    uint32_t n = NodeIndex(node, "SetNodeLimit");
    const size_t limit = packets > 0 ? packets : SIZE_MAX;
    m_nodeLimits.erase(std::remove_if(m_nodeLimits.begin(),
                                      m_nodeLimits.end(),
                                      [n](const NodeLimit& l) { return l.node == n; }),
                       m_nodeLimits.end());
    if (packets > 0)
    {
        m_nodeLimits.push_back({ALL_PORTS, n, limit});
    }
    for (auto& kv : m_trees)
    {
        kv.second.SetLimit(n, limit);
    }
}

std::string
P4PifoTreeScheduler::SetNodeRates(const std::string& text)
{
    NS_LOG_FUNCTION(this << text);
    std::vector<NodeRate> rates;
    std::string error = ParseNodeRates(text, true, &rates);
    if (!error.empty())
    {
        return error;
    }
    // Those for every port first, which replace the ports' own: as in
    // NodeRates, a port's own wins, whatever the order of the text. They leave
    // the trees of the ports with their own entry for the node alone: a bucket
    // set twice could let the references that wait for it pass at once (when
    // the first rate is 0 or its burst larger)
    for (const NodeRate& r : rates)
    {
        if (r.port != ALL_PORTS)
        {
            continue;
        }
        std::set<size_t> own;
        for (const NodeRate& o : rates)
        {
            if (o.port != ALL_PORTS && o.node == r.node)
            {
                own.insert(static_cast<size_t>(o.port));
            }
        }
        SetAllPortsRate(r.node, r.rate, r.burst, own);
    }
    for (const NodeRate& r : rates)
    {
        if (r.port != ALL_PORTS)
        {
            SetNodeRate(static_cast<uint32_t>(r.port),
                        m_shape.GetNode(r.node).name,
                        DataRate(r.rate),
                        r.burst);
        }
    }
    return "";
}

std::string
P4PifoTreeScheduler::SetNodeLimits(const std::string& text)
{
    NS_LOG_FUNCTION(this << text);
    std::vector<NodeLimit> limits;
    std::string error = ParseNodeLimits(text, true, &limits);
    if (!error.empty())
    {
        return error;
    }
    std::stable_partition(limits.begin(), limits.end(), [](const NodeLimit& l) {
        return l.port == ALL_PORTS;
    });
    for (const NodeLimit& l : limits)
    {
        const std::string& name = m_shape.GetNode(l.node).name;
        if (l.port == ALL_PORTS)
        {
            SetNodeLimit(name, l.packets);
        }
        else
        {
            SetNodeLimit(static_cast<uint32_t>(l.port), name, l.packets);
        }
    }
    return "";
}

size_t
P4PifoTreeScheduler::GetNodeLimit(uint32_t port, const std::string& node) const
{
    auto lock = LockTrees();
    uint32_t n = NodeIndex(node, "GetNodeLimit");
    size_t limit = SIZE_MAX;
    if (const Tree* tree = FindTree(port))
    {
        limit = tree->GetLimit(n);
    }
    else if (const NodeLimit* l = FindNodeLimit(port, n))
    {
        limit = l->packets;
    }
    return limit == SIZE_MAX ? 0 : limit;
}

void
P4PifoTreeScheduler::DoDispose()
{
    // Free the packets while the switch that made them lives (see
    // P4QueueScheduler::DoDispose); the drop counts stay
    for (auto& kv : m_trees)
    {
        kv.second.Clear();
    }
    P4QueueScheduler::DoDispose();
}

const P4PifoTreeScheduler::NodeRate*
P4PifoTreeScheduler::FindNodeRate(size_t port, uint32_t node) const
{
    const NodeRate* all = nullptr;
    for (const NodeRate& r : m_nodeRates)
    {
        if (r.node != node)
        {
            continue;
        }
        if (r.port == static_cast<int64_t>(port))
        {
            return &r;
        }
        if (r.port == ALL_PORTS)
        {
            all = &r;
        }
    }
    return all;
}

const P4PifoTreeScheduler::NodeLimit*
P4PifoTreeScheduler::FindNodeLimit(size_t port, uint32_t node) const
{
    const NodeLimit* all = nullptr;
    for (const NodeLimit& l : m_nodeLimits)
    {
        if (l.node != node)
        {
            continue;
        }
        if (l.port == static_cast<int64_t>(port))
        {
            return &l;
        }
        if (l.port == ALL_PORTS)
        {
            all = &l;
        }
    }
    return all;
}

uint32_t
P4PifoTreeScheduler::NodeIndex(const std::string& node, const std::string& function) const
{
    int n = m_shape.FindNode(node);
    NS_ABORT_MSG_IF(n < 0,
                    "P4PifoTreeScheduler::" << function << ": the tree " << m_shape.ToString()
                                            << " has no node \"" << node << "\"");
    return static_cast<uint32_t>(n);
}

void
P4PifoTreeScheduler::WakeAll() const
{
    // In the order of the ports, so the events come out the same on every platform
    std::vector<size_t> ports;
    for (const auto& kv : m_trees)
    {
        ports.push_back(kv.first);
    }
    std::sort(ports.begin(), ports.end());
    for (size_t port : ports)
    {
        Wake(static_cast<uint32_t>(port));
    }
}

P4PifoTreeScheduler::Tree&
P4PifoTreeScheduler::GetTree(size_t port)
{
    auto it = m_trees.find(port);
    if (it == m_trees.end())
    {
        it = m_trees.emplace(port, Tree(m_shape, m_capacity)).first;
        for (uint32_t node = 0; node < m_shape.GetNodes(); node++)
        {
            if (const NodeRate* r = FindNodeRate(port, node))
            {
                it->second.SetRate(node, r->rate, r->burst);
            }
            if (const NodeLimit* l = FindNodeLimit(port, node))
            {
                it->second.SetLimit(node, l->packets);
            }
        }
    }
    return it->second;
}

const P4PifoTreeScheduler::Tree*
P4PifoTreeScheduler::FindTree(size_t port) const
{
    auto it = m_trees.find(port);
    return it == m_trees.end() ? nullptr : &it->second;
}

void
P4PifoTreeScheduler::WarnIgnored(const std::string& command)
{
    auto lock = LockTrees();
    if (m_warned.insert(command).second)
    {
        std::cerr << "P4sim warning: switch " << m_switchId << ": " << command
                  << " does not apply to P4PifoTreeScheduler and is ignored (each port has one "
                     "PIFO tree; its rates are those of NodeRates; set_queue_depth without a "
                     "priority sets its capacity)"
                  << std::endl;
    }
}

} // namespace ns3
