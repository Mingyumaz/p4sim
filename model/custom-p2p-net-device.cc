/*
 * Copyright (c) 2025 TU Dresden
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "ns3/custom-p2p-net-device.h"
#include "ns3/abort.h"
#include "ns3/enum.h"
#include "ns3/error-model.h"
#include "ns3/llc-snap-header.h"
#include "ns3/log.h"
#include "ns3/mac48-address.h"
#include "ns3/p4sim-ns3-compat.h"
#include "ns3/pointer.h"
#include "ns3/queue.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"

#include <iostream>
#include <stdexcept>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("CustomP2PNetDevice");

NS_OBJECT_ENSURE_REGISTERED(CustomP2PNetDevice);

TypeId
CustomP2PNetDevice::GetTypeId(void)
{
    static TypeId tid =
        TypeId("ns3::CustomP2PNetDevice")
            .SetParent<NetDevice>()
            .AddConstructor<CustomP2PNetDevice>()
            .AddAttribute(
                "Mtu",
                "The MAC-level Maximum Transmission Unit",
                UintegerValue(DEFAULT_MTU),
                MakeUintegerAccessor(&CustomP2PNetDevice::SetMtu, &CustomP2PNetDevice::GetMtu),
                MakeUintegerChecker<uint16_t>())
            .AddAttribute("Address",
                          "The MAC address of this device.",
                          Mac48AddressValue(Mac48Address("ff:ff:ff:ff:ff:ff")),
                          MakeMac48AddressAccessor(&CustomP2PNetDevice::m_address),
                          MakeMac48AddressChecker())
            .AddAttribute("DataRate",
                          "The default data rate for point to point links",
                          DataRateValue(DataRate("32768b/s")),
                          MakeDataRateAccessor(&CustomP2PNetDevice::m_bps),
                          MakeDataRateChecker())
            .AddAttribute("ReceiveErrorModel",
                          "The receiver error model used to simulate packet loss",
                          PointerValue(),
                          MakePointerAccessor(&CustomP2PNetDevice::m_receiveErrorModel),
                          MakePointerChecker<ErrorModel>())
            .AddAttribute("InterframeGap",
                          "The time to wait between packet (frame) transmissions",
                          TimeValue(Seconds(0.0)),
                          MakeTimeAccessor(&CustomP2PNetDevice::m_tInterframeGap),
                          MakeTimeChecker())
            .AddAttribute(
                "Framing",
                "What this device puts on the wire around each frame it sends, "
                "as the Framing attribute of SwitchedEthernetChannel. None (the "
                "default): the frame alone. Ethernet: IEEE 802.3, an 8-byte "
                "preamble and start-of-frame delimiter, a 4-byte FCS, padding up "
                "to the 64-byte minimum frame, and a 12-byte interframe gap. They "
                "only take time; the far end receives the frame as it was sent.",
                EnumValue(LinkFraming::NONE),
                P4SIM_MAKE_ENUM_ACCESSOR(LinkFraming::Type, &CustomP2PNetDevice::m_framing),
                MakeEnumChecker(LinkFraming::NONE, "None", LinkFraming::ETHERNET, "Ethernet"))
            //
            // Transmit queueing discipline for the device which includes its own set
            // of trace hooks.
            //
            .AddAttribute("TxQueue",
                          "A queue to use as the transmit queue in the device.",
                          PointerValue(),
                          MakePointerAccessor(&CustomP2PNetDevice::m_queue),
                          MakePointerChecker<Queue<Packet>>())

            //
            // In [CUSTOM_DST_PORT_MIN, CUSTOM_DST_PORT_MAX], the packet will be assigned a custom
            // header
            //
            .AddAttribute("CustomDstPortMin",
                          "The minimum destination port number to add the custom header",
                          UintegerValue(10000),
                          MakeUintegerAccessor(&CustomP2PNetDevice::m_customDstPortMin),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("CustomDstPortMax",
                          "The maximum destination port number to add the custom header",
                          UintegerValue(12000),
                          MakeUintegerAccessor(&CustomP2PNetDevice::m_customDstPortMax),
                          MakeUintegerChecker<uint16_t>())
            //
            // Trace sources at the "top" of the net device, where packets transition
            // to/from higher layers.
            //
            .AddTraceSource("MacTx",
                            "Trace source indicating a packet has arrived "
                            "for transmission by this device",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_macTxTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacTxDrop",
                            "Trace source indicating a packet has been dropped "
                            "by the device before transmission",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_macTxDropTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacPromiscRx",
                            "A packet has been received by this device, "
                            "has been passed up from the physical layer "
                            "and is being forwarded up the local protocol stack.  "
                            "This is a promiscuous trace,",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_macPromiscRxTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacRx",
                            "A packet has been received by this device, "
                            "has been passed up from the physical layer "
                            "and is being forwarded up the local protocol stack.  "
                            "This is a non-promiscuous trace,",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_macRxTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacRxDrop",
                            "A frame has been received by this device and dropped: "
                            "a custom header that it cannot take off",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_macRxDropTrace),
                            "ns3::Packet::TracedCallback")
            //
            // Trace sources at the "bottom" of the net device, where packets transition
            // to/from the channel.
            //
            .AddTraceSource("PhyTxBegin",
                            "Trace source indicating a packet has begun "
                            "transmitting over the channel",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_phyTxBeginTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyTxEnd",
                            "Trace source indicating a packet has been "
                            "completely transmitted over the channel",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_phyTxEndTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyTxDrop",
                            "Trace source indicating a packet has been "
                            "dropped by the device during transmission",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_phyTxDropTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyRxEnd",
                            "Trace source indicating a packet has been "
                            "completely received by the device",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_phyRxEndTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyRxDrop",
                            "Trace source indicating a packet has been "
                            "dropped by the device during reception",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_phyRxDropTrace),
                            "ns3::Packet::TracedCallback")
            //
            // Trace sources designed to simulate a packet sniffer facility (tcpdump).
            // Note that there is really no difference between promiscuous and
            // non-promiscuous traces in a point-to-point link.
            //
            .AddTraceSource("Sniffer",
                            "Trace source simulating a non-promiscuous packet sniffer "
                            "attached to the device",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_snifferTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PromiscSniffer",
                            "Trace source simulating a promiscuous packet sniffer "
                            "attached to the device",
                            MakeTraceSourceAccessor(&CustomP2PNetDevice::m_promiscSnifferTrace),
                            "ns3::Packet::TracedCallback");
    return tid;
}

CustomP2PNetDevice::CustomP2PNetDevice()
    : m_txMachineState(READY),
      m_channel(0),
      m_NeedProcessHeader(false),
      m_linkUp(false),
      m_currentPkt(0)
{
    NS_LOG_FUNCTION(this);
}

CustomP2PNetDevice::~CustomP2PNetDevice()
{
    NS_LOG_FUNCTION(this);
}

namespace
{

constexpr uint16_t ETHERTYPE_IPV4 = 0x0800; //!< EtherType of IPv4
constexpr uint8_t IP_PROTOCOL_TCP = 6;      //!< IP protocol of TCP
constexpr uint8_t IP_PROTOCOL_UDP = 17;     //!< IP protocol of UDP

constexpr uint32_t ETHERNET_HEADER_SIZE = 14; //!< Ethernet header, without preamble
constexpr uint32_t IPV4_HEADER_SIZE = 20;     //!< IPv4 header without options, as ns-3 sends it
constexpr uint32_t UDP_HEADER_SIZE = 8;       //!< UDP header
constexpr uint32_t TCP_HEADER_MIN_SIZE = 20;  //!< TCP header without options

/// Bytes of an IPv4 packet that tell whether it gets the custom header: the
/// IPv4 header, and the ports, length and data offset of UDP or TCP
constexpr uint32_t TAG_CHECK_SIZE = IPV4_HEADER_SIZE + TCP_HEADER_MIN_SIZE;

/// The fields of an IPv4 header that the device reads
struct Ipv4Fields
{
    uint8_t protocol{0};       //!< IP protocol
    uint16_t totalLength{0};   //!< Total length
    bool firstFragment{false}; //!< A whole datagram or its first fragment
};

/**
 * Read an IPv4 header without options (ns-3 sends none; the device changes no
 * header with options)
 * \param b the first bytes of the packet
 * \param bytes how many bytes b holds
 * \param size the size of the packet
 * \param ip set to the fields of the header
 * \return whether b starts with such a header, of a packet of at most size bytes
 */
