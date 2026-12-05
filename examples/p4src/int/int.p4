// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 TU Dresden. Author: Mingyu Ma <mingyu.ma@tu-dresden.de>

// In-band network telemetry (INT-MD, "eMbed data") over UDP, with the headers of
// the INT dataplane specification 2.1 (p4lang/p4-applications). Every switch runs
// this program; its flow table gives it its role:
//
// - Source (table int_watchlist): a UDP packet of a watched flow gets the INT
//   headers behind its UDP header: the 4-byte shim and the 12-byte INT-MD header,
//   which asks each hop for the instructions 0xF000 (bits 0 to 3): switch ID,
//   ingress and egress port, hop latency, queue ID and queue occupancy, 16 bytes
//   per hop. The IPv4 DSCP becomes INT_DSCP, which marks the INT headers; the shim
//   keeps the original DSCP.
// - Every switch on the way, the source and the sink included, puts its metadata
//   in front of the stack, so that the newest hop comes first, and counts down
//   Remaining Hop Count; at 0 it adds nothing and sets the E bit. The hop latency
//   is the time from the ingress to the egress of the switch in nanoseconds
//   (PipelineDelay and the wait in the queue), the queue occupancy the number of
//   packets that stayed in the queue (deq_qdepth).
// - Sink (table int_sink_ports): at a port to a host, the packet loses the INT
//   headers and gets its DSCP back, so that the host receives it as it was sent.
//   An ingress clone of the packet becomes the report: the packet as it reached
//   the sink, with the sink's metadata, cut after the stack, in a UDP datagram to
//   the collector (table int_report). The clone leaves through the port of the
//   collector, so the sink's hop latency and queue are those of that port; its
//   egress port is that of the host.
//
// The program reads only the INT headers that its own source writes. The hosts
// send UDP without a checksum (ns-3's default); with one, each hop would have to
// update it. Packets with IPv4 options get no INT.

#include <core.p4>
#include <v1model.p4>

#define MAX_HOPS 8

const bit<16> TYPE_IPV4 = 0x0800;
const bit<8> PROTO_UDP = 17;
const bit<6> INT_DSCP = 0x17;        // marks INT; the operator chooses the value
const bit<16> INT_INSTRUCTIONS = 0xF000;
const bit<5> INT_HOP_WORDS = 4;      // 16 bytes of metadata per hop
const bit<32> INSTANCE_NORMAL = 0;
const bit<32> INSTANCE_INGRESS_CLONE = 1;

typedef bit<9> egressSpec_t;
typedef bit<48> macAddr_t;
typedef bit<32> ip4Addr_t;

header ethernet_t {
    macAddr_t dstAddr;
    macAddr_t srcAddr;
    bit<16> etherType;
}

header ipv4_t {
    bit<4> version;
    bit<4> ihl;
    bit<6> dscp;
    bit<2> ecn;
    bit<16> totalLen;
    bit<16> identification;
    bit<3> flags;
    bit<13> fragOffset;
    bit<8> ttl;
    bit<8> protocol;
    bit<16> hdrChecksum;
    ip4Addr_t srcAddr;
    ip4Addr_t dstAddr;
}

header udp_t {
    bit<16> srcPort;
    bit<16> dstPort;
    bit<16> length_;
    bit<16> checksum;
}

// INT shim header for UDP
header int_shim_t {
    bit<4> type;     // 1: INT-MD
    bit<2> npt;      // 0: INT marked by the DSCP
    bit<2> rsvd;
    bit<8> len;      // INT-MD header and stack, in 4-byte words
    bit<8> rsvd2;
    bit<6> dscp;     // the original DSCP
    bit<2> rsvd3;
}

// INT-MD metadata header
header int_md_t {
    bit<4> ver;      // 2
    bit<1> d;        // the sink drops the packet
    bit<1> e;        // a hop found Remaining Hop Count at 0
    bit<1> m;        // a hop found the MTU too small
    bit<12> rsvd;
    bit<5> hopMl;    // words of metadata per hop
    bit<8> remainingHopCnt;
    bit<16> instructions;
    bit<16> domainId;
    bit<16> dsInstructions;
    bit<16> dsFlags;
}

