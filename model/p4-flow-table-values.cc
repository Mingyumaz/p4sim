/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "p4-flow-table-internal.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <utility>

namespace ns3::flowtable
{

namespace
{

int
DigitValue(char c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'Z')
    {
        return c - 'A' + 10;
    }
    return 99;
}

} // namespace

/**
 * Python's int(text, base) for base 0, 2, 8, 10 or 16, on a token without
 * spaces: a sign, for base 0 (and the base itself) the prefix 0x, 0o or 0b,
 * digits with single underscores between them (one may follow the prefix); in
 * base 0, a decimal number with a leading 0 must be all zeros.
 * \return false where Python raises ValueError
 */
bool
ParsePyInt(const std::string& text, int base, PyInteger* value)
{
    size_t i = 0;
    const size_t n = text.size();
    PyInteger v;
    if (i < n && (text[i] == '+' || text[i] == '-'))
    {
        v.negative = (text[i] == '-');
        i++;
    }
    bool prefix = false;
    if (i + 1 < n && text[i] == '0')
    {
        char p = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i + 1])));
        int prefixBase = p == 'x' ? 16 : p == 'o' ? 8 : p == 'b' ? 2 : 0;
        if (prefixBase != 0 && (base == 0 || base == prefixBase))
        {
            base = prefixBase;
            i += 2;
            prefix = true;
        }
    }
    bool zerosOnly = false;
    if (base == 0)
    {
        base = 10;
        zerosOnly = (i < n && text[i] == '0');
    }
    if (prefix && i < n && text[i] == '_')
    {
        i++;
    }
    size_t digits = 0;
    bool underscore = false;
    for (; i < n; i++)
    {
        if (text[i] == '_')
        {
            if (underscore || digits == 0)
            {
                return false;
            }
            underscore = true;
            continue;
        }
        int d = DigitValue(text[i]);
        if (d >= base || (zerosOnly && d != 0))
        {
            return false;
        }
        underscore = false;
        digits++;
        unsigned carry = static_cast<unsigned>(d);
        for (uint8_t& byte : v.magnitude)
        {
            unsigned x = byte * static_cast<unsigned>(base) + carry;
            byte = static_cast<uint8_t>(x & 0xff);
            carry = x >> 8;
        }
        while (carry != 0)
        {
            v.magnitude.push_back(static_cast<uint8_t>(carry & 0xff));
            carry >>= 8;
        }
    }
    if (digits == 0 || underscore)
    {
        return false;
    }
    if (v.magnitude.empty())
    {
        v.negative = false;
    }
    *value = std::move(v);
    return true;
}

/// The value of \p v if it fits a signed integer of \p bits bits (a Thrift i16,
/// i32 or i64); false if Thrift could not send it
bool
FitsThrift(const PyInteger& v, int bits, int64_t* out)
{
    if (v.magnitude.size() > 8)
    {
        return false;
    }
    uint64_t magnitude = 0;
    for (size_t i = v.magnitude.size(); i-- > 0;)
    {
        magnitude = (magnitude << 8) | v.magnitude[i];
    }
    const uint64_t limit = uint64_t{1} << (bits - 1); // |minimum|
    if (v.negative ? magnitude > limit : magnitude >= limit)
    {
        return false;
    }
    *out = v.negative ? static_cast<int64_t>(0 - magnitude) : static_cast<int64_t>(magnitude);
    return true;
}

/// int(text) of Python for an argument that Thrift sends in \p bits bits:
/// ERROR if Python raises, UNSUPPORTED if Thrift cannot send the value
Status
ThriftInt(const std::string& text, int bits, int64_t* out)
{
    PyInteger v;
    if (!ParsePyInt(text, 10, &v))
    {
        return Status::ERROR;
    }
    return FitsThrift(v, bits, out) ? Status::OK : Status::UNSUPPORTED;
}

/**
 * Python's float(text) on a token without spaces: a sign, then inf, infinity
 * or nan in any case, or decimal digits (single underscores between digits)
 * with a point and an exponent. strtod() then rounds as Python does.
 */
