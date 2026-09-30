//
// Copyright 2019 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhd/config.hpp>
#include <uhd/rfnoc/noc_block_base.hpp>
#include <uhd/types/ranges.hpp>
#include <boost/optional.hpp>
#include <optional>

namespace uhd { namespace rfnoc {

/*! DDC Block Control Class
 *
 * \ingroup rfnoc_blocks
 *
 * # Overview
 *
 * The DDC is a multi-channel digital downconverter with a built-in DDS
 * frequency shifter. It is commonly placed after a radio to select a channel
 * from a wideband input and reduce its sample rate before forwarding it to
 * another RFNoC block or the host.
 *
 * The block processes signed complex 16-bit samples (`sc16`). Each channel has
 * its own frequency shift and decimation. The FPGA image sets the channel
 * count and maximum decimation; the controller reads these capabilities at
 * initialization.
 *
 * # Features
 *
 * - Per-channel frequency shifting with optional timed commands.
 * - Integer decimation using a CIC filter followed by a configurable cascade
 *   of half-band filters.
 * - IQ scaling to compensate for the gain of the decimation filters.
 *
 * # Runtime Configuration
 *
 * Each channel has two configurable properties:
 *
 * - `freq`: Frequency shift in Hz. Use `set_freq()` to attach an optional
 *   command time.
 * - `decim`: Integer decimation value.
 *
 * Frequency shifts can change during a burst. Decimation changes apply only
 * between bursts.
 *
 * The \ref ddc_runtime_control "Runtime control and frequency timing" section
 * below explains rate and scale changes and highlights the differences between
 * single-sample and multi-sample frequency commands.
 *
 * # Quick start
 *
 * - Connect the DDC between the radio and the RX streamer (static RFNoC
 *   connections to the radio are already present in all shipping FPGA images).
 *   It has one input and one output port per channel.
 * - Configure the block after `commit()`, so its input rate is known. Set the
 *   output rate with `set_output_rate()`. The decimation factor is the input rate
 *   divided by the requested rate, coerced to a supported value.
 * - Set the frequency shift with `set_freq()`, in Hz. Pass a `uhd::time_spec_t`
 *   as a third argument to apply the change at a given time.
 * - Read back the coerced values with `get_output_rate()` and `get_freq()`.
 *
 * The usual flow is to configure the block, then start a streaming session:
 *
 * - The stream command tells the radio to stream data. The DDC, connected
 *   downstream of the radio, downconverts the data as it passes through.
 * - Data arrives as packets grouped into bursts. Each burst is processed with the
 *   configuration in effect, then forwarded to the next destination, such as a
 *   replay block, the host, or another RFNoC block.
 * - Samples are `sc16`. Decimation changes take effect between bursts.
 *
 * RFNoC API:
 *
 * ```cpp
 * uhd::device_addr_t args("addr=192.168.10.2");
 * auto graph = uhd::rfnoc::rfnoc_graph::make(args);
 * const uhd::rfnoc::block_id_t radio_id{"0/Radio#0"};
 * const uhd::rfnoc::block_id_t ddc_id{"0/DDC#0"};
 * auto radio = graph->get_block<uhd::rfnoc::radio_control>(radio_id);
 * auto ddc   = graph->get_block<uhd::rfnoc::ddc_block_control>(ddc_id);
 * uhd::stream_args_t stream_args("sc16", "sc16");
 * auto rx = graph->create_rx_streamer(1, stream_args);
 * graph->connect(ddc_id, 0, rx, 0);
 * graph->commit();
 *
 * radio->set_rate(200e6);
 * ddc->set_output_rate(1e6, 0);
 * ddc->set_freq(100e3, 0);
 *
 * uhd::stream_cmd_t cmd(uhd::stream_cmd_t::STREAM_MODE_START_CONTINUOUS);
 * cmd.stream_now = true;
 * rx->issue_stream_cmd(cmd);
 * ```
 *
 * multi_usrp API:
 *
 * ```cpp
 * uhd::device_addr_t args("addr=192.168.10.2");
 * auto usrp = uhd::usrp::multi_usrp::make(args);
 * usrp->set_master_clock_rate(200e6); // radio rate, the DDC input rate
 * usrp->set_rx_rate(1e6, 0);          // DDC output rate
 * uhd::tune_request_t tune_req(2.4e9);
 * tune_req.dsp_freq_policy = uhd::tune_request_t::POLICY_MANUAL;
 * tune_req.dsp_freq        = 100e3;   // DDC frequency shift
 * usrp->set_rx_freq(tune_req, 0);
 *
 * uhd::stream_args_t stream_args("sc16", "sc16");
 * auto rx = usrp->get_rx_stream(stream_args);
 * uhd::stream_cmd_t cmd(uhd::stream_cmd_t::STREAM_MODE_START_CONTINUOUS);
 * cmd.stream_now = true;
 * usrp->issue_stream_cmd(cmd, 0);
 * ```
 *
 * The Python block API uses the same method names as the RFNoC API example.
 *
 * # Theory of Operation
 *
 * The DDC has legacy single-sample and multi-sample implementations, selected
 * by the FPGA image at synthesis time.
 * The details below focus on the multi-sample implementation; differences from
 * the legacy implementation are noted where relevant and summarized in
 * \ref ddc_legacy "Legacy and multi-sample differences".
 *
 * Contents:
 *
 * - \ref ddc_signal_chain "Signal-processing chain"
 *   - \ref ddc_frequency_shifter "Frequency shifter"
 *   - \ref ddc_cic_decimator "CIC decimator"
 *   - \ref ddc_hbf_cascade "Half-band decimation cascade"
 *   - \ref ddc_filter_characteristics "DDC filter characteristics"
 *   - \ref ddc_recommended_factors "Recommended decimation factors"
 *   - \ref ddc_iq_scaling "IQ scaling"
 * - \ref ddc_runtime_control "Runtime control and frequency timing"
 *   - \ref ddc_rate_changes "Rate and scaling changes between bursts"
 *   - \ref ddc_freq_commands "Frequency commands and the sample timeline"
 *   - \ref ddc_tagging
 *     "Timed command processing, word alignment, and frequency changes"
 * - \ref ddc_packets "Packets, timestamps, and burst boundaries"
 *   - \ref ddc_packet_formation "Packet formation across decimation"
 *   - \ref ddc_packet_timestamps "Timestamps on output packets"
 *   - \ref ddc_end_of_burst "End of burst and incomplete final output"
 * - \ref ddc_hardware "Hardware organization"
 *   - \ref ddc_variants "Implementation variants and channels"
 *   - \ref ddc_clocks "Clocks and sample interfaces"
 *   - \ref ddc_shared_control "Shared and per-channel control"
 * - \ref ddc_legacy "Legacy and multi-sample differences"
 *
 * Each DDC channel selects one band from a wideband input, shifts that band to
 * DC, low-pass filters it, and reduces the sample rate by an integer decimation
 * factor. The figure shows the per-channel data path.
 *
 * <img src="ddc_channel_signal_chain.svg" width="1100" >
 *
 * The chain runs in this order:
 *
 * - DDS frequency shifter.
 * - CIC decimator.
 * - Half-band cascade.
 * - IQ scaling.
 *
 * The multi-sample design adds a \ref ddc_tagging "command alignment stage"
 * ahead of the DDS. The channel processes `SPC` samples per clock cycle; see
 * \ref ddc_hardware "Hardware organization".
 *
 * With `NUM_HB` half-band stages and a CIC limit of `CIC_MAX_DECIM`, the
 * maximum decimation is
 * \f$\mathrm{CIC\_MAX\_DECIM} \times 2^{\mathrm{NUM\_HB}}\f$.
 *
 * ## Signal-processing chain {#ddc_signal_chain}
 *
 * Frequency shifting comes first, so the band of interest is centered at DC before the
 * filters reduce the rate. The filters then remove content outside the output
 * band, and IQ scaling corrects the gain left by the CIC.
 *
 * ### Frequency shifter {#ddc_frequency_shifter}
 *
 * The DDS multiplies each complex input sample by a sinusoid, derived
 * from a phase increment \f$\Delta\phi\f$ configurable from the host. A phase
 * accumulator advances by the configured increment each sample, and phase
 * offsets generate values for all `SPC` samples in a word. Parallel
 * sine/cosine generators and complex multipliers apply the shift without changing
 * the sample rate or `sc16` format. The multi-sample DDS normalizes its sinusoid
 * amplitude internally.
 *
 * ### CIC decimator {#ddc_cic_decimator}
 *
 * The cascaded-integrator-comb (CIC) filter provides the first integer rate
 * reduction without per-rate coefficients or multipliers. It has order
 * \f$N=4\f$, with four integrators, four combs, and a differential delay of one
 * sample. Its rate factor \f$R\f$ ranges from one to `CIC_MAX_DECIM`.
 *
 * <img src="ddc_cic_decimation.svg" width="1100" >
 *
 * The figure shows the integrate, decimate, comb, normalize and round stages.
 *
 * - **Integrators:** run at the input rate on sign-extended I and Q across the
 *   `SPC` lanes and successive words.
 * - **Rate selector:** keeps every \f$R\f$-th result and packs the survivors into
 *   `SPC`-wide output words. Decimation reduces the number of valid output words
 *   rather than the clock rate.
 * - **Combs:** run at the reduced rate and complete the low-pass response. The
 *   unscaled DC gain is \f$R^4\f$.
 * - **Normalization:** a rate-dependent barrel shift removes
 *   \f$\lceil\log_2(R^4)\rceil\f$ bits before each component is rounded to 16 bits.
 *   The shift only approximates division by \f$R^4\f$, so the IQ scaler corrects
 *   the residual gain.
 *
 * ### Half-band decimator {#ddc_hbf_cascade}
 *
 * Up to `NUM_HB` half-band FIR stages follow the CIC. Each enabled stage halves
 * the rate and increases frequency selectivity.
 *
 * - The first two stages use 47-tap coefficients, and the third uses 63 taps.
 *   The coefficients are fixed in the FPGA image.
 * - Width converters repack lanes as parallelism drops. Once one lane remains,
 *   further decimation reduces the number of valid output words.
 * - With no stage enabled, the cascade bypasses the half-band filters.
 *
 * The controller assigns factors of two to available half-band stages and
 * the remaining factor to the CIC. With `H` active stages, the total DDC
 * decimation is \f$R_{\mathrm{DDC}} = R_{\mathrm{CIC}} R_{\mathrm{HBF}}\f$,
 * where \f$R_{\mathrm{HBF}} = 2^H\f$. For example, decimation by 12 uses two
 * stages and CIC decimation `R_CIC=3`, when at least two stages are available.
 * CIC-only rates can have more passband rolloff.
 *
 * ### DDC filter characteristics {#ddc_filter_characteristics}
 *
 * The DDC decimation factor is divided between the CIC and the half-band
 * cascade:
 *
 * - \f$R_{DDC} = R_{CIC} R_{HBF}\f$.
 *   - \f$R_{HBF} = 2^H\f$ is the half-band cascade decimation factor,
 *     where `H` is the number of factors of two in \f$R_{DDC}\f$, limited
 *     to the available HBF stages (`NUM_HB`).
 *   - \f$R_{CIC} = R_{DDC} / R_{HBF}\f$ is the remaining
 *     decimation factor realized by the CIC.
 * - In particular:
 *   - Odd DDC decimation factors use the CIC only.
 *   - Decimation by 2, 4, 8, ..., up to \f$2^{NUM\_HB}\f$ use HBF stages only.
 *   - Even factors that are not powers of two use one or more HBF stages, preceded by
 *     the CIC decimation filter, which is responsible for the remaining decimation
 *     factor component.
 *
 * The CIC-HBF cascade combines the strengths of both filter types:
 *
 * - The CIC provides efficient integer rate reduction without multiplications,
 *   but has passband droop and limited suppression near its transition band.
 * - Each HBF stage provides factor-of-two rate reduction and additional
 *   spectral shaping at a lower rate.
 * - The cascade supports large rate reductions while improving suppression
 *   of aliasing components that would remain more prominent with a CIC-only
 *   response.
 *
 * The following figures illustrate selected frequency-domain effects of DDC
 * decimation over the input Nyquist interval, from
 * \f$-f_{S,in}/2\f$ to \f$+f_{S,in}/2\f$. They show how the
 * CIC and HBF stages shape the spectrum, including spectral replicas that
 * contribute to aliasing.
 *
 * #### CIC-only decimation
 *
 * The figure illustrates decimation by \f$R_{CIC}=5\f$ using the
 * fourth-order CIC stage:
 *
 * - The passband has limited flatness, with approximately \f$-16\,dB\f$
 *   droop at the passband edge.
 * - Repeated responses at \f$\pm f_{S,out}\f$ illustrate the aliases
 *   folding into the passband.
 *
 * <img src="ddc_cic_transfer_function.svg" width="800" >
 *
 * #### HBF-only decimation
 *
 * The figure illustrates the spectral effects of one 47-coefficient half-band
 * decimation stage as used in the UHD DDC:
 *
 * - The HBF has a flatter passband, a narrower transition band, and higher
 *   stopband attenuation than the CIC.
 * - Its higher stopband attenuation reduces the energy of aliases folding
 *   into the passband.
 *
 * <img src="ddc_hbf_transfer_function.svg" width="800" >
 *
 * #### CIC-HBF cascade decimation
 *
 * The figure illustrates the combined spectral effects of total decimation
 * \f$R=10\f$ with \f$R_{CIC}=5\f$ and \f$R_{HBF}=2\f$:
 *
 * - The cascade response is the product of the CIC and HBF responses,
 *   or equivalently the sum of their magnitudes in dB.
 * - The lobes inside the output passband are CIC aliasing components shaped
 *   and attenuated by the HBF.
 * - Lobes of \f$|H_{Cascade}|\f$ inside the replicated HBF responses indicate
 *   frequency regions with lower image rejection.
 *
 * <img src="ddc_cic_hbf_cascade_transfer_function.svg" width="800" >
 *
 * Decimation rates involving more HBF stages improve passband flatness and
 * provide improved suppression of aliasing components. They assign a larger
 * portion of the rate conversion to well-filtered factor-of-two stages, leaving
 * a smaller decimation factor for the CIC. The signal then occupies a smaller
 * normalized portion of the CIC response, keeping it closer to the CIC's flat
 * central region and reducing droop across the signal band.
 *
 * ### Recommended decimation factors {#ddc_recommended_factors}
 *
 * When the FPGA image includes half-band stages, prefer an even decimation factor so
 * that there is at least one stage active. Odd factors use the CIC alone
 * and may have more passband rolloff.
 *
 * ### IQ scaling {#ddc_iq_scaling}
 *
 * The CIC has an unscaled DC gain of \f$R^4\f$, which the normalization shift
 * only approximates by dividing by \f$2^k\f$. The leftover gain of
 * \f$R^4/2^k\f$ varies by up to 6 dB with the decimation factor, so the IQ
 * scale restores unity gain at every rate.
 *
 * Each sample lane has a complex multiplier that applies the same signed 18-bit
 * (Q2.15) factor to I and Q, then rounds and clips the result to `sc16`. The
 * controller sets the factor to correct residual CIC gain and tracks the error
 * from fixed-point rounding. Scaling does not change the sample rate.
 *
 * ## Runtime control and frequency timing {#ddc_runtime_control}
 *
 * Decimation and IQ scaling change only between bursts. Frequency shifts can
 * change during a burst. Timed frequency changes are aligned to the input-sample
 * timeline derived from CHDR timestamps carried with the IQ data. Each packet's CHDR
 * timestamp gives the time of its first sample, and the command tagger derives the
 * times of later samples.
 *
 * ### Rate and scaling changes between bursts {#ddc_rate_changes}
 *
 * - The block controller splits the decimation factor between the half-band stages and
 *   the CIC, and programs the matching IQ scale.
 * - The FPGA captures both between bursts and holds them during a burst. Writes
 *   made mid-burst take effect on the next burst.
 * - The block pauses input while the new configuration settles.
 * - Rate changes do not support timed commands.
 *
 * ### Frequency commands and the sample timeline {#ddc_freq_commands}
 *
 * `set_freq()` converts Hz to a per-sample phase increment using the DDC input
 * rate and attaches an optional command time to the write. The control write can
 * be acknowledged before the frequency change is applied to the IQ samples.
 * An acknowledgement confirms that the FPGA accepted the command, not that it
 * has already changed the frequency; in multi-sample mode, the command waits in
 * the per-channel queue until earlier commands clear and the target sample arrives.
 *
 * The single-sample and multi-sample implementations handle commands
 * differently:
 *
 * - **Legacy single-sample implementation:** Untimed commands set the
 *   frequency for the next sample. If no sample has been processed, a later
 *   untimed write can replace a pending one. Timed commands wait for the
 *   requested input-sample timestamp and apply at that sample.
 * - **Multi-sample implementation:** A 32-entry FIFO per channel processes
 *   commands in arrival order. Untimed commands apply to the next accepted
 *   `SPC`-sample word; each remains active for at least one word transfer, meaning a
 *   clock cycle in which the next stage accepts a word. Timed commands wait for the
 *   requested input-sample timestamp and apply to the word containing that sample.
 *   Timed and untimed commands wait behind commands that have arrived earlier in the
 *   command FIFO. They are also not applied while no samples are flowing.
 *
 * Flow control:
 *
 * - If the command FIFO is full, the control response waits for room and will
 *   not acknowledge the write until space is available.
 * - An acknowledged write may still be queued, and a timed command can hold up
 *   later untimed commands.
 * - Leave at least one `ce_clk` cycle between frequency writes. For untimed writes,
 *   the command delay already exceeds this minimum. For timed writes, ensure that
 *   consecutive frequency shift commands are spaced by at least `SPC+1` samples to
 *   ensure correct command alignment.
 *
 * ### Timed command processing, word alignment, and frequency changes {#ddc_tagging}
 *
 * - The multi-sample tagger derives sample time from incoming CHDR timestamps,
 *   advancing by `SPC` ticks per input word. It assumes one timestamp tick per
 *   input sample and has no access to the radio timekeeper.
 * - A timed command waits until its requested sample arrives, then tags that
 *   sample's lane and passes the command to the DDS.
 * - An untimed command at the front of the FIFO applies to the next accepted
 *   word. Both wait for input data.
 *
 * When a timed command targets a sample within a word, the DDS applies the new
 * phase increment starting with the word's first sample, not with the tagged
 * sample. For example, with `SPC=8`, a word starting at time 8 contains samples
 * 8 through 15. A command for time 10 tags lane 2, but the new frequency also
 * applies to samples 8 and 9. The transition is word-granular; later words keep
 * the new frequency until another command takes effect.
 *
 * ## Packets, timestamps, and burst boundaries {#ddc_packets}
 *
 * The DDC processes each burst continuously across CHDR packet boundaries.
 * Packet ends do not reset the filters. The rate-change handler forms new
 * output packets from the decimated stream. The figure shows an equal-length
 * example: decimation by two maps four input packets starting at T0 through T3
 * to two output packets starting at T0 and T2.
 *
 * <img src="ddc_packet_burst_flow.svg" width="1000" >
 *
 * ### Packet formation across decimation {#ddc_packet_formation}
 *
 * - The NoC shell splits each packet into `SPC`-sample words and metadata: payload
 *   length, timestamp, packet end, and end-of-burst.
 * - A burst can contain several packets. Only end-of-burst on the final word ends
 *   the run.
 * - Decimation changes the sample count, so input packet lengths do not necessarily
 *   equal output packet lengths.
 * - The handler ends an output packet at a selected payload length, or earlier at
 *   the end of the burst. The length is taken from the largest input packet seen
 *   so far, within the FPGA image's packet limit.
 * - Output packet boundaries need not match input packet boundaries. The NoC
 *   shell assembles the output words and metadata into CHDR packets.
 *
 * ### Timestamps on output packets {#ddc_packet_timestamps}
 *
 * - For a timed burst, the handler copies the first input timestamp to the first
 *   output packet as is without compensating for processing latency.
 * - For each accepted `SPC`-sample output word, the timestamp advances by the
 *   configured interval.
 * - The multi-sample DDC timestamps every output packet in a timed burst. Untimed
 *   input remains untimed.
 * - The output packet timestamps are adjusted to reflect the post decimation sample
 *   rate. Each output sample increments the timestamp by decimation factor times the
 *   input sample interval.
 *
 * ### End of burst and incomplete final output {#ddc_end_of_burst}
 *
 * - On input end-of-burst, the handler stops accepting the next burst while the
 *   current one drains.
 * - The final output word carries packet end and end-of-burst.
 * - If not enough input samples arrive to form a complete output sample word, a
 *   timeout terminates the burst. The terminating transfer carries no defined
 *   sample data (the data bus is not zero-filled) and is not a filtered sample.
 * - After termination, the handler clears the rate-changing DSP path and holds new
 *   input until the next burst can use its configuration.
 * - The DDS may still have words in flight when the CIC resets, so the DDC gates
 *   them from the next burst. A packet end alone does not reset the path.
 * - Each new burst keeps the frequency increment last configured, but starts the
 *   shift at phase 0. The increment sets the sinusoid, and the phase accumulator
 *   tracks the current phase in that waveform while the DDS multiplies the IQ
 *   samples to apply the frequency shift.
 *
 * ## Hardware organization {#ddc_hardware}
 *
 * <img src="ddc_hardware_organization.svg" width="1000" >
 *
 * The figure shows the block-level organization: a shared control bridge and one
 * datapath per channel.
 *
 * ### Implementation variants and channels {#ddc_variants}
 *
 * The FPGA image selects the implementation at synthesis time. This is not a
 * runtime mode.
 *
 * - `NIPC == 1` selects the legacy single-sample design. `NIPC > 1` selects the
 *   multi-sample design.
 * - Each of the `NUM_PORTS` channels has its own input, output, frequency shifter,
 *   and filter chain. The block shares one control connection across channels.
 * - All channels share the same synthesized limits for half-band stages, CIC
 *   decimation, and samples per clock cycle. Each channel can use its own runtime
 *   rate and frequency settings.
 *
 * ### Clocks and sample interfaces {#ddc_clocks}
 *
 * - The RFNoC shell converts CHDR packets into sample-word streams in the
 *   compute-engine (`ce_clk`) clock domain and assembles output packets from those
 *   streams. It carries packet metadata with the samples.
 * - The shell handles buffering, clock-domain crossings, and reset
 *   synchronization for each data port.
 * - `NIPC` counts items per clock at the image-core and NoC-shell interface.
 * - The DDC processes complex `sc16` samples with an internal parallelism `SPC`
 *   (samples per clock). The radio's NIPC and the block-local NIPC(=SPC) are
 *   independent. An image core can choose a lower block-local NIPC when `ce_clk`
 *   can sustain the sample rate with less parallelism.
 * - In the multi-sample DDC, `SPC` equals the local NIPC, and each transfer carries
 *   `SPC` samples in a `32 * SPC`-bit word.
 * - The shell packs samples between the CHDR transport width and the internal
 *   sample-word width. `MTU` limits CHDR words per packet, not sample-word width.
 * - Channel processing and registers use `ce_clk`. The shell bridges incoming
 *   control packets from the separate control clock domain.
 *
 * ### Shared and per-channel control {#ddc_shared_control}
 *
 * - The shared control interface reports the hardware version, half-band count,
 *   maximum CIC decimation, and samples per clock.
 * - Rate, scaling, and frequency controls are per channel. Changing one channel
 *   does not affect another.
 * - Each multi-sample channel contains a command processor, a rate-change and packet
 *   handler, and the DSP chain described above.
 *
 * ## Legacy and multi-sample differences {#ddc_legacy}
 *
 * - The block-local `NIPC` selects the datapath: `NIPC == 1` selects legacy and
 *   `NIPC > 1` selects multi-sample. It need not match the radio's NIPC. See
 *   \ref ddc_variants "Implementation variants and channels".
 * - Multi-sample frequency commands use a per-channel FIFO and apply at word
 *   boundaries. See \ref ddc_runtime_control "Runtime control and frequency timing".
 * - The multi-sample DDC timestamps every output packet in a timed burst. See
 *   \ref ddc_packet_timestamps "Timestamps on output packets".
 * - Compatibility major selects the register map. The multi-sample DDC rejects
 *   reads and writes to the legacy IQ-swap/real-mode mux register. See Register
 *   Maps and Compatibility.
 *
 * # FPGA Compile-Time Configuration
 *
 * The DDC FPGA block is configured through the following parameters:
 *
 * - `NUM_PORTS`: Number of independent DDC channels.
 * - `NUM_HB`: Number of half-band filter stages in each channel.
 * - `CIC_MAX_DECIM`: Maximum CIC decimation in each channel.
 * - `NIPC`: Number of items per clock cycle at the NoC-shell interface.
 *   `NIPC == 1` selects the legacy single-sample implementation. Values
 *   greater than one select the multi-sample implementation, which processes
 *   samples in parallel for wideband images.
 *
 * The in-tree block YAML descriptor derives `NIPC` from RF bandwidth, sizing each
 * chain for about 200 MHz and rounds `NIPC` up to a power of two. An image core
 * can override `NIPC` based on connected ce clock rate and FPGA resource budget
 * to reduce or increase the DSP parallelism. This will impact the maximum input
 * samples rates the DDC can handle.
 *
 * # Register Maps and Compatibility
 *
 * Compatibility major 0 selects the legacy register map, used for bandwidths
 * up to 200 MHz. Major 1 selects the multi-sample map for wideband designs.
 * The controller reads `RB_COMPAT_NUM` and chooses `REG_ADDRS_V0` or
 * `REG_ADDRS_V1`; it rejects unsupported major versions.
 *
 */
class UHD_API ddc_block_control : public noc_block_base
{
public:
    RFNOC_DECLARE_BLOCK(ddc_block_control)

