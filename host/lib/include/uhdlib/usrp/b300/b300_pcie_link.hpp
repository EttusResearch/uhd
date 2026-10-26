//
// Copyright 2025 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhd/rfnoc/rfnoc_types.hpp>
#include <uhd/types/device_addr.hpp>
#include <uhdlib/transport/link_base.hpp>
#include <uhdlib/transport/links.hpp>
#include <uhdlib/usrp/b300/b300_pcie_fifo.hpp>
#include <uhdlib/usrp/b300/b300_pcie_session.hpp>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace uhd { namespace usrp { namespace b300 {

/**
 * Frame buffer implementation for B300 PCIe transport
 */
class b300_pcie_frame_buff : public uhd::transport::frame_buff
{
public:
    b300_pcie_frame_buff()
    {
        _data = nullptr;
    }

    // Get a reference to the internal FIFO data pointer so it can be modified
    // by the acquire operation
    uint64_t** get_fifo_ptr_ref()
    {
        return reinterpret_cast<uint64_t**>(&_data);
    }
};

/**
 * B300 PCIe transport link implementation.
 * Creates and manages FIFOs for data transport over PCIe.
 *
 * RX batching: every receive, acquire, and release is a system call and, in the
 * driver, a read or write of a PCIe register, which is expensive on low-end
 * and embedded hosts. For sample-data links the link therefore acquires several
 * frames from the FIFO at once, hands them out one by one, and returns frames to
 * the FIFO in groups. To make this effective at high data rates, a blocking
 * acquire waits for as many frames as arrive within the latency budget (derived
 * from the measured frame period), but for at most RX_BATCH_WAIT_MS: if fewer
 * frames arrive, for example at the end of a burst, it falls back to waiting for
 * a single frame with the caller's timeout, so data is never held back for
 * longer. At low sample rates a frame takes longer than the budget, so the link
 * waits for one frame only and adds no latency. The batch size is also limited by
 * the ring size, and batching is not used on Windows. The receive side of a link
 * is used by one thread at a time.
 */
