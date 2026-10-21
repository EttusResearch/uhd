//
// Copyright 2011-2015 Ettus Research LLC
// Copyright 2018 Ettus Research, a National Instruments Company
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <uhd/convert.hpp>
#include <uhd/usrp/multi_usrp.hpp>
#include <uhd/utils/cast.hpp>
#include <uhd/utils/safe_main.hpp>
#include <uhd/utils/scope_exit.hpp>
#include <uhd/utils/thread.hpp>
#include <condition_variable>
#include <boost/algorithm/string.hpp>
#include <boost/format.hpp>
#include <boost/program_options.hpp>
#include <atomic>
#include <chrono>
#include <complex>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace po = boost::program_options;
using namespace std::chrono_literals;

namespace {
constexpr auto CLOCK_TIMEOUT = 1000ms; // 1000mS timeout for external clock locking
} // namespace

using start_time_type = std::chrono::time_point<std::chrono::steady_clock>;

// A TX streamer together with the samples-per-burst used by its worker.
struct tx_streamer_config
{
    uhd::tx_streamer::sptr stream;
    size_t spb;
};

/***********************************************************************
 * Test result variables
 **********************************************************************/
std::atomic_ullong num_overruns{0};
std::atomic_ullong num_underruns{0};
std::atomic_ullong num_rx_samps{0};
std::atomic_ullong num_tx_samps{0};
std::atomic_ullong num_dropped_samps{0};
std::atomic_ullong num_seq_errors{0};
std::atomic_ullong num_seqrx_errors{0}; // "D"s
std::atomic_ullong num_late_commands{0};
std::atomic_ullong num_timeouts_rx{0};
std::atomic_ullong num_timeouts_tx{0};

inline auto time_delta(const start_time_type& ref_time)
{
    return std::chrono::steady_clock::now() - ref_time;
}

inline std::string time_delta_str(const start_time_type& ref_time)
{
    const auto delta   = time_delta(ref_time);
    const auto hours   = std::chrono::duration_cast<std::chrono::hours>(delta);
    const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(delta - hours);
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(delta - hours - minutes);
    const auto nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(
        delta - hours - minutes - seconds);

    return str(boost::format("%02d:%02d:%02d.%06d") % hours.count() % minutes.count()
               % seconds.count() % nanoseconds.count());
}

#define NOW() (time_delta_str(start_time))

/***********************************************************************
 * Benchmark RX Rate
 **********************************************************************/
void benchmark_rx_rate(uhd::usrp::multi_usrp::sptr usrp,
    const std::string& rx_cpu,
    uhd::rx_streamer::sptr rx_stream,
    size_t spb,
    bool random_nsamps,
    const start_time_type& start_time,
    std::atomic<bool>& burst_timer_elapsed,
    const std::atomic<bool>& abort_requested,
    bool elevate_priority,
    double adjusted_rx_delay,
    double user_rx_delay,
    bool rx_stream_now)
{
    if (elevate_priority) {
        uhd::set_thread_priority_safe();
    }

    // print pre-test summary
    auto time_stamp   = NOW();
    auto rx_rate      = usrp->get_rx_rate() / 1e6;
    auto num_channels = rx_stream->get_num_channels();
    std::cout << boost::format("[%s] Testing receive rate %f Msps on %u channels\n")
                     % time_stamp % rx_rate % num_channels;

    // setup variables and allocate buffer
    uhd::rx_metadata_t md;
    if (spb == 0) {
        spb = rx_stream->get_max_num_samps();
    }
    std::vector<char> buff(spb * uhd::convert::get_bytes_per_item(rx_cpu));
    std::vector<void*> buffs;
    for (size_t ch = 0; ch < rx_stream->get_num_channels(); ch++)
        buffs.push_back(&buff.front()); // same buffer for each channel
    bool had_an_overflow = false;
    uhd::time_spec_t last_time;
    const double rate = usrp->get_rx_rate();

    uhd::stream_cmd_t cmd(uhd::stream_cmd_t::STREAM_MODE_START_CONTINUOUS);
    cmd.num_samps = spb;
    if (random_nsamps) {
        cmd.stream_mode = uhd::stream_cmd_t::STREAM_MODE_NUM_SAMPS_AND_DONE;
        cmd.num_samps   = (rand() % spb) + 1;
    }

    cmd.time_spec  = usrp->get_time_now() + uhd::time_spec_t(adjusted_rx_delay);
    cmd.stream_now = rx_stream_now;
    rx_stream->issue_stream_cmd(cmd);

    const float burst_pkt_time =
        std::max<float>(0.100f, (2 * spb / static_cast<float>(rate)));
    float recv_timeout = burst_pkt_time + static_cast<float>(adjusted_rx_delay);

    bool stop_called = false;
    while (true) {
        if (burst_timer_elapsed and not stop_called) {
            rx_stream->issue_stream_cmd(uhd::stream_cmd_t::STREAM_MODE_STOP_CONTINUOUS);
            stop_called = true;
        }
        if (abort_requested) {
            if (not stop_called) {
                rx_stream->issue_stream_cmd(
                    uhd::stream_cmd_t::STREAM_MODE_STOP_CONTINUOUS);
            }
            return;
        }
        if (random_nsamps) {
            cmd.time_spec = usrp->get_time_now() + uhd::time_spec_t(user_rx_delay);
            cmd.num_samps = (rand() % spb) + 1;
            rx_stream->issue_stream_cmd(cmd);
        }
        try {
            num_rx_samps += rx_stream->recv(buffs, cmd.num_samps, md, recv_timeout)
                            * rx_stream->get_num_channels();
            recv_timeout = burst_pkt_time;
        } catch (const uhd::io_error&) {
            try {
                rx_stream->issue_stream_cmd(
                    uhd::stream_cmd_t::STREAM_MODE_STOP_CONTINUOUS);
            } catch (const std::exception& e) {
                std::cerr << "[" << NOW()
                          << "] Failed to stop RX after IO error: " << e.what()
                          << std::endl;
            }
            // The worker wrapper logs the original error and stops peers.
            throw;
        }

        // handle the error codes
        switch (md.error_code) {
            case uhd::rx_metadata_t::ERROR_CODE_NONE:
                if (had_an_overflow) {
                    had_an_overflow = false;
                    const long long dropped_samps =
                        (md.time_spec - last_time).to_ticks(rate);
                    if (dropped_samps < 0) {
                        std::cerr << "[" << NOW()
                                  << "] Timestamp after overrun recovery "
                                     "ahead of error timestamp! Unable to calculate "
                                     "number of dropped samples."
                                     "(Delta: "
                                  << dropped_samps << " ticks)\n";
                    }
                    num_dropped_samps += std::max<long long>(1LL, dropped_samps);
                }
                if ((burst_timer_elapsed or stop_called) and md.end_of_burst) {
                    return;
                }
                break;

            // ERROR_CODE_OVERFLOW can indicate overflow or sequence error
            case uhd::rx_metadata_t::ERROR_CODE_OVERFLOW:
                last_time       = md.time_spec;
                had_an_overflow = true;
                // check out_of_sequence flag to see if it was a sequence error or
                // overflow
                if (!md.out_of_sequence) {
                    num_overruns++;
                } else {
                    num_seqrx_errors++;
                    std::cerr << "[" << NOW() << "] Detected Rx sequence error."
                              << std::endl;
                }
                break;

            case uhd::rx_metadata_t::ERROR_CODE_LATE_COMMAND:
                std::cerr << "[" << NOW() << "] Receiver error: " << md.strerror()
                          << ", restart streaming..." << std::endl;
                num_late_commands++;
                // Radio core will be in the idle state. Issue stream command to restart
                // streaming.
                cmd.time_spec  = usrp->get_time_now() + uhd::time_spec_t(0.05);
                cmd.stream_now = (buffs.size() == 1);
                rx_stream->issue_stream_cmd(cmd);
                break;

            case uhd::rx_metadata_t::ERROR_CODE_TIMEOUT:
                if (burst_timer_elapsed) {
                    return;
                }
                std::cerr << "[" << NOW() << "] Receiver error: " << md.strerror()
                          << ", continuing..." << std::endl;
                num_timeouts_rx++;
                break;

                // Otherwise, it's an error
            default:
                std::cerr << "[" << NOW() << "] Receiver error: " << md.strerror()
                          << std::endl;
                std::cerr << "[" << NOW() << "] Unexpected error on recv, continuing..."
                          << std::endl;
                break;
        }
    }
}

