//
// Copyright 2019 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <uhd/config.hpp>
#include <uhd/rfnoc/noc_block_base.hpp>
#include <uhd/types/ranges.hpp>
#include <uhd/types/time_spec.hpp>
#include <boost/optional.hpp>
#include <optional>

namespace uhd { namespace rfnoc {

/*! DUC Block Control Class
 *
 * \ingroup rfnoc_blocks
 *
 * # Overview
 *
 * The DUC is a multi-channel digital upconverter with a built-in DDS
 * frequency shifter. It is commonly placed before a radio to increase the
 * sample rate and shift the signal to the transmit frequency.
 *
 * The block processes signed complex 16-bit samples (`sc16`). Each channel has
 * its own frequency shift and interpolation. The FPGA image sets the channel
 * count and maximum interpolation; the controller reads these capabilities
 * at initialization.
 *
 * # Features
 *
 * - Per-channel frequency shifting with optional timed commands.
 * - Integer interpolation using a cascade of half-band filters followed by a
 *   CIC interpolator.
 * - IQ scaling to compensate for the gain of the interpolation filters.
 *
 * # Runtime Configuration
 *
 * Each channel has two configurable properties:
 *
 * - `freq`: Frequency shift in Hz. Use `set_freq()` to attach an optional
 *   command time.
 * - `interp`: Integer interpolation value.
 *
 * Frequency shifts can change during a burst. Interpolation changes apply
 * only between bursts.
 *
 * The \ref duc_runtime_control "Runtime control and frequency timing" section below
 * explains rate and scale changes and highlights the differences between
 * single-sample and multi-sample frequency commands.
 *
 * # Quick start
 *
 * - Connect the DUC between the TX streamer and the radio (static RFNoC
 *   connections to the radio are already present in all shipping FPGA images).
 *   It has one input and one output port per channel.
 * - Configure the block after `commit()`, so its output rate is known. Set the
 *   input rate with `set_input_rate()`. The interpolation factor is the output
 *   rate divided by the requested input rate, coerced to a supported value.
 * - The output rate follows the sample rate of the downstream radio. Read it back
 *   with `get_output_rate()`.
 * - Set the frequency shift with `set_freq()`, in Hz. Pass a `uhd::time_spec_t`
 *   as a third argument to apply the change at a given time.
 *
 * The usual flow is to configure the block, then send samples:
 *
 * - Bursts of samples arrive at the DUC from the TX streamer, or from another
 *   RFNoC block such as a replay block.
 * - The DUC interpolates and frequency shifts each burst with the configuration in
 *   effect, then forwards it to the radio for transmission.
 * - Samples are `sc16`. Interpolation changes take effect between bursts.
 *
 * RFNoC API:
 *
 * ```cpp
 * uhd::device_addr_t args("addr=192.168.10.2");
 * auto graph = uhd::rfnoc::rfnoc_graph::make(args);
 * const uhd::rfnoc::block_id_t radio_id{"0/Radio#0"};
 * const uhd::rfnoc::block_id_t duc_id{"0/DUC#0"};
 * auto radio = graph->get_block<uhd::rfnoc::radio_control>(radio_id);
 * auto duc   = graph->get_block<uhd::rfnoc::duc_block_control>(duc_id);
 * uhd::stream_args_t stream_args("sc16", "sc16");
 * auto tx = graph->create_tx_streamer(1, stream_args);
 * graph->connect(tx, 0, duc_id, 0);
 * graph->commit();
 *
 * radio->set_rate(200e6);
 * duc->set_input_rate(1e6, 0);
 * duc->set_freq(100e3, 0);
 * // Send bursts with tx->send()
 * ```
 *
 * multi_usrp API:
 *
 * ```cpp
 * uhd::device_addr_t args("addr=192.168.10.2");
 * auto usrp = uhd::usrp::multi_usrp::make(args);
 * usrp->set_master_clock_rate(200e6); // radio rate, the DUC output rate
 * usrp->set_tx_rate(1e6, 0);          // DUC input rate
 * uhd::tune_request_t tune_req(2.4e9);
 * tune_req.dsp_freq_policy = uhd::tune_request_t::POLICY_MANUAL;
 * tune_req.dsp_freq        = 100e3;   // DUC frequency shift
 * usrp->set_tx_freq(tune_req, 0);
 *
 * uhd::stream_args_t stream_args("sc16", "sc16");
 * auto tx = usrp->get_tx_stream(stream_args);
 * // Send bursts with tx->send()
 * ```
 *
 * The Python block API uses the same method names as the RFNoC API example.
 *
 * # Theory of Operation
 *
 * The DUC has legacy single-sample and multi-sample implementations, selected
 * by the FPGA image at synthesis time.
 * The details below focus on the multi-sample implementation; differences from
 * the legacy implementation are noted where relevant and summarized in
 * \ref duc_legacy "Legacy and multi-sample differences".
 *
 * Contents:
 *
 * - \ref duc_signal_chain "Signal-processing chain"
 *   - \ref duc_hbf_cascade "Half-band interpolation cascade"
 *   - \ref duc_cic_interpolator "CIC interpolator"
 *   - \ref duc_filter_characteristics "DUC filter characteristics"
 *   - \ref duc_recommended_factors "Recommended interpolation factors"
 *   - \ref duc_iq_scaling "IQ scaling"
 *   - \ref duc_frequency_shifter "Frequency shifter"
 * - \ref duc_runtime_control "Runtime control and frequency timing"
 *   - \ref duc_rate_changes "Rate and scaling changes between bursts"
 *   - \ref duc_freq_commands "Frequency commands and the output sample timeline"
 *   - \ref duc_tagging
 *     "Timed command processing, word alignment, and frequency changes"
 * - \ref duc_packets "Packets, timestamps, and burst boundaries"
 *   - \ref duc_packet_formation "Packet formation across interpolation"
 *   - \ref duc_packet_timestamps "Timestamps and DDS sideband alignment"
 *   - \ref duc_end_of_burst "End of burst and incomplete final output"
 * - \ref duc_hardware "Hardware organization"
 *   - \ref duc_variants "Implementation variants and channels"
 *   - \ref duc_clocks "Clocks and sample interfaces"
 *   - \ref duc_shared_control "Shared and per-channel control"
 * - \ref duc_legacy "Legacy and multi-sample differences"
 *
 * Each DUC channel interpolates a baseband signal to the radio sample rate and
 * shifts it to the transmit frequency. The figure shows the per-channel
 * data path.
 *
 * <img src="duc_channel_signal_chain.svg" width="1100" >
 *
 * The chain runs in this order:
 *
 * - Half-band interpolation cascade.
 * - CIC interpolator.
 * - IQ scaling.
 * - Command alignment and DDS frequency shifter.
 *
 * The frequency shift runs last, after interpolation, so it operates at the output
 * sample rate. The channel processes `SPC` samples per clock cycle; see
 * \ref duc_hardware "Hardware organization".
 *
 * With `NUM_HB` half-band stages and a CIC limit of `CIC_MAX_INTERP`, the
 * maximum interpolation is
 * \f$\mathrm{CIC\_MAX\_INTERP} \times 2^{\mathrm{NUM\_HB}}\f$.
 *
 * ## Signal-processing chain {#duc_signal_chain}
 *
 * The DUC block first interpolates the samples before applying the frequency shift:
 * - The half-band and CIC stages interpolate the IQ samples and suppress the
 *   interpolation images.
 * - IQ scaling corrects the gain left by the CIC.
 * - The frequency shifter places the signal at its transmit frequency.
 *
 * ### Half-band interpolator {#duc_hbf_cascade}
 *
 * Up to `NUM_HB` half-band stages can be active. Each active stage doubles the
 * sample rate and suppresses the interpolation images it creates.
 *
 * - The cascade uses fixed 47-tap coefficients, stored in the FPGA image.
 * - All stages bypass when none are selected.
 * - Width converters arrange the input `SPC` samples for the selected stage and
 *   repack its output.
 * - Stages add lanes where possible. Once parallelism is exhausted, interpolation
 *   produces more valid output words.
 * - The block controller enables up to `NUM_HB` number of half-band stages, each
 *   interpolating by a factor of two, depending on the desired interpolation factor.
 *   The remaining interpolation factor is delegated to the CIC filter.
 *   See \ref duc_filter_characteristics "DUC filter characteristics" for the split.
 *
 * ### CIC interpolator {#duc_cic_interpolator}
 *
 * The cascaded-integrator-comb (CIC) interpolator implements the remaining integer
 * resampling factor. Its order is 4, and its interpolation factor
 * \f$R\f$ ranges from one to `CIC_MAX_INTERP`. Unlike the DDC's CIC, the combs
 * precede the rate change and the integrators follow it.
 *
 * <img src="duc_cic_interpolation.svg" width="1100" >
 *
 * The figure shows the comb, zero-insertion, integrator, normalize and round
 * stages.
 *
 * - **Combs:** take successive differences at the input rate on sign-extended I
 *   and Q.
 * - **Zero insertion:** expands each word by \f$R\f$, inserting zero-valued samples
 *   between inputs.
 * - **Integrators:** run at the output rate and form running sums that smooth the
 *   result. The interface stays `SPC` samples wide, so interpolation produces more
 *   valid output words rather than wider samples.
 * - **Normalization:** with differential delay one, the unscaled DC gain is
 *   \f$R^3\f$. A rate-dependent barrel shift removes
 *   \f$\lceil\log_2(R^3)\rceil\f$ bits before rounding to 16 bits. The IQ scaler
 *   corrects the residual gain.
 *
 * ### DUC filter characteristics {#duc_filter_characteristics}
 *
 * The DUC interpolation factor is divided between the half-band cascade and
 * the CIC:
 *
 * - \f$R_{DUC} = R_{HBF} R_{CIC}\f$.
 *   - \f$R_{HBF} = 2^H\f$ is the half-band cascade interpolation
 *     factor, limited by the available HBF stages (`NUM_HB`).
 *   - \f$R_{CIC} = R_{DUC} / R_{HBF}\f$ is the
 *     remaining interpolation factor realized by the CIC.
 * - In particular:
 *   - Odd interpolation factors use the CIC only.
 *   - Interpolation by 2, 4, 8, ..., up to \f$2^{NUM\_HB}\f$ uses
 *     HBF stages only.
 *   - Even factors that are not powers of two use HBF stages followed by the remaining
 *     CIC interpolation.
 *
 * The following figures illustrate selected frequency-domain effects of DUC
 * interpolation over the output Nyquist interval. They show the passband and
 * the interpolation images created by increasing the sample rate, together
 * with their attenuation by the CIC and HBF stages.
 *
 * #### CIC-only interpolation
 *
 * The figure shows interpolation by \f$R_{CIC}=5\f$: the passband
 * signal remains centered at DC, while interpolation produces spectral images
 * centered at multiples of the input sampling rate. The fourth-order CIC
 * filter attenuates those images:
 *
 * - The passband has limited flatness and noticeable droop toward its edge.
 * - The CIC attenuates, but does not strongly suppress, the interpolation
 *   images around multiples of the input sampling rate.
 *
 * <img src="duc_cic_transfer_function.svg" width="800" >
 *
 * #### HBF-only interpolation
 *
 * The figure shows interpolation by \f$R_{HBF}=2\f$: the passband
 * signal remains centered at DC, while interpolation produces spectral images
 * centered at multiples of the input sampling rate. The 47-coefficient
 * half-band filter attenuates those images:
 *
 * - The HBF has a flatter passband, a narrower transition band, and higher
 *   stopband attenuation than the CIC.
 * - Its higher stopband attenuation more strongly suppresses interpolation
 *   images.
 *
 * <img src="duc_hbf_transfer_function.svg" width="800" >
 *
 * #### HBF-CIC cascade interpolation
 *
 * The figure illustrates total interpolation \f$R=10\f$ with
 * \f$R_{HBF}=2\f$ and \f$R_{CIC}=5\f$:
 *
 * - The cascade response is the product of the HBF and CIC responses.
 * - The HBF provides strong suppression of the first interpolation images,
 *   while the CIC supplies the remaining interpolation factor.
 * - In this example, the cascade suppresses the shown interpolation images by
 *   more than 40 dB relative to the passband.
 *
 * <img src="duc_hbf_cic_cascade_transfer_function.svg" width="800" >
 *
 * Interpolation rates involving more HBF stages improve passband flatness and
 * provide improved suppression of interpolation images. They assign a larger
 * portion of the rate conversion to well-filtered factor-of-two stages, leaving
 * a smaller interpolation factor for the CIC. The signal then occupies a
 * smaller normalized portion of the CIC response, keeping it closer to the
 * CIC's flat central region and reducing droop across the signal band.
 *
 * ### Recommended interpolation factors {#duc_recommended_factors}
 *
 * When the FPGA image includes half-band stages, prefer an even interpolation
 * factor so that at least one stage is active. Odd factors use the CIC
 * alone and may have more passband rolloff. For example, interpolation by 12 uses
 * two half-band stages and CIC interpolation \f$R=3\f$, when at least two half-band
 * stages are available.
 *
 * ### IQ scaling {#duc_iq_scaling}
 *
 * The CIC has an unscaled DC gain of \f$R^3\f$, which the normalization shift
 * only approximates by dividing by \f$2^k\f$. The residual gain
 * \f$R^3/2^k\f$ varies by up to 6 dB with the interpolation factor, so the
 * IQ scale restores unity gain at every rate.
 *
 * Each sample lane has a complex multiplier that applies the same signed 18-bit
 * Q2.15 factor to I and Q, then rounds and clips the result to `sc16`. The
 * controller sets the factor to correct residual CIC gain and tracks the error
 * from fixed-point rounding. Scaling does not change the sample rate.
 *
 * ### Frequency shifter {#duc_frequency_shifter}
 *
 * The DDS multiplies each interpolated sample by a sinusoid derived from a
 * phase increment \f$\Delta\phi\f$ configurable from the host. The phase
 * accumulator advances by the configured increment for each output sample.
 * Per-lane phase offsets generate values for all `SPC` samples in a word.
 * Parallel sine/cosine generators and complex multipliers apply the shift
 * without changing the output rate or `sc16` format. The multi-sample DDS
 * normalizes its sinusoid amplitude.
 *
 * The \ref duc_tagging "command processor" precedes the DDS. Both follow
 * interpolation, so timed
 * frequency commands use the output sample timeline without rate conversion.
 *
 * ## Runtime control and frequency timing {#duc_runtime_control}
 *
 * Interpolation and IQ scaling change only between bursts. Frequency shifts can
 * change during a burst. Timed frequency changes are aligned to the output-sample
 * timeline derived from CHDR timestamps carried with the IQ data. Each packet's CHDR
 * timestamp gives the time of its first output sample, and the command tagger derives
 * the times of later samples.
 *
 * ### Rate and scaling changes between bursts {#duc_rate_changes}
 *
 * - The controller enables factors-of-two stages up to `NUM_HB` and assigns the
 *   remaining factor to the CIC.
 * - It also programs the matching IQ scale.
 * - The FPGA captures both between bursts and holds them during a burst. Writes
 *   made mid-burst take effect on the next burst.
 * - The block pauses input while the new configuration settles.
 * - Interpolation changes do not support timed commands.
 *
 * ### Frequency commands and the output sample timeline {#duc_freq_commands}
 *
 * `set_freq()` converts Hz to a per-sample phase increment using the DUC output
 * rate and attaches an optional command time to the write. The control write can
 * be acknowledged before the frequency change is applied to the IQ samples.
 * An acknowledgement confirms that the FPGA accepted the command, not that it
 * has already changed the frequency; in multi-sample mode, the command waits in
 * the per-channel queue until earlier commands clear and the target sample arrives.
 *
 * The single-sample and multi-sample implementations queue commands differently:
 *
 * - **Legacy single-sample implementation:** Untimed commands set the frequency
 *   for the next sample. If no sample has been processed, a later untimed write
 *   can replace a pending one. Timed commands apply at the requested
 *   output-sample timestamp.
 * - **Multi-sample implementation:** A 32-entry FIFO per channel processes
 *   commands in arrival order. Untimed commands apply to the next accepted
 *   `SPC`-sample word and stay active for at least one word transfer, meaning a clock
 *   cycle in which the next stage accepts a word. Timed commands
 *   apply to the word containing the requested output sample. Timed and untimed
 *   commands wait behind commands that arrived earlier in the command FIFO.
 *   Neither type applies while no samples are flowing.
 *
 * Flow control:
 *
 * - If the command FIFO is full, the control response waits for room and will
 *   not acknowledge the write until space is available.
 * - An acknowledged write may still be queued, and a timed command can hold up
 *   later untimed commands.
 * - Leave at least one `ce_clk` cycle between frequency writes. For untimed
 *   writes, the command delay already exceeds this minimum. For timed writes,
 *   ensure that consecutive frequency shift commands are spaced by at least
 *   `SPC+1` output samples to ensure correct command alignment.
 *
 * ### Timed command processing, word alignment, and frequency changes {#duc_tagging}
 *
 * - In multi-sample mode, a timed command identifies a sample in the output stream,
 *   but the DDS applies changes to whole `SPC`-sample words.
 * - The DUC derives output timestamps from the incoming CHDR timestamp and advances
 *   by `SPC` ticks per output word. Alignment assumes one timestamp tick per output
 *   sample.
 * - The DUC has no access to the radio timekeeper and cannot derive another
 *   ticks-per-sample ratio.
 * - The tagger waits until the word containing a timed command's sample arrives,
 *   marks its lane, and sends the command to the DDS.
 * - An untimed command at the front of the FIFO applies to the next accepted word.
 *   Both wait for output samples.
 * - The command processor and DDS follow interpolation, so they use the radio's
 *   output sample timeline.
 *
 * When a timed command targets a sample within an output word, the multi-sample
 * DDS applies the new phase increment starting with the word's first output
 * sample, not with the tagged sample. With `SPC=8`, a word starting at time 8
 * contains samples 8 through 15. A command for time 10 tags lane 2, but the new
 * frequency also applies to samples 8 and 9. The transition is word-granular;
 * later words keep the new frequency until another command takes effect.
 *
 * ## Packets, timestamps, and burst boundaries {#duc_packets}
 *
 * The DUC processes each burst continuously across CHDR packet boundaries. Packet
 * ends do not reset the filters. The rate-change handler forms new output packets
 * from the interpolated stream.
 *
 * In the equal-length example below, interpolation by two turns two input packets
 * into four output packets. Only the first output packet carries the burst's
 * starting CHDR timestamp. The figure shows the multi-sample timestamp behavior.
 *
 * <img src="duc_packet_burst_flow.svg" width="1000" >
 *
 * ### Packet formation across interpolation {#duc_packet_formation}
 *
 * - The NoC shell splits each packet into `SPC`-sample words and metadata: payload
 *   length, timestamp, packet end, and end-of-burst.
 * - A burst can contain several packets. Only end-of-burst on the final word ends
 *   the run.
 * - Interpolation changes the sample count, so input packet lengths do not
 *   necessarily equal output packet lengths.
 * - The handler ends an output packet at a selected payload length, or earlier at
 *   the end of the burst. The length is taken from the largest input packet seen
 *   so far, within the FPGA image's packet limit.
 * - Output packet boundaries need not match input packet boundaries. The NoC
 *   shell assembles the output words and metadata into CHDR packets.
 *
 * ### Timestamps and DDS sideband alignment {#duc_packet_timestamps}
 *
 * The output packet timestamps reflect the post-interpolation sample rate. Each output
 * sample advances the timestamp by one output sample interval, which is the input
 * sample interval divided by the interpolation factor.
 *
 * For a timed burst, the handler copies the first input timestamp to the first
 * output packet as is without compensating for processing latency. Timestamp-valid
 * behavior after the first packet differs by implementation:
 *
 * - **Legacy single-sample DUC:** The handler initializes timestamp-valid from the
 *   first input packet and advances output time as samples leave. If a later input
 *   packet has no timestamp, it clears timestamp-valid at an output packet
 *   boundary. When only the first input packet is timed, only the first output
 *   packet is timed. When every input packet is timed, each output packet can carry
 *   an advancing timestamp.
 * - **Multi-sample DUC:** Only the first output packet of a timed burst carries a
 *   timestamp, regardless of whether later input packets carry timestamps. This
 *   matches the common first-input-packet-only convention. CHDR packet timestamps
 *   are optional, so both behaviors conform to RFNoC. An untimed input burst
 *   remains untimed on output.
 *
 * The DDS adds pipeline delay after interpolation and command processing. A
 * per-channel FIFO carries the timestamp and has-time sideband with each word
 * through the DDS, preserving alignment under latency and backpressure. It does
 * not adjust timestamps for processing delay.
 *
 * ### End of burst and incomplete final output {#duc_end_of_burst}
 *
 * - On input end-of-burst, the handler stops accepting the next burst while the
 *   current one drains.
 * - The final output word carries end-of-burst through the command processor
 *   and DDS to the NoC shell.
 * - If the final output word is incomplete, a timeout terminates the burst. The
 *   terminating transfer carries no defined sample data (the data bus is not
 *   zero-filled) and is not another interpolated sample.
 * - After termination, the handler clears the rate-changing DSP path and holds new
 *   input until the next burst can use its configuration.
 * - Each new burst keeps the frequency increment last configured, but starts the
 *   shift at phase 0. The increment sets the sinusoid, and the phase accumulator
 *   tracks the current phase in that waveform while the DDS multiplies the IQ
 *   samples to apply the frequency shift.
 *   An ordinary packet end does not reset either value.
 *
 * ## Hardware organization {#duc_hardware}
 *
 * <img src="duc_hardware_organization.svg" width="1000" >
 *
 * The figure shows the block-level organization: a shared control bridge and one
 * datapath per channel.
 *
 * ### Implementation variants and channels {#duc_variants}
 *
 * The FPGA image selects the implementation at synthesis time. This is not a
 * runtime mode.
 *
 * - `NIPC > 1` selects the multi-sample design. `NIPC == 1` selects legacy unless
 *   `USE_MS` selects multi-sample explicitly.
 * - Each of the `NUM_PORTS` channels has its own input, output, frequency shifter,
 *   and filter chain. The block shares one control connection across channels.
 * - All channels share the same synthesized limits for half-band stages, CIC
 *   interpolation, and samples per clock cycle. Each channel can use its own runtime
 *   rate and frequency settings.
 *
 * ### Clocks and sample interfaces {#duc_clocks}
 *
 * - The RFNoC shell converts CHDR packets into sample-word streams in the
 *   compute-engine (`ce_clk`) domain and assembles output packets from those streams.
 *   It carries packet metadata with the samples.
 * - The shell handles buffering, clock-domain crossings, and reset synchronization
 *   for each data port.
 * - `NIPC` counts items per clock at the image-core and NoC-shell interface.
 * - The DUC processes complex `sc16` samples with an internal parallelism `SPC`
 *   (samples per clock). The radio's NIPC and the block-local NIPC(=SPC) are independent.
 *   An image core can choose a lower block-local NIPC when `ce_clk` can sustain the
 *   sample rate with less parallelism.
 * - In the multi-sample DUC, `SPC` equals the local NIPC, and each transfer carries
 *   `SPC` samples in a `32 * SPC`-bit word.
 * - The shell packs samples between the CHDR transport width and the internal
 *   sample-word width. `MTU` limits CHDR words per packet, not sample-word width.
 * - Channel processing and registers use `ce_clk`. The shell bridges incoming
 *   control packets from the separate control clock domain.
 *
 * ### Shared and per-channel control {#duc_shared_control}
 *
 * - The shared control interface reports the hardware version, half-band count,
 *   maximum CIC interpolation, and samples per clock.
 * - Rate, scaling, and frequency controls are per channel. Changing one channel does
 *   not affect another.
 * - Each multi-sample channel contains a rate-change and packet handler, the DUC
 *   chain, and the command processor and DDS described above.
 *
 * ## Legacy and multi-sample differences {#duc_legacy}
 *
 * - The block-local `NIPC` selects the datapath: values greater than one select
 *   multi-sample, while `NIPC == 1` selects legacy unless `USE_MS` is enabled. See
 *   \ref duc_variants "Implementation variants and channels".
 * - Multi-sample frequency commands use a per-channel FIFO and apply at word
 *   boundaries. See \ref duc_runtime_control "Runtime control and frequency timing".
 * - Legacy output timestamps follow the input packet timestamps. The multi-sample
 *   DUC timestamps only the first output packet in a timed burst, regardless of
 *   later input packet timestamps. Both behaviors conform to RFNoC. See
 *   \ref duc_packet_timestamps "Timestamps and DDS sideband alignment".
 * - Compatibility major selects the register map. See Register Maps and
 *   Compatibility.
 *
 * # FPGA Compile-Time Configuration
 *
 * The DUC FPGA block is configured through the following parameters:
 *
 * - `NUM_PORTS`: Number of independent DUC channels.
 * - `NUM_HB`: Number of half-band filter stages in each channel.
 * - `CIC_MAX_INTERP`: Maximum CIC interpolation in each channel.
 * - `NIPC`: Number of items per clock cycle at the NoC-shell interface.
 *   Values greater than one select the multi-sample implementation, which
 *   processes samples in parallel for wideband images.
 * - `USE_MS`: Select the multi-sample implementation even when `NIPC == 1`.
 *   Otherwise, `NIPC == 1` selects the legacy single-sample implementation.
 *
 * The in-tree block YAML descriptor derives `NIPC` from RF bandwidth, sizing each
 * chain for about 200 MHz and rounds `NIPC` up to a power of two. An image core
 * can override `NIPC` based on connected ce clock rate and FPGA resource budget
 * to reduce or increase the DSP parallelism. This will impact the maximum sample
 * rates the DUC can handle.
 *
 * # Register Maps and Compatibility
 *
 * Compatibility major 0 selects the legacy register map, used for bandwidths
 * up to 200 MHz. Major 1 selects the multi-sample map for wideband designs.
 * The controller reads `REG_COMPAT_NUM` and chooses `REG_ADDRS_V0` or
 * `REG_ADDRS_V1`; it rejects unsupported major versions.
 *
 */
class UHD_API duc_block_control : public noc_block_base
{
public:
    RFNOC_DECLARE_BLOCK(duc_block_control)