// The metadata of one hop for the instructions 0xF000
header int_hop_t {
    bit<32> switchId;
    bit<16> ingressPort;
    bit<16> egressPort;
    bit<32> hopLatency;
    bit<8> queueId;
    bit<24> queueOccupancy;
}

struct headers_t {
    ethernet_t reportEthernet;
    ipv4_t reportIpv4;
    udp_t reportUdp;
    ethernet_t ethernet;
    ipv4_t ipv4;
    udp_t udp;
    int_shim_t intShim;
    int_md_t intMd;
    int_hop_t intHop;                 // this switch's metadata
    int_hop_t[MAX_HOPS] intStack;     // the metadata of the switches before
}

struct metadata_t {
    bit<8> intWords;                  // parser: words of the stack still to read
    bit<1> intSource;
    bit<8> intMaxHops;
    bit<1> intSink;
    bit<32> switchId;
    // The report clone keeps these (field list 1)
    @field_list(1)
    bit<9> ingressPort;
    @field_list(1)
    bit<9> egressPort;
    @field_list(1)
    bit<48> ingressTimestamp;
}

parser MyParser(packet_in packet, out headers_t hdr, inout metadata_t meta,
                inout standard_metadata_t smeta) {
    state start {
        packet.extract(hdr.ethernet);
        transition select(hdr.ethernet.etherType) {
            TYPE_IPV4: parse_ipv4;
            default: accept;
        }
    }

    state parse_ipv4 {
        packet.extract(hdr.ipv4);
        transition select(hdr.ipv4.ihl, hdr.ipv4.protocol) {
            (5, PROTO_UDP): parse_udp;
            default: accept;
        }
    }

    state parse_udp {
        packet.extract(hdr.udp);
        transition select(hdr.ipv4.dscp) {
            INT_DSCP: parse_int;
            default: accept;
        }
    }

    state parse_int {
        packet.extract(hdr.intShim);
        packet.extract(hdr.intMd);
        meta.intWords = hdr.intShim.len - 3; // the stack
        transition select(meta.intWords) {
            0: accept;
            default: parse_int_hop;
        }
    }

    state parse_int_hop {
        packet.extract(hdr.intStack.next);
        meta.intWords = meta.intWords - (bit<8>) INT_HOP_WORDS;
        transition select(meta.intWords) {
            0: accept;
            default: parse_int_hop;
        }
    }
}

control MyVerifyChecksum(inout headers_t hdr, inout metadata_t meta) {
    apply { }
}

control MyIngress(inout headers_t hdr, inout metadata_t meta,
                  inout standard_metadata_t smeta) {
    action drop() {
        mark_to_drop(smeta);
    }

    action ipv4_forward(macAddr_t dstAddr, egressSpec_t port) {
        smeta.egress_spec = port;
        hdr.ethernet.srcAddr = hdr.ethernet.dstAddr;
        hdr.ethernet.dstAddr = dstAddr;
        hdr.ipv4.ttl = hdr.ipv4.ttl - 1;
    }

    table ipv4_lpm {
        key = {
            hdr.ipv4.dstAddr: lpm;
        }
        actions = {
            ipv4_forward;
            drop;
        }
        size = 64;
        default_action = drop();
    }

    // INT source: the flows to watch, by the port of their sender
    action int_source(bit<8> maxHops) {
        meta.intSource = 1;
        meta.intMaxHops = maxHops;
    }

    table int_watchlist {
        key = {
            smeta.ingress_port: exact;
            hdr.ipv4.srcAddr: exact;
            hdr.ipv4.dstAddr: exact;
            hdr.udp.dstPort: exact;
        }
        actions = {
            int_source;
            NoAction;
        }
        size = 64;
        default_action = NoAction();
    }

    // INT sink: the ports to hosts. The egress removes the INT headers; the
    // clone, for the mirroring session of the collector, becomes the report
    action int_sink(bit<32> reportSession) {
        meta.intSink = 1;
        clone_preserving_field_list(CloneType.I2E, reportSession, 1);
    }

    table int_sink_ports {
        key = {
            smeta.egress_spec: exact;
        }
        actions = {
            int_sink;
            NoAction;
        }
        size = 64;
        default_action = NoAction();
    }

    apply {
        if (hdr.ipv4.isValid()) {
            ipv4_lpm.apply();
            meta.ingressPort = smeta.ingress_port;
            meta.egressPort = smeta.egress_spec;
            meta.ingressTimestamp = smeta.ingress_global_timestamp;
            if (hdr.intShim.isValid()) {
                int_sink_ports.apply();
            } else if (hdr.udp.isValid()) {
                int_watchlist.apply();
            }
        }
    }
}