    //! Version-specific register map for the DDC block
    struct reg_addrs_t
    {
        uint16_t major_compat; //!< Expected major compat number for this version
        uint16_t minor_compat; //!< Expected minor compat number for this version
        // Readback addresses
        uint32_t rb_num_hb; //!< Address of num-halfbands readback register
        uint32_t rb_cic_max_decim; //!< Address of max-CIC-decimation readback register
        //! Address of samples-per-clock readback register; std::nullopt for V0
        std::optional<uint32_t> rb_spc;
        // Per-channel write addresses
        uint32_t sr_decim_addr; //!< Decimation word
        uint32_t sr_freq_addr; //!< DDS frequency word
        uint32_t sr_scale_iq_addr; //!< IQ scale factor
        std::optional<uint32_t> sr_n_addr; //!< Rate N; std::nullopt for V1
        std::optional<uint32_t> sr_m_addr; //!< Rate M; std::nullopt for V1
        uint32_t sr_time_incr_addr; //!< Timestamp increment
        // Single-sample-only registers (not poked by block controller, exposed for
        // external callers). std::nullopt for V1.
        std::optional<uint32_t> sr_config_addr;
        std::optional<uint32_t> sr_mux_addr;
        std::optional<uint32_t> sr_coeffs_addr;
        //! Per-channel register bank stride in bytes (= 2^DDC_PORT_ADDR_W in the RTL)
        uint32_t reg_chan_offset;
    };

