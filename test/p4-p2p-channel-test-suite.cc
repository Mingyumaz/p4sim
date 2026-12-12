/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2009 INRIA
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
 * Author: Mathieu Lacage <mathieu.lacage@sophia.inria.fr>
 */

#include "ns3/p4sim-ns3-compat.h"
#include "ns3/test.h"
#include "ns3/boolean.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/global-value.h"
#include "ns3/ipv4-header.h"
#include "ns3/simulator.h"
#include "ns3/custom-header.h"
#include "ns3/custom-p2p-net-device.h"
#include "ns3/p4-p2p-channel.h"
#include "ns3/net-device-queue-interface.h"
#include "ns3/tcp-header.h"
#include "ns3/tcp-option-ts.h"
#include "ns3/udp-header.h"

#include <cmath>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ns3;

/**
 * \brief Test class for PointToPoint model
 *
 * It tries to send one packet from one NetDevice to another, over a
 * P4P2PChannel.
 */
class PointToPointTest : public TestCase
{
public:
  /**
   * \brief Create the test
   */
  PointToPointTest ();

  /**
   * \brief Run the test
   */
  virtual void DoRun (void);

private:
  Ptr<const Packet> m_recvdPacket; //!< received packet
  /**
   * \brief Send one packet to the device specified
   *
   * \param device NetDevice to send to.
   * \param buffer Payload content of the packet.
   * \param size Size of the payload.
   */
  void SendOnePacket (Ptr<CustomP2PNetDevice> device, uint8_t const *buffer, uint32_t size);
  /**
   * \brief Callback function which sets the recvdPacket parameter
   *
   * \param dev The receiving device.
   * \param pkt The received packet.
   * \param mode The protocol mode used.
   * \param sender The sender address.
   * 
   * \return A boolean indicating packet handled properly.
   */
  bool RxPacket (Ptr<NetDevice> dev, Ptr<const Packet> pkt, uint16_t mode, const Address &sender);
};

PointToPointTest::PointToPointTest () : TestCase ("PointToPoint")
{
}

void
PointToPointTest::SendOnePacket (Ptr<CustomP2PNetDevice> device, uint8_t const *buffer,
                                 uint32_t size)
{
  Ptr<Packet> p = Create<Packet> (buffer, size);
  device->Send (p, device->GetBroadcast (), 0x800);
}

bool
PointToPointTest::RxPacket (Ptr<NetDevice> dev, Ptr<const Packet> pkt, uint16_t mode,
                            const Address &sender)
{
  m_recvdPacket = pkt;
  return true;
}

void
PointToPointTest::DoRun (void)
{
  Ptr<Node> a = CreateObject<Node> ();
  Ptr<Node> b = CreateObject<Node> ();
  Ptr<CustomP2PNetDevice> devA = CreateObject<CustomP2PNetDevice> ();
  Ptr<CustomP2PNetDevice> devB = CreateObject<CustomP2PNetDevice> ();
  Ptr<P4P2PChannel> channel = CreateObject<P4P2PChannel> ();

  devA->Attach (channel);
  devA->SetAddress (Mac48Address::Allocate ());
  devA->SetQueue (CreateObject<DropTailQueue<Packet>> ());
  devB->Attach (channel);
  devB->SetAddress (Mac48Address::Allocate ());
  devB->SetQueue (CreateObject<DropTailQueue<Packet>> ());

  a->AddDevice (devA);
  b->AddDevice (devB);

  devB->SetReceiveCallback (MakeCallback (&PointToPointTest::RxPacket, this));
  uint8_t txBuffer[] = "\"Can you tell me where my country lies?\" \\ said the unifaun to his true "
                       "love's eyes. \\ \"It lies with me!\" cried the Queen of Maybe \\ - for her "
                       "merchandise, he traded in his prize.";
  size_t txBufferSize = sizeof (txBuffer);

  Simulator::Schedule (Seconds (1.0), &PointToPointTest::SendOnePacket, this, devA, txBuffer,
                       txBufferSize);

  Simulator::Run ();

  NS_TEST_EXPECT_MSG_EQ (m_recvdPacket->GetSize (), txBufferSize, "trivial");

  uint8_t rxBuffer[1500]; // As large as the P2P MTU size, assuming that the user didn't change it.

  m_recvdPacket->CopyData (rxBuffer, txBufferSize);
  NS_TEST_EXPECT_MSG_EQ (memcmp (rxBuffer, txBuffer, txBufferSize), 0, "trivial");

  Simulator::Destroy ();
}

/**
 * \brief Short frames on a 100 Gbps link keep the exact line rate
 *
 * A short frame takes a fraction of a nanosecond more than a whole number of
 * nanoseconds. The simulator rounds each event time to 1 ns, but back-to-back
 * frames must still arrive at the exact line rate: the rounding must not add up.
 */
