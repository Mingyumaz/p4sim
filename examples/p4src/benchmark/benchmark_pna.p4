// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 TU Dresden. Author: Mingyu Ma <mingyu.ma@tu-dresden.de>

// PNA version of simple_v1model.p4, for p4-benchmark --arch=pna (as
// benchmark_psa.p4 for PSA): the same tables (ipv4_nhop, arp_simple) with the
// same actions and parameters, so that one flow table serves all of them.
// Unlike simple_pna_ipv4.p4, the tables have no const entries.

#include <core.p4>
#include <pna.p4>

const bit<16> TYPE_ARP = 0x806;
const bit<16> TYPE_IPV4 = 0x800;

typedef bit<48> macAddr_t;
typedef bit<32> ip4Addr_t;

header ethernet_t {
    macAddr_t dstAddr;
    macAddr_t srcAddr;
    bit<16>   etherType;
}

header arp_t {
    bit<16>   hw_type;
    bit<16>   protocol_type;
    bit<8>    hw_size;
    bit<8>    protocol_size;
    bit<16>   opcode;
    macAddr_t srcMac;
    ip4Addr_t srcIp;
    macAddr_t dstMac;
    ip4Addr_t dstIp;
}

header ipv4_t {
    bit<4>    version;
    bit<4>    ihl;
    bit<8>    diffserv;
    bit<16>   totalLen;
    bit<16>   identification;
    bit<3>    flags;
    bit<13>   fragOffset;
    bit<8>    ttl;
    bit<8>    protocol;
    bit<16>   hdrChecksum;
    ip4Addr_t srcAddr;
    ip4Addr_t dstAddr;
}

struct metadata_t {
}

struct headers_t {
    ethernet_t ethernet;
    arp_t      arp;
    ipv4_t     ipv4;
}

parser MainParserImpl(packet_in packet,
                      out headers_t hdr,
                      inout metadata_t meta,
                      in pna_main_parser_input_metadata_t istd) {
    state start {
        packet.extract(hdr.ethernet);
        transition select(hdr.ethernet.etherType) {
            TYPE_ARP:  parse_arp;
            TYPE_IPV4: parse_ipv4;
            default:   accept;
        }
    }
    state parse_arp {
        packet.extract(hdr.arp);
        transition accept;
    }
    state parse_ipv4 {
        packet.extract(hdr.ipv4);
        transition accept;
    }
}

control PreControlImpl(in    headers_t hdr,
                       inout metadata_t meta,
                       in    pna_pre_input_metadata_t  istd,
                       inout pna_pre_output_metadata_t ostd) {
    apply { }
}

control MainControlImpl(inout headers_t hdr,
                        inout metadata_t meta,
                        in    pna_main_input_metadata_t  istd,
                        inout pna_main_output_metadata_t ostd) {
    action drop() {
        drop_packet();
    }
    action ipv4_forward(macAddr_t dstAddr, PortId_t port) {
        send_to_port(port);
        hdr.ethernet.srcAddr = hdr.ethernet.dstAddr;
        hdr.ethernet.dstAddr = dstAddr;
        hdr.ipv4.ttl = hdr.ipv4.ttl - 1;
    }
    action set_arp_nhop(PortId_t port) {
        send_to_port(port);
    }
    table ipv4_nhop {
        key = {
            hdr.ipv4.dstAddr: exact;
        }
        actions = {
            ipv4_forward;
            drop;
            NoAction;
        }
        size = 1024;
        default_action = drop();
    }
    table arp_simple {
        key = {
            hdr.arp.dstIp: exact;
        }
        actions = {
            set_arp_nhop;
            drop;
        }
        size = 1024;
        default_action = drop();
    }
    apply {
        if (hdr.ipv4.isValid() && hdr.ipv4.ttl > 0) {
            ipv4_nhop.apply();
        } else if (hdr.arp.isValid()) {
            arp_simple.apply();
        } else {
            drop();
        }
    }
}

control MainDeparserImpl(packet_out packet,
                         in    headers_t hdr,
                         in    metadata_t meta,
                         in    pna_main_output_metadata_t ostd) {
    apply {
        packet.emit(hdr.ethernet);
        packet.emit(hdr.arp);
        packet.emit(hdr.ipv4);
    }
}

PNA_NIC(MainParserImpl(), PreControlImpl(), MainControlImpl(), MainDeparserImpl()) main;
