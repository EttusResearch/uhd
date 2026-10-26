// Copyright 2025 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "b300_regs.hpp"
#include <uhd/exception.hpp>
#include <uhd/utils/log.hpp>
#include <uhd/utils/platform.hpp>
#include <uhd/utils/safe_call.hpp>
#include <uhdlib/transport/adapter.hpp>
#include <uhdlib/usrp/b300/b300_pcie_link.hpp>
#include <boost/format.hpp>
#include <algorithm>
#include <chrono>
#include <thread>

using namespace uhd::usrp::b300;
using namespace uhd::transport;
using namespace std::chrono_literals;

//! Static page size
const size_t page_size = uhd::get_page_size();

namespace {
// Only links that carry sample data use RX batching. The control and flow control
// (STRS) links use small frames and must keep a low latency, so frame size is
// used to tell them apart.
constexpr size_t RX_BATCH_MIN_FRAME_SIZE = 4096;
// Maximum number of RX frames to acquire from the FIFO in one call
constexpr size_t RX_BATCH_MAX_FRAMES = 32;
// A batch may use at most 1/RX_BATCH_RING_DIVISOR of the ring, so that batching
// cannot tie up a large part of a small ring. This is a conservative choice, not a
// tuned value. With the default ring (8192 frames), RX_BATCH_MAX_FRAMES always
// applies. The divisor only matters for rings smaller than 4 * RX_BATCH_MAX_FRAMES.
constexpr size_t RX_BATCH_RING_DIVISOR = 4;
// Maximum time (in ms) to wait for a full batch. The driver only accepts whole
// milliseconds, so this is also the shortest wait possible. If fewer frames arrive
// in that time (for example at the end of a burst or after a sample rate change),
// the link waits for a single frame instead. Batching therefore never delays
// data by more than this.
constexpr uint32_t RX_BATCH_WAIT_MS = 1;
// The batch size depends on the frame period, which is the time between two
// frames. It is estimated from the time between two acquires, divided by the
// number of frames the second one returned. That only works while samples are
// streaming. After an idle period, the time since the last acquire says nothing
// about the sample rate. Gaps of this length or longer are therefore ignored.
// Otherwise a pause would make the frames look slow and batching would turn off.
constexpr double RX_MAX_FRAME_GAP_US = 20000.0;
// The control thread polls the control link in a tight loop with a zero timeout,
// and each poll costs a system call and PCIe register reads. When no response is
// expected, a poll that comes less than this long after the previous one returns
// right away, without calling the driver. The downside is that a message the
// device sends on its own can be noticed up to this much later.
constexpr std::chrono::microseconds CTRL_IDLE_POLL_INTERVAL{500};
// A response is likely to be pending for this long after a request was sent, so
// the throttling above is switched off during that time. Responses usually arrive
// within a millisecond, so this is generous. A response that takes longer is still
// received, but it can be delayed by up to CTRL_IDLE_POLL_INTERVAL.
constexpr std::chrono::milliseconds CTRL_EXPECT_RESPONSE_WINDOW{20};
class b300_pcie_adapter_info : public uhd::transport::adapter_info
{
public:
    explicit b300_pcie_adapter_info(const std::string& resource) : _resource(resource) {}
    ~b300_pcie_adapter_info(){};

    std::string to_string() override
    {
        return std::string("B300-PCIe:") + _resource;
    }

    bool operator==(const b300_pcie_adapter_info& rhs) const
    {
        return (_resource == rhs._resource);
    }

private:
    const std::string _resource;
};
} // namespace

/******************************************************************************
 * Structors
 *****************************************************************************/