bool
ReadIpv4Header(const uint8_t* b, uint32_t bytes, uint32_t size, Ipv4Fields& ip)
{
    if (bytes < IPV4_HEADER_SIZE || b[0] != 0x45) // version 4, 5 words
    {
        return false;
    }
    ip.protocol = b[9];
    ip.totalLength = (b[2] << 8) | b[3];
    ip.firstFragment = (((b[6] & 0x1f) << 8) | b[7]) == 0;
    return ip.totalLength >= IPV4_HEADER_SIZE && ip.totalLength <= size;
}

/**
 * \param b the first bytes of a UDP header
 * \return its length field
 */
uint16_t
ReadUdpLength(const uint8_t* b)
{
    return (b[4] << 8) | b[5];
}

} // namespace

bool
CustomP2PNetDevice::UsesCustomHeader() const
{
    return m_NeedProcessHeader && m_customHeaderSize > 0;
}

uint32_t
CustomP2PNetDevice::GetTaggedTransportSize(const uint8_t* ipv4, uint32_t bytes, uint32_t size) const
{
    Ipv4Fields ip;
    if (!ReadIpv4Header(ipv4, bytes, size, ip) || !ip.firstFragment)
    {
        return 0; // a later fragment has no port
    }
    const uint8_t* transport = ipv4 + IPV4_HEADER_SIZE;
    uint32_t transportBytes = bytes - IPV4_HEADER_SIZE;
    uint32_t transportSize = 0;
    if (ip.protocol == IP_PROTOCOL_UDP)
    {
        transportSize = UDP_HEADER_SIZE;
    }
    else if (ip.protocol == IP_PROTOCOL_TCP && transportBytes > 12)
    {
        transportSize = (transport[12] >> 4) * 4; // data offset
    }
    if (transportSize < UDP_HEADER_SIZE ||
        (ip.protocol == IP_PROTOCOL_TCP && transportSize < TCP_HEADER_MIN_SIZE) ||
        transportBytes < 4 || IPV4_HEADER_SIZE + transportSize > ip.totalLength)
    {
        return 0;
    }
    uint16_t dstPort = (transport[2] << 8) | transport[3];
    if (dstPort < m_customDstPortMin || dstPort > m_customDstPortMax)
    {
        return 0;
    }
    return transportSize;
}