bool
ParsePyFloat(const std::string& text, double* value)
{
    size_t i = 0;
    const size_t n = text.size();
    std::string clean;
    double sign = 1;
    if (i < n && (text[i] == '+' || text[i] == '-'))
    {
        sign = (text[i] == '-') ? -1 : 1;
        clean += text[i++];
    }
    std::string word = text.substr(i);
    std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (word == "inf" || word == "infinity")
    {
        *value = sign * std::numeric_limits<double>::infinity();
        return true;
    }
    if (word == "nan")
    {
        *value = std::numeric_limits<double>::quiet_NaN();
        return true;
    }
    auto isDigit = [&](size_t k) { return k < n && text[k] >= '0' && text[k] <= '9'; };
    auto digitPart = [&]() {
        bool any = false;
        while (i < n)
        {
            if (isDigit(i))
            {
                clean += text[i++];
                any = true;
            }
            else if (text[i] == '_' && any && isDigit(i + 1))
            {
                i++;
            }
            else
            {
                break;
            }
        }
        return any;
    };
    bool integer = digitPart();
    bool fraction = false;
    if (i < n && text[i] == '.')
    {
        clean += text[i++];
        fraction = digitPart();
    }
    if (!integer && !fraction)
    {
        return false;
    }
    if (i < n && (text[i] == 'e' || text[i] == 'E'))
    {
        clean += text[i++];
        if (i < n && (text[i] == '+' || text[i] == '-'))
        {
            clean += text[i++];
        }
        if (!digitPart())
        {
            return false;
        }
    }
    if (i != n)
    {
        return false;
    }
    *value = std::strtod(clean.c_str(), nullptr);
    return true;
}

/// Python's text.split(separator)
std::vector<std::string>
SplitPy(const std::string& text, const std::string& separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t found; (found = text.find(separator, start)) != std::string::npos;)
    {
        parts.push_back(text.substr(start, found - start));
        start = found + separator.size();
    }
    parts.push_back(text.substr(start));
    return parts;
}

/// Python's text.split() for printable ASCII and tabs
std::vector<std::string>
SplitWords(const std::string& text)
{
    std::vector<std::string> words;
    size_t i = 0;
    while (i < text.size())
    {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t'))
        {
            i++;
        }
        size_t start = i;
        while (i < text.size() && text[i] != ' ' && text[i] != '\t')
        {
            i++;
        }
        if (i > start)
        {
            words.push_back(text.substr(start, i - start));
        }
    }
    return words;
}

/// Python's text.strip() for printable ASCII and tabs
std::string
Strip(const std::string& text)
{
    size_t start = text.find_first_not_of(" \t");
    if (start == std::string::npos)
    {
        return "";
    }
    return text.substr(start, text.find_last_not_of(" \t") - start + 1);
}