/***********************************************************************
 * Benchmark TX Rate
 **********************************************************************/
void benchmark_tx_rate(uhd::usrp::multi_usrp::sptr usrp,
    const std::string& tx_cpu,
    uhd::tx_streamer::sptr tx_stream,
    std::atomic<bool>& burst_timer_elapsed,
    const std::atomic<bool>& abort_requested,
    const start_time_type& start_time,
    const size_t spb,
    const size_t sample_align,
    bool elevate_priority,
    double tx_delay,
    bool random_nsamps = false)
{
    if (elevate_priority) {
        uhd::set_thread_priority_safe();
    }

    // print pre-test summary
    auto time_stamp   = NOW();
    auto tx_rate      = usrp->get_tx_rate();
    auto num_channels = tx_stream->get_num_channels();
    std::cout << boost::format("[%s] Testing transmit rate %f Msps on %u channels\n")
                     % time_stamp % (tx_rate / 1e6) % num_channels;

    // setup variables and allocate buffer
    std::vector<char> buff(spb * uhd::convert::get_bytes_per_item(tx_cpu));
    std::vector<const void*> buffs;
    for (size_t ch = 0; ch < tx_stream->get_num_channels(); ch++)
        buffs.push_back(&buff.front()); // same buffer for each channel
    // Create the metadata, and populate the time spec at the latest possible moment
    uhd::tx_metadata_t md;
    md.has_time_spec = (tx_delay != 0.0);
    md.time_spec     = usrp->get_time_now() + uhd::time_spec_t(tx_delay);

    // Calculate timeout time
    // The timeout time cannot be reduced after the first packet as is done for
    // TX because the delay will only happen after the TX buffers in the FPGA
    // are full and that is dependent on several factors such as the device,
    // FPGA configuration, and device arguments.  The extra 100ms is to account
    // for overhead of the send() call (enough).
    const double burst_pkt_time = std::max<double>(0.1, (2.0 * spb / tx_rate));
    double timeout              = burst_pkt_time + tx_delay;

    if (random_nsamps) {
        std::srand((unsigned int)time(NULL));
        while (not burst_timer_elapsed and not abort_requested) {
            size_t num_samps = (rand() % spb) + 1;
            if (sample_align) {
                num_samps =
                    std::max(sample_align, num_samps - (num_samps % sample_align));
            }
            num_tx_samps += tx_stream->send(buffs, num_samps, md, timeout)
                            * tx_stream->get_num_channels();
            md.has_time_spec = false;
        }
    } else {
        while (not burst_timer_elapsed and not abort_requested) {
            const size_t num_tx_samps_sent_now =
                tx_stream->send(buffs, spb, md, timeout) * tx_stream->get_num_channels();
            num_tx_samps += num_tx_samps_sent_now;
            if (num_tx_samps_sent_now == 0) {
                num_timeouts_tx++;
                if ((num_timeouts_tx % 10000) == 1) {
                    std::cerr << "[" << NOW() << "] Tx timeouts: " << num_timeouts_tx
                              << std::endl;
                }
            }
            md.has_time_spec = false;
        }
    }

    // send a mini EOB packet
    md.end_of_burst = true;
    tx_stream->send(buffs, 0, md);
}