std::string
CustomP2PNetDevice::CheckCustomHeader(const CustomHeader& header)
{
    if (header.GetSerializedSize() == 0)
    {
        return "the custom header has no field";
    }
    HeaderLayer layer = header.GetLayer();
    HeaderLayerOperator op = header.GetOperator();
    if (layer != LAYER_2 && layer != LAYER_3 && layer != LAYER_4)
    {
        return "the device puts the custom header on layer 2, 3 or 4, not on layer " +
               std::to_string(layer);
    }
    if (op != ADD_BEFORE && op != REPLACE && op != ADD_AFTER)
    {
        return "unknown operator " + std::to_string(op);
    }
    // The protocol number that the custom header's protocol field holds, if
    // a header before it pointed to the header it follows or replaces
    uint64_t protocolNumber = 0;
    std::string what;
    if ((layer == LAYER_2 && op != ADD_BEFORE) || (layer == LAYER_3 && op == ADD_BEFORE))
    {
        protocolNumber = ETHERTYPE_IPV4;
        what = "the EtherType 0x0800 (12 bits)";
    }
    else if (layer == LAYER_3 || (layer == LAYER_4 && op == ADD_BEFORE))
    {
        protocolNumber = 0xff;
        what = "an IP protocol (8 bits)";
    }
    if (protocolNumber != 0)
    {
        CustomHeader probe = header;
        try
        {
            probe.SetProtocolNumber(protocolNumber);
        }
        catch (const std::out_of_range& e)
        {
            return "the protocol field (see CustomHeader::SetProtocolFieldNumber()) must hold " +
                   what + ": " + e.what();
        }
    }
    return "";
}

void
CustomP2PNetDevice::SetCustomHeader(CustomHeader customHeader)
{
    NS_LOG_FUNCTION(this);
    std::string problem = CheckCustomHeader(customHeader);
    if (!problem.empty())
    {
        NS_FATAL_ERROR("CustomP2PNetDevice::SetCustomHeader: " << problem);
    }
    m_header = customHeader;
    m_rxHeader = customHeader;
    m_customHeaderSize = customHeader.GetSerializedSize();
    m_rxBytes.assign(m_customHeaderSize + ETHERNET_HEADER_SIZE + TAG_CHECK_SIZE, 0);
    m_NeedProcessHeader = true;
}

void
CustomP2PNetDevice::AddEthernetHeader(Ptr<Packet> p,
                                      Mac48Address source,
                                      Mac48Address dest,
                                      uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(p << source << dest << protocolNumber);
    EthernetHeader eeh_header(false);
    eeh_header.SetSource(source);
    eeh_header.SetDestination(dest);

    NS_LOG_DEBUG("Add Ethernet with protocolNumber: " << std::hex << "0x" << protocolNumber
                                                      << std::dec);
    eeh_header.SetLengthType(protocolNumber);

    p->AddHeader(eeh_header);
}

