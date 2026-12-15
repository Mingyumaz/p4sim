/*
 * Copyright (c) 2025 TU Dresden
 * SPDX-License-Identifier: Apache-2.0
 */

/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/format-utils.h"
#include "ns3/p4sim-ns3-compat.h"

#include "ns3/log.h"
#include "ns3/test.h"

#include <climits>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("P4FormatUtilsTest");

namespace {

// Keep the call dependent on Args so a deleted overload causes substitution
// failure. Restoring even a declaration makes the corresponding assertion fail.
template <typename, template <typename...> class Call, typename... Args>
constexpr bool canCall = false;

template <template <typename...> class Call, typename... Args>
constexpr bool canCall<std::void_t<Call<Args...>>, Call, Args...> = true;

template <typename... Args>
using IntToStrCall = decltype (IntToStr (std::declval<Args> ()...));
template <typename... Args>
using StrToIntCall = decltype (StrToInt (std::declval<Args> ()...));
template <typename... Args>
using StrToDoubleCall = decltype (StrToDouble (std::declval<Args> ()...));
template <typename... Args>
using HexCharToIntCall = decltype (HexCharToInt (std::declval<Args> ()...));
template <typename... Args>
using HexStrToBytesCall = decltype (HexStrToBytes (std::declval<Args> ()...));
template <typename... Args>
using IpStrToBytesCall = decltype (IpStrToBytes (std::declval<Args> ()...));
template <typename... Args>
using IntToBytesCall = decltype (IntToBytes (std::declval<Args> ()...));
template <typename... Args>
using ParseParamCall = decltype (ParseParam (std::declval<Args> ()...));

static_assert (!canCall<void, IntToStrCall, int>);
static_assert (!canCall<void, StrToIntCall, const std::string &>);
static_assert (!canCall<void, StrToDoubleCall, const std::string &>);
static_assert (!canCall<void, HexCharToIntCall, char>);
static_assert (!canCall<void, HexStrToBytesCall, const std::string &>);
static_assert (!canCall<void, HexStrToBytesCall, const std::string &, unsigned int>);
static_assert (!canCall<void, IpStrToBytesCall, const std::string &>);
static_assert (!canCall<void, IpStrToBytesCall, const std::string &, unsigned int>);
static_assert (!canCall<void, IntToBytesCall, const std::string &, int>);
static_assert (!canCall<void, ParseParamCall, std::string &, unsigned int>);

// Positive controls for the same check.
template <typename... Args>
using UintToStringCall = decltype (UintToString (std::declval<Args> ()...));
template <typename... Args>
using Uint32IpToHexCall = decltype (Uint32IpToHex (std::declval<Args> ()...));

static_assert (canCall<void, UintToStringCall, unsigned int>);
static_assert (canCall<void, Uint32IpToHexCall, unsigned int>);

static_assert (std::is_same_v<decltype (getTickCount ()), uint64_t>);
static_assert (std::is_same_v<decltype (GetP4SimDir ()), std::string>);
static_assert (std::is_same_v<decltype (GetP4ExamplePath ()), std::string>);
static_assert (std::is_same_v<decltype (GetP4TestPath ()), std::string>);

} // namespace

class FormatUtilsTestCase : public TestCase
{
public:
  FormatUtilsTestCase ()
      : TestCase ("Unsigned decimal and hexadecimal IPv4 formatting")
  {
  }

private:
  void
  DoRun () override
  {
    NS_TEST_EXPECT_MSG_EQ (UintToString (0), "0", "Zero needs one digit");
    NS_TEST_EXPECT_MSG_EQ (UintToString (12345), "12345", "Expected decimal digits");
    NS_TEST_EXPECT_MSG_EQ (UintToString (UINT_MAX), std::to_string (UINT_MAX),
                           "The largest unsigned int must stay unsigned");

    NS_TEST_EXPECT_MSG_EQ (Uint32IpToHex (0), "0x00000000", "Zero needs eight digits");
    NS_TEST_EXPECT_MSG_EQ (Uint32IpToHex (167837697), "0x0a010001", "Address 10.1.0.1");
    NS_TEST_EXPECT_MSG_EQ (Uint32IpToHex (0xabcdef01), "0xabcdef01", "Expected lowercase hex");
    NS_TEST_EXPECT_MSG_EQ (Uint32IpToHex (0xffffffff), "0xffffffff", "Address 255.255.255.255");
  }
};

