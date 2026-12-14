/*
 * Copyright (c) 2025 TU Dresden
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Mingyu Ma <mingyu.ma@tu-dresden.de>
 */

#ifndef P4_PROGRAM_CORE_H
#define P4_PROGRAM_CORE_H

#include "ns3/packet.h"

#include <bm/bm_sim/packet.h>
#include <bm/bm_sim/phv.h>
#include <bm/bm_sim/switch.h>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class P4WarnOnceThreadsTestCase;

namespace ns3
{

/**
 * @ingroup p4sim
 * @brief A P4 program running on BMv2 in an ns-3 simulation.
 *
 * The target supplies the packet path and the state of its ports and queues.
 */
class P4ProgramCore : public bm::Switch
{
  public:
    // === override ===
    /**
     * @brief [Deprecated] Receive a packet from the network, using ReceivePacket instead.
     * @param port_num the port number
     * @param buffer the buffer
     * @param len the length of the buffer
     */
    int receive_(uint32_t port_num, const char* buffer, int len) override;

    /**
     * @brief Call this function after initialization of the switch to start the switch
     */
    void start_and_return_() override;

    /**
     *  @brief Notify the switch of a configuration swap
     */
    void swap_notify_() override;

    // === Counters and meters of the runtime API (runtime CLI, P4RuntimeApi) ===
    // A PSA or PNA program declares Counter and Meter as externs, which keep
    // their own arrays (utils/psa_externs). As in BMv2's psa_switch, these calls
    // reach the extern of that name; any other name goes to BMv2's counter and
    // meter arrays, as before (v1model, direct counters and meters).

    /// @brief Read a counter (runtime API)
    bm::Counter::CounterErrorCode read_counters(
        bm::cxt_id_t cxt_id,
        const std::string& counter_name,
        size_t index,
        bm::MatchTableAbstract::counter_value_t* bytes,
        bm::MatchTableAbstract::counter_value_t* packets) override;

    /// @brief Reset all counters of a counter array (runtime API)
    bm::Counter::CounterErrorCode reset_counters(bm::cxt_id_t cxt_id,
                                                 const std::string& counter_name) override;

    /// @brief Write a counter (runtime API)
    bm::Counter::CounterErrorCode write_counters(
        bm::cxt_id_t cxt_id,
        const std::string& counter_name,
        size_t index,
        bm::MatchTableAbstract::counter_value_t bytes,
        bm::MatchTableAbstract::counter_value_t packets) override;

    /// @brief Set the rates of all meters of a meter array (runtime API)
    bm::Meter::MeterErrorCode meter_array_set_rates(
        bm::cxt_id_t cxt_id,
        const std::string& meter_name,
        const std::vector<bm::Meter::rate_config_t>& configs) override;

    /// @brief Set the rates of one meter (runtime API)
    bm::Meter::MeterErrorCode meter_set_rates(
        bm::cxt_id_t cxt_id,
        const std::string& meter_name,
        size_t idx,
        const std::vector<bm::Meter::rate_config_t>& configs) override;

    /// @brief Read the rates of one meter (runtime API)
    bm::Meter::MeterErrorCode meter_get_rates(
        bm::cxt_id_t cxt_id,
        const std::string& meter_name,
        size_t idx,
        std::vector<bm::Meter::rate_config_t>* configs) override;

    /// @brief Unset the rates of one meter (runtime API)
    bm::Meter::MeterErrorCode meter_reset_rates(bm::cxt_id_t cxt_id,
                                                const std::string& meter_name,
                                                size_t idx) override;

    /**
     * @brief Find a field of the user metadata in a P4 program
     * @param config the BMv2 JSON of the program
     * @param name the name: "rank" finds "<struct type>.rank" of the user
     *        metadata, the full name "<struct type>.rank" that field alone
     * @param attribute the attribute that gave the name ("RankField"), for the message
     * @param field gets its name in the PHV, "scalars.<struct type>.rank"
     * @return an error message (no such field, several, more than 64 bits);
     *         empty if \p field is set
     */
    static std::string FindMetadataField(const std::string& config,
                                         const std::string& name,
                                         const std::string& attribute,
                                         std::string* field);