b300_pcie_link::b300_pcie_link(b300_pcie_session::sptr session,
    uint32_t instance,
    std::function<void(uint32_t)>&& release_cb,
    const link_params_t& params,
    uhd::rfnoc::chdr_w_t chdr_w,
    uint32_t rx_batch_latency_us)
    : recv_link_base_t(params.num_recv_frames, params.recv_frame_size)
    , send_link_base_t(params.num_send_frames, params.send_frame_size)
    , _b300_session(session)
    , _fifo_instance(instance)
    , _release_cb(std::move(release_cb))
    , _link_params(params)
    , _chdr_w(chdr_w)
    , _rx_latency_us(rx_batch_latency_us)
    , _is_ctrl_link(instance == 0)
{
    UHD_LOG_TRACE("B300", "Creating B300 PCIe link for channel " << instance);
    UHD_LOG_TRACE("B300", "Using page size: " << page_size);

    UHD_LOG_DEBUG("B300",
        boost::format("B300 PCIe RX transport configured with frame size = %u, "
                      "#frames = %u, buffer size = %u")
            % _link_params.recv_frame_size % _link_params.num_recv_frames
            % (_link_params.recv_frame_size * _link_params.num_recv_frames));

    UHD_LOG_DEBUG("B300",
        boost::format("B300 PCIe TX transport configured with frame size = %u, "
                      "#frames = %u, buffer size = %u")
            % _link_params.send_frame_size % _link_params.num_send_frames
            % (_link_params.send_frame_size * _link_params.num_send_frames));

    // --- DMA Register Configuration ---
    // 1. Disable and clear DMA streams in case last shutdown was unclean
    _b300_session->poke32(PCIE_TX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance),
        DMA_CTRL_DISABLED | DMA_CTRL_CLEAR_STB);
    _b300_session->poke32(PCIE_RX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance),
        DMA_CTRL_DISABLED | DMA_CTRL_CLEAR_STB);

    _wait_until_stream_ready();

    // 2. Configure frame width
    // DMA register expects frame size in units of (CHDR_width_in_bits / 8) bytes
    const size_t chdr_word_size = uhd::rfnoc::chdr_w_to_bits(_chdr_w) / 8;
    _b300_session->poke32(PCIE_TX_DMA_REG(DMA_FRAME_SIZE_REG, _fifo_instance),
        static_cast<uint32_t>(_link_params.send_frame_size / chdr_word_size));
    _b300_session->poke32(PCIE_RX_DMA_REG(DMA_FRAME_SIZE_REG, _fifo_instance),
        static_cast<uint32_t>(_link_params.recv_frame_size / chdr_word_size));


    // Create FIFOs
    _recv_fifo = _b300_session->create_rx_fifo(_fifo_instance);
    _send_fifo = _b300_session->create_tx_fifo(_fifo_instance + B300_TX_FIFO_OFFSET);

    // Make sure FIFOs were created successfully
    if (_recv_fifo && _send_fifo) {
        _rx_batch_max = std::min(
            RX_BATCH_MAX_FRAMES, _link_params.num_recv_frames / RX_BATCH_RING_DIVISOR);
#ifdef _WIN32
        // The Windows FIFO backend requests the full count from the driver but
        // tracks only the contiguous part, so a batch that wraps around the ring
        // would desynchronize its bookkeeping. Keep one frame per acquire there.
        _rx_batching = false;
#else
        _rx_batching = _rx_latency_us > 0
                       && _link_params.recv_frame_size >= RX_BATCH_MIN_FRAME_SIZE
                       && _rx_batch_max >= 2;
#endif
        if (_rx_batching) {
            UHD_LOG_DEBUG("B300",
                "RX frame batching enabled on channel "
                    << instance << " with latency budget " << _rx_latency_us << " us");
        }

        // Initialize FIFOs
        _recv_fifo->configure(
            (_link_params.recv_frame_size * _link_params.num_recv_frames)
            / sizeof(uint64_t));

        _send_fifo->configure(
            (_link_params.send_frame_size * _link_params.num_send_frames)
            / sizeof(uint64_t));

        // Start FIFOs
        _recv_fifo->start();
        _send_fifo->start();

        // Flush stale RX data before enabling the DMA streams.
        UHD_SAFE_CALL(_flush_rx_buff());

        // 3. Configure 64-bit word flipping and enable DMA streams
        _b300_session->poke32(PCIE_TX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance),
            DMA_CTRL_SW_BUF_U64 | DMA_CTRL_ENABLED);
        _b300_session->poke32(PCIE_RX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance),
            DMA_CTRL_SW_BUF_U64 | DMA_CTRL_ENABLED);
    } else {
        throw uhd::runtime_error("Could not create B300 PCIe link!");
    }

    // Preallocate frame_buffs
    _recv_buffs.reserve(_link_params.num_recv_frames);
    _send_buffs.reserve(_link_params.num_send_frames);

    for (size_t i = 0; i < _link_params.num_recv_frames; i++) {
        _recv_buffs.emplace_back();
        recv_link_base_t::preload_free_buff(&_recv_buffs.back());
    }

    for (size_t i = 0; i < _link_params.num_send_frames; i++) {
        _send_buffs.emplace_back();
        send_link_base_t::preload_free_buff(&_send_buffs.back());
    }

    // Create adapter info and register it to get adapter_id
    auto info   = b300_pcie_adapter_info(_b300_session->get_resource());
    auto& ctx   = uhd::transport::adapter_ctx::get();
    _adapter_id = ctx.register_adapter(info);
}