/**
 * @brief GetP4SimDir returns the p4sim folder of this build, whatever P4SIM_DIR
 * says. A P4SIM_DIR that names another folder is ignored, with one notice on
 * std::cerr; one that names this folder gives no notice.
 */
class P4SimDirTestCase : public TestCase
{
public:
  P4SimDirTestCase ()
      : TestCase ("GetP4SimDir: the p4sim folder of this build, whatever P4SIM_DIR says")
  {
  }

private:
  /// True if \p a and \p b exist and are the same folder
  static bool
  SameFolder (const std::string &a, const std::string &b)
  {
    std::error_code ec;
    return std::filesystem::equivalent (a, b, ec);
  }

  void
  DoRun () override
  {
    SetDataDir (NS_TEST_SOURCEDIR);
    const std::filesystem::path p4simDir =
        std::filesystem::canonical (CreateDataDirFilename (".."));
    const char *saved = std::getenv ("P4SIM_DIR");
    const std::string savedValue = (saved != nullptr) ? saved : "";

    std::ostringstream notices;
    std::streambuf *cerrBuffer = std::cerr.rdbuf (notices.rdbuf ());

    ::unsetenv ("P4SIM_DIR");
    const std::string withoutVariable = GetP4SimDir ();
    const std::string flowTable = GetP4ExamplePath () + "/simple_v1model/flowtable_0.txt";
    // This folder, spelled differently
    ::setenv ("P4SIM_DIR", (p4simDir / "test" / "..").c_str (), 1);
    const std::string thisFolder = GetP4SimDir ();
    const std::string noticesThisFolder = notices.str ();
    // Another folder, twice
    ::setenv ("P4SIM_DIR", p4simDir.parent_path ().c_str (), 1);
    const std::string otherFolder = GetP4SimDir ();
    GetP4SimDir ();

    std::cerr.rdbuf (cerrBuffer);
    if (savedValue.empty ())
      {
        ::unsetenv ("P4SIM_DIR");
      }
    else
      {
        ::setenv ("P4SIM_DIR", savedValue.c_str (), 1);
      }

    NS_TEST_EXPECT_MSG_EQ (SameFolder (withoutVariable, p4simDir), true,
                           "Without P4SIM_DIR: " << withoutVariable);
    NS_TEST_EXPECT_MSG_EQ (std::filesystem::exists (flowTable), true, "Not found: " << flowTable);
    NS_TEST_EXPECT_MSG_EQ (SameFolder (thisFolder, p4simDir), true,
                           "P4SIM_DIR names this folder: " << thisFolder);
    NS_TEST_EXPECT_MSG_EQ (noticesThisFolder, "", "A notice although P4SIM_DIR names this folder");
    NS_TEST_EXPECT_MSG_EQ (SameFolder (otherFolder, p4simDir), true,
                           "P4SIM_DIR names another folder: " << otherFolder);
    const std::string all = notices.str ();
    const std::string notice = "ignoring P4SIM_DIR";
    uint32_t count = 0;
    for (size_t pos = all.find (notice); pos != std::string::npos; pos = all.find (notice, pos + 1))
      {
        count++;
      }
    NS_TEST_EXPECT_MSG_EQ (count, 1, "Not one notice: " << all);
  }
};

/**
 * @brief TestSuite for format-utils.h
 */
class FormatUtilsTestSuite : public TestSuite
{
public:
  FormatUtilsTestSuite ();
};

FormatUtilsTestSuite::FormatUtilsTestSuite ()
    : TestSuite ("format-utils", TestSuite::Type::UNIT) // Test suite name and type
{
  AddTestCase (new FormatUtilsTestCase, P4SIM_TEST_QUICK);
  AddTestCase (new P4SimDirTestCase, P4SIM_TEST_QUICK);
}

// Register the test suite with NS-3
static FormatUtilsTestSuite formatUtilsTestSuite;

} // namespace ns3