namespace
{

/// The CLI's int_to_bytes(): \p bytes big-endian bytes; a negative value gives zeros
Status
IntToBytes(const PyInteger& v, size_t bytes, std::string* out, std::string* message)
{
    if (v.negative || v.magnitude.empty())
    {
        out->assign(bytes, '\0');
        return Status::OK;
    }
    if (v.magnitude.size() > bytes)
    {
        *message = "Parameter is too large";
        return Status::ERROR;
    }
    out->assign(bytes - v.magnitude.size(), '\0');
    for (size_t i = v.magnitude.size(); i-- > 0;)
    {
        out->push_back(static_cast<char>(v.magnitude[i]));
    }
    return Status::OK;
}

/// Bytes of an address whose parts the CLI packs with struct.pack('B'): a part
/// outside 0 to 255 ends the CLI (struct.error)
Status
PackBytes(const std::vector<PyInteger>& parts, std::string* out)
{
    out->clear();
    for (const PyInteger& part : parts)
    {
        if (part.negative || part.magnitude.size() > 1)
        {
            return Status::UNSUPPORTED;
        }
        out->push_back(static_cast<char>(part.magnitude.empty() ? 0 : part.magnitude[0]));
    }
    return Status::OK;
}

/// The CLI's ipv4Addr_to_bytes(), for a value with a '.'
Status
ParseIpv4(const std::string& text, std::string* out, std::string* message)
{
    std::vector<std::string> parts = SplitPy(text, ".");
    std::vector<PyInteger> values(parts.size());
    bool valid = parts.size() == 4;
    for (size_t i = 0; valid && i < parts.size(); i++)
    {
        valid = ParsePyInt(parts[i], 10, &values[i]);
    }
    if (!valid)
    {
        *message = "Invalid IPv4 address";
        return Status::ERROR;
    }
    return PackBytes(values, out);
}

/// The CLI's macAddr_to_bytes(), for a value with a ':'
Status
ParseMac(const std::string& text, std::string* out, std::string* message)
{
    std::vector<std::string> parts = SplitPy(text, ":");
    std::vector<PyInteger> values(parts.size());
    bool valid = parts.size() == 6;
    for (size_t i = 0; valid && i < parts.size(); i++)
    {
        valid = ParsePyInt(parts[i], 16, &values[i]);
    }
    if (!valid)
    {
        *message = "Invalid MAC address";
        return Status::ERROR;
    }
    return PackBytes(values, out);
}

/**
 * The CLI's ipv6Addr_to_bytes(), for a value with a ':': Python's
 * ipaddress.IPv6Address (_ip_int_from_string). A scope ID (%) and an IPv4
 * suffix are left to the CLI.
 */
Status
ParseIpv6(const std::string& text, std::string* out, std::string* message)
{
    *message = "Invalid IPv6 address";
    if (text.find('%') != std::string::npos)
    {
        return Status::UNSUPPORTED;
    }
    std::vector<std::string> parts = SplitPy(text, ":");
    if (parts.size() < 3)
    {
        return Status::ERROR;
    }
    if (parts.back().find('.') != std::string::npos)
    {
        return Status::UNSUPPORTED;
    }
    const size_t hextets = 8;
    if (parts.size() > hextets + 1)
    {
        return Status::ERROR;
    }
    size_t skip = 0; // index of the empty part of '::', 0 = none
    for (size_t i = 1; i + 1 < parts.size(); i++)
    {
        if (parts[i].empty())
        {
            if (skip != 0)
            {
                return Status::ERROR;
            }
            skip = i;
        }
    }
    size_t high = 0;
    size_t low = 0;
    size_t skipped = 0;
    if (skip != 0)
    {
        high = skip;
        low = parts.size() - skip - 1;
        if (parts.front().empty() && --high != 0)
        {
            return Status::ERROR;
        }
        if (parts.back().empty() && --low != 0)
        {
            return Status::ERROR;
        }
        if (high + low >= hextets)
        {
            return Status::ERROR;
        }
        skipped = hextets - (high + low);
    }
    else
    {
        if (parts.size() != hextets || parts.front().empty() || parts.back().empty())
        {
            return Status::ERROR;
        }
        high = parts.size();
    }
    std::vector<uint16_t> words;
    auto hextet = [&](const std::string& part) {
        if (part.empty() || part.size() > 4 ||
            part.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        {
            return false;
        }
        words.push_back(static_cast<uint16_t>(std::strtoul(part.c_str(), nullptr, 16)));
        return true;
    };
    for (size_t i = 0; i < high; i++)
    {
        if (!hextet(parts[i]))
        {
            return Status::ERROR;
        }
    }
    words.insert(words.end(), skipped, 0);
    for (size_t i = parts.size() - low; i < parts.size(); i++)
    {
        if (!hextet(parts[i]))
        {
            return Status::ERROR;
        }
    }
    out->clear();
    for (uint16_t word : words)
    {
        out->push_back(static_cast<char>(word >> 8));
        out->push_back(static_cast<char>(word & 0xff));
    }
    return Status::OK;
}

} // namespace

/**
 * The CLI's parse_param(): a value for a field of \p width bits
 * \param message the UIn_BadParamError text if ERROR
 */
Status
ParseParam(const std::string& text, int width, std::string* out, std::string* message)
{
    if (width == 32 && text.find('.') != std::string::npos)
    {
        return ParseIpv4(text, out, message);
    }
    if (width == 48 && text.find(':') != std::string::npos)
    {
        return ParseMac(text, out, message);
    }
    if (width == 128 && text.find(':') != std::string::npos)
    {
        return ParseIpv6(text, out, message);
    }
    PyInteger v;
    if (!ParsePyInt(text, 0, &v))
    {
        *message = "Invalid input, could not cast to integer, try in hex with 0x prefix";
        return Status::ERROR;
    }
    return IntToBytes(v, static_cast<size_t>((width + 7) / 8), out, message);
}

namespace
{

/// The Thrift names of BMv2's error codes, as the CLI prints them
std::string
CodeName(const std::vector<const char*>& names, int code)
{
    if (code > 0 && static_cast<size_t>(code) < names.size())
    {
        return names[code];
    }
    return std::to_string(code);
}

} // namespace

std::string
TableError(bm::MatchErrorCode code)
{
    static const std::vector<const char*> names = {
        "SUCCESS",
        "TABLE_FULL",
        "INVALID_HANDLE",
        "EXPIRED_HANDLE",
        "COUNTERS_DISABLED",
        "METERS_DISABLED",
        "AGEING_DISABLED",
        "INVALID_TABLE_NAME",
        "INVALID_ACTION_NAME",
        "WRONG_TABLE_TYPE",
        "INVALID_MBR_HANDLE",
        "MBR_STILL_USED",
        "MBR_ALREADY_IN_GRP",
        "MBR_NOT_IN_GRP",
        "INVALID_GRP_HANDLE",
        "GRP_STILL_USED",
        "EMPTY_GRP",
        "DUPLICATE_ENTRY",
        "BAD_MATCH_KEY",
        "INVALID_METER_OPERATION",
        "DEFAULT_ACTION_IS_CONST",
        "DEFAULT_ENTRY_IS_CONST",
        "NO_DEFAULT_ENTRY",
        "INVALID_ACTION_PROFILE_NAME",
        "NO_ACTION_PROFILE_SELECTION",
        "IMMUTABLE_TABLE_ENTRIES",
        "BAD_ACTION_DATA",
        "NO_TABLE_KEY",
        "ERROR",
    };
    return "Invalid table operation (" + CodeName(names, static_cast<int>(code)) + ")";
}

std::string
MeterError(int code)
{
    static const std::vector<const char*> names = {"SUCCESS",
                                                   "INVALID_METER_NAME",
                                                   "INVALID_INDEX",
                                                   "BAD_RATES_LIST",
                                                   "INVALID_INFO_RATE_VALUE",
                                                   "INVALID_BURST_SIZE_VALUE",
                                                   "ERROR"};
    return "Invalid meter operation (" + CodeName(names, code) + ")";
}

std::string
CounterError(int code)
{
    static const std::vector<const char*> names = {"SUCCESS",
                                                   "INVALID_COUNTER_NAME",
                                                   "INVALID_INDEX",
                                                   "ERROR"};
    return "Invalid counter operation (" + CodeName(names, code) + ")";
}

std::string
RegisterError(int code)
{
    static const std::vector<const char*> names = {"SUCCESS",
                                                   "INVALID_REGISTER_NAME",
                                                   "INVALID_INDEX",
                                                   "ERROR"};
    return "Invalid register operation (" + CodeName(names, code) + ")";
}

std::string
PreError(int code)
{
    static const std::vector<const char*> names = {"SUCCESS",
                                                   "TABLE_FULL",
                                                   "INVALID_MGID",
                                                   "INVALID_MGRP_HANDLE",
                                                   "INVALID_L1_HANDLE",
                                                   "ERROR"};
    return "Invalid PRE operation (" + CodeName(names, code) + ")";
}

std::string
ParseVSetError(int code)
{
    static const std::vector<const char*> names = {"SUCCESS", "INVALID_PARSE_VSET_NAME", "ERROR"};
    return "Invalid parser value set operation (" + CodeName(names, code) + ")";
}

std::string
CrcError(int code)
{
    static const std::vector<const char*> names = {"SUCCESS",
                                                   "INVALID_CALCULATION_NAME",
                                                   "WRONG_TYPE_CALCULATION",
                                                   "INVALID_CONFIG"};
    return "Invalid crc operation (" + CodeName(names, code) + ")";
}

/// Python's "%d" % len(...) and str(int)
std::string
Str(size_t n)
{
    return std::to_string(n);
}

} // namespace ns3::flowtable
