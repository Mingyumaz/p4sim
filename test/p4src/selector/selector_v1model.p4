// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 TU Dresden. Author: Mingyu Ma <mingyu.ma@tu-dresden.de>

// Packet test program for action profiles and action selectors (v1model). The
// ingress looks up the destination MAC in by_dst, whose entries point to
// members of the action profile "members". On a miss it looks up the EtherType
// in by_type, whose entries point to groups of the action selector "groups";
// the selector picks the member of a group from the source MAC (hash
// "identity"): member (source MAC % number of members) in handle order.

#include <core.p4>
#include <v1model.p4>

header ethernet_t {
    bit<48> dstAddr;
    bit<48> srcAddr;
    bit<16> etherType;
}

struct headers_t {
    ethernet_t ethernet;
}

struct metadata_t {
}

parser MyParser(packet_in pkt, out headers_t hdr, inout metadata_t meta,
                inout standard_metadata_t smeta) {
    state start {
        pkt.extract(hdr.ethernet);
        transition accept;
    }
}

control MyVerifyChecksum(inout headers_t hdr, inout metadata_t meta) {
    apply { }
}

control MyIngress(inout headers_t hdr, inout metadata_t meta,
                  inout standard_metadata_t smeta) {
    action_profile(32w8) members;
    action_selector(HashAlgorithm.identity, 32w8, 32w16) groups;

    action drop() {
        mark_to_drop(smeta);
    }
    action forward(bit<9> port) {
        smeta.egress_spec = port;
    }
    action forward_tag(bit<9> port, bit<16> tag) {
        smeta.egress_spec = port;
        hdr.ethernet.etherType = tag;
    }

    table by_dst {
        key = { hdr.ethernet.dstAddr: exact; }
        actions = { forward; forward_tag; drop; }
        implementation = members;
    }
    table by_type {
        key = {
            hdr.ethernet.etherType: exact;
            hdr.ethernet.srcAddr: selector;
        }
        actions = { forward; forward_tag; drop; }
        implementation = groups;
    }

    apply {
        if (!by_dst.apply().hit) {
            by_type.apply();
        }
    }
}

control MyEgress(inout headers_t hdr, inout metadata_t meta,
                 inout standard_metadata_t smeta) {
    apply { }
}

control MyComputeChecksum(inout headers_t hdr, inout metadata_t meta) {
    apply { }
}

control MyDeparser(packet_out pkt, in headers_t hdr) {
    apply {
        pkt.emit(hdr.ethernet);
    }
}

V1Switch(MyParser(), MyVerifyChecksum(), MyIngress(), MyEgress(), MyComputeChecksum(),
         MyDeparser()) main;