    //! Compat register address (same across all register map versions)
    static const uint32_t RB_COMPAT_NUM;
    //! Register map for the single-sample (legacy) DDC (compat major 0)
    static const reg_addrs_t REG_ADDRS_V0;
    //! Register map for the multi-sample DDC (compat major 1)
    static const reg_addrs_t REG_ADDRS_V1;

    /*! Set the DDS frequency
     *
     * This block will shift the signal at the input by this frequency before
     * decimation. The frequency is specified in Hz rather than as a normalized
     * frequency; the valid range is from -get_input_rate()/2 to
     * +get_input_rate()/2.
     *
     * Note: When the sample rate is modified, the frequency shift is kept
     * constant.
     * Because the FPGA internally uses a relative phase increment, changing
     * the input sampling rate will trigger a property propagation to
     * recalculate the phase increment based off of this value.
     *
     * For the multi-sample implementation, timed and untimed frequency
     * commands are queued in a 32-entry FPGA queue. While the DDC is actively
     * processing data, queued commands are processed one at a time; an untimed
     * command is applied on the next transfer, while a timed command also waits
     * for its requested timestamp.
     *
     * This function will coerce the frequency to a valid value, and return the
     * coerced value.
     *
     * \param freq The frequency shift in Hz
     * \param chan The channel to which this change shall be applied
     * \param time When to apply the new frequency
     * \returns The coerced, actual current frequency of the DDS
     */
    virtual double set_freq(const double freq,
        const size_t chan,
        const std::optional<uhd::time_spec_t> time = {}) = 0;

