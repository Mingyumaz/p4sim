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

#include "ns3/p4-switch-core.h"

#include <cstddef>
#include <cstdint>

namespace ns3
{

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

    uint64_t m_packetId{0};     ///< Packet ID used in the receive log
    uint64_t m_switchRate;      ///< Packet rate of the whole pipeline (pps), 0 = no limit
    size_t m_nbQueuesPerPort;   ///< Number of priority queues per port
    bool m_programFound{false}; ///< The core has resolved the current program's objects

    /// Link rate of port 0, read at startup: seeds the Traffic Manager's PortRate and
    /// appears in log messages. Serialisation is timed by each port's channel.
    uint64_t m_linkRateBps{1000000000ULL};
};

} // namespace ns3

#endif // P4_QUEUED_CORE_H