control MyEgress(inout headers_t hdr, inout metadata_t meta,
                 inout standard_metadata_t smeta) {
    action set_switch_id(bit<32> switchId) {
        meta.switchId = switchId;
    }

    table int_switch_id {
        actions = {
            set_switch_id;
        }
        default_action = set_switch_id(0);
    }

    // The source: the shim and the INT-MD header, with an empty stack
    action add_int_headers() {
        hdr.intShim.setValid();
        hdr.intShim.type = 1;
        hdr.intShim.npt = 0;
        hdr.intShim.rsvd = 0;
        hdr.intShim.len = 3;
        hdr.intShim.rsvd2 = 0;
        hdr.intShim.dscp = hdr.ipv4.dscp;
        hdr.intShim.rsvd3 = 0;
        hdr.intMd.setValid();
        hdr.intMd.ver = 2;
        hdr.intMd.d = 0;
        hdr.intMd.e = 0;
        hdr.intMd.m = 0;
        hdr.intMd.rsvd = 0;
        hdr.intMd.hopMl = INT_HOP_WORDS;
        hdr.intMd.remainingHopCnt = meta.intMaxHops;
        hdr.intMd.instructions = INT_INSTRUCTIONS;
        hdr.intMd.domainId = 0;
        hdr.intMd.dsInstructions = 0;
        hdr.intMd.dsFlags = 0;
        hdr.ipv4.dscp = INT_DSCP;
        hdr.ipv4.totalLen = hdr.ipv4.totalLen + 16;
        hdr.udp.length_ = hdr.udp.length_ + 16;
    }

    // Every hop: its metadata in front of the stack
    action add_int_hop() {
        hdr.intHop.setValid();
        hdr.intHop.switchId = meta.switchId;
        hdr.intHop.ingressPort = (bit<16>) meta.ingressPort;
        hdr.intHop.egressPort = (bit<16>) meta.egressPort;
        hdr.intHop.hopLatency = (bit<32>) (smeta.egress_global_timestamp - meta.ingressTimestamp);
        // v1model.p4 has no qid; with strict priority the queue is the priority
        hdr.intHop.queueId = (bit<8>) smeta.priority;
        hdr.intHop.queueOccupancy = (bit<24>) smeta.deq_qdepth;
        hdr.intMd.remainingHopCnt = hdr.intMd.remainingHopCnt - 1;
        hdr.intShim.len = hdr.intShim.len + (bit<8>) INT_HOP_WORDS;
        hdr.ipv4.totalLen = hdr.ipv4.totalLen + 16;
        hdr.udp.length_ = hdr.udp.length_ + 16;
    }

    // The sink: the packet as its sender sent it
    action remove_int_headers() {
        bit<16> intBytes = ((bit<16>) hdr.intShim.len + 1) << 2; // with the shim
        hdr.ipv4.dscp = hdr.intShim.dscp;
        hdr.ipv4.totalLen = hdr.ipv4.totalLen - intBytes;
        hdr.udp.length_ = hdr.udp.length_ - intBytes;
        hdr.intShim.setInvalid();
        hdr.intMd.setInvalid();
        hdr.intStack.pop_front(MAX_HOPS);
    }

    // The report: the clone up to the end of the stack, in a UDP datagram
    action send_int_report(macAddr_t srcMac, macAddr_t dstMac, ip4Addr_t srcAddr,
                           ip4Addr_t dstAddr, bit<16> dstPort) {
        // Ethernet, IPv4, UDP, shim, INT-MD header and stack of the clone
        bit<16> inner = 14 + 20 + 8 + 4 + ((bit<16>) hdr.intShim.len << 2);
        hdr.reportEthernet.setValid();
        hdr.reportEthernet.dstAddr = dstMac;
        hdr.reportEthernet.srcAddr = srcMac;
        hdr.reportEthernet.etherType = TYPE_IPV4;
        hdr.reportIpv4.setValid();
        hdr.reportIpv4.version = 4;
        hdr.reportIpv4.ihl = 5;
        hdr.reportIpv4.dscp = 0;
        hdr.reportIpv4.ecn = 0;
        hdr.reportIpv4.totalLen = 20 + 8 + inner;
        hdr.reportIpv4.identification = 0;
        hdr.reportIpv4.flags = 0;
        hdr.reportIpv4.fragOffset = 0;
        hdr.reportIpv4.ttl = 64;
        hdr.reportIpv4.protocol = PROTO_UDP;
        hdr.reportIpv4.hdrChecksum = 0;
        hdr.reportIpv4.srcAddr = srcAddr;
        hdr.reportIpv4.dstAddr = dstAddr;
        hdr.reportUdp.setValid();
        hdr.reportUdp.srcPort = dstPort;
        hdr.reportUdp.dstPort = dstPort;
        hdr.reportUdp.length_ = 8 + inner;
        hdr.reportUdp.checksum = 0;
        truncate((bit<32>) (14 + 20 + 8 + inner));
    }

    table int_report {
        actions = {
            send_int_report;
            NoAction;
        }
        default_action = NoAction();
    }

    apply {
        if (smeta.instance_type == INSTANCE_NORMAL && meta.intSink == 1) {
            remove_int_headers();
        } else if (hdr.ipv4.isValid()) {
            int_switch_id.apply();
            if (smeta.instance_type == INSTANCE_NORMAL && meta.intSource == 1) {
                add_int_headers();
            }
            if (hdr.intMd.isValid() && hdr.intMd.instructions == INT_INSTRUCTIONS &&
                hdr.intMd.hopMl == INT_HOP_WORDS) {
                if (hdr.intMd.remainingHopCnt == 0) {
                    hdr.intMd.e = 1;
                } else {
                    add_int_hop();
                }
            }
            if (smeta.instance_type == INSTANCE_INGRESS_CLONE && hdr.intShim.isValid()) {
                int_report.apply();
            }
        }
    }
}

