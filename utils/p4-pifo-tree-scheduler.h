/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#ifndef P4_PIFO_TREE_SCHEDULER_H
#define P4_PIFO_TREE_SCHEDULER_H

#include "ns3/data-rate.h"
#include "ns3/p4-pifo-tree.h"
#include "ns3/p4-queue-scheduler.h"

#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ns3
{

/**
 * \ingroup p4sim
 * \brief Hierarchical programmable scheduling: one PIFO tree (Sivaraman et al.,
 * SIGCOMM 2016) per port, of the shape Tree, such as "root(a(f0,f1),b)".
 *
 * Each node of the tree is a PIFO. The P4 program puts each packet into a leaf
 * (LeafField; the leaves are numbered in the order of the text, f0 = 0, f1 = 1,
 * b = 2) and gives it a rank for each level on the path to that leaf
 * (RankFields, from the root down: in the example f0 needs two ranks below the
 * root, b one). The switch reads them when the packet enters its queue. To send
 * a packet, the root gives out its smallest rank, which names a child; that
 * child gives out its smallest rank, and so on down to a leaf, whose packet with
 * the smallest rank leaves. Before the egress, the switch writes the rank that
 * each level gave out into DequeueRankFields: above the leaf they need not be
 * the packet's own ranks, and a P4 program that keeps a virtual time per node
 * needs them (see p4-pifo-hpfq).
 *
 * Shaping (ShapingFields; the shaping transactions of the paper): the P4
 * program may give each level a time before which the packet's element of that
 * level does not enter its node: the packet in its leaf, or above it the
 * reference to the child on its path. A time at level 0 thus holds the root's
 * reference to the packet's class, which shapes the class: the root does not
 * schedule the class more often than its references come in. An element waits
 * at least as long as the one below it. The port stays idle while all its
 * packets wait (non-work-conserving), and the switch wakes it when the next one
 * may leave. The times are in the switch's clock (ns, as
 * ingress_global_timestamp; PSA: ingress_timestamp), so the ingress computes
 * them, for example to pace
 * each flow (doc/switch.md); a fixed rate per node needs no P4 code (NodeRates,
 * below). A reference names a node, not a
 * packet: a packet of a shaped class without a time lets one of the class's
 * waiting packets out at once. Unlike the paper, where the
 * parent's transactions run when the element comes out of the shaper, all ranks
 * are computed in the ingress.
 *
 * Token buckets and backlog limits per node, without P4 code (NodeRates,
 * NodeLimits): a node's rate limits how fast references to it enter its
 * parent, with a burst in bytes (the shaping of the PIFO paper); the parent
 * then schedules them by rank, so references that waited behind a sibling
 * leave back to back once it is served. The rate holds over time, and exactly
 * at the output when the node has priority. The root's rate shapes the port. A
 * node's limit caps the packets in its subtree; more are dropped when they
 * arrive. With ShapingFields too, an element waits for the P4 program's time,
 * then for the bucket. The buckets count the frame's bytes as they entered the
 * switch (packet_length in v1model). A reference names a node: a bucket counts the bytes
 * of the packet whose reference it holds, so it counts the bytes that leave
 * exactly when the node sends its packets in their order of arrival and its
 * references reach the bucket in that order too (no ShapingFields time holds
 * them and no node below has a rate). Each port's tree has its own buckets and
 * limits, the same at every port unless one names its port ("2/a:50Mbps");
 * SetNodeRate() and SetNodeLimit() change them during the simulation, also
 * SetNodeRates() and SetNodeLimits() with the text of the attributes, which the
 * flow-table commands set_node_rate and set_node_limit run.
 *
 * Each tree holds QueueBufferSize packets, for the whole port, the waiting ones
 * too; a full tree, or a leaf that does not exist, drops the arriving packet.
 * enq_qdepth and deq_qdepth count the packets of the packet's leaf, the
 * waiting ones too (the switch's qid is the leaf). set_queue_depth without a
 * priority sets the capacity of a port's tree or of all; set_queue_rate and
 * set_queue_depth for one priority do not apply (ignored with a warning).
 *
 * The text "root" is one PIFO: with DropPolicy Arriving, P4PifoScheduler. A
 * tree of one leaf reads no LeafField.
 */
class P4PifoTreeScheduler : public P4QueueScheduler
{
  public:
    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
    static TypeId GetTypeId();

    void Configure(uint32_t switchId, size_t capacity, size_t nbPriorities) override;
    /// \return LeafField, a field of RankFields per level, then those of ShapingFields
    std::vector<P4SchedulerField> GetInputFields() const override;
    /// \return the fields of DequeueRankFields
    std::vector<P4SchedulerField> GetOutputFields() const override;
    size_t GetEnqueueDepth(uint32_t port, const P4QueueMetadata& meta) const override;
    bool Enqueue(uint32_t port,
                 const P4QueueMetadata& meta,
                 PacketPtr& packet,
                 PacketPtr* pushedOut) override;
    bool Dequeue(uint32_t port, PacketPtr* packet, P4DequeueInfo* info) override;
    Time GetNextDequeueTime(uint32_t port) override;
    size_t GetSize(uint32_t port) const override;
    uint64_t GetDrops() const override;
    int SetCapacity(size_t port, size_t priority, size_t packets) override;
    int SetPortCapacity(size_t port, size_t packets) override;
    int SetAllCapacities(size_t packets) override;
    int SetRate(size_t port, size_t priority, uint64_t pps) override;
    int SetPortRate(size_t port, uint64_t pps) override;
    int SetAllRates(uint64_t pps) override;
    size_t GetCapacity(size_t port, size_t priority) const override;
    uint64_t GetRate(size_t port, size_t priority) const override;

    /// \return the shape of the trees, once configured
    const PifoTreeShape& GetShape() const;

    /// \return the packets dropped because their leaf does not exist
    uint64_t GetLeafDrops() const;

    /// \param node the name of a node of the tree
    /// \return the packets dropped because \p node held its limit (NodeLimits),
    ///         at all ports
    uint64_t GetNodeDrops(const std::string& node) const;

    /**
     * \brief Set the token bucket of \p node at \p port, as NodeRates does for
     * one port, also during the simulation. The bucket keeps the bits that it
     * lacks now and fills at the new rate; the references that passed it and
     * still wait for their time pass it again, at the new rate (PifoTree's
     * SetRate()). The switch then looks again when the port's next packet may
     * leave.
     * \param port the port
     * \param node the name of a node of the tree
     * \param rate the rate; 0: no bucket
     * \param burst the bucket in bytes, as in NodeRates
     */
    void SetNodeRate(uint32_t port, const std::string& node, DataRate rate, uint64_t burst = 0);

    /**
     * \brief Set the token bucket of \p node at every port, also at the ports
     * that get their tree later; it replaces the buckets that NodeRates or
     * SetNodeRate() gave \p node at single ports
     * \param node the name of a node of the tree
     * \param rate the rate; 0: no bucket
     * \param burst the bucket in bytes, as in NodeRates
     */
    void SetNodeRate(const std::string& node, DataRate rate, uint64_t burst = 0);

    /// \param port the port
    /// \param node the name of a node of the tree
    /// \return the rate of the node's bucket at \p port (0: none) and its burst in bytes
    std::pair<DataRate, uint64_t> GetNodeRate(uint32_t port, const std::string& node) const;

    /**
     * \brief Set the backlog limit of \p node at \p port, as NodeLimits does
     * for one port, also during the simulation. A limit below what the subtree
     * holds drops nothing that is queued, only the packets that arrive.
     * \param port the port
     * \param node the name of a node of the tree
     * \param packets the packets that its subtree may hold; 0: no limit
     */
    void SetNodeLimit(uint32_t port, const std::string& node, size_t packets);

    /**
     * \brief Set the backlog limit of \p node at every port, also at the ports
     * that get their tree later; it replaces the limits that NodeLimits or
     * SetNodeLimit() gave \p node at single ports
     * \param node the name of a node of the tree
     * \param packets the packets that its subtree may hold; 0: no limit
     */
    void SetNodeLimit(const std::string& node, size_t packets);

    /// \param port the port
    /// \param node the name of a node of the tree
    /// \return the limit of the node at \p port; 0: none
    size_t GetNodeLimit(uint32_t port, const std::string& node) const;

    /**
     * \brief Set token buckets from a text as NodeRates has it, also during
     * the simulation (the flow-table command set_node_rate): each
     * "[port/]node:rate[:burst]" as SetNodeRate() for that port or for every
     * port; rate 0 removes the bucket. As in NodeRates, a port's own bucket
     * wins over the node's for every port in the same text, whatever their
     * order. If the text has a mistake, nothing changes.
     * \param text the buckets, separated by commas, such as "a:30Mbps:3000,2/b:0"
     * \return empty, or what is wrong with the text
     */
    std::string SetNodeRates(const std::string& text);

    /**
     * \brief Set backlog limits from a text as NodeLimits has it, also during
     * the simulation (the flow-table command set_node_limit): each
     * "[port/]node:packets" as SetNodeLimit(); 0 removes the limit. A port's
     * own limit wins, as in SetNodeRates(). If the text has a mistake, nothing
     * changes.
     * \param text the limits, separated by commas, such as "a:32,1/a:0"
     * \return empty, or what is wrong with the text
     */
    std::string SetNodeLimits(const std::string& text);

  protected:
    void DoDispose() override;

  private:
    using Tree = PifoTree<PacketPtr>; ///< the tree of a port

    /// Every port, in NodeRate::port and NodeLimit::port
    static constexpr int64_t ALL_PORTS = -1;

    /// A token bucket of NodeRates or SetNodeRate()
    struct NodeRate
    {
        int64_t port;   ///< its port; ALL_PORTS: every port without its own
        uint32_t node;  ///< the node
        uint64_t rate;  ///< bit/s; 0: none
        uint64_t burst; ///< bytes
    };

    /// A backlog limit of NodeLimits or SetNodeLimit()
    struct NodeLimit
    {
        int64_t port;   ///< its port; ALL_PORTS: every port without its own
        uint32_t node;  ///< the node
        size_t packets; ///< SIZE_MAX: none
    };

    /// \param text "[port/]node:rate[:burst],..."
    /// \param zero whether rate 0 (no bucket) is allowed
    /// \param rates set to the token buckets
    /// \return empty, or the first mistake of the text
    std::string ParseNodeRates(const std::string& text,
                               bool zero,
                               std::vector<NodeRate>* rates) const;

    /// \param text "[port/]node:packets,..."
    /// \param zero whether 0 (no limit) is allowed
    /// \param limits set to the limits
    /// \return empty, or the first mistake of the text
    std::string ParseNodeLimits(const std::string& text,
                                bool zero,
                                std::vector<NodeLimit>* limits) const;

    /// \param port a port
    /// \param node a node
    /// \return the bucket of \p node at \p port: its own, else that of every
    ///         port; nullptr if none
    const NodeRate* FindNodeRate(size_t port, uint32_t node) const;

    /// \param port a port
    /// \param node a node
    /// \return the limit of \p node at \p port, as FindNodeRate()
    const NodeLimit* FindNodeLimit(size_t port, uint32_t node) const;

    /// \param node the name of a node
    /// \param function for the message
    /// \return its index; aborts if the tree has no such node
    uint32_t NodeIndex(const std::string& node, const std::string& function) const;

    /// SetNodeRate() for every port, but the trees of the ports in \p except
    /// keep their bucket (SetNodeRates() sets them next)
    /// \param node a node
    /// \param bitRate the rate in bit/s; 0: no bucket
    /// \param burst the bucket in bytes
    /// \param except ports whose tree is left alone
    void SetAllPortsRate(uint32_t node,
                         uint64_t bitRate,
                         uint64_t burst,
                         const std::set<size_t>& except);

    /// Tell the switch that the next packets of the ports with a tree may leave
    /// at other times
    void WakeAll() const;

    /// \return the simulation time in ns, the clock of the trees
    uint64_t Now() const;

    /// A flow-table command can change a tree while its switch handles a
    /// packet. Wake() can call back into the tree to ask when to dequeue.
    /// \return the lock on the trees and their settings with a clock per thread
    std::unique_lock<std::recursive_mutex> LockTrees() const
    {
        return HasThreadClocks() ? std::unique_lock<std::recursive_mutex>(m_mutex)
                                 : std::unique_lock<std::recursive_mutex>();
    }

    mutable std::recursive_mutex m_mutex; ///< See LockTrees()

    /// \return the latest time of a waiting element, in ns: the end of ns-3's
    ///         time at its resolution
    static uint64_t MaxTime();

    /// \param port a port
    /// \return its tree, created with the default capacity if it has none
    Tree& GetTree(size_t port);

    /// \param port a port
    /// \return its tree, or nullptr if it has none yet
    const Tree* FindTree(size_t port) const;

    /// Print once per command that \p command does not apply to PIFO trees
    void WarnIgnored(const std::string& command);

    std::string m_treeText;                                ///< "Tree" attribute
    std::string m_leafField;                               ///< "LeafField" attribute
    std::string m_rankFieldsText;                          ///< "RankFields" attribute
    std::string m_dequeueRankFieldsText;                   ///< "DequeueRankFields" attribute
    std::string m_shapingFieldsText;                       ///< "ShapingFields" attribute
    std::string m_nodeRatesText;                           ///< "NodeRates" attribute
    std::string m_nodeLimitsText;                          ///< "NodeLimits" attribute
    PifoTreeShape m_shape;                                 ///< the shape, from Tree
    std::vector<NodeRate> m_nodeRates;                     ///< NodeRates, SetNodeRate()
    std::vector<NodeLimit> m_nodeLimits;                   ///< NodeLimits, SetNodeLimit()
    std::vector<std::string> m_rankFields;                 ///< a field per level, from RankFields
    std::vector<std::string> m_dequeueRankFields;          ///< from DequeueRankFields
    std::vector<std::string> m_shapingFields;              ///< from ShapingFields
    uint32_t m_switchId{0};                                ///< for messages
    size_t m_capacity{0};                                  ///< the capacity of a new tree
    std::unordered_map<size_t, Tree> m_trees;              ///< by port
    uint64_t m_leafDrops{0};        ///< packets with a leaf that does not exist
    bool m_warnedNever{false};      ///< warned of a time beyond ns-3's end
    bool m_warnedNoBytes{false};    ///< warned of a packet without its length
    std::set<std::string> m_warned; ///< the commands warned about
};

} // namespace ns3

#endif // P4_PIFO_TREE_SCHEDULER_H