b300_pcie_link::~b300_pcie_link()
{
    UHD_LOG_TRACE("B300", "Destroying B300 PCIe link for channel " << _fifo_instance);

    try {
        // Call release callback
        if (_release_cb) {
            _release_cb(_fifo_instance);
        }

        // --- Disable and clear DMA streams during link cleanup ---
        _b300_session->poke32(PCIE_TX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance),
            DMA_CTRL_DISABLED | DMA_CTRL_CLEAR_STB);
        _b300_session->poke32(PCIE_RX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance),
            DMA_CTRL_DISABLED | DMA_CTRL_CLEAR_STB);

        // Flush any pending buffers
        UHD_SAFE_CALL(_release_rx_frames(true));
        UHD_SAFE_CALL(_flush_rx_buff());

        // Stop FIFOs
        if (_recv_fifo) {
            _recv_fifo->stop();
        }
        if (_send_fifo) {
            _send_fifo->stop();
        }

    } catch (const std::exception& ex) {
        UHD_LOG_ERROR("B300", "Error during B300 PCIe link cleanup: " << ex.what());
    }
}

/******************************************************************************
 * Factory function
 *****************************************************************************/
b300_pcie_link::sptr b300_pcie_link::make(b300_pcie_session::sptr session,
    uint32_t instance,
    std::function<void(uint32_t)>&& release_cb,
    const link_params_t& params,
    uhd::rfnoc::chdr_w_t chdr_w,
    uint32_t rx_batch_latency_us)
{
    return sptr(new b300_pcie_link(
        session, instance, std::move(release_cb), params, chdr_w, rx_batch_latency_us));
}