class PointToPointExactRateTest : public TestCase
{
public:
  PointToPointExactRateTest () : TestCase ("Short frames on a 100 Gbps link keep the exact line rate")
  {
  }

private:
  void DoRun (void) override
  {
    const uint32_t frames = 50;
    Ptr<Node> a = CreateObject<Node> ();
    Ptr<Node> b = CreateObject<Node> ();
    Ptr<CustomP2PNetDevice> devA = CreateObject<CustomP2PNetDevice> ();
    Ptr<CustomP2PNetDevice> devB = CreateObject<CustomP2PNetDevice> ();
    Ptr<P4P2PChannel> channel = CreateObject<P4P2PChannel> ();
    devA->SetAttribute ("DataRate", DataRateValue (DataRate ("100Gbps")));
    devA->Attach (channel);
    devA->SetAddress (Mac48Address::Allocate ());
    devA->SetQueue (CreateObject<DropTailQueue<Packet>> ());
    devB->Attach (channel);
    devB->SetAddress (Mac48Address::Allocate ());
    devB->SetQueue (CreateObject<DropTailQueue<Packet>> ());
    a->AddDevice (devA);
    b->AddDevice (devB);

    devA->TraceConnectWithoutContext ("PhyTxBegin",
                                      MakeCallback (&PointToPointExactRateTest::TxBegin, this));
    devB->SetReceiveCallback (MakeCallback (&PointToPointExactRateTest::Rx, this));
    for (uint32_t k = 0; k < frames; k++)
      {
        Simulator::Schedule (MicroSeconds (1), &PointToPointExactRateTest::Send, this, devA);
      }
    Simulator::Run ();
    Simulator::Destroy ();

    NS_TEST_ASSERT_MSG_EQ (m_arrivals.size (), frames, "Frames were lost");
    // The size of a frame on the wire, headers included
    const double txNs = m_wireBytes * 8.0 / 100e9 * 1e9;
    for (size_t k = 1; k < m_arrivals.size (); k++)
      {
        // Frame k arrives k serialisation times after the first one
        double error = (m_arrivals[k] - m_arrivals[0]).GetNanoSeconds () - k * txNs;
        NS_TEST_EXPECT_MSG_LT_OR_EQ (std::abs (error), 1.0,
                                     "Frame " << k << " is " << error
                                              << " ns from its exact arrival");
      }
  }

  void Send (Ptr<CustomP2PNetDevice> device)
  {
    device->Send (Create<Packet> (40), device->GetBroadcast (), 0x800);
  }

  void TxBegin (Ptr<const Packet> frame)
  {
    m_wireBytes = frame->GetSize ();
  }

  bool Rx (Ptr<NetDevice> dev, Ptr<const Packet> pkt, uint16_t mode, const Address &sender)
  {
    m_arrivals.push_back (Simulator::Now ());
    return true;
  }

  uint32_t m_wireBytes{0};      //!< size of a frame on the wire
  std::vector<Time> m_arrivals; //!< arrival times at device B
};

/**
 * \ingroup p4sim-tests
 * CustomHeader: a field takes the values that fit its width, also a field of
 * 64 bits (whose limit, 1 << 64, is undefined in C++: it took none but 0 on
 * x86), and a header keeps its fields when serialized and read back.
 */
class CustomHeaderFieldTest : public TestCase
{
public:
  CustomHeaderFieldTest ()
      : TestCase ("CustomHeader: fields of 1 to 64 bits take the values that fit")
  {
  }

private:
  void DoRun () override
  {
    CustomHeader header;
    header.AddField ("flag", 1);
    header.AddField ("tag", 15);
    header.AddField ("wide", 64);
    header.SetField ("flag", 1);
    header.SetField ("tag", 0x7fff);
    header.SetField ("wide", 0xfedcba9876543210ULL);
    NS_TEST_EXPECT_MSG_EQ (header.GetField ("wide"), 0xfedcba9876543210ULL, "64-bit field");
    bool rejected = false;
    try
      {
        header.SetField ("tag", 0x8000);
      }
    catch (const std::out_of_range &)
      {
        rejected = true;
      }
    NS_TEST_EXPECT_MSG_EQ (rejected, true, "A 15-bit field took 0x8000");

    Buffer buffer;
    buffer.AddAtStart (header.GetSerializedSize ());
    header.Serialize (buffer.Begin ());
    CustomHeader read (header);
    read.SetField ("flag", 0);
    read.SetField ("tag", 0);
    read.SetField ("wide", 0);
    read.Deserialize (buffer.Begin ());
    NS_TEST_EXPECT_MSG_EQ (read.GetField ("flag"), 1, "flag read back");
    NS_TEST_EXPECT_MSG_EQ (read.GetField ("tag"), 0x7fff, "tag read back");
    NS_TEST_EXPECT_MSG_EQ (read.GetField ("wide"), 0xfedcba9876543210ULL, "wide read back");
  }
};