void
CustomP2PNetDevice::AddHeader(Ptr<Packet> p,
                              Mac48Address source,
                              Mac48Address dest,
                              uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(p << source << dest << protocolNumber);

    EthernetHeader eth(false);
    eth.SetSource(source);
    eth.SetDestination(dest);
    eth.SetLengthType(protocolNumber);

    // Read the bytes that tell whether the packet gets the custom header;
    // a packet that gets none keeps its headers as they are
    uint8_t ipv4[TAG_CHECK_SIZE];
    uint32_t transportSize = 0;
    if (protocolNumber == ETHERTYPE_IPV4)
    {
        uint32_t bytes = p->CopyData(ipv4, TAG_CHECK_SIZE);
        transportSize = GetTaggedTransportSize(ipv4, bytes, p->GetSize());
    }
    if (transportSize == 0)
    {
        NS_LOG_DEBUG("No custom header for this packet");
        p->AddHeader(eth);
        return;
    }

    // Each header's protocol field names the next header. A field that named
    // the header the custom header now follows or replaces names the custom
    // header (0xDC), and the custom header's protocol field holds what the
    // field named.
    HeaderLayer layer = m_header.GetLayer();
    HeaderLayerOperator op = m_header.GetOperator();
    if (layer == LAYER_2 && op == ADD_BEFORE)
    {
        // [custom] [Ethernet] [IPv4]: nothing names the custom header
        p->AddHeader(eth);
        p->AddHeader(m_header);
        return;
    }
    if (layer == LAYER_2 && op == REPLACE)
    {
        // [custom (0x0800)] [IPv4]
        m_header.SetProtocolNumber(protocolNumber);
        p->AddHeader(m_header);
        return;
    }
    if ((layer == LAYER_2 && op == ADD_AFTER) || (layer == LAYER_3 && op == ADD_BEFORE))
    {
        // [Ethernet (0xDC)] [custom (0x0800)] [IPv4]
        m_header.SetProtocolNumber(protocolNumber);
        p->AddHeader(m_header);
        eth.SetLengthType(m_p4ProtocolNumber);
        p->AddHeader(eth);
        return;
    }

    Ipv4Header ip;
    p->RemoveHeader(ip);
    if (layer == LAYER_3 && op == REPLACE)
    {
        // [Ethernet (0xDC)] [custom (IP protocol)] [UDP/TCP]
        m_header.SetProtocolNumber(ip.GetProtocol());
        p->AddHeader(m_header);
        eth.SetLengthType(m_p4ProtocolNumber);
        p->AddHeader(eth);
        return;
    }
    int32_t added = m_customHeaderSize;
    if (layer == LAYER_4 && op == ADD_AFTER)
    {
        // [Ethernet] [IPv4] [UDP/TCP] [custom]: nothing names the custom
        // header; the receiver knows it by the destination port. The UDP
        // length counts the custom header; the checksum of UDP or TCP stays
        // the one of the packet without it.
        if (ip.GetProtocol() == IP_PROTOCOL_UDP)
        {
            UdpHeader udp;
            p->RemoveHeader(udp);
            udp.ForcePayloadSize(ReadUdpLength(ipv4 + IPV4_HEADER_SIZE) + added);
            p->AddHeader(m_header);
            p->AddHeader(udp);
        }
        else
        {
            // The TCP header moves as it is
            Ptr<Packet> payload = p->CreateFragment(transportSize, p->GetSize() - transportSize);
            p->RemoveAtEnd(p->GetSize() - transportSize);
            payload->AddHeader(m_header);
            p->AddAtEnd(payload);
        }
    }
    else if (layer == LAYER_4 && op == REPLACE)
    {
        // [Ethernet] [IPv4 (0xDC)] [custom] [payload]: UDP and TCP have no
        // protocol field for the custom header to hold
        p->RemoveAtStart(transportSize);
        added -= transportSize;
        ip.SetProtocol(m_p4ProtocolNumber);
        p->AddHeader(m_header);
    }
    else // layer 3 ADD_AFTER, layer 4 ADD_BEFORE
    {
        // [Ethernet] [IPv4 (0xDC)] [custom (IP protocol)] [UDP/TCP]
        m_header.SetProtocolNumber(ip.GetProtocol());
        ip.SetProtocol(m_p4ProtocolNumber);
        p->AddHeader(m_header);
    }
    ip.SetPayloadSize(ip.GetPayloadSize() + added);
    if (Node::ChecksumEnabled())
    {
        ip.EnableChecksum();
    }
    p->AddHeader(ip);
    p->AddHeader(eth);
}

bool
CustomP2PNetDevice::ProcessHeader(Ptr<Packet> p, uint16_t& param)
{
    NS_LOG_FUNCTION(this << p << param);

    if (UsesCustomHeader())
    {
        return RemoveCustomHeader(p, param);
    }

    // No custom header (switch ports, or SetWithCustomHeader() before
    // SetCustomHeader()): the packet arrives with an Ethernet header, on a
    // switch port the one it rebuilt (SendFrom → AddEthernetHeader).
    // Strip it and use its EtherType as the protocol for m_rxCallback.
    EthernetHeader eth;
    if (p->PeekHeader(eth))
    {
        param = eth.GetLengthType(); // e.g. 0x0800 for IPv4, 0x0806 for ARP
        p->RemoveHeader(eth);
        NS_LOG_DEBUG("ProcessHeader: EtherType=0x" << std::hex << param << std::dec
                                                   << "  payload=" << p->GetSize() << " B");
    }
    else
    {
        NS_LOG_WARN("ProcessHeader (switch port): no Ethernet header found;"
                    " packet may be dropped  size=" << p->GetSize());
    }

    return true;
}