    //! Version-specific register addresses
    struct reg_addrs_t
    {
        uint16_t major_compat;
        uint16_t minor_compat;
        uint32_t num_hb;
        uint32_t cic_max_interp;
        std::optional<uint32_t> spc;
        std::optional<uint32_t> n_addr;
        std::optional<uint32_t> m_addr;
        std::optional<uint32_t> config_addr;
        uint32_t interp_addr;
        uint32_t freq_addr;
        uint32_t scale_iq_addr;
        uint32_t time_incr_addr;
    };

    // Compat register address (same across all versions)
    static const uint32_t REG_COMPAT_NUM;
    // Register addresses for version 0.x
    static const reg_addrs_t REG_ADDRS_V0;
    // Register addresses for version 1.x
    static const reg_addrs_t REG_ADDRS_V1;

    /*! Set the DDS frequency
     *
     * This block applies the frequency shift after interpolation. The frequency
     * is specified in Hz rather than as a normalized frequency; the valid range
     * is from -get_output_rate()/2 to +get_output_rate()/2.
     *
     * Note: When the sample rate is modified, the frequency shift is kept
     * constant.
     * Because the FPGA internally uses a relative phase increment, changing
     * the input sampling rate will trigger a property propagation to
     * recalculate the phase increment based off of this value.
     *
     * For the multi-sample implementation, timed and untimed frequency
     * commands are queued in a 32-entry FPGA queue. While the DUC is actively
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

    [[deprecated("Prefer std::optional over boost::optional.")]] virtual double set_freq(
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
     * The frequency shifter is the last component in the DUC, and thus can
     * shift frequencies (digitally) between -get_output_rate()/2
     * and +get_output_rate()/2.
     *
     * The returned values are in Hz (not normalized frequencies) and are valid
     * inputs for set_freq().
     *
     * \return The range of frequencies that the DUC can shift the input by
     */
    virtual uhd::freq_range_t get_frequency_range(const size_t chan) const = 0;