namespace {

const uint16_t IN_RANGE_PORT = 11000; //!< in [CustomDstPortMin, CustomDstPortMax]: custom header
const uint16_t OTHER_PORT = 5000; //!< outside the range: no custom header
const uint16_t TEMPLATE_PROTO_ID = 0x0abc; //!< the template's value of the protocol field
const uint8_t CUSTOM_PROTOCOL = 0xDC; //!< what a protocol field holds to name the custom header

/// Both MAC addresses on the link: the devices' own, so the frames are the same in each run
const uint8_t MAC_A[6] = {0, 0, 0, 0, 0, 1};
const uint8_t MAC_B[6] = {0, 0, 0, 0, 0, 2};

/**
 * \param layer the layer of the custom header
 * \param op its operator
 * \return the custom header of p4-basic-tunnel: a 16-bit protocol field and a
 *         16-bit destination
 */
CustomHeader
TunnelHeader (HeaderLayer layer, HeaderLayerOperator op)
{
  CustomHeader header;
  header.SetLayer (layer);
  header.SetOperator (op);
  header.AddField ("proto_id", 16);
  header.AddField ("dst_id", 16);
  header.SetField ("proto_id", TEMPLATE_PROTO_ID);
  header.SetField ("dst_id", 0x22);
  return header;
}

/// \return the name of a layer and operator, for messages
std::string
Placement (HeaderLayer layer, HeaderLayerOperator op)
{
  std::ostringstream os;
  os << "layer " << layer << " "
     << (op == ADD_BEFORE ? "ADD_BEFORE" : (op == ADD_AFTER ? "ADD_AFTER" : "REPLACE"));
  return os.str ();
}

/// \return the bytes of a packet
std::vector<uint8_t>
Bytes (Ptr<const Packet> p)
{
  std::vector<uint8_t> bytes (p->GetSize ());
  p->CopyData (bytes.data (), bytes.size ());
  return bytes;
}

/// An IPv4 packet to send, as ns-3 builds them
struct TestPacket
{
  std::string name;             //!< for the messages
  uint8_t protocol;             //!< 17 (UDP), 6 (TCP) or another IP protocol (no transport header)
  uint16_t dstPort;             //!< destination port of UDP or TCP
  uint32_t payload;             //!< bytes after the transport header
  bool checksums;               //!< with ChecksumEnabled: IPv4, UDP and TCP checksums
  uint16_t fragmentOffset;      //!< fragment offset in bytes; not 0: no transport header
  bool moreFragments;           //!< the MF flag
  uint16_t udpLength;           //!< length field of UDP; 0: of this packet
  bool tagged;                  //!< whether the device adds the custom header
};

/// \return the packet, from its IPv4 header on
Ptr<Packet>
MakePacket (const TestPacket &t)
{
  std::vector<uint8_t> payload (t.payload);
  for (uint32_t i = 0; i < t.payload; i++)
    {
      payload[i] = static_cast<uint8_t> (i % 251);
    }
  Ptr<Packet> p = t.payload == 0 ? Create<Packet> () : Create<Packet> (payload.data (), t.payload);
  Ipv4Address src ("10.1.1.1");
  Ipv4Address dst ("10.1.1.2");
  if (t.fragmentOffset == 0 && t.protocol == 17)
    {
      UdpHeader udp;
      udp.SetSourcePort (49153);
      udp.SetDestinationPort (t.dstPort);
      if (t.udpLength != 0)
        {
          udp.ForcePayloadSize (t.udpLength);
        }
      if (t.checksums)
        {
          udp.EnableChecksums ();
          udp.InitializeChecksum (src, dst, 17);
        }
      p->AddHeader (udp);
    }
  else if (t.fragmentOffset == 0 && t.protocol == 6)
    {
      TcpHeader tcp;
      tcp.SetSourcePort (49153);
      tcp.SetDestinationPort (t.dstPort);
      tcp.SetSequenceNumber (SequenceNumber32 (1000));
      tcp.SetAckNumber (SequenceNumber32 (2000));
      tcp.SetFlags (TcpHeader::ACK);
      tcp.SetWindowSize (65535);
      Ptr<TcpOptionTS> ts = CreateObject<TcpOptionTS> ();
      ts->SetTimestamp (12345);
      ts->SetEcho (678);
      tcp.AppendOption (ts); // 12 bytes of options: data offset 8
      if (t.checksums)
        {
          tcp.EnableChecksums ();
          tcp.InitializeChecksum (src, dst, 6);
        }
      p->AddHeader (tcp);
    }
  Ipv4Header ip;
  ip.SetSource (src);
  ip.SetDestination (dst);
  ip.SetProtocol (t.protocol);
  ip.SetTtl (64);
  ip.SetIdentification (7);
  ip.SetPayloadSize (p->GetSize ());
  ip.SetFragmentOffset (t.fragmentOffset);
  if (t.moreFragments)
    {
      ip.SetMoreFragments ();
    }
  if (t.checksums)
    {
      ip.EnableChecksum ();
    }
  p->AddHeader (ip);
  return p;
}

/// Sets a 16-bit field in network byte order
void
Put16 (std::vector<uint8_t> &b, size_t at, uint32_t value)
{
  b[at] = static_cast<uint8_t> (value >> 8);
  b[at + 1] = static_cast<uint8_t> (value);
}

/// \return a 16-bit field in network byte order
uint32_t
Get16 (const std::vector<uint8_t> &b, size_t at)
{
  return (b[at] << 8) | b[at + 1];
}

/// Sets the checksum of the IPv4 header at the start of b (RFC 791)
void
SetIpv4Checksum (std::vector<uint8_t> &b)
{
  Put16 (b, 10, 0);
  uint32_t sum = 0;
  for (size_t i = 0; i < 20; i += 2)
    {
      sum += Get16 (b, i);
    }
  while (sum >> 16)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }
  Put16 (b, 10, ~sum & 0xffff);
}