class b300_pcie_link : public uhd::transport::recv_link_base<b300_pcie_link>,
                       public uhd::transport::send_link_base<b300_pcie_link>
{
public:
    using sptr = std::shared_ptr<b300_pcie_link>;

    //! Default RX batching latency budget in microseconds
    static constexpr uint32_t DEFAULT_RX_BATCH_LATENCY_US = 200;

    /**
     * Create a new B300 PCIe link
     *
     * \param session The PCIe session
     * \param instance DMA channel number
     * \param release_cb Callback to call when link is destroyed
     * \param params Link parameters
     * \param rx_batch_latency_us Latency budget for batching RX sample frames
     *        (microseconds, 0 disables batching). See the class documentation.
     * \return Shared pointer to the created link
     */
    static sptr make(b300_pcie_session::sptr session,
        uint32_t instance,
        std::function<void(uint32_t)>&& release_cb,
        const uhd::transport::link_params_t& params,
        uhd::rfnoc::chdr_w_t chdr_w,
        uint32_t rx_batch_latency_us = DEFAULT_RX_BATCH_LATENCY_US);

    /**
     * Create a new B300 PCIe link
     *
     * \param session The PCIe session
     * \param instance DMA channel number
     * \param release_cb Callback to call when link is destroyed
     * \param default_params Default link parameters
     * \param hints User hints to override default parameters. In addition to the
     *        frame/buffer size hints, `recv_batch_latency_us` sets the RX batching
     *        latency budget (default DEFAULT_RX_BATCH_LATENCY_US, 0 disables).
     * \param recv_buff_size Output parameter for actual receive buffer size
     * \param send_buff_size Output parameter for actual send buffer size
     * \return Shared pointer to the created link
     */
    static sptr make(b300_pcie_session::sptr session,
        uint32_t instance,
        std::function<void(uint32_t)>&& release_cb,
        const uhd::transport::link_params_t& default_params,
        const uhd::device_addr_t& hints,
        size_t& recv_buff_size,
        size_t& send_buff_size,
        uhd::rfnoc::chdr_w_t chdr_w);

    /**
     * Destructor
     */
    ~b300_pcie_link();

    /**
     * Get the physical adapter ID used for this link
     */
    uhd::transport::adapter_id_t get_send_adapter_id() const override;

    /**
     * Get the physical adapter ID used for this link
     */
    uhd::transport::adapter_id_t get_recv_adapter_id() const override;

    /**
     * Check if this link supports out-of-order send buffer release
     */
    bool supports_send_buff_out_of_order() const override
    {
        return false;
    }

    /**
     * Check if this link supports out-of-order receive buffer release
     */
    bool supports_recv_buff_out_of_order() const override
    {
        return false;
    }

private:
    using recv_link_base_t = uhd::transport::recv_link_base<b300_pcie_link>;
    using send_link_base_t = uhd::transport::send_link_base<b300_pcie_link>;

    // Friend declarations to allow base classes to call private methods
    friend recv_link_base_t;
    friend send_link_base_t;

    /**
     * Constructor
     *
     * \param session The PCIe session
     * \param instance DMA channel number
     * \param release_cb Callback to call when link is destroyed
     * \param params Link parameters
     * \param rx_batch_latency_us RX batching latency budget in microseconds
     */
    b300_pcie_link(b300_pcie_session::sptr session,
        uint32_t instance,
        std::function<void(uint32_t)>&& release_cb,
        const uhd::transport::link_params_t& params,
        uhd::rfnoc::chdr_w_t chdr_w,
        uint32_t rx_batch_latency_us);

    // Methods called by recv_link_base
    size_t get_recv_buff_derived(uhd::transport::frame_buff& buff, int32_t timeout_ms);
    void release_recv_buff_derived(uhd::transport::frame_buff& buff);

    // Methods called by send_link_base
    bool get_send_buff_derived(uhd::transport::frame_buff& buff, int32_t timeout_ms);
    void release_send_buff_derived(uhd::transport::frame_buff& buff);

    // Flush the receive buffer to handle overflow/underflow conditions
    void _flush_rx_buff();

    // Return frames the application has given back to the FIFO. With
    // release_all, also return frames acquired from the FIFO but not handed
    // out yet (only when shutting down).
    void _release_rx_frames(bool release_all);

    // Wait until DMA stream is ready (not busy)
    void _wait_until_stream_ready();

    // Reference to the PCIe session
    b300_pcie_session::sptr _b300_session;

    // DMA channel index
    const uint32_t _fifo_instance;

    // Callback when link is released
    std::function<void(uint32_t)> _release_cb;

    // Link parameters
    const uhd::transport::link_params_t _link_params;

    // CHDR width
    const uhd::rfnoc::chdr_w_t _chdr_w;

    // Recv and send FIFO objects
    b300_pcie_fifo::sptr _recv_fifo, _send_fifo;

    // Frame buffer objects for reuse
    std::vector<b300_pcie_frame_buff> _recv_buffs;
    std::vector<b300_pcie_frame_buff> _send_buffs;

    // RX batching state (see class documentation)
    const uint32_t _rx_latency_us; // latency budget in microseconds, 0 = disabled
    bool _rx_batching          = false; // batching is used on this link
    size_t _rx_batch_max       = 1; // max frames acquired at once, limited by the ring
    uint64_t* _rx_batch_next   = nullptr; // next acquired frame to hand out
    size_t _rx_batch_left      = 0; // frames acquired but not yet handed out
    size_t _rx_pending_release = 0; // frames returned by the app, not yet released
    size_t _rx_unreleased      = 0; // frames acquired from the FIFO, not yet released
    size_t _rx_avail_frames    = 0; // frames the FIFO reported as still available
    double _rx_frame_period_us = 0.0; // estimated time between frames
    bool _rx_have_last_acquire = false;
    std::chrono::steady_clock::time_point _rx_last_acquire;

    // Control link poll throttling. The control endpoint polls the control link
    // with a zero timeout in a tight loop, which costs a system call and PCIe
    // register accesses each time. While no request was sent recently, idle polls
    // return without calling the driver if the previous poll was very recent.
    const bool _is_ctrl_link;
    std::atomic<int64_t> _ctrl_last_send_ns{0};
    std::chrono::steady_clock::time_point _ctrl_last_poll;

    // Adapter ID info
    uhd::transport::adapter_id_t _adapter_id;
};

}}} // namespace uhd::usrp::b300