bool
CustomP2PNetDevice::RemoveCustomHeader(Ptr<Packet> p, uint16_t& protocol)
{
    NS_LOG_FUNCTION(this << p);
    HeaderLayer layer = m_header.GetLayer();
    HeaderLayerOperator op = m_header.GetOperator();

    // Each header's protocol field names the next header, from the Ethernet
    // header on: 0xDC names the custom header, whose protocol field names the
    // header after it, the one that the field named before. Only on layer 2
    // ADD_BEFORE and REPLACE does nothing name the custom header: it is the
    // first header of the frame.
    if (layer == LAYER_2 && op != ADD_AFTER && StartsWithCustomHeader(p))
    {
        p->RemoveHeader(m_rxHeader);
        if (op == REPLACE)
        {
            protocol = m_rxHeader.GetProtocolNumber(); // the EtherType it replaced
            return true;
        }
    }

    EthernetHeader eth(false);
    if (p->GetSize() < eth.GetSerializedSize())
    {
        NS_LOG_WARN("ProcessHeader: no Ethernet header found; size=" << p->GetSize());
        return true;
    }
    p->RemoveHeader(eth);
    protocol = eth.GetLengthType();

    if (protocol == m_p4ProtocolNumber)
    {
        // [Ethernet (0xDC)] [custom (EtherType)]
        if (!((layer == LAYER_2 && op == ADD_AFTER) || (layer == LAYER_3 && op == ADD_BEFORE)))
        {
            return DropCustomFrame(layer == LAYER_3 && op == REPLACE
                                       ? "the custom header in place of IPv4 (layer 3 REPLACE)"
                                       : "a custom header after the Ethernet header");
        }
        if (p->GetSize() < m_customHeaderSize)
        {
            return DropCustomFrame("a custom header cut short");
        }
        p->RemoveHeader(m_rxHeader);
        protocol = m_rxHeader.GetProtocolNumber();
        return true;
    }

    bool afterIpv4 = (layer == LAYER_3 && op == ADD_AFTER) || layer == LAYER_4;
    if (protocol != ETHERTYPE_IPV4 || !afterIpv4)
    {
        return true;
    }
    uint8_t ipv4[TAG_CHECK_SIZE];
    uint32_t bytes = p->CopyData(ipv4, TAG_CHECK_SIZE);
    Ipv4Fields fields;
    if (!ReadIpv4Header(ipv4, bytes, p->GetSize(), fields))
    {
        return true;
    }
    uint32_t transportSize = 0; // of the header before the custom header, on layer 4 ADD_AFTER
    if (fields.protocol == m_p4ProtocolNumber)
    {
        // [IPv4 (0xDC)] [custom (IP protocol)]
        if (!((layer == LAYER_3 && op == ADD_AFTER) || (layer == LAYER_4 && op == ADD_BEFORE)))
        {
            return DropCustomFrame(layer == LAYER_4 && op == REPLACE
                                       ? "the custom header in place of UDP/TCP (layer 4 REPLACE)"
                                       : "a custom header after the IPv4 header");
        }
        if (fields.totalLength < IPV4_HEADER_SIZE + m_customHeaderSize)
        {
            return DropCustomFrame("a custom header cut short");
        }
    }
    else if (layer == LAYER_4 && op == ADD_AFTER)
    {
        // [IPv4] [UDP/TCP] [custom], known by the destination port
        transportSize = GetTaggedTransportSize(ipv4, bytes, p->GetSize());
        if (transportSize == 0)
        {
            return true;
        }
        if (fields.totalLength < IPV4_HEADER_SIZE + transportSize + m_customHeaderSize ||
            (fields.protocol == IP_PROTOCOL_UDP &&
             ReadUdpLength(ipv4 + IPV4_HEADER_SIZE) < UDP_HEADER_SIZE + m_customHeaderSize))
        {
            return DropCustomFrame("a custom header cut short");
        }
    }
    else
    {
        return true;
    }

    Ipv4Header ip;
    p->RemoveHeader(ip);
    if (transportSize == 0)
    {
        p->RemoveHeader(m_rxHeader);
        ip.SetProtocol(m_rxHeader.GetProtocolNumber());
    }
    else if (fields.protocol == IP_PROTOCOL_UDP)
    {
        UdpHeader udp;
        p->RemoveHeader(udp);
        p->RemoveHeader(m_rxHeader);
        udp.ForcePayloadSize(ReadUdpLength(ipv4 + IPV4_HEADER_SIZE) - m_customHeaderSize);
        p->AddHeader(udp);
    }
    else
    {
        uint32_t removed = transportSize + m_customHeaderSize;
        Ptr<Packet> payload = p->CreateFragment(removed, p->GetSize() - removed);
        p->RemoveAtEnd(p->GetSize() - transportSize);
        p->AddAtEnd(payload);
    }
    ip.SetPayloadSize(ip.GetPayloadSize() - m_customHeaderSize);
    if (Node::ChecksumEnabled())
    {
        ip.EnableChecksum();
    }
    p->AddHeader(ip);
    return true;
}

bool
CustomP2PNetDevice::StartsWithCustomHeader(Ptr<const Packet> p)
{
    uint32_t size = p->GetSize();
    uint32_t bytes = p->CopyData(m_rxBytes.data(), m_rxBytes.size());
    const uint8_t* b = m_rxBytes.data();

    // An Ethernet frame whose IPv4 packet gets no custom header
    Ipv4Fields ip;
    if (bytes >= ETHERNET_HEADER_SIZE && ((b[12] << 8) | b[13]) == ETHERTYPE_IPV4 &&
        ReadIpv4Header(b + ETHERNET_HEADER_SIZE,
                       bytes - ETHERNET_HEADER_SIZE,
                       size - ETHERNET_HEADER_SIZE,
                       ip) &&
        GetTaggedTransportSize(b + ETHERNET_HEADER_SIZE,
                               bytes - ETHERNET_HEADER_SIZE,
                               size - ETHERNET_HEADER_SIZE) == 0)
    {
        return false;
    }

    // The custom header, on ADD_BEFORE an Ethernet header for IPv4, and an
    // IPv4 packet that gets the custom header
    uint32_t ipv4Start = m_customHeaderSize;
    if (m_header.GetOperator() == ADD_BEFORE)
    {
        ipv4Start += ETHERNET_HEADER_SIZE;
        if (bytes < ipv4Start || ((b[ipv4Start - 2] << 8) | b[ipv4Start - 1]) != ETHERTYPE_IPV4)
        {
            return false;
        }
    }
    return bytes > ipv4Start &&
           GetTaggedTransportSize(b + ipv4Start, bytes - ipv4Start, size - ipv4Start) > 0;
}

bool
CustomP2PNetDevice::DropCustomFrame(const std::string& reason)
{
    NS_LOG_WARN("Dropping a frame with " << reason);
    if (!m_rxDropWarned)
    {
        m_rxDropWarned = true;
        std::cerr << "P4sim warning: CustomP2PNetDevice of node " << (m_node ? m_node->GetId() : 0)
                  << " drops the frames with " << reason
                  << ": it cannot take that custom header off" << std::endl;
    }
    return false;
}