/**
 * The frame that device A must send: built by hand from the packet, as the
 * protocol fields name the next header
 * \param layer the layer of the custom header
 * \param op its operator
 * \param ip the packet from its IPv4 header on
 * \param t what the packet is
 * \return the frame
 */
std::vector<uint8_t>
ExpectedFrame (HeaderLayer layer, HeaderLayerOperator op, const std::vector<uint8_t> &ip,
               const TestPacket &t)
{
  auto ethernet = [] (uint16_t type) {
    std::vector<uint8_t> e (MAC_B, MAC_B + 6);
    e.insert (e.end (), MAC_A, MAC_A + 6);
    e.push_back (static_cast<uint8_t> (type >> 8));
    e.push_back (static_cast<uint8_t> (type));
    return e;
  };
  auto custom = [] (uint16_t protoId) {
    return std::vector<uint8_t>{static_cast<uint8_t> (protoId >> 8),
                                static_cast<uint8_t> (protoId), 0x00, 0x22};
  };
  auto join = [] (std::vector<std::vector<uint8_t>> parts) {
    std::vector<uint8_t> all;
    for (const auto &part : parts)
      {
        all.insert (all.end (), part.begin (), part.end ());
      }
    return all;
  };
  const uint32_t customSize = 4;
  if (!t.tagged)
    {
      return join ({ethernet (0x0800), ip});
    }
  std::vector<uint8_t> ipHeader (ip.begin (), ip.begin () + 20);
  uint32_t transportSize = t.protocol == 17 ? 8 : (ip[20 + 12] >> 4) * 4;
  std::vector<uint8_t> transport (ip.begin () + 20, ip.begin () + 20 + transportSize);
  std::vector<uint8_t> rest (ip.begin () + 20 + transportSize, ip.end ());
  // The IPv4 header with another protocol and length, its checksum recomputed
  // if the stack computes checksums (else 0, as ns-3 leaves it)
  auto ipv4 = [&] (uint8_t protocol, uint32_t totalLength) {
    std::vector<uint8_t> h = ipHeader;
    h[9] = protocol;
    Put16 (h, 2, totalLength);
    if (t.checksums)
      {
        SetIpv4Checksum (h);
      }
    return h;
  };
  uint32_t totalLength = Get16 (ip, 2);
  if (layer == LAYER_2 && op == ADD_BEFORE)
    {
      return join ({custom (TEMPLATE_PROTO_ID), ethernet (0x0800), ip});
    }
  if (layer == LAYER_2 && op == REPLACE)
    {
      return join ({custom (0x0800), ip});
    }
  if ((layer == LAYER_2 && op == ADD_AFTER) || (layer == LAYER_3 && op == ADD_BEFORE))
    {
      return join ({ethernet (CUSTOM_PROTOCOL), custom (0x0800), ip});
    }
  if (layer == LAYER_3 && op == REPLACE)
    {
      return join ({ethernet (CUSTOM_PROTOCOL), custom (t.protocol), transport, rest});
    }
  if (layer == LAYER_4 && op == ADD_AFTER)
    {
      if (t.protocol == 17)
        {
          Put16 (transport, 4, Get16 (transport, 4) + customSize);
        }
      return join ({ethernet (0x0800), ipv4 (t.protocol, totalLength + customSize), transport,
                    custom (TEMPLATE_PROTO_ID), rest});
    }
  if (layer == LAYER_4 && op == REPLACE)
    {
      return join ({ethernet (0x0800),
                    ipv4 (CUSTOM_PROTOCOL, totalLength - transportSize + customSize),
                    custom (TEMPLATE_PROTO_ID), rest});
    }
  // layer 3 ADD_AFTER, layer 4 ADD_BEFORE
  return join ({ethernet (0x0800), ipv4 (CUSTOM_PROTOCOL, totalLength + customSize),
                custom (t.protocol), transport, rest});
}