b300_pcie_link::sptr b300_pcie_link::make(b300_pcie_session::sptr session,
    uint32_t instance,
    std::function<void(uint32_t)>&& release_cb,
    const link_params_t& default_params,
    const uhd::device_addr_t& hints,
    size_t& recv_buff_size,
    size_t& send_buff_size,
    uhd::rfnoc::chdr_w_t chdr_w)
{
    UHD_ASSERT_THROW(default_params.num_recv_frames != 0);
    UHD_ASSERT_THROW(default_params.num_send_frames != 0);
    UHD_ASSERT_THROW(default_params.recv_frame_size != 0);
    UHD_ASSERT_THROW(default_params.send_frame_size != 0);
    UHD_ASSERT_THROW(default_params.recv_buff_size != 0);
    UHD_ASSERT_THROW(default_params.send_buff_size != 0);

    // Initialize xport_params
    link_params_t link_params = default_params;

    // The kernel buffer for this transport must be (num_frames * frame_size) big. Unlike
    // ethernet, where the kernel buffer size is independent of the circular buffer size
    // for the transport, it is possible for users to over constrain the system when they
    // set the num_frames and the buff_size. So we give buff_size priority over num_frames
    // and throw an error if they conflict.

    // RX
    link_params.recv_frame_size =
        hints.cast<size_t>("recv_frame_size", default_params.recv_frame_size);

    size_t usr_num_recv_frames =
        hints.cast<size_t>("num_recv_frames", default_params.num_recv_frames);
    size_t usr_recv_buff_size =
        hints.cast<size_t>("recv_buff_size", default_params.recv_buff_size);

    if (hints.has_key("recv_buff_size")) {
        if (usr_recv_buff_size % page_size != 0) {
            throw uhd::value_error(
                (boost::format("recv_buff_size must be multiple of %d") % page_size)
                    .str());
        }
    }

    if (hints.has_key("recv_frame_size") and hints.has_key("num_recv_frames")) {
        if (usr_num_recv_frames * link_params.recv_frame_size % page_size != 0) {
            throw uhd::value_error(
                (boost::format(
                     "num_recv_frames * recv_frame_size must be an even multiple of %d")
                    % page_size)
                    .str());
        }
    }

    if (hints.has_key("num_recv_frames") and hints.has_key("recv_buff_size")) {
        if (usr_recv_buff_size < link_params.recv_frame_size) {
            throw uhd::value_error("recv_buff_size must be equal to or greater than "
                                   "(num_recv_frames * recv_frame_size)");
        }

        if ((usr_recv_buff_size / link_params.recv_frame_size) != usr_num_recv_frames) {
            throw uhd::value_error(
                "Conflicting values for recv_buff_size and num_recv_frames");
        }
    }

    if (hints.has_key("recv_buff_size")) {
        link_params.num_recv_frames = std::max<size_t>(
            1, usr_recv_buff_size / link_params.recv_frame_size); // Round down
    } else if (hints.has_key("num_recv_frames")) {
        link_params.num_recv_frames = usr_num_recv_frames;
    }

    if (link_params.num_recv_frames * link_params.recv_frame_size % page_size != 0) {
        throw uhd::value_error(
            (boost::format(
                 "num_recv_frames * recv_frame_size must be an even multiple of %d")
                % page_size)
                .str());
    }

    // TX
    link_params.send_frame_size =
        hints.cast<size_t>("send_frame_size", default_params.send_frame_size);

    size_t usr_num_send_frames =
        hints.cast<size_t>("num_send_frames", default_params.num_send_frames);
    size_t usr_send_buff_size =
        hints.cast<size_t>("send_buff_size", default_params.send_buff_size);

    if (hints.has_key("send_buff_size")) {
        if (usr_send_buff_size % page_size != 0) {
            throw uhd::value_error(
                (boost::format("send_buff_size must be multiple of %d") % page_size)
                    .str());
        }
    }

    if (hints.has_key("send_frame_size") and hints.has_key("num_send_frames")) {
        if (usr_num_send_frames * link_params.send_frame_size % page_size != 0) {
            throw uhd::value_error(
                (boost::format(
                     "num_send_frames * send_frame_size must be an even multiple of %d")
                    % page_size)
                    .str());
        }
    }

    if (hints.has_key("num_send_frames") and hints.has_key("send_buff_size")) {
        if (usr_send_buff_size < link_params.send_frame_size) {
            throw uhd::value_error("send_buff_size must be equal to or greater than "
                                   "(num_send_frames * send_frame_size)");
        }

        if ((usr_send_buff_size / link_params.send_frame_size) != usr_num_send_frames) {
            throw uhd::value_error(
                "Conflicting values for send_buff_size and num_send_frames");
        }
    }

    if (hints.has_key("send_buff_size")) {
        link_params.num_send_frames = std::max<size_t>(
            1, usr_send_buff_size / link_params.send_frame_size); // Round down
    } else if (hints.has_key("num_send_frames")) {
        link_params.num_send_frames = usr_num_send_frames;
    }

    if (link_params.num_send_frames * link_params.send_frame_size % page_size != 0) {
        throw uhd::value_error(
            (boost::format(
                 "num_send_frames * send_frame_size must be an even multiple of %d")
                % page_size)
                .str());
    }

    recv_buff_size = link_params.num_recv_frames * link_params.recv_frame_size;
    send_buff_size = link_params.num_send_frames * link_params.send_frame_size;

    const uint32_t rx_batch_latency_us = static_cast<uint32_t>(std::max<int32_t>(0,
        hints.cast<int32_t>(
            "recv_batch_latency_us", static_cast<int32_t>(DEFAULT_RX_BATCH_LATENCY_US))));

    return b300_pcie_link::sptr(new b300_pcie_link(session,
        instance,
        std::move(release_cb),
        link_params,
        chdr_w,
        rx_batch_latency_us));
}

