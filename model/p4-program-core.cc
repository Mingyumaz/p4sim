/*
 * Copyright (c) 2025 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_OFF

#ifdef Mutex
#undef Mutex
#endif

// Undefine conflicting macro if it exists
#ifdef registry_t
#undef registry_t
#endif

#include <bm/spdlog/spdlog.h>
// The externs of PSA and PNA programs (before the #undef: they include syslog.h)
#include "../utils/psa_externs/psa_counter.h"
#include "../utils/psa_externs/psa_meter.h"
#undef LOG_INFO
#undef LOG_ERROR
#undef LOG_DEBUG

#include "ns3/log.h"
#include "ns3/p4-program-core.h"

#include <iostream>
#include <json/json.h>
#include <sstream>

NS_LOG_COMPONENT_DEFINE("P4ProgramCore");

namespace ns3
{

P4ProgramCore::P4ProgramCore(bool enableSwap)
    : bm::Switch(enableSwap)
{
}

// The counter and meter calls of the runtime API, as in BMv2's psa_switch: a
// name of a Counter or Meter extern reaches the extern; any other name goes
// to BMv2's counter and meter arrays. The extern is looked up in its own
// block: the lookup holds a lock that BMv2's array calls take again.

bm::Counter::CounterErrorCode
P4ProgramCore::read_counters(bm::cxt_id_t cxt_id,
                             const std::string& counter_name,
                             size_t index,
                             bm::MatchTableAbstract::counter_value_t* bytes,
                             bm::MatchTableAbstract::counter_value_t* packets)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(counter_name);
        if (auto* counter = dynamic_cast<bm::psa::PSA_Counter*>(ex.get()))
        {
            if (index >= counter->size())
            {
                return bm::Counter::CounterErrorCode::INVALID_INDEX;
            }
            return counter->get_counter(index).query_counter(bytes, packets);
        }
    }
    return bm::Switch::read_counters(cxt_id, counter_name, index, bytes, packets);
}

bm::Counter::CounterErrorCode
P4ProgramCore::reset_counters(bm::cxt_id_t cxt_id, const std::string& counter_name)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(counter_name);
        if (auto* counter = dynamic_cast<bm::psa::PSA_Counter*>(ex.get()))
        {
            return counter->reset_counters();
        }
    }
    return bm::Switch::reset_counters(cxt_id, counter_name);
}

bm::Counter::CounterErrorCode
P4ProgramCore::write_counters(bm::cxt_id_t cxt_id,
                              const std::string& counter_name,
                              size_t index,
                              bm::MatchTableAbstract::counter_value_t bytes,
                              bm::MatchTableAbstract::counter_value_t packets)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(counter_name);
        if (auto* counter = dynamic_cast<bm::psa::PSA_Counter*>(ex.get()))
        {
            if (index >= counter->size())
            {
                return bm::Counter::CounterErrorCode::INVALID_INDEX;
            }
            return counter->get_counter(index).write_counter(bytes, packets);
        }
    }
    return bm::Switch::write_counters(cxt_id, counter_name, index, bytes, packets);
}

bm::Meter::MeterErrorCode
P4ProgramCore::meter_array_set_rates(bm::cxt_id_t cxt_id,
                                     const std::string& meter_name,
                                     const std::vector<bm::Meter::rate_config_t>& configs)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(meter_name);
        if (auto* meter = dynamic_cast<bm::psa::PSA_Meter*>(ex.get()))
        {
            return meter->set_rates(configs);
        }
    }
    return bm::Switch::meter_array_set_rates(cxt_id, meter_name, configs);
}

bm::Meter::MeterErrorCode
P4ProgramCore::meter_set_rates(bm::cxt_id_t cxt_id,
                               const std::string& meter_name,
                               size_t idx,
                               const std::vector<bm::Meter::rate_config_t>& configs)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(meter_name);
        if (auto* meter = dynamic_cast<bm::psa::PSA_Meter*>(ex.get()))
        {
            if (idx >= meter->size())
            {
                return bm::Meter::MeterErrorCode::INVALID_INDEX;
            }
            return meter->get_meter(idx).set_rates(configs);
        }
    }
    return bm::Switch::meter_set_rates(cxt_id, meter_name, idx, configs);
}

bm::Meter::MeterErrorCode
P4ProgramCore::meter_get_rates(bm::cxt_id_t cxt_id,
                               const std::string& meter_name,
                               size_t idx,
                               std::vector<bm::Meter::rate_config_t>* configs)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(meter_name);
        if (auto* meter = dynamic_cast<bm::psa::PSA_Meter*>(ex.get()))
        {
            if (idx >= meter->size())
            {
                return bm::Meter::MeterErrorCode::INVALID_INDEX;
            }
            // Replace the caller's list, as BMv2 does for meter arrays (v1model)
            *configs = meter->get_meter(idx).get_rates();
            return bm::Meter::MeterErrorCode::SUCCESS;
        }
    }
    return bm::Switch::meter_get_rates(cxt_id, meter_name, idx, configs);
}

bm::Meter::MeterErrorCode
P4ProgramCore::meter_reset_rates(bm::cxt_id_t cxt_id, const std::string& meter_name, size_t idx)
{
    {
        auto ex = get_context(cxt_id)->get_extern_instance(meter_name);
        if (auto* meter = dynamic_cast<bm::psa::PSA_Meter*>(ex.get()))
        {
            if (idx >= meter->size())
            {
                return bm::Meter::MeterErrorCode::INVALID_INDEX;
            }
            return meter->get_meter(idx).reset_rates();
        }
    }
    return bm::Switch::meter_reset_rates(cxt_id, meter_name, idx);
}

void
P4ProgramCore::WarnOnce(const std::string& message)
{
    // reset_state() warns in a runtime call, while the simulation may warn too
    std::lock_guard<std::mutex> lock(m_warningsMutex);
    if (m_warnings.insert(message).second)
    {
        std::cerr << "P4sim warning: switch " << m_p4SwitchId << ": " << message << std::endl;
    }
}

int
P4ProgramCore::receive_(uint32_t port_num, const char* buffer, int len)
{
    NS_LOG_FUNCTION("Deprecated function, using ReceivePacket instead.");
    return 0;
}

void
P4ProgramCore::start_and_return_()
{
    NS_LOG_FUNCTION("Switch begin to start.");
}

void
P4ProgramCore::swap_notify_()
{
    NS_LOG_FUNCTION("P4 switch has been notified of a config swap.");
}

P4ProgramCore::PhvField
P4ProgramCore::FindField(bm::PHV* phv, const std::string& name)
{
    PhvField found;
    if (name.empty() || !phv->has_field(name))
    {
        return found;
    }
    // The name may be an alias (intrinsic_metadata.ingress_global_timestamp is
    // standard_metadata.ingress_global_timestamp): find the field's header
    const bm::Field& field = phv->get_field(name);
    int index = 0;
    for (auto it = phv->header_begin(); it != phv->header_end(); ++it, ++index)
    {
        int offset = it->get_field_offset(field);
        if (offset >= 0)
        {
            found.header = index;
            found.offset = offset;
            return found;
        }
    }
    return found;
}

P4ProgramCore::PhvField
P4ProgramCore::Required(PhvField field, std::string_view name) const
{
    NS_ABORT_MSG_IF(!field.Exists(),
                    "Switch ID " << m_p4SwitchId << ": the P4 program has no field " << name);
    return field;
}

std::string
P4ProgramCore::FindMetadataField(const std::string& config,
                                 const std::string& name,
                                 const std::string& attribute,
                                 std::string* field)
{
    // P4c puts the fields of the user metadata into the header "scalars", named
    // "<struct type>.<field>" (meta.rank of a struct metadata_t: metadata_t.rank),
    // next to its temporaries (tmp_0, ...), which have no dot. In a PSA program the
    // ingress and the egress share the fields of a user metadata type. p4c-bm2-psa
    // also puts copies of the PSA standard metadata there
    // (psa_ingress_output_metadata_t.egress_port), which nothing reads or writes:
    // the program uses the headers of those types (psa_ingress_output_metadata).
    Json::Value root;
    Json::CharReaderBuilder reader;
    std::string errors;
    std::istringstream stream(config);
    if (!Json::parseFromStream(reader, stream, &root, &errors))
    {
        return "cannot read the P4 program: " + errors;
    }
    std::string scalarsType;
    std::set<std::string> headerTypes; // the types of the other headers
    for (const Json::Value& header : root["headers"])
    {
        if (header["name"].asString() == "scalars")
        {
            scalarsType = header["header_type"].asString();
        }
        else
        {
            headerTypes.insert(header["header_type"].asString());
        }
    }
    std::vector<std::pair<std::string, int>> matches; // name, bits
    std::string fields;                               // the metadata fields, for the message
    const std::string suffix = "." + name;
    for (const Json::Value& type : root["header_types"])
    {
        if (type["name"].asString() != scalarsType)
        {
            continue;
        }
        for (const Json::Value& f : type["fields"])
        {
            std::string candidate = f[0].asString();
            const size_t dot = candidate.find('.');
            if (dot == std::string::npos)
            {
                continue; // a temporary or padding
            }
            if (headerTypes.count(candidate.substr(0, dot)))
            {
                continue; // a copy of a header's field (PSA standard metadata)
            }
            fields += (fields.empty() ? "" : ", ") + candidate;
            bool endsWith =
                candidate.size() > suffix.size() &&
                candidate.compare(candidate.size() - suffix.size(), suffix.size(), suffix) == 0;
            if (candidate == name || endsWith)
            {
                matches.emplace_back(candidate, f[1].asInt());
            }
        }
    }
    if (matches.empty())
    {
        return "the P4 program has no metadata field \"" + name + "\" for " + attribute +
               "; its metadata fields: " + (fields.empty() ? std::string("none") : fields);
    }
    if (matches.size() > 1)
    {
        std::string names;
        for (const auto& m : matches)
        {
            names += (names.empty() ? "" : ", ") + m.first;
        }
        return "several metadata fields match " + attribute + " \"" + name + "\": " + names +
               "; give the full name";
    }
    if (matches[0].second > 64)
    {
        return "the field " + matches[0].first + " (" + attribute + ") has " +
               std::to_string(matches[0].second) + " bits, at most 64";
    }
    *field = "scalars." + matches[0].first;
    return "";
}

} // namespace ns3