/**
 * Two P4 point-to-point devices with the same custom header: device A sends
 * a packet; the test sees the frame on the wire and what device B hands up
 */
class CustomHeaderLink
{
public:
  /**
   * \param layer the layer of the custom header
   * \param op its operator
   * \param setHeader false: only SetWithCustomHeader (true), no custom header set
   */
  CustomHeaderLink (HeaderLayer layer, HeaderLayerOperator op, bool setHeader = true)
  {
    Ptr<Node> a = CreateObject<Node> ();
    Ptr<Node> b = CreateObject<Node> ();
    m_a = CreateObject<CustomP2PNetDevice> ();
    m_b = CreateObject<CustomP2PNetDevice> ();
    Ptr<P4P2PChannel> channel = CreateObject<P4P2PChannel> ();
    for (Ptr<CustomP2PNetDevice> dev : {m_a, m_b})
      {
        dev->SetAttribute ("DataRate", DataRateValue (DataRate ("10Gbps")));
        dev->Attach (channel);
        dev->SetQueue (CreateObject<DropTailQueue<Packet>> ());
        if (setHeader)
          {
            dev->SetCustomHeader (TunnelHeader (layer, op));
          }
        else
          {
            dev->SetWithCustomHeader (true);
          }
      }
    Mac48Address macA;
    Mac48Address macB;
    macA.CopyFrom (MAC_A);
    macB.CopyFrom (MAC_B);
    m_a->SetAddress (macA);
    m_b->SetAddress (macB);
    a->AddDevice (m_a);
    b->AddDevice (m_b);
    m_a->TraceConnectWithoutContext ("PhyTxBegin", MakeCallback (&CustomHeaderLink::Wire, this));
    m_b->SetReceiveCallback (MakeCallback (&CustomHeaderLink::Rx, this));
    m_b->TraceConnectWithoutContext ("MacRxDrop", MakeCallback (&CustomHeaderLink::Drop, this));
  }

  /**
   * Send a packet from A to B and run the simulation until B has it
   * \param p the packet, from its IPv4 header on
   */
  void Send (Ptr<const Packet> p)
  {
    m_wire.clear ();
    m_received.clear ();
    m_receivedCount = 0;
    m_protocol = 0;
    m_drops = 0;
    m_a->Send (p->Copy (), m_b->GetAddress (), 0x0800);
    Simulator::Run ();
  }

  /// \return both devices, the sending one first
  std::vector<Ptr<CustomP2PNetDevice>> Devices () const { return { m_a, m_b }; }

  std::vector<uint8_t> m_wire;     //!< the frame that A sent
  std::vector<uint8_t> m_received; //!< the packet that B handed up
  uint32_t m_receivedCount{0};     //!< how many packets B handed up
  uint16_t m_protocol{0};          //!< their protocol
  uint32_t m_drops{0};             //!< how many frames B dropped (MacRxDrop)

private:
  void Wire (Ptr<const Packet> frame)
  {
    m_wire = Bytes (frame);
  }

  bool Rx (Ptr<NetDevice> dev, Ptr<const Packet> pkt, uint16_t protocol, const Address &sender)
  {
    m_received = Bytes (pkt);
    m_receivedCount++;
    m_protocol = protocol;
    return true;
  }

  void Drop (Ptr<const Packet> frame)
  {
    m_drops++;
  }

  Ptr<CustomP2PNetDevice> m_a; //!< the sending device
  Ptr<CustomP2PNetDevice> m_b; //!< the receiving device
};

/// The packets of the round trips: UDP and TCP, for a port in the range and
/// another, with checksums, and the fragments of a datagram for the range
std::vector<TestPacket>
RoundTripPackets ()
{
  return {
      {"UDP for a port in the range", 17, IN_RANGE_PORT, 1000, false, 0, false, 0, true},
      {"UDP for another port", 17, OTHER_PORT, 1000, false, 0, false, 0, false},
      {"TCP with options for a port in the range", 6, IN_RANGE_PORT, 500, false, 0, false, 0,
       true},
      {"TCP for another port", 6, OTHER_PORT, 500, false, 0, false, 0, false},
      {"TCP without data for a port in the range", 6, IN_RANGE_PORT, 0, false, 0, false, 0, true},
      {"UDP with checksums", 17, IN_RANGE_PORT, 1000, true, 0, false, 0, true},
      {"TCP with checksums", 6, IN_RANGE_PORT, 500, true, 0, false, 0, true},
      {"the first fragment of a UDP datagram", 17, IN_RANGE_PORT, 1472, false, 0, true, 3008, true},
      {"a later fragment", 17, IN_RANGE_PORT, 1480, false, 1480, true, 0, false},
  };
}

/**
 * Sends a packet over the link, the stack's ChecksumEnabled as the packet says
 * \param link the link
 * \param t the packet
 * \return the packet, from its IPv4 header on
 */
