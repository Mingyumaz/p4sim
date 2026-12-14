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

#include "ns3/p4-queued-core.h"

#include "ns3/data-rate.h"
#include "ns3/log.h"
#include "ns3/p4-queue-scheduler.h"
#include "ns3/p4-switch-net-device.h"

#undef LOG_INFO
#undef LOG_ERROR
#undef LOG_DEBUG
#undef LOG_WARN
#undef LOG_LOGIC

NS_LOG_COMPONENT_DEFINE("P4QueuedCore");

namespace ns3
{

P4QueuedCore::P4QueuedCore(P4SwitchNetDevice* netDevice,
                           bool enableSwap,
                           uint64_t packetRate,
                           size_t nbQueuesPerPort)
    : P4SwitchCore(netDevice, enableSwap),
      m_switchRate(packetRate),
      m_nbQueuesPerPort(nbQueuesPerPort)
{
}

void
P4QueuedCore::swap_notify_()
{
    NS_LOG_FUNCTION("p4_switch has been notified of a config swap");
    CheckQueueingMetadata();
}

void
P4QueuedCore::ProgramSwapped()
{
    m_programFound = false; // the new program has other objects and another PHV
}

void
P4QueuedCore::CalculateScheduleTime()
{
    // SwitchRate limits the whole pipeline (see StartIngress()); 0 = no limit.
    // The egress queues have no rate limit unless SetEgressQueueRate() and the
    // like set one, as in BMv2.
    SetPipelineRate(m_switchRate);

    // Port 0 supplies the Traffic Manager's initial rate. Keep the default
    // of 1 Gbps if the switch has no port yet or the rate is unknown.
    if (m_switchNetDevice && m_switchNetDevice->GetNPorts() > 0)
    {
        uint64_t rate = m_switchNetDevice->GetPortDataRate(0).GetBitRate();
        if (rate > 0)
        {
            m_linkRateBps = rate;
            NS_LOG_INFO("Switch ID " << m_p4SwitchId
                                     << ": link rate from port 0 = " << m_linkRateBps << " bps");
        }
        else
        {
            NS_LOG_DEBUG("Switch ID " << m_p4SwitchId
                                      << ": no data rate on port 0; using default 1 Gbps");
        }
    }

    NS_LOG_DEBUG("Switch ID: " << m_p4SwitchId << " SwitchRate = " << m_switchRate
                               << " pps (0 = no limit), link rate = " << m_linkRateBps << " bps");
}

// Queue commands take the queue index. PSA maps priority p to queue
// nbQueues - 1 - p in EnqueueNow() unless ClassOfServiceQueues is set.

int
P4QueuedCore::SetEgressPriorityQueueDepth(size_t port, size_t priority, const size_t depth_pkts)
{
    return m_queueScheduler->SetCapacity(port, priority, depth_pkts);
}

int
P4QueuedCore::SetEgressQueueDepth(size_t port, const size_t depth_pkts)
{
    return m_queueScheduler->SetPortCapacity(port, depth_pkts);
}

int
P4QueuedCore::SetAllEgressQueueDepths(const size_t depth_pkts)
{
    return m_queueScheduler->SetAllCapacities(depth_pkts);
}

int
P4QueuedCore::SetEgressPriorityQueueRate(size_t port, size_t priority, const uint64_t rate_pps)
{
    return m_queueScheduler->SetRate(port, priority, rate_pps);
}

int
P4QueuedCore::SetEgressQueueRate(size_t port, const uint64_t rate_pps)
{
    return m_queueScheduler->SetPortRate(port, rate_pps);
}

int
P4QueuedCore::SetAllEgressQueueRates(const uint64_t rate_pps)
{
    return m_queueScheduler->SetAllRates(rate_pps);
}

size_t
P4QueuedCore::GetNQueuesPerPort() const
{
    return m_nbQueuesPerPort;
}

size_t
P4QueuedCore::GetEgressPriorityQueueDepth(size_t port, size_t priority) const
{
    return m_queueScheduler->GetCapacity(port, priority);
}

uint64_t
P4QueuedCore::GetEgressPriorityQueueRate(size_t port, size_t priority) const
{
    return m_queueScheduler->GetRate(port, priority);
}

} // namespace ns3
