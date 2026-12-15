/* Copyright 2013-present Barefoot Networks, Inc.
 * Copyright 2021 VMware, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * Authors: Antonin Bas <antonin@barefootnetworks.com>
 * Modified: Mingyu Ma <mingyu.ma@tu-dresden.de>
 *           Vineet Goel <vineetgoel692@gmail.com>
 */

#ifndef P4_QUEUED_CORE_H
#define P4_QUEUED_CORE_H

#include "ns3/event-id.h"
#include "ns3/p4-queue-scheduler.h"
#include "ns3/p4-switch-core.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace ns3
{

enum class TmTxOutcome : uint8_t;

/**
 * @brief Common base of the v1model and PSA cores with scheduled output queues.
 */
class P4QueuedCore : public P4SwitchCore
{
  public:
    /// Check the queueing metadata when BMv2 changes the program.
    void swap_notify_() override;
    /// Invalidate the cached program objects before admitting held frames.
    void ProgramSwapped() override;

    /// Apply the pipeline rate and read the link rate of port 0 if available.
    void CalculateScheduleTime();

    // ---- Event-driven scheduler ----

    /**
     * @brief Attempt to dequeue and process one packet from the output queues.
     *
     * ScheduleEgressIfNeeded() arranges this after enqueue or transmission.
     * If rate limits hold the packet, retry at the next eligible time
     * (P4QueueScheduler::GetNextDequeueTime()). A rate change from another
     * system can make the packet eligible between the two scheduler calls.
     *
     * @param port  Egress port to dequeue from.
     */
    void EventDrivenEgressDequeue(uint32_t port);

    /**
     * @brief Schedule the earliest eligible dequeue for @p port.
     *
     * Called after enqueue, after egress processing and when the port becomes
     * available. If the port can take a packet, replace any pending dequeue
     * with one at the time the scheduler now gives, unless the queues are empty.
     *
     * @param port the egress port
     */
    void ScheduleEgressIfNeeded(uint32_t port);

    /**
     * @brief The scheduler says the next packet of \p port may leave at
     * another time: ScheduleEgressIfNeeded() if the port has packets.
     * @param port  The egress port.
     */
    void QueuesChanged(uint32_t port) override;

    /**
     * @brief Handle the end of link serialisation or a refused transmission.
     *
     * A bridge port sending directly for the Traffic Manager reports back to
     * it. Otherwise free the port and let it serve its transfer buffer first,
     * then the output queues.
     *
     * @param port the egress port whose transmission just completed
     */
    void PortTxComplete(uint32_t port);

    // === Queue configuration ===
    /// Set the capacity of one queue in packets.
    int SetEgressPriorityQueueDepth(size_t port, size_t priority, size_t depthPkts);
    /// Set the capacity of each queue on a port in packets.
    int SetEgressQueueDepth(size_t port, size_t depthPkts);
    /// Set the capacity of every queue in packets.
    int SetAllEgressQueueDepths(size_t depthPkts);
    /// Set the rate of one queue in packets per second, 0 for no limit.
    int SetEgressPriorityQueueRate(size_t port, size_t priority, uint64_t ratePps);
    /// Set the rate of each queue on a port in packets per second.
    int SetEgressQueueRate(size_t port, uint64_t ratePps);
    /// Set the rate of every queue in packets per second.
    int SetAllEgressQueueRates(uint64_t ratePps);

    /// @brief The number of priority queues per port
    size_t GetNQueuesPerPort() const;
    /// @brief The capacity of an egress queue in packets (set_queue_depth)
    size_t GetEgressPriorityQueueDepth(size_t port, size_t priority) const;
    /// @brief The rate of an egress queue in packets per second, 0 = no limit (set_queue_rate)
    uint64_t GetEgressPriorityQueueRate(size_t port, size_t priority) const;

  protected:
    /**
     * @param netDevice the switch net device
     * @param enableSwap whether the switch can swap programs
     * @param packetRate pipeline rate in packets per second, 0 for no limit
     * @param nbQueuesPerPort number of priority queues per port
     */
    P4QueuedCore(P4SwitchNetDevice* netDevice,
                 bool enableSwap,
                 uint64_t packetRate,
                 size_t nbQueuesPerPort);

    /// Cancel all outstanding port events before the derived core is torn down.
    void CancelPortEvents();

    /**
     * @brief Put a packet that leaves the ingress into the output queues of
     * \p port, and let the port take it if it is free. A packet that the
     * queues drop, or one that they push out, is freed. Fires the queue
     * traces of the switch (QueueEnqueue, QueueDrop).
     * @param port the egress port
     * @param meta what the queue scheduler needs to know about the packet
     * @param packet the packet
     */
    void QueuePacket(uint32_t port,
                     const P4QueueMetadata& meta,
                     std::unique_ptr<bm::Packet>&& packet);

    /**
     * @brief The egress pipeline dropped or recirculated a packet of \p port:
     * nothing goes to the port, which may take its next packet.
     */
    void EgressDone(uint32_t port);

    /**
     * @brief A frame has passed the egress pipeline: append it to the port's
     * transfer buffer, send the oldest frame if the port is free, and let the
     * port take its next packet if there is room (see
     * P4SwitchCore::SetTransferBufferSize()).
     */
    void SendOrBuffer(uint32_t port, TransferFrame&& frame);

    uint64_t m_packetId{0};     ///< Packet ID used in the receive log
    uint64_t m_switchRate;      ///< Packet rate of the whole pipeline (pps), 0 = no limit
    size_t m_nbQueuesPerPort;   ///< Number of priority queues per port
    bool m_programFound{false}; ///< The core has resolved the current program's objects

    /// Link rate of port 0, read at startup: seeds the Traffic Manager's PortRate and
    /// appears in log messages. Serialisation is timed by each port's channel.
    uint64_t m_linkRateBps{1000000000ULL};

    /**
     * @brief Ports on which the optional Traffic Manager awaits completion.
     *
     * The target marks a port before sending, as a bridge device can report
     * completion during the send. Erase the mark before notifying the target
     * so that each frame receives one completion.
     */
    struct TmPortState
    {
        std::unordered_set<uint32_t> onBridgePort; ///< Waiting for PortTxComplete()
        std::unordered_set<uint32_t> inBuffer;     ///< Waiting for room in the transfer buffer
        std::function<void(uint32_t, TmTxOutcome)> notify; ///< Schedule the target's completion
    };

    /// Installed at startup only by a target using the Traffic Manager.
    std::unique_ptr<TmPortState> m_tmPorts;

  private:
    // ---- Event-driven scheduler state ----

    /**
     * @brief Per-port transmission state.
     *
     * Set busy before handing the frame to the device so a reentrant enqueue
     * sees the port as busy. PortTxComplete() clears it after serialisation.
     * CancelPortEvents() cancels all three events when the core is torn down.
     */
    struct PortTxState
    {
        bool busy{false};
        EventId pendingEvent{};    ///< Dequeue timer, replaced when eligibility changes
        EventId txCompleteEvent{}; ///< PortTxComplete() for a frame the device refused
        EventId bufferEvent{};     ///< TransmitFromBuffer(), scheduled by PortTxComplete()
    };

    /// Indexed by egress port number and created on first use.
    std::unordered_map<uint32_t, PortTxState> m_portTxState;

    /// Whether port \p port could send a frame now: it sends none, and its channel is free
    bool TransmitterFree(uint32_t port);

    /// Send the oldest frame of the port's transfer buffer; the port is busy until
    /// the device calls PortTxComplete()
    /// @return whether the device took the frame
    bool TransmitNext(uint32_t port);

    /**
     * @brief Send the oldest frame of the port's transfer buffer if the port is
     * free, then let the port take its next packet. PortTxComplete() schedules it
     * in the same instant: the device calls PortTxComplete() from its end of
     * transmission, and does not expect a new frame from there.
     */
    void TransmitFromBuffer(uint32_t port);

    /**
     * @brief With a transfer buffer: if the TM waits for \p port and the port can
     * take its next packet (it is idle, or its buffer has room), notify the TM,
     * which then hands the port its next frame. The TM counts its frame as
     * transmitted then: the transfer buffer never drops. (A frame that the
     * device refuses at once, in SendOrBuffer(), counts as dropped.)
     */
    void ReleaseTmFrame(uint32_t port);

    /**
     * @brief Run the architecture's egress pipeline after a successful dequeue.
     * @param outPort the egress port
     * @param packet the packet taken from the queue
     * @param info the queue, its remaining depth and the scheduler's output fields
     */
    virtual void ProcessEgress(size_t outPort,
                               std::unique_ptr<bm::Packet>&& packet,
                               const P4DequeueInfo& info) = 0;
};

} // namespace ns3

#endif // P4_QUEUED_CORE_H