void benchmark_tx_rate_async_helper(uhd::tx_streamer::sptr tx_stream,
    const start_time_type& start_time,
    std::atomic<bool>& burst_timer_elapsed,
    const std::atomic<bool>& abort_requested,
    double tx_eob_ack_timeout)
{
    // setup variables and allocate buffer
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>
        eob_deadline;
    uhd::async_metadata_t async_md;
    bool exit_flag = false;

    while (not abort_requested) {
        if (burst_timer_elapsed && !exit_flag) {
            exit_flag = true;
            if (tx_eob_ack_timeout > 0) {
                eob_deadline = std::chrono::steady_clock::now()
                               + std::chrono::duration<double>(tx_eob_ack_timeout);
                std::cout << "[" << NOW() << "] Waiting " << tx_eob_ack_timeout
                          << " seconds for Tx EOB ACK..." << std::endl;
            }
        }

        if (not tx_stream->recv_async_msg(async_md)) {
            if (exit_flag) {
                // Without a configured timeout we don't wait for the EOB ACK at all.
                if (tx_eob_ack_timeout <= 0) {
                    return;
                }
                if (std::chrono::steady_clock::now() > eob_deadline) {
                    std::cerr << "[" << NOW()
                              << "] Timed out waiting for Tx EOB ACK after "
                              << tx_eob_ack_timeout << " seconds." << std::endl;
                    return;
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
            }
            continue;
        }

        // handle the error codes
        switch (async_md.event_code) {
            case uhd::async_metadata_t::EVENT_CODE_BURST_ACK:
                return;

            case uhd::async_metadata_t::EVENT_CODE_UNDERFLOW:
            case uhd::async_metadata_t::EVENT_CODE_UNDERFLOW_IN_PACKET:
                num_underruns++;
                break;

            case uhd::async_metadata_t::EVENT_CODE_SEQ_ERROR:
            case uhd::async_metadata_t::EVENT_CODE_SEQ_ERROR_IN_BURST:
                num_seq_errors++;
                break;

            default:
                std::cerr << "[" << NOW() << "] Event code: " << async_md.event_code
                          << std::endl;
                std::cerr << "Unexpected event on async recv, continuing..." << std::endl;
                break;
        }
    }
}

/***********************************************************************
 * Main code + dispatcher
 **********************************************************************/
int UHD_SAFE_MAIN(int argc, char* argv[])
{
    const std::string program_doc =
        "usage: benchmark_rate [--help] [--args ARGS] [--duration DURATION]\n"
        "                      [--rx_subdev RX_SUBDEV] [--tx_subdev TX_SUBDEV]\n"
        "                      [--rx_stream_args RX_STREAM_ARGS]\n"
        "                      [--tx_stream_args TX_STREAM_ARGS]\n"
        "                      [--rx_rate RX_RATE] [--tx_rate TX_RATE]\n"
        "                      [--rx_spp RX_SPP] [--tx_spp TX_SPP]\n"
        "                      [--rx_spb RX_SPB] [--tx_spb TX_SPB]\n"
        "                      [--tx_sample_align TX_SAMPLE_ALIGN]\n"
        "                      [--rx_otw {sc16,sc8}] [--tx_otw {sc16,sc8}]\n"
        "                      [--rx_cpu RX_CPU] [--tx_cpu TX_CPU]\n"
        "                      [--ref {internal,external,mimo,gpsdo}]\n"
        "                      [--pps {internal,external,mimo,gpsdo}]\n"
        "                      [--random] [--channels CHANNELS]\n"
        "                      [--rx_channels RX_CHANNELS]\n"
        "                      [--tx_channels TX_CHANNELS]\n"
        "                      [--overrun-threshold OVERRUN_THRESHOLD]\n"
        "                      [--underrun-threshold UNDERRUN_THRESHOLD]\n"
        "                      [--drop-threshold DROP_THRESHOLD]\n"
        "                      [--seq-threshold SEQ_THRESHOLD]\n"
        "                      [--tx_delay TX_DELAY] [--rx_delay RX_DELAY]\n"
        "                      [--priority PRIORITY] [--multi_streamer]\n"
        "                      [--tx_eob_ack_timeout TX_EOB_ACK_TIMEOUT]\n"
        "\n\n"
        "This example program benchmarks the streaming performance of a USRP\n"
        "device at user-specified RX and/or TX sample rate per channel. Specify\n"
        "--rx_rate for an RX-only test, --tx_rate for a TX-only test, or both for\n"
        "a full-duplex test. As a result, overruns, underruns, dropped packets,\n"
        "and other relevant statistics are reported.\n"
        "\n"
        "Key features:\n"
        "  - Supports RX-only, TX-only, or simultaneous RX+TX benchmarking.\n"
        "  - Configurable sample rates, buffer sizes, packet sizes, and data\n"
        "    formats.\n"
        "  - Multi-channel and multi-USRP device support.\n"
        "  - Reports detailed statistics and error thresholds.\n"
        "  - Creates all streamers before starting streaming workers.\n"
        "  - Worker exceptions stop the test early and return a failure status.\n"
        "\n"
        "Benchmark Statistics Overview:\n"
        "  Transmit (TX) Statistics\n"
        "    - Num transmitted samples: The total number of samples successfully\n"
        "      sent from the host to the USRP device.\n"
        "    - Num underruns detected: The number of times the TX radio transmit\n"
        "      buffer ran empty because the host did not supply data fast enough\n"
        "      (EVENT_CODE_UNDERFLOW or EVENT_CODE_UNDERFLOW_IN_PACKET).\n"
        "    - Num sequence errors (Tx): The count of sequence error events from\n"
        "      host to device, indicating packet loss or drops between the host\n"
        "      and the USRP device (EVENT_CODE_SEQ_ERROR or\n"
        "      EVENT_CODE_SEQ_ERROR_IN_BURST).\n"
        "    - Num timeouts (Tx): Number of times the TX streamer was unable to\n"
        "      send data within the requested time window.\n"
        "  Receive (RX) Statistics\n"
        "    - Num received samples: The total number of samples successfully\n"
        "      received from the USRP device.\n"
        "    - Num overruns detected: The number of RX radio receive buffer\n"
        "      overflows, which occur when the host does not read incoming data\n"
        "      fast enough (ERROR_CODE_OVERFLOW).\n"
        "    - Num sequence errors (Rx): The count of sequence error events from\n"
        "      device to host, indicating packet drops between the USRP device\n"
        "      and the host (detected via the out_of_sequence flag in metadata).\n"
        "    - Num dropped samples: Number of samples lost during recovery from\n"
        "      overflow situations.\n"
        "    - Num late commands: Number of timed receive commands that were\n"
        "      scheduled for a time in the past (this program uses timed receive\n"
        "      commands when a --rx-delay is configured or when --multi_streamer\n"
        "      is configured to run multiple streamers in parallel).\n"
        "    - Num timeouts (Rx): Number of times the RX streamer could not\n"
        "      complete a receive request within the allotted time.\n"
        "\n"
        "Usage examples:\n"
        "1. Benchmark RX rate only (single channel, default settings):\n"
        "     benchmark_rate --args=\"addr=192.168.10.2\" --rx_rate=10e6\n"
        "                    --duration=10\n"
        "2. Benchmark TX rate only (single channel, default settings):\n"
        "     benchmark_rate --args=\"addr=192.168.10.2\" --tx_rate=10e6\n"
        "                    --duration=10\n"
        "3. Full-duplex (RX and TX together, single channel):\n"
        "     benchmark_rate --args=\"addr=192.168.10.2\" --rx_rate=10e6\n"
        "                    --tx_rate=10e6 --duration=10\n"
        "4. Set error thresholds to fail early on overruns/underruns:\n"
        "     benchmark_rate --args=\"addr=192.168.10.2\"\n"
        "                    --rx_rate=10e6 --tx_rate=10e6\n"
        "                    --overrun-threshold=10 --underrun-threshold=10\n"
        "5. Use two USRPs with two channels each:\n"
        "     benchmark_rate --args=\"addr0=192.168.10.2,addr1=192.168.10.3\"\n"
        "                    --rx_rate=10e6 --tx_rate=10e6 --channels \"0,1,2,3\"\n";
    // variables to be set by po
    std::string args;
    std::string rx_subdev, tx_subdev;
    std::string rx_stream_args, tx_stream_args;
    double duration;
    double rx_rate, tx_rate;
    std::string rx_otw, tx_otw;
    std::string rx_cpu, tx_cpu;
    std::string ref, pps;
    std::string channel_list, rx_channel_list, tx_channel_list;
    bool random_nsamps = false;
    std::atomic<bool> burst_timer_elapsed(false);
    size_t overrun_threshold, underrun_threshold, drop_threshold, seq_threshold;
    size_t rx_spp, tx_spp, rx_spb, tx_spb, tx_align = 0;
    double tx_delay, rx_delay, adjusted_tx_delay, adjusted_rx_delay;
    bool rx_stream_now = false;
    std::string priority;
    bool elevate_priority = false;
    double tx_eob_ack_timeout;

    // setup the program options
    po::options_description desc("Allowed options");
    // clang-format off
    desc.add_options()
        ("help", "Show this help message and exit.")
        ("args", po::value<std::string>(&args)->default_value(""), "USRP device selection and configuration "
            "arguments."
            "\nSpecify key-value pairs (e.g., addr, serial, type, master_clock_rate) separated by commas."
            "\nFor multi-device setups, specify multiple IP addresses (e.g., addr0, addr1) to group multiple USRPs into a "
            "single virtual device."
            "\nSee the UHD manual for model-specific options."
            "\nExamples:"
            "\n  --args \"addr=192.168.10.2\""
            "\n  --args \"addr=192.168.10.2,master_clock_rate=200e6\""
            "\n  --args \"addr0=192.168.10.2,addr1=192.168.10.3\""
            "\nIf not specified, UHD connects to the first available device.")
        ("duration", po::value<double>(&duration)->default_value(10.0), "Duration for the test in seconds.")
        ("rx_subdev", po::value<std::string>(&rx_subdev), "RX subdevice configuration defining the mapping of "
            "channels to RF RX paths."
            "\nThe format and available values depend on your USRP model. If not specified, the channels will be numbered "
            "in order of the devices, daughterboard slots, and their RF RX channels."
            "\nFor typical applications, this default subdevice configuration is sufficient."
            "\nNote: this example program expects a single-USRP subdevice configuration which is applied to all USRPs "
            "equally, if multiple USRPs are configured."
            "\nExample:"
            "\nAssume we have an X310 with two UBX daughterboards installed. Then the default channel mapping is:"
            "\n  - Ch 0 -> A:0 (1st UBX in slot A, RF RX 0)"
            "\n  - Ch 1 -> B:0 (2nd UBX in slot B, RF RX 0)"
            "\nSpecifying --subdev=\"B:0 A:0\" would change the channel mapping to:"
            "\n  - Ch 0 -> B:0 (2nd UBX in slot B RF RX 0)"
            "\n  - Ch 1 -> A:0 (1st UBX in slot A RF RX 0)")
        ("tx_subdev", po::value<std::string>(&tx_subdev), "TX subdevice configuration defining the mapping of "
            "channels to RF TX paths.")
        ("rx_stream_args", po::value<std::string>(&rx_stream_args)->default_value(""), "Specifies additional "
            "key-value arguments for configuring the RX streamer. These options allow advanced control over streaming "
            "behavior, such as buffer sizes or data formats.")
        ("tx_stream_args", po::value<std::string>(&tx_stream_args)->default_value(""), "Specifies additional "
            "key-value arguments for configuring the TX streamer.")
        ("rx_rate", po::value<double>(&rx_rate), "RX sample rate in samples/second. Note that each USRP "
            "device only supports a set of discrete sample rates, which depend on the hardware model and configuration. "
            "If you request a rate that is not supported, the USRP device will automatically select and use the closest "
            "available rate.")
        ("tx_rate", po::value<double>(&tx_rate), "TX sample rate in samples/second.")
        ("rx_spp", po::value<size_t>(&rx_spp), "Number of samples per packet (spp) for USRP-to-host "
            "streaming."
            "\nAdjusting this value can affect packetization, latency, and streaming efficiency."
            "\nIf not specified, UHD automatically selects a value based on device capabilities and MTU size.")
        ("tx_spp", po::value<size_t>(&tx_spp), "Number of samples per packet (spp) for host-to-USRP "
            "streaming.")
        ("rx_spb", po::value<size_t>(&rx_spb), "Size of the host data buffer that is allocated for each Rx "
            "channel."
            "\nLarger values can improve throughput but may increase latency."
            "\nTypical values range from 1,000 to 10,000 samples, but optimal values depend on device, transport, and "
            "application requirements."
            "\nIf not specified, UHD automatically selects a value based on the maximum value supported by the USRP RX "
            "streamer.")
        ("tx_spb", po::value<size_t>(&tx_spb), "Size of the host data buffer that is allocated for each Tx "
            "channel.")
        ("tx_sample_align", po::value<size_t>(&tx_align), "Ensure that each packet (or burst) sent to the "
            "USRP contains a number of samples that is a multiple of the specified value."
            "\nThis enforces optimal alignment for the device's internal data path (CHDR width and radio samples per "
            "cycle), which can improve streaming efficiency."
            "\nAdvanced option; most users can leave this unset.")
        ("rx_otw", po::value<std::string>(&rx_otw)->default_value("sc16"), "Specifies the over-the-wire (OTW) "
            "data format used for transmission between the USRP device and the host. Common values are \"sc16\" (16-bit "
            "signed complex) and \"sc8\" (8-bit signed complex). Using \"sc8\" can reduce network bandwidth at the cost "
            "of dynamic range."
            "\nNote, that not all conversions between CPU and OTW formats are possible.")
        ("tx_otw", po::value<std::string>(&tx_otw)->default_value("sc16"), "Specifies the over-the-wire (OTW) "
            "data format used for transmission between the host and the USRP device.")
        ("rx_cpu", po::value<std::string>(&rx_cpu)->default_value("fc32"), "specify the host/cpu sample mode for RX")
        ("tx_cpu", po::value<std::string>(&tx_cpu)->default_value("fc32"), "specify the host/cpu sample mode for TX")
        ("ref", po::value<std::string>(&ref), "Sets the source for the frequency reference. Available values "
            "depend on the USRP model. Typical values are 'internal', 'external', 'mimo', and 'gpsdo'.")
        ("pps", po::value<std::string>(&pps), "Specifies the PPS source for time synchronization. Available "
            "values depend on the USRP model. Typical values are 'internal', 'external', 'mimo', and 'gpsdo'.")
        ("random", "Run with random values of samples in send() and recv() to stress-test the I/O.")
        ("channels", po::value<std::string>(&channel_list)->default_value("0"), "Specifies which channels to "
            "use. E.g. \"0\", \"1\", \"0,1\", etc.")
        ("rx_channels", po::value<std::string>(&rx_channel_list), "Specifies which RX channels to use. E.g. "
            "\"0\", \"1\", \"0,1\", etc.")
        ("tx_channels", po::value<std::string>(&tx_channel_list), "Specifies which TX channels to use. E.g. "
            "\"0\", \"1\", \"0,1\", etc.")
        ("overrun-threshold", po::value<size_t>(&overrun_threshold),
         "Number of overruns (O) which will declare the benchmark a failure.")
        ("underrun-threshold", po::value<size_t>(&underrun_threshold),
         "Number of underruns (U) which will declare the benchmark a failure.")
        ("drop-threshold", po::value<size_t>(&drop_threshold),
         "Number of dropped packets which will declare the benchmark a failure.")
        ("seq-threshold", po::value<size_t>(&seq_threshold),
         "Number of packet sequence errors which will declare the benchmark a failure.")
        // NOTE: tx_delay defaults to 0.25 while rx_delay defaults to 0.05 when left unspecified
        // in multi-channel and multi-streamer configurations.
        ("tx_delay", po::value<double>(&tx_delay)->default_value(0.0), "Delay before starting TX in seconds.")
        ("rx_delay", po::value<double>(&rx_delay)->default_value(0.0), "Delay before starting RX in seconds.")
        ("priority", po::value<std::string>(&priority)->default_value("normal"), "Thread priority (normal, "
            "high).")
        ("multi_streamer", "Create a separate data streamer for each TX/RX channel, each running in a "
            "separate thread.")
        ("tx_eob_ack_timeout", po::value<double>(&tx_eob_ack_timeout)->default_value(-1),
         "Timeout (in seconds) to use when waiting for Tx EOB ACK. Defaults to not waiting for the ACK.")
    ;
    // clang-format on
    po::variables_map vm;
    po::store(po::parse_command_line(argc, argv, desc), vm);
    po::notify(vm);

    // print the help message
    if (vm.count("help") or (vm.count("rx_rate") + vm.count("tx_rate")) == 0) {
        std::cout << program_doc << std::endl;
        std::cout << desc << std::endl;
        return ~0;
    }

    if (priority == "high") {
        uhd::set_thread_priority_safe();
        elevate_priority = true;
    }

    // Random number of samples?
    if (vm.count("random")) {
        std::cout << "Using random number of samples in send() and recv() calls."
                  << std::endl;
        random_nsamps = true;
    }

    adjusted_tx_delay = tx_delay;
    adjusted_rx_delay = rx_delay;

    // create a usrp device
    std::cout << std::endl;
    uhd::device_addrs_t device_addrs = uhd::device::find(args, uhd::device::USRP);
    if (not device_addrs.empty() and device_addrs.at(0).get("type", "") == "usrp1") {
        std::cerr << "*** Warning! ***" << std::endl;
        std::cerr << "Benchmark results will be inaccurate on USRP1 due to insufficient "
                     "features.\n"
                  << std::endl;
    }
    start_time_type start_time(std::chrono::steady_clock::now());
    std::cout << boost::format("[%s] Creating the usrp device with: %s...") % NOW() % args
              << std::endl;
    uhd::usrp::multi_usrp::sptr usrp = uhd::usrp::multi_usrp::make(args);

    // always select the subdevice first, the channel mapping affects the other settings
    if (vm.count("rx_subdev")) {
        usrp->set_rx_subdev_spec(rx_subdev);
    }
    if (vm.count("tx_subdev")) {
        usrp->set_tx_subdev_spec(tx_subdev);
    }

    std::cout << boost::format("Using Device: %s") % usrp->get_pp_string() << std::endl;
    const size_t num_mboards = usrp->get_num_mboards();

    if (vm.count("ref")) {
        if (ref == "mimo") {
            if (num_mboards != 2) {
                std::cerr
                    << "ERROR: ref = \"mimo\" implies 2 motherboards; your system has "
                    << num_mboards << " boards" << std::endl;
                return -1;
            }
            usrp->set_clock_source("mimo", 1);
        } else {
            usrp->set_clock_source(ref);
        }

        if (ref != "internal") {
            std::cout << "Now confirming lock on clock signals..." << std::endl;
            bool is_locked = false;
            auto end_time  = std::chrono::steady_clock::now() + CLOCK_TIMEOUT;
            for (size_t i = 0; i < num_mboards; i++) {
                if (ref == "mimo" and i == 0)
                    continue;
                while ((is_locked = usrp->get_mboard_sensor("ref_locked", i).to_bool())
                           == false
                       and std::chrono::steady_clock::now() < end_time) {
                    std::this_thread::sleep_for(1ms);
                }
                if (is_locked == false) {
                    std::cerr << "ERROR: Unable to confirm clock signal locked on board:"
                              << i << std::endl;
                    return -1;
                }
            }
        }
    }

    if (vm.count("pps")) {
        if (pps == "mimo") {
            if (num_mboards != 2) {
                std::cerr
                    << "ERROR: ref = \"mimo\" implies 2 motherboards; your system has "
                    << num_mboards << " boards" << std::endl;
                return -1;
            }
            // make mboard 1 a slave over the MIMO Cable
            usrp->set_time_source("mimo", 1);
        } else {
            usrp->set_time_source(pps);
        }
    }

    // check that the device has sufficient RX and TX channels available
    std::vector<std::string> channel_strings;
    std::vector<size_t> rx_channel_nums;
    if (vm.count("rx_rate")) {
        if (!vm.count("rx_channels")) {
            rx_channel_list = channel_list;
        }

        boost::split(channel_strings, rx_channel_list, boost::is_any_of("\"',"));
        for (size_t ch = 0; ch < channel_strings.size(); ch++) {
            const size_t chan = [&]() {
                try {
                    return uhd::cast::from_str<size_t>(channel_strings[ch]);
                } catch (const uhd::runtime_error&) {
                    throw uhd::runtime_error(
                        "Unable to parse channel number(s) specified: "
                        + rx_channel_list);
                }
            }();
            if (chan >= usrp->get_rx_num_channels()) {
                throw uhd::runtime_error("Invalid channel(s) specified.");
            } else {
                rx_channel_nums.push_back(chan);
            }
        }
    }

    std::vector<size_t> tx_channel_nums;
    if (vm.count("tx_rate")) {
        if (!vm.count("tx_channels")) {
            tx_channel_list = channel_list;
        }

        boost::split(channel_strings, tx_channel_list, boost::is_any_of("\"',"));
        for (size_t ch = 0; ch < channel_strings.size(); ch++) {
            const size_t chan = [&]() {
                try {
                    return uhd::cast::from_str<size_t>(channel_strings[ch]);
                } catch (const uhd::runtime_error&) {
                    throw uhd::runtime_error(
                        "Unable to parse channel number(s) specified: "
                        + tx_channel_list);
                }
            }();
            if (chan >= usrp->get_tx_num_channels()) {
                throw std::runtime_error("Invalid channel(s) specified.");
            } else {
                tx_channel_nums.push_back(chan);
            }
        }
    }

    std::cout << boost::format("[%s] Setting device timestamp to 0...") % NOW()
              << std::endl;
    if (pps == "mimo" or ref == "mimo") {
        // only set the master's time, the slave's is automatically sync'd
        usrp->set_time_now(uhd::time_spec_t(0.0), 0);
        // ensure that the setter has completed
        usrp->get_time_now();
        // wait for the time to sync
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } else if (rx_channel_nums.size() > 1 or tx_channel_nums.size() > 1) {
        usrp->set_time_unknown_pps(uhd::time_spec_t(0.0));
    } else {
        usrp->set_time_now(0.0);
    }

    std::vector<uhd::rx_streamer::sptr> rx_streams;
    std::vector<tx_streamer_config> tx_streams;
    size_t rx_samples_per_burst = 0;

    // Prepare both directions before launching any streaming threads.
    if (vm.count("rx_rate")) {
        usrp->set_rx_rate(rx_rate);
        // Set an appropriate rx_delay value (if needed) to be used as the time_spec for
        // streaming.
        // A time_spec is needed to time align multiple channels or if the user specifies
        // a delay. Also delay start in case we are using multiple streamers to stream
        // multi channel data to avoid management transaction contention between threads
        // during setup.
        if ((rx_delay == 0.0 || vm.count("multi_streamer"))
            && rx_channel_nums.size() > 1) {
            adjusted_rx_delay = std::max(rx_delay, 0.05);
        }
        if (rx_delay == 0.0
            && (vm.count("multi_streamer") || rx_channel_nums.size() == 1)) {
            rx_stream_now = true;
        }

        if (vm.count("rx_spp")) {
            std::cout << "Setting RX samples per packet (spp) to " << rx_spp << std::endl;
            usrp->set_rx_spp(rx_spp);
            rx_samples_per_burst = rx_spp;
        }
        if (vm.count("rx_spb")) {
            rx_samples_per_burst = rx_spb;
        }
        if (vm.count("multi_streamer")) {
            for (size_t count = 0; count < rx_channel_nums.size(); count++) {
                std::vector<size_t> this_streamer_channels{rx_channel_nums[count]};
                // create a receive streamer
                uhd::stream_args_t stream_args(rx_cpu, rx_otw);
                stream_args.channels = this_streamer_channels;
                stream_args.args     = uhd::device_addr_t(rx_stream_args);
                std::cout << "[" << NOW() << "] Creating RX streamer for channel "
                          << rx_channel_nums[count] << "..." << std::endl;
                uhd::rx_streamer::sptr rx_stream = usrp->get_rx_stream(stream_args);
                rx_streams.push_back(rx_stream);
            }
        } else {
            // create a receive streamer
            uhd::stream_args_t stream_args(rx_cpu, rx_otw);
            stream_args.channels = rx_channel_nums;
            stream_args.args     = uhd::device_addr_t(rx_stream_args);
            std::cout << "[" << NOW() << "] Creating RX streamer for channels "
                      << rx_channel_list << "..." << std::endl;
            uhd::rx_streamer::sptr rx_stream = usrp->get_rx_stream(stream_args);
            rx_streams.push_back(rx_stream);
        }
    }

    // Prepare the transmit streamers.
    if (vm.count("tx_rate")) {
        usrp->set_tx_rate(tx_rate);
        // Set an appropriate tx_delay value (if needed) to be used as the time_spec for
        // streaming.
        // A time_spec is needed to time align multiple channels or if the user specifies
        // a delay. Also delay start in case we are using multiple streamers to stream
        // multi channel data to avoid management transaction contention between threads
        // during setup.
        if ((tx_delay == 0.0 || vm.count("multi_streamer"))
            && tx_channel_nums.size() > 1) {
            adjusted_tx_delay = std::max(tx_delay, 0.25);
        }

        if (vm.count("multi_streamer")) {
            for (size_t count = 0; count < tx_channel_nums.size(); count++) {
                std::vector<size_t> this_streamer_channels{tx_channel_nums[count]};

                // create a transmit streamer
                uhd::stream_args_t stream_args(tx_cpu, tx_otw);
                stream_args.channels = this_streamer_channels;
                stream_args.args     = uhd::device_addr_t(tx_stream_args);
                if (vm.count("tx_spp") && !stream_args.args.has_key("spp")) {
                    stream_args.args["spp"] = std::to_string(tx_spp);
                }
                std::cout << "[" << NOW() << "] Creating TX streamer for channel "
                          << tx_channel_nums[count] << "..." << std::endl;
                uhd::tx_streamer::sptr tx_stream = usrp->get_tx_stream(stream_args);
                std::cout << "Setting TX samples per packet (spp) to "
                          << tx_stream->get_max_num_samps() << std::endl;
                size_t spb = tx_stream->get_max_num_samps();
                if (vm.count("tx_spb")) {
                    spb = tx_spb;
                    if (vm.count("tx_sample_align") && (spb % tx_align) != 0) {
                        std::cout << "WARNING: --tx_spb and --tx_sample_align have "
                                     "conflicting values!"
                                  << std::endl;
                    }
                } else if (vm.count("tx_sample_align")) {
                    spb = spb - (spb % tx_align);
                }
                std::cout << "Setting TX samples per burst (spb) to " << spb << std::endl;
                tx_streams.push_back({tx_stream, spb});
            }
        } else {
            // create a transmit streamer
            uhd::stream_args_t stream_args(tx_cpu, tx_otw);
            stream_args.channels = tx_channel_nums;
            stream_args.args     = uhd::device_addr_t(tx_stream_args);
            if (vm.count("tx_spp") && !stream_args.args.has_key("spp")) {
                stream_args.args["spp"] = std::to_string(tx_spp);
            }
            std::cout << "[" << NOW() << "] Creating TX streamer for channels "
                      << tx_channel_list << "..." << std::endl;
            uhd::tx_streamer::sptr tx_stream = usrp->get_tx_stream(stream_args);
            std::cout << "Setting TX samples per packet (spp) to "
                      << tx_stream->get_max_num_samps() << std::endl;
            size_t spb = tx_stream->get_max_num_samps();
            if (vm.count("tx_spb")) {
                spb = tx_spb;
                if (vm.count("tx_sample_align") && (spb % tx_align) != 0) {
                    std::cout << "WARNING: --tx_spb and --tx_sample_align have "
                                 "conflicting values!"
                              << std::endl;
                }
            } else if (vm.count("tx_sample_align")) {
                spb = spb - (spb % tx_align);
            }
            std::cout << "Setting TX samples per burst (spb) to " << spb << std::endl;
            tx_streams.push_back({tx_stream, spb});
        }
    }

    // Include the initial delay in the host-side test duration.
    // In full duplex, the direction with the shorter delay runs longer.
    if (vm.count("rx_rate") and vm.count("tx_rate")) {
        duration += std::max(adjusted_rx_delay, adjusted_tx_delay);
    } else if (vm.count("rx_rate")) {
        duration += adjusted_rx_delay;
    } else {
        duration += adjusted_tx_delay;
    }
    const int64_t secs  = int64_t(duration);
    const int64_t usecs = int64_t((duration - secs) * 1e6);

    std::cout << "[" << NOW() << "] All streamers created. Starting workers..."
              << std::endl;
    std::atomic<bool> abort_requested{false};
    std::mutex error_mutex;
    std::condition_variable error_condition;
    std::exception_ptr worker_error;
    std::vector<std::thread> threads;
    const auto join_threads = [&]() {
        for (auto& thread : threads) {
            if (thread.joinable()) {
                thread.join();
            }
        }
    };
    // Also stop and join on exceptions during thread creation or naming.
    auto cleanup            = uhd::utils::scope_exit::make([&]() {
        abort_requested = true;
        join_threads();
    });
    const auto guard_worker = [&](const std::string& name, auto worker) {
        return [&, name, worker = std::move(worker)]() {
            if (abort_requested) {
                return;
            }
            try {
                worker();
            } catch (...) {
                const std::exception_ptr error = std::current_exception();
                {
                    std::lock_guard<std::mutex> lock(error_mutex);
                    if (!worker_error) {
                        worker_error = error;
                    }
                    std::cerr << "Error in " << name << ": ";
                    try {
                        std::rethrow_exception(error);
                    } catch (const std::exception& e) {
                        std::cerr << e.what() << std::endl;
                    } catch (...) {
                        std::cerr << "unknown exception" << std::endl;
                    }
                    abort_requested = true;
                }
                error_condition.notify_one();
            }
        };
    };
    // Launch one RX worker per prepared streamer after all setup is complete.
    for (size_t count = 0; count < rx_streams.size(); count++) {
        const uhd::rx_streamer::sptr rx_stream = rx_streams[count];
        const std::string name                 = vm.count("multi_streamer")
                                                     ? "bmark_rx_strm" + std::to_string(count)
                                                     : "bmark_rx_stream";
        threads.emplace_back(
            guard_worker(name, [=, &burst_timer_elapsed, &abort_requested]() {
                benchmark_rx_rate(usrp,
                    rx_cpu,
                    rx_stream,
                    rx_samples_per_burst,
                    random_nsamps,
                    start_time,
                    burst_timer_elapsed,
                    abort_requested,
                    elevate_priority,
                    adjusted_rx_delay,
                    rx_delay,
                    rx_stream_now);
            }));
        uhd::set_thread_name(&threads.back(), name);
    }
    // Launch a TX worker and an async-message helper per prepared streamer.
    for (size_t count = 0; count < tx_streams.size(); count++) {
        const uhd::tx_streamer::sptr tx_stream = tx_streams[count].stream;
        const size_t spb                       = tx_streams[count].spb;
        const std::string name                 = vm.count("multi_streamer")
                                                     ? "bmark_tx_strm" + std::to_string(count)
                                                     : "bmark_tx_stream";
        threads.emplace_back(
            guard_worker(name, [=, &burst_timer_elapsed, &abort_requested]() {
                benchmark_tx_rate(usrp,
                    tx_cpu,
                    tx_stream,
                    burst_timer_elapsed,
                    abort_requested,
                    start_time,
                    spb,
                    tx_align,
                    elevate_priority,
                    adjusted_tx_delay,
                    random_nsamps);
            }));
        uhd::set_thread_name(&threads.back(), name);
        const std::string helper_name = vm.count("multi_streamer")
                                            ? "bmark_tx_hlpr" + std::to_string(count)
                                            : "bmark_tx_helper";
        threads.emplace_back(
            guard_worker(helper_name, [=, &burst_timer_elapsed, &abort_requested]() {
                benchmark_tx_rate_async_helper(tx_stream,
                    start_time,
                    burst_timer_elapsed,
                    abort_requested,
                    tx_eob_ack_timeout);
            }));
        uhd::set_thread_name(&threads.back(), helper_name);
    }
    bool worker_failed = false;
    {
        std::unique_lock<std::mutex> lock(error_mutex);
        worker_failed = error_condition.wait_for(lock,
            std::chrono::seconds(secs) + std::chrono::microseconds(usecs),
            [&]() { return bool(worker_error); });
    }
    // On failure, guard_worker has already set abort_requested; the timer did not elapse.
    if (!worker_failed) {
        burst_timer_elapsed = true;
    }
    join_threads();
    if (worker_error) {
        std::rethrow_exception(worker_error);
    }

    std::cout << "[" << NOW() << "] Benchmark complete." << std::endl << std::endl;

    // print summary
    const std::string threshold_err(" ERROR: Exceeds threshold!");
    const bool overrun_threshold_err = vm.count("overrun-threshold")
                                       and num_overruns > overrun_threshold;
    const bool underrun_threshold_err = vm.count("underrun-threshold")
                                        and num_underruns > underrun_threshold;
    const bool drop_threshold_err = vm.count("drop-threshold")
                                    and num_seqrx_errors > drop_threshold;
    const bool seq_threshold_err = vm.count("seq-threshold")
                                   and num_seq_errors > seq_threshold;
    std::cout << std::endl
              << boost::format("Benchmark rate summary:\n"
                               "  Num received samples:     %u\n"
                               "  Num dropped samples:      %u\n"
                               "  Num overruns detected:    %u\n"
                               "  Num transmitted samples:  %u\n"
                               "  Num sequence errors (Tx): %u\n"
                               "  Num sequence errors (Rx): %u\n"
                               "  Num underruns detected:   %u\n"
                               "  Num late commands:        %u\n"
                               "  Num timeouts (Tx):        %u\n"
                               "  Num timeouts (Rx):        %u\n")
                     % num_rx_samps % num_dropped_samps % num_overruns % num_tx_samps
                     % num_seq_errors % num_seqrx_errors % num_underruns
                     % num_late_commands % num_timeouts_tx % num_timeouts_rx
              << std::endl;
    // finished
    std::cout << std::endl << "Done!" << std::endl << std::endl;

    if (overrun_threshold_err || underrun_threshold_err || drop_threshold_err
        || seq_threshold_err) {
        std::cout << "The following error thresholds were exceeded:\n";
        if (overrun_threshold_err) {
            std::cout << boost::format("  * Overruns (%d/%d)") % num_overruns
                             % overrun_threshold
                      << std::endl;
        }
        if (underrun_threshold_err) {
            std::cout << boost::format("  * Underruns (%d/%d)") % num_underruns
                             % underrun_threshold
                      << std::endl;
        }
        if (drop_threshold_err) {
            std::cout << boost::format("  * Dropped packets (RX) (%d/%d)")
                             % num_seqrx_errors % drop_threshold
                      << std::endl;
        }
        if (seq_threshold_err) {
            std::cout << boost::format("  * Dropped packets (TX) (%d/%d)")
                             % num_seq_errors % seq_threshold
                      << std::endl;
        }
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
