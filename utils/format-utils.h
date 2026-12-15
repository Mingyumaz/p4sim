/*
 * Copyright (c) 2025 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#ifndef FORMAT_UTILS_H
#define FORMAT_UTILS_H

#include <cstdint>
#include <string>

namespace ns3
{

/**
 * @brief Convert an unsigned integer to a decimal string.
 *
 * Example:
 *   Input: 123
 *   Output: "123"
 *
 * @param num Input unsigned integer.
 * @return A decimal string representation of the number.
 */
std::string UintToString(unsigned int num);

/**
 * @brief Convert a 32-bit unsigned integer representing an IPv4 address to a hexadecimal string.
 *
 * Example:
 *   Input: 167837697 (equivalent to 10.1.0.1)
 *   Output: "0x0a010001"
 *
 * @param ip 32-bit unsigned integer IPv4 address.
 * @return A hexadecimal string representation of the IP address.
 */
std::string Uint32IpToHex(unsigned int ip);

/**
 * @brief Read the steady clock for measuring elapsed time.
 *
 * @return Milliseconds since the steady clock's epoch.
 */
uint64_t getTickCount();

/**
 * @brief Get the P4Sim project root directory path.
 *
 * The p4sim folder of this build: CMakeLists.txt passes it to the compiler, so
 * every ns-3 tree reads its own P4 files. No environment variable is needed.
 * If P4SIM_DIR names another folder, it is ignored and a notice is printed
 * once. P4SIM_DIR is used only if that folder no longer exists, or if p4sim was
 * not built with CMake; without it, the path is derived from the location of
 * the program.
 *
 * @return The absolute path to the p4sim directory.
 */
std::string GetP4SimDir();

/**
 * @brief Get the path to the P4Sim examples/p4src directory.
 *
 * Convenience function that returns GetP4SimDir() + "/examples/p4src".
 * Use this as a base path and append specific example subdirectories.
 *
 * Example:
 *   GetP4ExamplePath() => "/home/user/ns3/contrib/p4sim/examples/p4src"
 *   GetP4ExamplePath() + "/source_routing" => ".../p4src/source_routing"
 *
 * @return The full absolute path to examples/p4src.
 */
std::string GetP4ExamplePath();

/**
 * @brief Get the path to the P4Sim test/p4src directory.
 *
 * Convenience function that returns GetP4SimDir() + "/test/p4src".
 * Use this as a base path and append specific test subdirectories.
 *
 * Example:
 *   GetP4TestPath() => "/home/user/ns3/contrib/p4sim/test/p4src"
 *   GetP4TestPath() + "/simple_v1model" => ".../p4src/simple_v1model"
 *
 * @return The full absolute path to test/p4src.
 */
std::string GetP4TestPath();

// Removed after P4sim 2.4: P4sim no longer used these conversions, and on bad
// input they returned zero or an empty string, or truncated the value, instead
// of throwing as documented. The declarations stay, deleted, so that an old
// call fails to compile and points to the alternative given for it.

/// Use std::to_string(num) to get an owning std::string.
char* IntToStr(int num) = delete;

/// Use std::from_chars on the digits with base 10, 16 (after 0x) or 2 (after 0b).
unsigned int StrToInt(const std::string& str) = delete;

/// Use std::stod(str, &pos) and check how many characters it consumed.
double StrToDouble(const std::string& str) = delete;

/// Use std::from_chars(&c, &c + 1, value, 16).
int HexCharToInt(char c) = delete;

/// Write the value with a 0x prefix in the flow table file.
std::string HexStrToBytes(const std::string& str) = delete;

/// Write a 0x value in the flow table file. The P4 field supplies the width.
std::string HexStrToBytes(const std::string& str, unsigned int bitWidth) = delete;

/// Use Ipv4Address::Serialize() for four bytes or Uint32IpToHex(address.Get()) for text.
std::string IpStrToBytes(const std::string& str) = delete;

/// Use Ipv4Address::Serialize() and truncate or zero-pad its four bytes to the desired size.
std::string IpStrToBytes(const std::string& str, unsigned int bitWidth) = delete;

/// Write the decimal value in the flow table file.
std::string IntToBytes(const std::string& inputStr, int bitWidth) = delete;

/// Write the action parameter in the flow table file. The P4 action supplies the width.
std::string ParseParam(std::string& inputStr, unsigned int bitWidth) = delete;

} // namespace ns3

#endif /* FORMAT_UTILS_H */