std::vector<uint8_t>
SendOver (CustomHeaderLink &link, const TestPacket &t)
{
  BooleanValue checksums;
  GlobalValue::GetValueByName ("ChecksumEnabled", checksums);
  GlobalValue::Bind ("ChecksumEnabled", BooleanValue (t.checksums));
  Ptr<Packet> p = MakePacket (t);
  link.Send (p);
  GlobalValue::Bind ("ChecksumEnabled", checksums);
  return Bytes (p);
}

} // namespace

/**
 * \ingroup p4sim-tests
 * CustomP2PNetDevice: with the custom header on a layer and operator that the
 * receiving device can undo, each packet goes on the wire as the protocol
 * fields name the next header (the custom header's protocol field holds what
 * the field before it named, which now names it, 0xDC) and arrives as it was
 * sent, byte for byte: UDP and TCP (with options), for a port in the range
 * and another, with checksums, and the fragments of a datagram (only the first
 * gets the custom header).
 */
class CustomHeaderRoundTripTest : public TestCase
{
public:
  /**
   * \param layer the layer of the custom header
   * \param op its operator
   */
  CustomHeaderRoundTripTest (HeaderLayer layer, HeaderLayerOperator op)
      : TestCase ("CustomP2PNetDevice: a custom header on " + Placement (layer, op) +
                  " goes on the wire as the protocol fields say and comes off"),
        m_layer (layer),
        m_op (op)
  {
  }

private:
  void DoRun () override
  {
    CustomHeaderLink link (m_layer, m_op);
    for (const TestPacket &t : RoundTripPackets ())
      {
        std::vector<uint8_t> ip = SendOver (link, t);
        std::vector<uint8_t> expected = ExpectedFrame (m_layer, m_op, ip, t);
        NS_TEST_EXPECT_MSG_EQ ((link.m_wire == expected), true,
                               t.name << ": the frame on the wire (" << link.m_wire.size ()
                                      << " bytes, " << expected.size () << " expected)");
        NS_TEST_EXPECT_MSG_EQ (link.m_receivedCount, 1u, t.name << ": received");
        NS_TEST_EXPECT_MSG_EQ (link.m_protocol, 0x0800, t.name << ": protocol");
        NS_TEST_EXPECT_MSG_EQ ((link.m_received == ip), true,
                               t.name << ": not received as sent (" << link.m_received.size ()
                                      << " of " << ip.size () << " bytes)");
      }
    Simulator::Destroy ();
  }

  HeaderLayer m_layer;       //!< the layer of the custom header
  HeaderLayerOperator m_op;  //!< its operator
};

/**
 * \ingroup p4sim-tests
 * CustomP2PNetDevice: on layer 3 and 4 REPLACE, the custom header takes the
 * place of IPv4 or of UDP/TCP, which no device can restore: the frame goes on
 * the wire as the protocol fields say, and the receiving device drops it
 * (MacRxDrop); a packet without the custom header arrives as it was sent.
 */
class CustomHeaderReplaceTest : public TestCase
{
public:
  CustomHeaderReplaceTest ()
      : TestCase ("CustomP2PNetDevice: on layer 3 and 4 REPLACE the receiving device drops the "
                  "frames with the custom header")
  {
  }

private:
  void DoRun () override
  {
    for (HeaderLayer layer : {LAYER_3, LAYER_4})
      {
        CustomHeaderLink link (layer, REPLACE);
        for (const TestPacket &t : RoundTripPackets ())
          {
            std::vector<uint8_t> ip = SendOver (link, t);
            std::string name = Placement (layer, REPLACE) + ", " + t.name;
            NS_TEST_EXPECT_MSG_EQ ((link.m_wire == ExpectedFrame (layer, REPLACE, ip, t)), true,
                                   name << ": the frame on the wire");
            uint32_t drops = t.tagged ? 1 : 0;
            uint32_t received = t.tagged ? 0 : 1;
            NS_TEST_EXPECT_MSG_EQ (link.m_drops, drops, name << ": dropped frames");
            NS_TEST_EXPECT_MSG_EQ (link.m_receivedCount, received, name << ": received");
            if (!t.tagged)
              {
                NS_TEST_EXPECT_MSG_EQ ((link.m_received == ip), true,
                                       name << ": not received as sent");
              }
          }
        Simulator::Destroy ();
      }
  }
};

/**
 * \ingroup p4sim-tests
 * CustomP2PNetDevice: ICMP gets no custom header and arrives as it was sent,
 * on every layer and operator. The IP protocol of ICMP, 1, made the old
 * receive loop take it for the Ethernet header and never end.
 */