/******************************************************************************
 * Link API methods
 *****************************************************************************/
size_t b300_pcie_link::get_recv_buff_derived(frame_buff& buff, int32_t timeout_ms)
{
    // This will modify the data pointer in buff if successful:
    uint64_t** data_ptr = static_cast<b300_pcie_frame_buff&>(buff).get_fifo_ptr_ref();
    const size_t frame_elems = _link_params.recv_frame_size / sizeof(uint64_t);

    if (_is_ctrl_link && timeout_ms == 0) {
        // Polls with no wait must not block (the control transport holds its lock
        // while calling this). While no request was sent recently, skip the
        // driver call if the last poll was less than CTRL_IDLE_POLL_INTERVAL ago.
        const auto now        = std::chrono::steady_clock::now();
        const auto since_send = std::chrono::nanoseconds(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch())
                .count()
            - _ctrl_last_send_ns.load(std::memory_order_relaxed));
        if (since_send > CTRL_EXPECT_RESPONSE_WINDOW
            && (now - _ctrl_last_poll) < CTRL_IDLE_POLL_INTERVAL) {
            return 0;
        }
        _ctrl_last_poll = now;
    }

    if (!_rx_batching) {
        auto result = _recv_fifo->acquire(
            *data_ptr, frame_elems, static_cast<uint32_t>(timeout_ms));
        if (result.timed_out) {
            return 0; // return 0 for timeout.
        }
        return result.elements_acquired * sizeof(uint64_t);
    }

    // Hand out a frame that was already acquired, without entering the driver
    if (_rx_batch_left > 0) {
        *data_ptr = _rx_batch_next;
        _rx_batch_next += frame_elems;
        _rx_batch_left--;
        return _link_params.recv_frame_size;
    }

    // Give frames back before (possibly) blocking in the driver
    if (_rx_pending_release > 0) {
        _release_rx_frames(false);
    }

    // Frames the FIFO already reported as available cannot disappear, so asking
    // for that many never blocks. If the caller is willing to block (a timeout
    // other than 0), also ask for as many frames as arrive within the latency
    // budget.
    size_t num_frames_wanted = _rx_avail_frames;
    if (timeout_ms != 0 && _rx_frame_period_us > 0.0) {
        num_frames_wanted = std::max(num_frames_wanted,
            static_cast<size_t>(double(_rx_latency_us) / _rx_frame_period_us));
    }
    // Never ask for more than the batch limit or than the ring can still hold
    // next to the frames that are acquired and not yet released
    const size_t free_frames = _link_params.num_recv_frames > _rx_unreleased
                                   ? _link_params.num_recv_frames - _rx_unreleased
                                   : 0;
    num_frames_wanted        = std::clamp<size_t>(num_frames_wanted, 1, _rx_batch_max);
    num_frames_wanted = std::max<size_t>(1, std::min(num_frames_wanted, free_frames));

    auto try_acquire = [&](const size_t frames, const uint32_t timeout) {
        const auto result = _recv_fifo->acquire(*data_ptr, frames * frame_elems, timeout);
        if (result.timed_out || result.elements_acquired < frame_elems) {
            return false;
        }
        const size_t num_frames_received = result.elements_acquired / frame_elems;
        _rx_avail_frames                 = result.elements_remaining / frame_elems;
        _rx_batch_next                   = *data_ptr + frame_elems;
        _rx_batch_left                   = num_frames_received - 1;
        _rx_unreleased += num_frames_received;

        // Learn the frame period from the time this acquire took. Only waits
        // for data are informative, not gaps while the stream was idle.
        const auto now = std::chrono::steady_clock::now();
        if (_rx_have_last_acquire) {
            const double dt_us =
                std::chrono::duration<double, std::micro>(now - _rx_last_acquire).count();
            if (dt_us < RX_MAX_FRAME_GAP_US) {
                const double per_frame = dt_us / num_frames_received;
                _rx_frame_period_us    = (_rx_frame_period_us == 0.0)
                                             ? per_frame
                                             : 0.9 * _rx_frame_period_us + 0.1 * per_frame;
            }
        }
        _rx_last_acquire      = now;
        _rx_have_last_acquire = true;
        return true;
    };

    if (num_frames_wanted == 1) {
        if (try_acquire(1, static_cast<uint32_t>(timeout_ms))) {
            return _link_params.recv_frame_size;
        }
        _rx_avail_frames = 0;
        return 0;
    }

    // Wait for a full batch, but only briefly: never hold frames that have
    // arrived for the caller's whole timeout. Frames the FIFO already reported
    // as available are returned at once, so this only waits for a prediction.
    const uint32_t batch_timeout_ms =
        (timeout_ms == 0)
            ? 0
            : (timeout_ms < 0 ? RX_BATCH_WAIT_MS
                              : std::min<uint32_t>(timeout_ms, RX_BATCH_WAIT_MS));
    if (try_acquire(num_frames_wanted, batch_timeout_ms)) {
        return _link_params.recv_frame_size;
    }

    // Fewer frames than predicted arrived (end of a burst, or the rate dropped).
    // Forget the prediction and wait for the first frame for the remaining time.
    _rx_avail_frames    = 0;
    _rx_frame_period_us = 0.0;
    if (timeout_ms == 0) {
        return 0;
    }
    const uint32_t remaining_ms =
        (timeout_ms < 0) ? static_cast<uint32_t>(timeout_ms)
                         : static_cast<uint32_t>(timeout_ms) - batch_timeout_ms;
    if (try_acquire(1, remaining_ms)) {
        return _link_params.recv_frame_size;
    }
    return 0;
}

