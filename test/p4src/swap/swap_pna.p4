// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2025 TU Dresden. Author: Mingyu Ma <mingyu.ma@tu-dresden.de>

// Test program for p4-config-swap: egress_ports_pna.p4 with the ports
// exchanged. Forwards a frame by destination MAC: 00:00:00:00:00:01 to port 2,
// 00:00:00:00:00:02 to port 1; other frames are dropped.
// It has one header more than egress_ports_pna.p4 (tag, never valid), so
// that the swap changes the PHV: the core must find its fields again.

#include <core.p4>
#include <pna.p4>

header tag_t {
    bit<16> value;
}

header ethernet_t {
    bit<48> dstAddr;
    bit<48> srcAddr;
    bit<16> etherType;
}

struct headers_t {
    tag_t      tag;
    ethernet_t ethernet;
}

struct metadata_t {
}

parser MainParserImpl(packet_in pkt, out headers_t hdr, inout metadata_t meta,
                      in pna_main_parser_input_metadata_t istd) {
    state start {
        pkt.extract(hdr.ethernet);
        transition accept;
    }
}

control PreControlImpl(in headers_t hdr, inout metadata_t meta,
                       in pna_pre_input_metadata_t istd,
                       inout pna_pre_output_metadata_t ostd) {
    apply { }
}

control MainControlImpl(inout headers_t hdr, inout metadata_t meta,
                        in pna_main_input_metadata_t istd,
                        inout pna_main_output_metadata_t ostd) {
    action to_port(PortId_t port) {
        send_to_port(port);
    }
    table mac_port {
        key = { hdr.ethernet.dstAddr: exact; }
        actions = { to_port; NoAction; }
        const entries = {
            0x000000000001: to_port((PortId_t) 2);
            0x000000000002: to_port((PortId_t) 1);
        }
        default_action = NoAction();
    }
    apply {
        mac_port.apply();
    }
}

control MainDeparserImpl(packet_out pkt, in headers_t hdr, in metadata_t meta,
                         in pna_main_output_metadata_t ostd) {
    apply {
        pkt.emit(hdr.ethernet);
    }
}

PNA_NIC(MainParserImpl(), PreControlImpl(), MainControlImpl(), MainDeparserImpl()) main;
