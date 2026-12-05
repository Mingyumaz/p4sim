/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

/**
 * In-band network telemetry: INT-MD over UDP, with the headers of the INT
 * specification 2.1 (examples/p4src/int/int.p4 explains the program).
 *
 *    h1 ── 0 s1 1 ──────── 1 s2 2 ──────── 2 s3 0 ── h2
 *                            0               1
 *                            │               │
 *                            h3          collector
 *
 * The numbers are the ports. The link from s2 to s3 has 10 Mbps, the others
 * 100 Mbps; every switch has a PipelineDelay of 1 us. h1 sends a UDP packet to
 * h2 every 20 ms. s1, the INT source, adds the INT headers to them; s1, s2 and s3
 * add their metadata; s3, the INT sink, removes the headers and sends a report
 * of each packet to the collector. From 2 to 2.5 s, h3 sends 12 Mbps of UDP to
 * h2, so the queue of s2 to s3 grows.
 *
 * The program checks that h2 receives each packet as h1 sent it, and that the
 * reports show the path, the hop latency of an idle switch (its PipelineDelay),
 * and the queue of s2 while the congestion lasts, and only then.
 */

#include "example-check.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/format-utils.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/p4-helper.h"
#include "ns3/p4-switch-net-device.h"
#include "ns3/switched-ethernet-channel.h"
#include "ns3/switched-ethernet-helper.h"

#include <iomanip>
#include <string>
#include <vector>

using namespace ns3;
using namespace p4sim_example;

namespace
{

const uint16_t ETHERTYPE_IPV4 = 0x0800;      ///< Ipv4L3Protocol::PROT_NUMBER, deprecated in ns-3.49
const uint16_t PORT = 5000;                  ///< UDP port of h2 for h1's packets
const uint16_t REPORT_PORT = 32766;          ///< UDP port of the collector
const Time INTERVAL = MilliSeconds(20);      ///< between two packets of h1
const uint32_t N_PACKETS = 150;              ///< packets of h1, from 1 s on
const uint32_t PAYLOAD = 200;                ///< bytes of UDP data in each of them
const uint8_t TOS = 0x28;                    ///< h1's IPv4 TOS: DSCP 10 (AF11)
const Time CONGESTION_START = Seconds(2);    ///< h3 starts sending to h2
const Time CONGESTION_STOP = Seconds(2.5);   ///< and stops
const Time PIPELINE_DELAY = MicroSeconds(1); ///< of every switch
const uint8_t INT_DSCP = 0x17;               ///< int.p4
const uint8_t MAX_HOPS = 8;                  ///< Remaining Hop Count at s1 (flowtable_0.txt)

/// The metadata of one hop in a report
struct Hop
{
    uint32_t switchId;
    uint16_t ingressPort;
    uint16_t egressPort;
    uint32_t hopLatency; ///< ns
    uint8_t queueId;
    uint32_t queueOccupancy; ///< packets
};

/// A report at the collector: what it says about the packet, and its hops, the newest first
struct Report
{
    Time time;
    bool headersFit;      ///< IPv4 and UDP lengths, shim and INT-MD header as int.p4 writes them
    uint8_t originalDscp; ///< in the shim
    uint8_t remainingHops;
    bool e;
    std::vector<Hop> hops;
};

std::vector<Report> g_reports;
uint32_t g_arrivals = 0; ///< packets of h1 at h2
uint32_t g_asSent = 0;   ///< of them, those exactly as h1 sent them

/// The big-endian number of \p n bytes at \p b
uint32_t
Read(const uint8_t* b, uint32_t n)
{
    uint32_t value = 0;
    for (uint32_t i = 0; i < n; i++)
    {
        value = value << 8 | b[i];
    }
    return value;
}

/// Whether the IPv4 header at \p b has a correct checksum
bool
Ipv4ChecksumOk(const uint8_t* b)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 20; i += 2)
    {
        sum += Read(b + i, 2);
    }
    sum = (sum & 0xffff) + (sum >> 16);
    sum = (sum & 0xffff) + (sum >> 16);
    return sum == 0xffff;
}

/// The data of h1's packet \p seq: its number, then a pattern
std::vector<uint8_t>
Payload(uint32_t seq)
{
    std::vector<uint8_t> data(PAYLOAD);
    for (uint32_t i = 0; i < PAYLOAD; i++)
    {
        data[i] = i < 4 ? (seq >> (24 - 8 * i)) & 0xff : (seq + i) & 0xff;
    }
    return data;
}

/// h1 sends its packet \p seq
void
Send(Ptr<Socket> socket, uint32_t seq)
{
    std::vector<uint8_t> data = Payload(seq);
    socket->Send(Create<Packet>(data.data(), data.size()));
}

