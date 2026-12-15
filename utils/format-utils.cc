/*
 * Copyright (c) 2025 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "ns3/format-utils.h"
#include "ns3/log.h"
#include "ns3/system-path.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <system_error>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("P4FormatUtils");

std::string
UintToString(unsigned int num)
{
    NS_LOG_FUNCTION(num);
    std::ostringstream oss;
    oss << num;
    return oss.str();
}

std::string
Uint32IpToHex(unsigned int ip)
{
    std::ostringstream stream;
    stream << "0x" << std::hex << std::setw(8) << std::setfill('0') << ip;
    return stream.str();
}

uint64_t
getTickCount()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string
GetP4SimDir()
{
    const char* env = std::getenv("P4SIM_DIR");
    const std::string envDir = (env != nullptr) ? env : "";
#ifdef P4SIM_SOURCE_DIR
    // The p4sim folder of this build (CMakeLists.txt passes it to the compiler).
    // It wins over P4SIM_DIR, which is often set in ~/.bashrc and then names
    // the same folder for every ns-3 tree.
    const std::string buildDir = P4SIM_SOURCE_DIR;
    std::error_code ec;
    if (std::filesystem::is_directory(buildDir, ec))
    {
        static bool noticeShown = false;
        if (!envDir.empty() && !noticeShown && !std::filesystem::equivalent(envDir, buildDir, ec))
        {
            noticeShown = true;
            std::cerr << "p4sim: ignoring P4SIM_DIR=" << envDir << "; the P4 files are read from "
                      << buildDir << ", the p4sim folder of this build" << std::endl;
        }
        return buildDir;
    }
#endif
    if (!envDir.empty())
    {
        return envDir;
    }
    // Derive the folder from the location of the program: an example is in
    // <ns3-root>/build/contrib/p4sim/examples/
    std::string exePath = SystemPath::FindSelfDirectory();
    return SystemPath::Append(exePath, "../../../../contrib/p4sim");
}

std::string
GetP4ExamplePath()
{
    return GetP4SimDir() + "/examples/p4src";
}

std::string
GetP4TestPath()
{
    return GetP4SimDir() + "/test/p4src";
}


} // namespace ns3
