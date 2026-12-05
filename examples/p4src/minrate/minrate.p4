// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 TU Dresden. Author: Mingyu Ma <mingyu.ma@tu-dresden.de>

// Minimum rate guarantees with ns3::P4PifoScheduler (example p4-pifo-minrate),
// as the scheduling transaction of the PIFO paper (Sivaraman et al., SIGCOMM
// 2016) computes them: each flow has a token bucket that fills at the flow's
// guaranteed rate. A packet that finds the bits of its frame in the bucket is
// within the rate and gets rank 0; the others get rank 1. The PIFO sends rank 0
// first and each rank in the order of arrival, so each flow gets its rate as
// long as the rates together fit the port, and the flows share the rest as in a
// FIFO. A full PIFO drops the packets of rank 1 first (DropPolicy LargestRank).
// - flow_min_rate maps the IPv4 source address to a flow, its rate in bit/s and
//   its burst in bytes.
// - The buckets count bits x 10^9 (bit/s x ns), so the ingress needs no
//   division. A flow that sent nothing for 100 ms finds its bucket full, which
//   holds for bursts up to the rate x 100 ms.
// - Without a flow_min_rate entry a packet gets rank 1.

#include <core.p4>
#include <v1model.p4>

const bit<64> NS_PER_S = 1000000000;
const bit<64> FULL_AFTER = 100000000; // ns

header ethernet_t {
    bit<48> dstAddr;
    bit<48> srcAddr;
    bit<16> etherType;
}

header ipv4_t {
    bit<4>  version;
    bit<4>  ihl;
    bit<8>  diffserv;
    bit<16> totalLen;
    bit<16> identification;
    bit<3>  flags;
    bit<13> fragOffset;
    bit<8>  ttl;
    bit<8>  protocol;
    bit<16> hdrChecksum;
    bit<32> srcAddr;
    bit<32> dstAddr;
}

struct headers_t {
    ethernet_t ethernet;
    ipv4_t     ipv4;
}

struct metadata_t {
    bit<64> rank; // the switch reads it by its name (RankField "rank")
}

register<bit<64>>(8) tokens;    // per flow: its bucket, bits x 10^9
register<bit<48>>(8) last_time; // per flow: the time of its last packet, ns
register<bit<32>>(8) within;    // per flow: its packets within the rate (rank 0)

parser MyParser(packet_in pkt, out headers_t hdr, inout metadata_t meta,
                inout standard_metadata_t std) {
    state start {
        pkt.extract(hdr.ethernet);
        transition select(hdr.ethernet.etherType) {
            0x0800: parse_ipv4;
            default: accept;
        }
    }
    state parse_ipv4 {
        pkt.extract(hdr.ipv4);
        transition accept;
    }
}

control MyVerifyChecksum(inout headers_t hdr, inout metadata_t meta) {
    apply { }
}

control MyIngress(inout headers_t hdr, inout metadata_t meta,
                  inout standard_metadata_t std) {
    action drop() {
        mark_to_drop(std);
    }
    action forward(bit<9> port) {
        std.egress_spec = port;
    }
    table ipv4_route {
        key = { hdr.ipv4.dstAddr: exact; }
        actions = { forward; drop; }
        default_action = drop();
        size = 64;
    }

    bit<32> flow = 0;
    bit<64> rate = 0;  // bit/s
    bit<64> burst = 0; // bits x 10^9
    action set_flow(bit<32> f, bit<64> bitRate, bit<64> burstBytes) {
        flow = f;
        rate = bitRate;
        burst = burstBytes * 8 * NS_PER_S;
    }
    table flow_min_rate {
        key = { hdr.ipv4.srcAddr: exact; }
        actions = { set_flow; NoAction; }
        default_action = NoAction();
        size = 8;
    }

    apply {
        if (!hdr.ipv4.isValid()) {
            drop();
            return;
        }
        ipv4_route.apply();
        meta.rank = 1;
        if (!flow_min_rate.apply().hit) {
            return;
        }
        // Fill the flow's bucket for the time since its last packet
        bit<64> t;
        tokens.read(t, flow);
        bit<48> last;
        last_time.read(last, flow);
        bit<64> elapsed = (bit<64>) (std.ingress_global_timestamp - last);
        if (elapsed >= FULL_AFTER) {
            t = burst;
        } else {
            t = t + elapsed * rate;
            if (t > burst) {
                t = burst;
            }
        }
        last_time.write(flow, std.ingress_global_timestamp);
        // Within the rate if the bucket holds the frame's bits
        bit<64> cost = (bit<64>) std.packet_length * 8 * NS_PER_S;
        if (t >= cost) {
            t = t - cost;
            meta.rank = 0;
            bit<32> n;
            within.read(n, flow);
            within.write(flow, n + 1);
        }
        tokens.write(flow, t);
    }
}

control MyEgress(inout headers_t hdr, inout metadata_t meta,
                 inout standard_metadata_t std) {
    apply { }
}

control MyComputeChecksum(inout headers_t hdr, inout metadata_t meta) {
    apply { }
}

control MyDeparser(packet_out pkt, in headers_t hdr) {
    apply {
        pkt.emit(hdr.ethernet);
        pkt.emit(hdr.ipv4);
    }
}

V1Switch(MyParser(), MyVerifyChecksum(), MyIngress(), MyEgress(), MyComputeChecksum(),
         MyDeparser()) main;
