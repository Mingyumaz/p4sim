/*
 * Copyright (c) 2026 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#include "p4-flow-table-internal.h"

#include <initializer_list>
#include <sstream>

namespace ns3
{

void
P4FlowTableLoader::Program::Read(const std::string& json, Cli cli)
{
    Json::Value root;
    Json::CharReaderBuilder builder;
    std::string errors;
    std::istringstream in(json);
    usable = Json::parseFromStream(builder, in, &root, &errors) && root.isObject();
    if (!usable)
    {
        return;
    }
    auto list = [&](const Json::Value& object, const char* key) -> const Json::Value& {
        static const Json::Value empty(Json::arrayValue);
        if (!object.isMember(key))
        {
            return empty;
        }
        if (!object[key].isArray())
        {
            usable = false;
            return empty;
        }
        return object[key];
    };
    auto has = [&](const Json::Value& object, std::initializer_list<const char*> keys) {
        for (const char* key : keys)
        {
            if (!object.isObject() || !object.isMember(key))
            {
                usable = false;
                return false;
            }
        }
        return true;
    };

    for (const Json::Value& a : list(root, "actions"))
    {
        if (!has(a, {"name", "id", "runtime_data"}) || !a["runtime_data"].isArray())
        {
            usable = false;
            return;
        }
        Action action{a["name"].asString(), {}};
        for (const Json::Value& p : a["runtime_data"])
        {
            if (!has(p, {"name", "bitwidth"}) || !p["bitwidth"].isInt())
            {
                usable = false;
                return;
            }
            action.widths.push_back(p["bitwidth"].asInt());
        }
        actions[action.name] = action;
    }

    // The width of a header field, as get_header_type() and get_field_bitwidth()
    auto fieldWidth = [&](const std::string& header, const std::string& field, int* width) {
        for (const Json::Value& h : list(root, "headers"))
        {
            if (h["name"].asString() != header)
            {
                continue;
            }
            for (const Json::Value& t : list(root, "header_types"))
            {
                if (t["name"].asString() != h["header_type"].asString())
                {
                    continue;
                }
                for (const Json::Value& f : t["fields"])
                {
                    if (f.isArray() && f.size() >= 2 && f[0].asString() == field)
                    {
                        if (!f[1].isInt())
                        {
                            return false;
                        }
                        *width = f[1].asInt();
                        return true;
                    }
                }
                return false;
            }
            return false;
        }
        return false;
    };

    for (const Json::Value& pipeline : list(root, "pipelines"))
    {
        // An action profile of the same name as an earlier one replaces it
        for (const Json::Value& p : list(pipeline, "action_profiles"))
        {
            if (!has(p, {"name", "id"}))
            {
                return;
            }
            profiles[p["name"].asString()] =
                NewProfile(p["name"].asString(), p.isMember("selector"));
        }
        if (!has(pipeline, {"tables"}))
        {
            return;
        }
        for (const Json::Value& t : list(pipeline, "tables"))
        {
            if (!has(t, {"name", "id", "match_type", "type", "support_timeout", "actions", "key"}))
            {
                return;
            }
            Table table;
            table.name = t["name"].asString();
            std::string type = t["type"].asString();
            if (!MatchTypeFrom(t["match_type"], &table.type) ||
                (type != "simple" && type != "indirect" && type != "indirect_ws"))
            {
                usable = false;
                return;
            }
            table.tableType = type == "simple"     ? TableType::SIMPLE
                              : type == "indirect" ? TableType::INDIRECT
                                                   : TableType::INDIRECT_WS;
            table.timeout = t["support_timeout"].asBool();
            for (const Json::Value& name : t["actions"])
            {
                if (actions.count(name.asString()) == 0)
                {
                    usable = false;
                    return;
                }
                table.actions.insert(name.asString());
            }
            if (table.tableType != TableType::SIMPLE)
            {
                // The table's action profile gets its actions; in the old JSON
                // format the table names a profile of its own
                ActionProfile* profile = nullptr;
                if (t.isMember("action_profile"))
                {
                    auto it = profiles.find(t["action_profile"].asString());
                    profile = (it == profiles.end()) ? nullptr : &it->second;
                }
                else if (t.isMember("act_prof_name"))
                {
                    std::string name = t["act_prof_name"].asString();
                    profile = &profiles[name];
                    *profile = NewProfile(name, t.isMember("selector"));
                }
                if (!profile)
                {
                    usable = false;
                    return;
                }
                profile->actions.insert(table.actions.begin(), table.actions.end());
                profileRefs[profile->serial]++;
                table.profile = profile->name;
                table.profileSerial = profile->serial;
            }
            for (const Json::Value& k : t["key"])
            {
                KeyField field{MatchType::EXACT, 1};
                if (!has(k, {"target", "match_type"}) ||
                    !MatchTypeFrom(k["match_type"], &field.type))
                {
                    usable = false;
                    return;
                }
                const Json::Value& target = k["target"];
                if (field.type == MatchType::VALID)
                {
                    usable = usable && target.isString();
                }
                else if (!target.isArray() || target.size() < 2)
                {
                    usable = false;
                }
                else if (target[1].asString() != "$valid$" &&
                         !fieldWidth(target[0].asString(), target[1].asString(), &field.width))
                {
                    usable = false;
                }
                if (!usable)
                {
                    return;
                }
                table.key.push_back(field);
            }
            tables[table.name] = table;
        }
    }

    for (const Json::Value& m : list(root, "meter_arrays"))
    {
        if (!has(m, {"name", "id", "type", "rate_count"}))
        {
            return;
        }
        Meter meter;
        meter.name = m["name"].asString();
        meter.direct = m.isMember("is_direct") && m["is_direct"].asBool();
        if (meter.direct)
        {
            if (!has(m, {"binding"}))
            {
                return;
            }
            meter.binding = true;
            meter.table = m["binding"].asString();
        }
        else if (!has(m, {"size"}))
        {
            return;
        }
        std::string type = m["type"].asString();
        if ((type != "packets" && type != "bytes") || !m["rate_count"].isInt())
        {
            usable = false;
            return;
        }
        meter.rateCount = m["rate_count"].asInt();
        meters[meter.name] = meter;
    }
    for (const Json::Value& c : list(root, "counter_arrays"))
    {
        if (!has(c, {"name", "id", "is_direct"}))
        {
            return;
        }
        Counter counter;
        counter.name = c["name"].asString();
        counter.direct = c["is_direct"].asBool();
        if (!has(c, {counter.direct ? "binding" : "size"}))
        {
            return;
        }
        counter.table = counter.direct ? c["binding"].asString() : "";
        counters[counter.name] = counter;
    }
    for (const Json::Value& r : list(root, "register_arrays"))
    {
        if (!has(r, {"name", "id", "size", "bitwidth"}))
        {
            return;
        }
        registers.insert(r["name"].asString());
    }
    for (const Json::Value& c : list(root, "calculations"))
    {
        if (!has(c, {"name", "algo"}))
        {
            return;
        }
        // A name that is no string never matches a name in a command
        const Json::Value& algo = c["algo"];
        if (c["name"].isString() && algo.isString() &&
            (algo.asString() == "crc16_custom" || algo.asString() == "crc32_custom"))
        {
            crcCalcs[c["name"].asString()] = algo.asString() == "crc16_custom" ? 16 : 32;
        }
    }
    for (const Json::Value& v : list(root, "parse_vsets"))
    {
        if (!has(v, {"name", "id", "compressed_bitwidth"}))
        {
            return;
        }
        const Json::Value& width = v["compressed_bitwidth"];
        parseVsets[v["name"].asString()] = width.isInt() ? width.asInt() : -1;
    }
    if (cli == Cli::PSA_SWITCH)
    {
        // load_json_psa(): the Meter externs are meter arrays too
        for (const Json::Value& e : list(root, "extern_instances"))
        {
            if (!has(e, {"type"}) || e["type"].asString() != "Meter")
            {
                if (!usable)
                {
                    return;
                }
                continue;
            }
            if (!has(e, {"name", "id"}))
            {
                return;
            }
            Meter meter;
            meter.name = e["name"].asString();
            for (const Json::Value& attribute : e["attribute_values"])
            {
                const Json::Value& value = attribute["value"];
                std::string name = attribute["name"].asString();
                if (name == "is_direct")
                {
                    // value == True in Python: true or 1
                    meter.direct = (value.isBool() && value.asBool()) ||
                                   (value.isIntegral() && !value.isBool() && value.asInt64() == 1);
                }
                else if (name == "rate_count")
                {
                    meter.rateCount = value.isInt() ? value.asInt() : -1;
                }
            }
            meters[meter.name] = meter;
        }
    }

    std::vector<std::string> names;
    auto build = [&](const auto& map, Suffixes* suffixes) {
        names.clear();
        for (const auto& entry : map)
        {
            names.push_back(entry.first);
        }
        BuildSuffixes(names, suffixes);
    };
    build(tables, &tableSuffixes);
    build(profiles, &profileSuffixes);
    build(actions, &actionSuffixes);
    build(meters, &meterSuffixes);
    build(counters, &counterSuffixes);
    build(parseVsets, &parseVsetSuffixes);
    names.assign(registers.begin(), registers.end());
    BuildSuffixes(names, &registerSuffixes);
}

} // namespace ns3