class CustomHeaderIcmpTest : public TestCase
{
public:
  CustomHeaderIcmpTest ()
      : TestCase ("CustomP2PNetDevice: ICMP passes every custom header placement unchanged")
  {
  }

private:
  void DoRun () override
  {
    TestPacket icmp{"ICMP", 1, 0, 64, false, 0, false, 0, false};
    for (HeaderLayer layer : {LAYER_2, LAYER_3, LAYER_4})
      {
        for (HeaderLayerOperator op : {ADD_BEFORE, REPLACE, ADD_AFTER})
          {
            CustomHeaderLink link (layer, op);
            std::vector<uint8_t> ip = SendOver (link, icmp);
            std::string name = Placement (layer, op);
            NS_TEST_EXPECT_MSG_EQ (link.m_receivedCount, 1u, name << ": received");
            NS_TEST_EXPECT_MSG_EQ ((link.m_received == ip), true, name << ": not received as sent");
            Simulator::Destroy ();
          }
      }
  }
};

/**
 * \ingroup p4sim-tests
 * CustomP2PNetDevice: SetWithCustomHeader (true) adds no custom header until
 * SetCustomHeader() sets one (it used to throw on the first packet for a port
 * in the range), SetWithCustomHeader (false) turns the custom header off, and
 * SetWithCustomHeader (true) turns the set one on again.
 */
class CustomHeaderSwitchTest : public TestCase
{
public:
  CustomHeaderSwitchTest ()
      : TestCase ("CustomP2PNetDevice: SetWithCustomHeader() adds no custom header until one is "
                  "set")
  {
  }

private:
  void DoRun () override
  {
    TestPacket t{
      "UDP for a port in the range", 17, IN_RANGE_PORT, 1000, false, 0, false, 0, true
    };
    TestPacket plain = t;
    plain.tagged = false;
    CustomHeaderLink link (LAYER_3, ADD_BEFORE, false);
    struct Step
    {
      std::string what;                                    //!< for the messages
      std::function<void (Ptr<CustomP2PNetDevice>)> apply; //!< done to both devices
      bool tagged;                                         //!< whether the packet gets the header
    };
    std::vector<Step> steps{
      { "SetWithCustomHeader (true) without a header", [] (Ptr<CustomP2PNetDevice>) {}, false },
      { "SetCustomHeader()", [] (Ptr<CustomP2PNetDevice> dev)
          { dev->SetCustomHeader (TunnelHeader (LAYER_3, ADD_BEFORE)); }, true },
      { "SetWithCustomHeader (false)",
        [] (Ptr<CustomP2PNetDevice> dev) { dev->SetWithCustomHeader (false); }, false },
      { "SetWithCustomHeader (true) again",
        [] (Ptr<CustomP2PNetDevice> dev) { dev->SetWithCustomHeader (true); }, true }
    };
    for (const Step &step : steps)
      {
        for (Ptr<CustomP2PNetDevice> dev : link.Devices ())
          {
            step.apply (dev);
          }
        std::vector<uint8_t> ip = SendOver (link, t);
        std::vector<uint8_t> expected
            = ExpectedFrame (LAYER_3, ADD_BEFORE, ip, step.tagged ? t : plain);
        NS_TEST_EXPECT_MSG_EQ ((link.m_wire == expected), true,
                               step.what << ": the frame on the wire (" << link.m_wire.size ()
                                         << " bytes, " << expected.size () << " expected)");
        NS_TEST_EXPECT_MSG_EQ (link.m_receivedCount, 1u, step.what << ": received");
        NS_TEST_EXPECT_MSG_EQ (link.m_protocol, 0x0800, step.what << ": protocol");
        NS_TEST_EXPECT_MSG_EQ ((link.m_received == ip), true,
                               step.what << ": not received as sent");
      }
    Simulator::Destroy ();
  }
};

/**
 * \ingroup p4sim-tests
 * CustomP2PNetDevice::CheckCustomHeader(): a header needs a field, a layer of
 * 2, 3 or 4, and, where it holds a protocol number, a protocol field wide
 * enough for it (12 bits for the EtherType 0x0800, 8 for an IP protocol).
 * CustomHeader::SetProtocolNumber() writes the field that
 * SetProtocolFieldNumber() chose.
 */
class CustomHeaderCheckTest : public TestCase
{
public:
  CustomHeaderCheckTest ()
      : TestCase ("CustomP2PNetDevice: a custom header needs a protocol field wide enough")
  {
  }

private:
  /// \return a header with a protocol field of protocolWidth bits (field 0) and a 16-bit field
  static CustomHeader Header (HeaderLayer layer, HeaderLayerOperator op, uint32_t protocolWidth)
  {
    CustomHeader header;
    header.SetLayer (layer);
    header.SetOperator (op);
    header.AddField ("proto", protocolWidth);
    header.AddField ("id", 16);
    return header;
  }