    /*! Return the sampling rate at this block's input
     *
     * \param chan The channel for which the rate is being queried
     * \returns the sampling rate at this block's input
     */
    virtual double get_input_rate(const size_t chan) const = 0;

    /*! Return the sampling rate at this block's output
     *
     * This is equivalent to calling get_input_rate() multiplied by the interpolation
     *
     * \param chan The channel for which the rate is being queried
     * \returns the sampling rate at this block's input
     */
    virtual double get_output_rate(const size_t chan) const = 0;

    /*! Manually set the sampling rate at this block's output
     *
     * \param rate The requested rate
     * \param chan The channel for which the rate is being set
     */
    virtual void set_output_rate(const double rate, const size_t chan) = 0;

    /*! Return a range of valid input rates, based on the current output rate
     *
     * Note the return value is only valid as long as the output rate does not
     * change.
     */
    virtual uhd::meta_range_t get_input_rates(const size_t chan) const = 0;

    /*! Attempt to set the input rate of this block
     *
     * This will set the interpolation such that the output rate is untouched, and
     * that the output rate divided by the new interpolation is as close as
     * possible to the requested \p rate.
     *
     * \param rate The requested rate
     * \param chan The channel for which the rate is being queried
     * \returns the coerced sampling rate at this block's output
     */
    virtual double set_input_rate(const double rate, const size_t chan) = 0;
};

}} // namespace uhd::rfnoc