void b300_pcie_link::release_recv_buff_derived(frame_buff& /*buff*/)
{
    if (!_rx_batching) {
        _recv_fifo->release(_link_params.recv_frame_size / sizeof(uint64_t));
        return;
    }
    if (++_rx_pending_release >= _rx_batch_max) {
        _release_rx_frames(false);
    }
}

void b300_pcie_link::_release_rx_frames(const bool release_all)
{
    // Frames are granted back to the hardware by count, oldest first. Frames the
    // application already returned are the oldest, so they can be released while
    // later frames are still in its hands. Frames acquired from the FIFO but not
    // handed out yet may only be released when shutting down.
    size_t frames       = _rx_pending_release;
    _rx_pending_release = 0;
    if (release_all) {
        frames += _rx_batch_left;
        _rx_batch_left = 0;
        _rx_batch_next = nullptr;
    }
    if (frames > 0) {
        _rx_unreleased -= std::min(frames, _rx_unreleased);
        _recv_fifo->release(frames * (_link_params.recv_frame_size / sizeof(uint64_t)));
    }
}

bool b300_pcie_link::get_send_buff_derived(frame_buff& buff, int32_t timeout_ms)
{
    // This will modify the data pointer in buff if successful:
    uint64_t** data_ptr = static_cast<b300_pcie_frame_buff&>(buff).get_fifo_ptr_ref();
    try {
        auto result = _send_fifo->acquire(*data_ptr,
            _link_params.send_frame_size / sizeof(uint64_t),
            static_cast<uint32_t>(timeout_ms));
        return !result.timed_out;
    } catch (const std::exception& ex) {
        UHD_LOG_WARNING("B300", "Error acquiring from TX FIFO: " << ex.what());
        return false;
    }
}