void
CustomP2PNetDevice::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_node = 0;
    m_channel = 0;
    m_receiveErrorModel = 0;
    m_currentPkt = 0;
    NetDevice::DoDispose();
}

void
CustomP2PNetDevice::SetDataRate(DataRate bps)
{
    NS_LOG_FUNCTION(this);
    m_bps = bps;
}

void
CustomP2PNetDevice::SetInterframeGap(Time t)
{
    NS_LOG_FUNCTION(this << t.As(Time::S));
    m_tInterframeGap = t;
}

LinkFraming::Type
CustomP2PNetDevice::GetFraming() const
{
    return m_framing;
}

bool
CustomP2PNetDevice::TransmitStart(Ptr<Packet> p)
{
    NS_LOG_FUNCTION(this << p);
    NS_LOG_LOGIC("UID is " << p->GetUid() << ")");

    //
    // This function is called to start the process of transmitting a packet.
    // We need to tell the channel that we've started wiggling the wire and
    // schedule an event that will be executed when the transmission is complete.
    //
    NS_ASSERT_MSG(m_txMachineState == READY, "Must be READY to transmit");
    m_txMachineState = BUSY;
    m_currentPkt = p;
    m_phyTxBeginTrace(m_currentPkt);

    // Exact times in seconds. The simulator rounds every event time to its
    // resolution (1 ns by default); a frame that follows the previous one back
    // to back (it starts no later than the rounded end of that frame and its
    // gap) starts at their exact end, so the rounding does not add up. After an
    // idle time, a frame starts now.
    bool backToBack = Time::From(m_txEnd, Time::S) >= Simulator::Now();
    int64x64_t start = backToBack ? m_txEnd : Simulator::Now().To(Time::S);
    // The frame takes its bytes with the link's framing (see the Framing
    // attribute); the gap of the framing and InterframeGap delay only the next
    // frame, not the delivery of this one.
    LinkFraming framing(m_framing);
    int64x64_t bitRate(m_bps.GetBitRate());
    int64x64_t frameEnd = start + int64x64_t(framing.GetWireBytes(p->GetSize()) * 8) / bitRate;
    m_txEnd =
        frameEnd + int64x64_t(framing.GetGapBytes() * 8) / bitRate + m_tInterframeGap.To(Time::S);
    Time txTime = Time::From(frameEnd, Time::S) - Simulator::Now();
    Time txCompleteTime = Time::From(m_txEnd, Time::S) - Simulator::Now();

    NS_LOG_LOGIC("Schedule TransmitCompleteEvent in " << txCompleteTime.As(Time::S));
    Simulator::Schedule(txCompleteTime, &CustomP2PNetDevice::TransmitComplete, this);

    bool result = m_channel->TransmitStart(p, this, txTime);
    if (result == false)
    {
        m_phyTxDropTrace(p);
    }
    return result;
}

void
CustomP2PNetDevice::TransmitComplete(void)
{
    NS_LOG_FUNCTION(this);

    //
    // This function is called to when we're all done transmitting a packet.
    // We try and pull another packet off of the transmit queue.  If the queue
    // is empty, we are done, otherwise we need to start transmitting the
    // next packet.
    //
    NS_ASSERT_MSG(m_txMachineState == BUSY, "Must be BUSY if transmitting");
    m_txMachineState = READY;

    NS_ASSERT_MSG(m_currentPkt != nullptr,
                  "CustomP2PNetDevice::TransmitComplete(): m_currentPkt zero");

    m_phyTxEndTrace(m_currentPkt);
    m_currentPkt = nullptr;

    Ptr<Packet> p = m_queue->Dequeue();
    if (p == nullptr)
    {
        NS_LOG_LOGIC("No pending packets in device queue after tx complete");
        return;
    }

    //
    // Got another packet off of the queue, so start the transmit process again.
    //
    m_snifferTrace(p);
    m_promiscSnifferTrace(p);
    TransmitStart(p);
}

bool
CustomP2PNetDevice::Attach(Ptr<P4P2PChannel> ch)
{
    NS_LOG_FUNCTION(this << &ch);

    m_channel = ch;

    m_channel->Attach(this);

    //
    // This device is up whenever it is attached to a channel.  A better plan
    // would be to have the link come up when both devices are attached, but this
    // is not done for now.
    //
    NotifyLinkUp();
    return true;
}

void
CustomP2PNetDevice::SetQueue(Ptr<Queue<Packet>> q)
{
    NS_LOG_FUNCTION(this << q);
    m_queue = q;
}

void
CustomP2PNetDevice::SetReceiveErrorModel(Ptr<ErrorModel> em)
{
    NS_LOG_FUNCTION(this << em);
    m_receiveErrorModel = em;
}