    double set_freq(const double freq, const size_t chan, const uhd::time_spec_t time)
    {
        return set_freq(freq, chan, std::make_optional(time));
    }

    [[deprecated("Prefer std::optional over boost::optional.")]] double set_freq(
        const double freq,
        const size_t chan,
        const boost::optional<uhd::time_spec_t> time)
    {
        return set_freq(
            freq, chan, bool(time) ? std::make_optional(*time) : std::nullopt);
    }

    /*! Return the current DDS frequency
     *
     * \returns The current frequency of the DDS
     */
    virtual double get_freq(const size_t chan) const = 0;

    /*! Return the range of frequencies that \p chan can be set to.
     *
     * The frequency shifter is the first component in the DDC, and thus can
     * shift frequencies (digitally) between -get_input_rate()/2
     * and +get_input_rate()/2.
     *
     * The returned values are in Hz (not normalized frequencies) and are valid
     * inputs for set_freq().
     *
     * \return The range of frequencies that the DDC can shift the input by
     */
    virtual uhd::freq_range_t get_frequency_range(const size_t chan) const = 0;

    /*! Return the sampling rate at this block's input
     *
     * \param chan The channel for which the rate is being queried
     * \returns the sampling rate at this block's input
     */
    virtual double get_input_rate(const size_t chan) const = 0;