/// An IPv4 packet reached h2's device: is it a packet of h1 as h1 sent it?
void
ReceiveAtH2(Ptr<NetDevice>,
            Ptr<const Packet> packet,
            uint16_t,
            const Address&,
            const Address&,
            NetDevice::PacketType)
{
    std::vector<uint8_t> b(packet->GetSize());
    packet->CopyData(b.data(), b.size());
    if (b.size() < 32 || b[9] != 17 || Read(&b[22], 2) != PORT)
    {
        return; // not h1's
    }
    uint32_t seq = Read(&b[28], 4);
    std::vector<uint8_t> expected = Payload(seq);
    bool asSent = b.size() == 28 + PAYLOAD && b[0] == 0x45 && b[1] == TOS &&
                  Read(&b[2], 2) == 28 + PAYLOAD && Ipv4ChecksumOk(b.data()) &&
                  Read(&b[24], 2) == 8 + PAYLOAD && Read(&b[26], 2) == 0 &&
                  std::equal(expected.begin(), expected.end(), b.begin() + 28);
    g_arrivals++;
    g_asSent += asSent;
}

/// A report reached the collector: Ethernet, IPv4, UDP, shim, INT-MD header and
/// stack of h1's packet, as it reached the sink, with the sink's metadata
void
ReceiveReport(Ptr<Socket> socket)
{
    while (Ptr<Packet> packet = socket->Recv())
    {
        std::vector<uint8_t> b(packet->GetSize());
        packet->CopyData(b.data(), b.size());
        const uint32_t ip = 14, udp = 34, shim = 42, md = 46, stack = 58;
        if (b.size() < stack)
        {
            g_reports.push_back({Simulator::Now(), false, 0, 0, false, {}});
            continue;
        }
        uint32_t len = b[shim + 1]; // words of INT-MD header and stack
        uint32_t nHops = (len - 3) / 4;
        Report r;
        r.time = Simulator::Now();
        r.originalDscp = b[shim + 3] >> 2;
        r.remainingHops = b[md + 3];
        r.e = (b[md] >> 2) & 1;
        // The INT headers add 4 + 4 * len bytes to the lengths of h1's packet
        uint32_t intBytes = 4 + 4 * len;
        r.headersFit = b.size() == stack + 16 * nHops && len == 3 + 4 * nHops &&
                       (b[ip + 1] >> 2) == INT_DSCP &&
                       Read(&b[ip + 2], 2) == 28 + PAYLOAD + intBytes &&
                       Read(&b[udp + 4], 2) == 8 + PAYLOAD + intBytes && b[shim] == 0x10 &&
                       b[md] >> 4 == 2 && (b[md + 2] & 0x1f) == 4 && Read(&b[md + 4], 2) == 0xf000;
        for (uint32_t i = 0; i < nHops && stack + 16 * (i + 1) <= b.size(); i++)
        {
            const uint8_t* h = &b[stack + 16 * i];
            r.hops.push_back({Read(h, 4),
                              static_cast<uint16_t>(Read(h + 4, 2)),
                              static_cast<uint16_t>(Read(h + 6, 2)),
                              Read(h + 8, 4),
                              h[12],
                              Read(h + 13, 3)});
        }
        g_reports.push_back(r);
    }
}

/// The hop of switch \p id in \p report, or nullptr
const Hop*
FindHop(const Report& report, uint32_t id)
{
    for (const Hop& hop : report.hops)
    {
        if (hop.switchId == id)
        {
            return &hop;
        }
    }
    return nullptr;
}

} // namespace