void
CustomP2PNetDevice::Receive(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet);
    uint16_t protocol = 0;

    NS_LOG_LOGIC("Receiver SIDE Start: ");
    // // PrintPacketHeaders (packet);
    // packet->Print (std::cout);
    // std::cout << " " << std::endl;

    if (m_receiveErrorModel && m_receiveErrorModel->IsCorrupt(packet))
    {
        //
        // If we have an error model and it indicates that it is time to lose a
        // corrupted packet, don't forward this packet up, let it go.
        //
        m_phyRxDropTrace(packet);
    }
    else
    {
        //
        // Hit the trace hooks.  All of these hooks are in the same place in this
        // device because it is so simple, but this is not usually the case in
        // more complicated devices.
        //
        m_snifferTrace(packet);
        m_promiscSnifferTrace(packet);
        m_phyRxEndTrace(packet);

        //
        // Trace sinks will expect complete packets, not packets without some of the
        // headers.
        //
        Ptr<Packet> originalPacket = packet->Copy();

        // The addresses for the callbacks. A frame that still has its Ethernet
        // header (on a switch port always) brings its own: a P4 switch must see
        // the frame's destination, not this port's address. A frame rebuilt from
        // the custom header has none; it is from the remote device, to this one.
        Address from = GetRemote();
        Address to = GetAddress();
        NetDevice::PacketType packetType = NetDevice::PACKET_HOST;
        EthernetHeader eth;
        if (!UsesCustomHeader() && packet->PeekHeader(eth))
        {
            Mac48Address dst = eth.GetDestination();
            from = eth.GetSource();
            to = dst;
            if (dst.IsBroadcast())
            {
                packetType = NetDevice::PACKET_BROADCAST;
            }
            else if (dst.IsGroup())
            {
                packetType = NetDevice::PACKET_MULTICAST;
            }
            else if (dst != m_address)
            {
                packetType = NetDevice::PACKET_OTHERHOST;
            }
        }

        // std::cout << "***Netdevice: Receive: before remove the custom header " << std::endl;
        // originalPacket->Print (std::cout);
        // std::cout << " " << std::endl;

        //
        // Strip off the point-to-point protocol header and forward this packet
        // up the protocol stack.  Since this is a simple point-to-point link,
        // there is no difference in what the promisc callback sees and what the
        // normal receive callback sees.
        //
        if (!ProcessHeader(packet, protocol))
        {
            m_macRxDropTrace(originalPacket);
            return;
        }

        // RemoveEthernetHeader(packet);
        // if (hasEthernet)
        // {
        //     originalPacket = packet->Copy();
        //     originalPacket->AddHeader(eeh_hd);
        // }

        // PrintPacketHeaders (packet); // @TEST

        // std::cout << m_NeedProcessHeader << packet->GetSize()
        //           << "***Netdevice: Receive: after remove the custom header 234" << std::endl;
        // packet->Print(std::cout);
        // std::cout << " " << std::endl;

        // std::cout << m_NeedProcessHeader << originalPacket->GetSize()
        //           << "***Netdevice: Receive: origin pacekt 321 " << std::endl;
        // originalPacket->Print(std::cout);
        // std::cout << " " << std::endl;

        if (!m_promiscCallback.IsNull())
        {
            m_macPromiscRxTrace(originalPacket);
            m_promiscCallback(this, packet, protocol, from, to, packetType);
        }

        m_macRxTrace(originalPacket);
        m_rxCallback(this, packet, protocol, GetRemote());
    }
}

Ptr<Queue<Packet>>
CustomP2PNetDevice::GetQueue(void) const
{
    NS_LOG_FUNCTION(this);
    return m_queue;
}

void
CustomP2PNetDevice::NotifyLinkUp(void)
{
    NS_LOG_FUNCTION(this);
    m_linkUp = true;
    m_linkChangeCallbacks();
}

void
CustomP2PNetDevice::SetIfIndex(const uint32_t index)
{
    NS_LOG_FUNCTION(this);
    m_ifIndex = index;
}

uint32_t
CustomP2PNetDevice::GetIfIndex(void) const
{
    NS_LOG_FUNCTION(this);
    return m_ifIndex;
}

Ptr<Channel>
CustomP2PNetDevice::GetChannel(void) const
{
    NS_LOG_FUNCTION(this);
    return m_channel;
}

//
// This is a point-to-point device, so we really don't need any kind of address
// information.  However, the base class NetDevice wants us to define the
// methods to get and set the address.  Rather than be rude and assert, we let
// clients get and set the address, but simply ignore them.

void
CustomP2PNetDevice::SetAddress(Address address)
{
    NS_LOG_FUNCTION(this << address);
    m_address = Mac48Address::ConvertFrom(address);
}

Address
CustomP2PNetDevice::GetAddress(void) const
{
    NS_LOG_FUNCTION(this);
    return m_address;
}

bool
CustomP2PNetDevice::IsLinkUp(void) const
{
    NS_LOG_FUNCTION(this);
    return m_linkUp;
}

void
CustomP2PNetDevice::AddLinkChangeCallback(Callback<void> callback)
{
    NS_LOG_FUNCTION(this);
    m_linkChangeCallbacks.ConnectWithoutContext(callback);
}

//
// This is a point-to-point device, so every transmission is a broadcast to
// all of the devices on the network.
//
bool
CustomP2PNetDevice::IsBroadcast(void) const
{
    NS_LOG_FUNCTION(this);
    return true;
}

//
// We don't really need any addressing information since this is a
// point-to-point device.  The base class NetDevice wants us to return a
// broadcast address, so we make up something reasonable.
//
Address
CustomP2PNetDevice::GetBroadcast(void) const
{
    NS_LOG_FUNCTION(this);
    return Mac48Address("ff:ff:ff:ff:ff:ff");
}

bool
CustomP2PNetDevice::IsMulticast(void) const
{
    NS_LOG_FUNCTION(this);
    return true;
}