  protected:
    /// @param enableSwap whether BMv2 may replace the program
    explicit P4ProgramCore(bool enableSwap);
    ~P4ProgramCore() override = default;

    /// Print a warning on stderr, once per switch and text; also from a runtime
    /// call, while the simulation runs
    void WarnOnce(const std::string& message);

    /// A field of the PHV, found by its name once per program: the index of its
    /// header in the PHV and its offset in the header. Every PHV of a program
    /// has the same headers, so these find the field in any of them without
    /// the string hash and map lookup of PHV::get_field(name). Each core finds
    /// the fields it uses on every packet at the first packet after the start
    /// and after a swap (ProgramSwapped()).
    struct PhvField
    {
        int header{-1}; ///< the header's index in the PHV; -1: the program has no such field
        int offset{0};  ///< the field's offset in its header

        /// @return the program has the field
        bool Exists() const
        {
            return header >= 0;
        }

        /// @param phv a PHV of the program
        /// @return the field in \p phv
        bm::Field& In(bm::PHV* phv) const
        {
            return phv->get_field(static_cast<bm::header_id_t>(header), offset);
        }
    };

    /**
     * @brief Find a field by name in a PHV
     * @param phv a PHV of the program
     * @param name the field's name, also an alias (intrinsic_metadata.*); empty: none
     * @return its header and offset; header -1 if the program has no such field
     */
    static PhvField FindField(bm::PHV* phv, const std::string& name);

    /**
     * @param field a field of the program
     * @param name its name, for the message
     * @return \p field; ends the simulation if the program has no such field
     */
    PhvField Required(PhvField field, std::string_view name) const;

    /// Copy the bytes of a BMv2 packet into an ns-3 packet.
    static Ptr<Packet> MakeNs3Packet(std::unique_ptr<bm::Packet>&& bm_packet)
    {
        // Create a new ns3::Packet using the data buffer
        char* bm_buf = bm_packet.get()->data();
        size_t len = bm_packet.get()->get_data_size();
        Ptr<Packet> ns_packet = Create<Packet>((uint8_t*)(bm_buf), len);

        return ns_packet;
    }

    /**
     * @brief Copy an ns-3 frame into a new packet of the program.
     * @param nsPacket the frame
     * @param inPort its ingress port
     * @param beforeCreate record the packet ID after copying the frame
     * @return the BMv2 packet
     */
    template <typename BeforeCreate>
    std::unique_ptr<bm::Packet> MakeBmPacket(const Ptr<Packet>& nsPacket,
                                             int inPort,
                                             BeforeCreate beforeCreate)
    {
        int len = nsPacket->GetSize();
        // The frame goes straight into the buffer of the BMv2 packet, behind 512 bytes
        // of room for headers that the program adds
        bm::PacketBuffer buffer(len + 512);
        nsPacket->CopyData(reinterpret_cast<uint8_t*>(buffer.push(len)), len);
        beforeCreate(m_packetId);
        std::unique_ptr<bm::Packet> bm_packet(
            new_packet_ptr(inPort, m_packetId++, len, std::move(buffer)));

        return bm_packet;
    }

    int m_p4SwitchId; //!< ID of the switch

  private:
    /// Calls WarnOnce() from several threads
    friend class ::P4WarnOnceThreadsTestCase;

    uint64_t m_packetId{0};           //!< Packet ID
    std::set<std::string> m_warnings; //!< printed by WarnOnce()
    std::mutex m_warningsMutex; //!< guards m_warnings: a runtime call may warn (reset_state())
};

} // namespace ns3

#endif // P4_PROGRAM_CORE_H