control MyComputeChecksum(inout headers_t hdr, inout metadata_t meta) {
    apply {
        update_checksum(
            hdr.ipv4.isValid(),
            { hdr.ipv4.version, hdr.ipv4.ihl, hdr.ipv4.dscp, hdr.ipv4.ecn,
              hdr.ipv4.totalLen, hdr.ipv4.identification, hdr.ipv4.flags,
              hdr.ipv4.fragOffset, hdr.ipv4.ttl, hdr.ipv4.protocol,
              hdr.ipv4.srcAddr, hdr.ipv4.dstAddr },
            hdr.ipv4.hdrChecksum,
            HashAlgorithm.csum16);
        update_checksum(
            hdr.reportIpv4.isValid(),
            { hdr.reportIpv4.version, hdr.reportIpv4.ihl, hdr.reportIpv4.dscp,
              hdr.reportIpv4.ecn, hdr.reportIpv4.totalLen,
              hdr.reportIpv4.identification, hdr.reportIpv4.flags,
              hdr.reportIpv4.fragOffset, hdr.reportIpv4.ttl,
              hdr.reportIpv4.protocol, hdr.reportIpv4.srcAddr,
              hdr.reportIpv4.dstAddr },
            hdr.reportIpv4.hdrChecksum,
            HashAlgorithm.csum16);
    }
}

control MyDeparser(packet_out packet, in headers_t hdr) {
    apply {
        packet.emit(hdr.reportEthernet);
        packet.emit(hdr.reportIpv4);
        packet.emit(hdr.reportUdp);
        packet.emit(hdr.ethernet);
        packet.emit(hdr.ipv4);
        packet.emit(hdr.udp);
        packet.emit(hdr.intShim);
        packet.emit(hdr.intMd);
        packet.emit(hdr.intHop);
        packet.emit(hdr.intStack);
    }
}

V1Switch(MyParser(), MyVerifyChecksum(), MyIngress(), MyEgress(), MyComputeChecksum(),
         MyDeparser()) main;