void b300_pcie_link::release_send_buff_derived(frame_buff& /*buff*/)
{
    _send_fifo->release(_link_params.send_frame_size / sizeof(uint64_t));

    if (_is_ctrl_link) {
        // A request was sent, so a response is expected soon: poll fast again
        _ctrl_last_send_ns.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count(),
            std::memory_order_relaxed);
    }
}

adapter_id_t b300_pcie_link::get_send_adapter_id() const
{
    return _adapter_id;
}

adapter_id_t b300_pcie_link::get_recv_adapter_id() const
{
    return _adapter_id;
}

/******************************************************************************
 * B300 PCIe-specific helpers
 *****************************************************************************/
void b300_pcie_link::_flush_rx_buff()
{
    // Poll the RX FIFO until it has remained empty for a quiet period.
    constexpr auto quiet_poll_interval = std::chrono::milliseconds(1);
    constexpr auto quiet_period        = std::chrono::milliseconds(20);
    constexpr auto flush_timeout       = std::chrono::milliseconds(1000);

    size_t num_elems_remaining = 0;
    const auto flush_deadline  = std::chrono::steady_clock::now() + flush_timeout;
    auto quiet_deadline        = std::chrono::steady_clock::time_point{};
    bool quiet_period_started  = false;

    while (std::chrono::steady_clock::now() < flush_deadline) {
        const size_t num_elems_requested = num_elems_remaining;
        uint64_t* elems_buffer           = nullptr;
        try {
            auto result         = _recv_fifo->acquire(elems_buffer,
                num_elems_requested,
                0); // timeout
            num_elems_remaining = result.elements_remaining;
            _recv_fifo->release(result.elements_acquired);

            if (num_elems_remaining) {
                quiet_period_started = false;
            } else {
                const auto now = std::chrono::steady_clock::now();
                if (!quiet_period_started) {
                    quiet_deadline       = now + quiet_period;
                    quiet_period_started = true;
                } else if (now >= quiet_deadline) {
                    return;
                }
                std::this_thread::sleep_for(quiet_poll_interval);
            }
        } catch (const std::exception& ex) {
            UHD_LOG_WARNING(
                "B300", "B300 PCIe data transfer failed during flush: " << ex.what());
            return;
        }
    }

    UHD_LOG_WARNING("B300",
        "Timed out flushing RX FIFO for channel " << _fifo_instance << " after "
                                                  << flush_timeout.count() << " ms");
}

void b300_pcie_link::_wait_until_stream_ready()
{
    constexpr size_t max_attempts = 10;
    constexpr auto poll_interval  = std::chrono::milliseconds(10);

    uint32_t tx_status = 0xFFFFFFFF;
    uint32_t rx_status = 0xFFFFFFFF;

    for (size_t attempt = 0; attempt < max_attempts; ++attempt) {
        tx_status =
            _b300_session->peek32(PCIE_TX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance));
        rx_status =
            _b300_session->peek32(PCIE_RX_DMA_REG(DMA_CTRL_STATUS_REG, _fifo_instance));

        bool tx_busy = (tx_status & DMA_STATUS_BUSY) != 0;
        bool rx_busy = (rx_status & DMA_STATUS_BUSY) != 0;

        if (!tx_busy && !rx_busy) {
            return;
        }
        std::this_thread::sleep_for(poll_interval);
    }

    std::string which_busy;
    if (tx_status & DMA_STATUS_BUSY)
        which_busy += "TX ";
    if (rx_status & DMA_STATUS_BUSY)
        which_busy += "RX ";

    UHD_LOG_ERROR("B300",
        "Timeout waiting for DMA stream(s) to become ready for channel "
            << _fifo_instance << ": still busy: " << which_busy);
    throw uhd::runtime_error(
        "Timeout waiting for DMA stream(s) to become ready for channel "
        + std::to_string(_fifo_instance) + ": still busy: " + which_busy);
}