Address
CustomP2PNetDevice::GetMulticast(Ipv4Address multicastGroup) const
{
    NS_LOG_FUNCTION(this);
    return Mac48Address("01:00:5e:00:00:00");
}

Address
CustomP2PNetDevice::GetMulticast(Ipv6Address addr) const
{
    NS_LOG_FUNCTION(this << addr);
    return Mac48Address("33:33:00:00:00:00");
}

bool
CustomP2PNetDevice::IsPointToPoint(void) const
{
    NS_LOG_FUNCTION(this);
    return true;
}

bool
CustomP2PNetDevice::IsBridge(void) const
{
    NS_LOG_FUNCTION(this);
    return false;
}

bool
CustomP2PNetDevice::Send(Ptr<Packet> packet, const Address& dest, uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(packet << dest << protocolNumber);
    return SendFrom(packet, m_address, dest, protocolNumber);
}

bool
CustomP2PNetDevice::SendFrom(Ptr<Packet> packet,
                             const Address& source,
                             const Address& dest,
                             uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(this << packet << source << dest << protocolNumber);
    NS_LOG_LOGIC("packet =" << packet << " UID is " << packet->GetUid() << ")");

    NS_ASSERT(IsLinkUp());

    //
    // Only transmit if send side of net device is enabled
    //
    // if (IsSendEnabled () == false)
    //   {
    //     m_macTxDropTrace (packet);
    //     return false;
    //   }

    Mac48Address mac_destination = Mac48Address::ConvertFrom(dest);
    Mac48Address mac_source = Mac48Address::ConvertFrom(source);
    NS_LOG_LOGIC("source=" << mac_source << ", dest=" << mac_destination);

    // SetWithCustomHeader(true) before SetCustomHeader() adds no custom header
    if (UsesCustomHeader())
    {
        AddHeader(packet, mac_source, mac_destination, protocolNumber);
    }
    else
    {
        NS_LOG_DEBUG("### Packet length total before adding the ethernet header"
                     << packet->GetSize());
        AddEthernetHeader(packet, mac_source, mac_destination, protocolNumber);
    }

    NS_LOG_DEBUG("### Packet length total " << packet->GetSize());

    m_macTxTrace(packet);

    //
    // Place the packet to be sent on the send queue.  Note that the
    // queue may fire a drop trace, but we will too.
    //
    if (m_queue->Enqueue(packet) == false)
    {
        m_macTxDropTrace(packet);
        return false;
    }

    //
    // If the device is idle, we need to start a transmission. Otherwise,
    // the transmission will be started when the current packet finished
    // transmission (see TransmitCompleteEvent)
    //
    if (m_txMachineState == READY)
    {
        if (m_queue->IsEmpty() == false)
        {
            Ptr<Packet> packet = m_queue->Dequeue();
            NS_ASSERT_MSG(packet != nullptr,
                          "CustomP2PNetDevice::SendFrom(): IsEmpty false but no packet on queue?");
            m_currentPkt = packet;
            m_promiscSnifferTrace(m_currentPkt);
            m_snifferTrace(m_currentPkt);
            TransmitStart(m_currentPkt);
        }
    }
    return true;
}

Ptr<Node>
CustomP2PNetDevice::GetNode(void) const
{
    NS_LOG_FUNCTION(this);
    return m_node;
}

void
CustomP2PNetDevice::SetNode(Ptr<Node> node)
{
    NS_LOG_FUNCTION(this);
    m_node = node;
}

bool
CustomP2PNetDevice::NeedsArp(void) const
{
    NS_LOG_FUNCTION(this);
    return false;
}

void
CustomP2PNetDevice::SetReceiveCallback(NetDevice::ReceiveCallback cb)
{
    NS_LOG_FUNCTION(&cb);
    m_rxCallback = cb;
}

void
CustomP2PNetDevice::SetPromiscReceiveCallback(NetDevice::PromiscReceiveCallback cb)
{
    NS_LOG_FUNCTION(&cb);
    m_promiscCallback = cb;
}

bool
CustomP2PNetDevice::SupportsSendFrom(void) const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

void
CustomP2PNetDevice::DoMpiReceive(Ptr<Packet> p)
{
    NS_LOG_FUNCTION(this << p);
    Receive(p);
}

Address
CustomP2PNetDevice::GetRemote(void) const
{
    NS_LOG_FUNCTION(this);
    NS_ASSERT(m_channel->GetNDevices() == 2);
    for (std::size_t i = 0; i < m_channel->GetNDevices(); ++i)
    {
        Ptr<NetDevice> tmp = m_channel->GetDevice(i);
        if (tmp != this)
        {
            return tmp->GetAddress();
        }
    }
    NS_ASSERT(false);
    // quiet compiler.
    return Address();
}

bool
CustomP2PNetDevice::SetMtu(uint16_t mtu)
{
    NS_LOG_FUNCTION(this << mtu);
    m_mtu = mtu;
    return true;
}

uint16_t
CustomP2PNetDevice::GetMtu(void) const
{
    NS_LOG_FUNCTION(this);
    return m_mtu;
}

void
CustomP2PNetDevice::SetWithCustomHeader(bool withHeader)
{
    m_NeedProcessHeader = withHeader;
}

bool
CustomP2PNetDevice::IsWithCustomHeader(void) const
{
    return m_NeedProcessHeader;
}

} // namespace ns3