int
main(int argc, char* argv[])
{
    std::string dir = GetP4ExamplePath() + "/int";
    std::string json = dir + "/int.json";
    bool pcap = false;
    CommandLine cmd(__FILE__);
    cmd.AddValue("json", "The compiled P4 program", json);
    cmd.AddValue("pcap", "Write a pcap file per host (p4-int-<node>-0.pcap)", pcap);
    cmd.Parse(argc, argv);

    // The switches s1, s2, s3 run int.p4 with the flow tables flowtable_<0|1|2>.txt
    P4Helper p4;
    p4.SetDeviceAttribute("JsonPath", StringValue(json));
    p4.SetDeviceAttribute("PipelineDelay", TimeValue(PIPELINE_DELAY));
    std::vector<Ptr<P4SwitchNetDevice>> switches;
    for (uint32_t s = 0; s < 3; s++)
    {
        p4.SetDeviceAttribute("FlowTablePath",
                              StringValue(dir + "/flowtable_" + std::to_string(s) + ".txt"));
        switches.push_back(DynamicCast<P4SwitchNetDevice>(p4.Install(CreateObject<Node>()).Get(0)));
    }

    // The hosts h1, h2, h3 and the collector. Ports are numbered in the order in
    // which they are connected: the hosts first, then the links
    struct Host
    {
        uint32_t sw; ///< index of its switch
        const char* address;
        const char* mac;
    };

    enum
    {
        H1,
        H2,
        H3,
        COLLECTOR
    };

    const std::vector<Host> hosts = {{0, "10.0.1.1", "08:00:00:00:01:01"},
                                     {2, "10.0.3.2", "08:00:00:00:03:02"},
                                     {1, "10.0.2.3", "08:00:00:00:02:03"},
                                     {2, "10.0.3.100", "08:00:00:00:03:64"}};
    NodeContainer nodes;
    nodes.Create(hosts.size());
    NetDeviceContainer devices;
    SwitchedEthernetHelper eth;
    eth.SetChannelAttribute("DataRate", StringValue("100Mbps"));
    eth.SetChannelAttribute("Delay", StringValue("10us"));
    for (uint32_t h = 0; h < hosts.size(); h++)
    {
        devices.Add(eth.ConnectHost(switches[hosts[h].sw], nodes.Get(h)).Get(0));
    }
    auto link = [](Ptr<P4SwitchNetDevice> a, Ptr<P4SwitchNetDevice> b, const std::string& rate) {
        Ptr<SwitchedEthernetChannel> channel = CreateObject<SwitchedEthernetChannel>();
        channel->SetAttribute("DataRate", StringValue(rate));
        channel->SetAttribute("Delay", StringValue("10us"));
        a->Attach(channel);
        b->Attach(channel);
    };
    link(switches[0], switches[1], "100Mbps"); // s1 port 1, s2 port 1
    link(switches[1], switches[2], "10Mbps");  // s2 port 2, s3 port 2

    // Addresses. A host sends every IPv4 packet to the MAC address of its switch,
    // 08:00:00:00:0<switch>:00, which forwards it by its IPv4 address
    InternetStackHelper internet;
    internet.Install(nodes);
    std::vector<Ipv4Address> addresses;
    std::vector<uint32_t> interfaces;
    for (uint32_t h = 0; h < hosts.size(); h++)
    {
        devices.Get(h)->SetAddress(Mac48Address(hosts[h].mac));
        addresses.emplace_back(hosts[h].address);
        Ptr<Ipv4> ipv4 = nodes.Get(h)->GetObject<Ipv4>();
        interfaces.push_back(ipv4->AddInterface(devices.Get(h)));
        ipv4->AddAddress(interfaces[h], Ipv4InterfaceAddress(addresses[h], Ipv4Mask("255.0.0.0")));
        ipv4->SetUp(interfaces[h]);
    }
    for (uint32_t h = 0; h < hosts.size(); h++)
    {
        Mac48Address gateway(("08:00:00:00:0" + std::to_string(hosts[h].sw + 1) + ":00").c_str());
        Ptr<ArpCache> arp =
            nodes.Get(h)->GetObject<Ipv4L3Protocol>()->GetInterface(interfaces[h])->GetArpCache();
        for (uint32_t o = 0; o < hosts.size(); o++)
        {
            if (o != h)
            {
                ArpCache::Entry* entry = arp->Add(addresses[o]);
                entry->SetMacAddress(gateway);
                entry->MarkPermanent();
            }
        }
    }

    // h1 -> h2: the watched flow
    PacketSinkHelper sink("ns3::UdpSocketFactory", InetSocketAddress(addresses[H2], PORT));
    sink.Install(nodes.Get(H2));
    Ptr<Socket> h1 = Socket::CreateSocket(nodes.Get(H1), UdpSocketFactory::GetTypeId());
    h1->Connect(InetSocketAddress(addresses[H2], PORT));
    h1->SetIpTos(TOS); // after Connect(), which in ns-3.39 sets the TOS of the address (0)
    for (uint32_t i = 0; i < N_PACKETS; i++)
    {
        Simulator::Schedule(Seconds(1) + i * INTERVAL, &Send, h1, i);
    }
    nodes.Get(H2)->RegisterProtocolHandler(MakeCallback(&ReceiveAtH2),
                                           ETHERTYPE_IPV4,
                                           devices.Get(H2));

    // h3 -> h2: the congestion, 12 Mbps into the 10 Mbps of s2 to s3
    InetSocketAddress h2(addresses[H2], 5001);
    sink.SetAttribute("Local", AddressValue(h2));
    sink.Install(nodes.Get(H2));
    OnOffHelper onoff("ns3::UdpSocketFactory", h2);
    onoff.SetConstantRate(DataRate("12Mbps"), 1470);
    ApplicationContainer congestion = onoff.Install(nodes.Get(H3));
    congestion.Start(CONGESTION_START);
    congestion.Stop(CONGESTION_STOP);

    // The collector
    Ptr<Socket> collector =
        Socket::CreateSocket(nodes.Get(COLLECTOR), UdpSocketFactory::GetTypeId());
    collector->Bind(InetSocketAddress(Ipv4Address::GetAny(), REPORT_PORT));
    collector->SetRecvCallback(MakeCallback(&ReceiveReport));

    if (pcap)
    {
        eth.EnablePcap("p4-int", devices, true);
    }

    Simulator::Stop(Seconds(5));
    Simulator::Run();
    Simulator::Destroy();

    // The reports, every tenth, in the order of the path
    std::cout << "Reports at the collector (every 10th): hop latency (us) and queue (packets)\n"
              << "  report (s)        s1             s2             s3\n"
              << std::fixed << std::setprecision(3);
    bool path = true;    // every report has the hops s3, s2, s1, with their ports
    bool headers = true; // and the headers as int.p4 writes them
    uint32_t idle = 0;   // reports in which every hop took just its PipelineDelay
    uint32_t maxQueueS2 = 0;
    uint32_t maxLatencyS2 = 0; // ns
    uint32_t lastIdle = 0;     // of the last 10 reports, after the congestion
    const uint32_t delay = PIPELINE_DELAY.GetNanoSeconds();
    for (size_t i = 0; i < g_reports.size(); i++)
    {
        const Report& r = g_reports[i];
        const Hop* s1 = FindHop(r, 1);
        const Hop* s2 = FindHop(r, 2);
        const Hop* s3 = FindHop(r, 3);
        bool hopsOk = r.hops.size() == 3 && r.hops[0].switchId == 3 && r.hops[1].switchId == 2 &&
                      r.hops[2].switchId == 1 && s1->ingressPort == 0 && s1->egressPort == 1 &&
                      s2->ingressPort == 1 && s2->egressPort == 2 && s3->ingressPort == 2 &&
                      s3->egressPort == 0;
        path = path && hopsOk;
        headers = headers && r.headersFit && r.originalDscp == (TOS >> 2) &&
                  r.remainingHops == MAX_HOPS - 3 && !r.e;
        if (!hopsOk)
        {
            continue;
        }
        bool allIdle = s1->hopLatency == delay && s2->hopLatency == delay &&
                       s3->hopLatency == delay && s2->queueOccupancy == 0;
        idle += (r.time < CONGESTION_START && allIdle);
        lastIdle += (i + 10 >= g_reports.size() && allIdle);
        maxQueueS2 = std::max(maxQueueS2, s2->queueOccupancy);
        maxLatencyS2 = std::max(maxLatencyS2, s2->hopLatency);
        if (i % 10 == 0)
        {
            std::cout << "  " << std::setw(10) << r.time.GetSeconds();
            for (const Hop* hop : {s1, s2, s3})
            {
                std::cout << "  " << std::setw(9) << hop->hopLatency / 1000.0 << " " << std::setw(3)
                          << hop->queueOccupancy;
            }
            std::cout << "\n";
        }
    }
    int failed = Check(g_arrivals == N_PACKETS && g_asSent == N_PACKETS,
                       std::to_string(g_asSent) + " of " + std::to_string(N_PACKETS) +
                           " packets of h1 reached h2 as h1 sent them, without INT headers");
    failed |= Check(g_reports.size() == N_PACKETS,
                    "the collector received " + std::to_string(g_reports.size()) + " reports");
    failed |= Check(path, "every report shows the path s1 -> s2 -> s3 with its ports");
    failed |= Check(headers,
                    "every report has the INT headers of int.p4: lengths, DSCP 0x17 with the "
                    "original DSCP in the shim, Remaining Hop Count 5");
    failed |= Check(idle == 50,
                    std::to_string(idle) + " of the 50 packets before the congestion found every "
                                           "switch idle: hop latency 1 us (PipelineDelay)");
    failed |= Check(maxQueueS2 >= 50 && maxLatencyS2 >= 50000000,
                    "during the congestion, the queue of s2 grew to " + std::to_string(maxQueueS2) +
                        " packets and its hop latency to " +
                        std::to_string(maxLatencyS2 / 1000000) + " ms");
    failed |=
        Check(lastIdle == 10,
              std::to_string(lastIdle) + " of the last 10 packets found every switch idle again");
    return failed;
}
