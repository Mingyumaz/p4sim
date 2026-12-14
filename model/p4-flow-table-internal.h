/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#ifndef P4_FLOW_TABLE_INTERNAL_H
#define P4_FLOW_TABLE_INTERNAL_H

/**
 * @file
 * @ingroup p4sim
 * @brief Internal declarations for the flow-table loader. This header is not installed.
 */

#include "ns3/p4-flow-table-loader.h"

namespace ns3
{

namespace flowtable
{

/// The outcome of parsing a value or a command
enum class Status
{
    OK,          //!< it runs
    ERROR,       //!< the CLI prints an error and goes on with the next line
    UNSUPPORTED, //!< only the CLI can run it (or it ends the CLI)
};

/// A Python int: its sign and magnitude, least significant byte first, without
/// leading zero bytes
struct PyInteger
{
    bool negative{false};           //!< below zero
    std::vector<uint8_t> magnitude; //!< |value|, empty for 0
};

bool ParsePyInt(const std::string& text, int base, PyInteger* value);
bool FitsThrift(const PyInteger& v, int bits, int64_t* out);
Status ThriftInt(const std::string& text, int bits, int64_t* out);
bool ParsePyFloat(const std::string& text, double* value);
std::vector<std::string> SplitPy(const std::string& text, const std::string& separator);
std::vector<std::string> SplitWords(const std::string& text);
std::string Strip(const std::string& text);
Status ParseParam(const std::string& text, int width, std::string* out, std::string* message);
std::string TableError(bm::MatchErrorCode code);
std::string MeterError(int code);
std::string CounterError(int code);
std::string RegisterError(int code);
std::string PreError(int code);
std::string ParseVSetError(int code);
std::string CrcError(int code);
std::string Str(size_t n);

} // namespace flowtable

} // namespace ns3

#endif // P4_FLOW_TABLE_INTERNAL_H