  void DoRun () override
  {
    CustomHeader empty;
    NS_TEST_EXPECT_MSG_NE (CustomP2PNetDevice::CheckCustomHeader (empty), "", "no field");
    NS_TEST_EXPECT_MSG_NE (CustomP2PNetDevice::CheckCustomHeader (Header (LAYER_5, ADD_BEFORE, 16)),
                           "", "layer 5");
    struct Case
    {
      HeaderLayer layer;
      HeaderLayerOperator op;
      uint32_t width;
      bool ok;
    };
    for (const Case &c : std::vector<Case>{
             {LAYER_2, ADD_AFTER, 16, true},  {LAYER_2, ADD_AFTER, 12, true},
             {LAYER_2, ADD_AFTER, 11, false}, {LAYER_2, REPLACE, 8, false},
             {LAYER_3, ADD_BEFORE, 8, false}, {LAYER_3, ADD_AFTER, 8, true},
             {LAYER_3, ADD_AFTER, 7, false},  {LAYER_3, REPLACE, 7, false},
             {LAYER_4, ADD_BEFORE, 7, false}, {LAYER_2, ADD_BEFORE, 1, true},
             {LAYER_4, ADD_AFTER, 1, true},   {LAYER_4, REPLACE, 1, true},
         })
      {
        std::string problem = CustomP2PNetDevice::CheckCustomHeader (Header (c.layer, c.op, c.width));
        NS_TEST_EXPECT_MSG_EQ (problem.empty (), c.ok,
                               Placement (c.layer, c.op) << ", a " << c.width
                                                         << "-bit protocol field: '" << problem
                                                         << "'");
      }

    // The protocol field is the one SetProtocolFieldNumber() chose
    CustomHeader second = Header (LAYER_3, ADD_AFTER, 4);
    second.SetProtocolFieldNumber (1);
    NS_TEST_EXPECT_MSG_EQ (CustomP2PNetDevice::CheckCustomHeader (second), "", "16-bit field 1");
    second.SetProtocolNumber (0x0800);
    NS_TEST_EXPECT_MSG_EQ (second.GetField ("id"), 0x0800, "SetProtocolNumber() wrote field 1");
    NS_TEST_EXPECT_MSG_EQ (second.GetProtocolNumber (), 0x0800, "GetProtocolNumber()");
    NS_TEST_EXPECT_MSG_EQ (second.GetField ("proto"), 0, "field 0 unchanged");

    // An index chosen before the fields were added, which they do not reach
    CustomHeader none;
    none.SetLayer (LAYER_3);
    none.SetOperator (ADD_BEFORE);
    none.SetProtocolFieldNumber (5);
    none.AddField ("proto", 16);
    NS_TEST_EXPECT_MSG_NE (CustomP2PNetDevice::CheckCustomHeader (none), "", "no field 5");

    // An index chosen after the fields were added, which they do not reach: it
    // is kept (it used to leave the index at 0, so that field 0 got the
    // protocol number)
    CustomHeader late = Header (LAYER_3, ADD_AFTER, 16);
    late.SetProtocolFieldNumber (5);
    NS_TEST_EXPECT_MSG_NE (CustomP2PNetDevice::CheckCustomHeader (late), "",
                           "no field 5, chosen after the fields");
    bool refused = false;
    try
      {
        late.SetProtocolNumber (0x0800);
      }
    catch (const std::out_of_range &)
      {
        refused = true;
      }
    NS_TEST_EXPECT_MSG_EQ (refused, true, "SetProtocolNumber() without field 5");
    NS_TEST_EXPECT_MSG_EQ (late.GetField ("proto"), 0, "field 0 unchanged");
  }
};

/**
 * \brief TestSuite for PointToPoint module
 */
class PointToPointTestSuite : public TestSuite
{
public:
  /**
   * \brief Constructor
   */
  PointToPointTestSuite ();
};

PointToPointTestSuite::PointToPointTestSuite () : TestSuite ("p4-p2p-channel", TestSuite::Type::UNIT)
{
  AddTestCase (new PointToPointTest, P4SIM_TEST_QUICK);
  AddTestCase (new PointToPointExactRateTest, P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderFieldTest, P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderCheckTest, P4SIM_TEST_QUICK);
  for (HeaderLayerOperator op : {ADD_BEFORE, REPLACE, ADD_AFTER})
    {
      AddTestCase (new CustomHeaderRoundTripTest (LAYER_2, op), P4SIM_TEST_QUICK);
    }
  AddTestCase (new CustomHeaderRoundTripTest (LAYER_3, ADD_BEFORE), P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderRoundTripTest (LAYER_3, ADD_AFTER), P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderRoundTripTest (LAYER_4, ADD_BEFORE), P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderRoundTripTest (LAYER_4, ADD_AFTER), P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderReplaceTest, P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderIcmpTest, P4SIM_TEST_QUICK);
  AddTestCase (new CustomHeaderSwitchTest, P4SIM_TEST_QUICK);
}

static PointToPointTestSuite g_pointToPointTestSuite; //!< The testsuite