    /*! Manually set the sampling rate at this block's input
     *
     * \param rate The requested rate
     * \param chan The channel for which the rate is being set
     */
    virtual void set_input_rate(const double rate, const size_t chan) = 0;

    /*! Return the sampling rate at this block's output
     *
     * This is equivalent to calling get_input_rate() divided by the decimation.
     *
     * \param chan The channel for which the rate is being queried
     * \returns the sampling rate at this block's input
     */
    virtual double get_output_rate(const size_t chan) const = 0;

    /*! Return a range of valid output rates, based on the current input rate
     *
     * Note the return value is only valid as long as the input rate does not
     * change.
     */
    virtual uhd::meta_range_t get_output_rates(const size_t chan) const = 0;

    /*! Attempt to set the output rate of this block
     *
     * This will set the decimation such that the input rate is untouched, and
     * that the input rate divided by the new decimation is as close as possible
     * to the requested \p rate.
     *
     * \param rate The requested rate
     * \param chan The channel for which the rate is being queried
     * \returns the coerced sampling rate at this block's output
     */
    virtual double set_output_rate(const double rate, const size_t chan) = 0;

    /**************************************************************************
     * Streaming-Related API Calls
     *************************************************************************/
    /*! Issue stream command: Instruct the RX part of the radio to send samples
     *
     * \param stream_cmd The actual stream command to execute
     * \param port The port for which the stream command is meant
     */
    virtual void issue_stream_cmd(
        const uhd::stream_cmd_t& stream_cmd, const size_t port) = 0;
};

}} // namespace uhd::rfnoc
