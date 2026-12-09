//
// Copyright 2020 Ettus Research, a National Instruments Brand
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <uhd/rfnoc/actions.hpp>
#include <uhd/rfnoc/ddc_block_control.hpp>
#include <uhd/rfnoc/defaults.hpp>
#include <uhd/rfnoc/detail/graph.hpp>
#include <uhd/rfnoc/duc_block_control.hpp>
#include <uhd/rfnoc/mock_block.hpp>
#include <uhd/rfnoc/mock_nodes.hpp>
#include <uhd/rfnoc/node_accessor.hpp>
#include <uhd/rfnoc/null_block_control.hpp>
#include <uhdlib/utils/narrow.hpp>
#include <boost/test/unit_test.hpp>
#include <iostream>

using namespace uhd::rfnoc;
using namespace uhd::rfnoc::test;

namespace {

constexpr size_t DEFAULT_MTU = 8000;

} // namespace

void run_ddc_block_test(const ddc_block_control::reg_addrs_t& reg_addrs)
{
    node_accessor_t node_accessor{};
    constexpr uint32_t num_hb     = 2;
    constexpr uint32_t max_cic    = 128;
    constexpr size_t num_chans    = 4;
    constexpr noc_id_t noc_id     = DDC_BLOCK;
    constexpr int TEST_DECIM      = 20;
    constexpr double DEFAULT_RATE = 200e6; // Matches typical MCR of X310

    if (reg_addrs.major_compat == 0) {
        BOOST_REQUIRE(reg_addrs.sr_n_addr);
        BOOST_REQUIRE(reg_addrs.sr_m_addr);
    } else {
        BOOST_CHECK(!reg_addrs.sr_n_addr);
        BOOST_CHECK(!reg_addrs.sr_m_addr);
    }

    auto block_container =
        get_mock_block(noc_id, num_chans, num_chans, uhd::device_addr_t("foo=bar"));
    auto& ddc_reg_iface = block_container.reg_iface;
    ddc_reg_iface->read_memory[ddc_block_control::RB_COMPAT_NUM] =
        uint32_t(reg_addrs.major_compat) << 16 | reg_addrs.minor_compat;
    ddc_reg_iface->read_memory[reg_addrs.rb_num_hb]        = num_hb;
    ddc_reg_iface->read_memory[reg_addrs.rb_cic_max_decim] = max_cic;
    constexpr uint32_t test_spc                            = 2;
    const uint32_t expected_spc = reg_addrs.rb_spc ? test_spc : 1;
    if (reg_addrs.rb_spc) {
        ddc_reg_iface->read_memory[*reg_addrs.rb_spc] = test_spc;
    }
    auto test_ddc = block_container.get_block<ddc_block_control>();
    BOOST_REQUIRE(test_ddc);
    BOOST_CHECK_EQUAL(test_ddc->get_block_args().get("foo"), "bar");

    node_accessor.init_props(test_ddc.get());
    UHD_LOG_DEBUG("TEST", "Init done.");
    test_ddc->set_property<int>("decim", TEST_DECIM, 0);

    BOOST_REQUIRE(ddc_reg_iface->write_memory.count(reg_addrs.sr_decim_addr));
    BOOST_CHECK_EQUAL(
        ddc_reg_iface->write_memory.at(reg_addrs.sr_decim_addr), 2 << 8 | 5);
    BOOST_REQUIRE(ddc_reg_iface->write_memory.count(reg_addrs.sr_time_incr_addr));
    BOOST_CHECK_EQUAL(ddc_reg_iface->write_memory.at(reg_addrs.sr_time_incr_addr),
        TEST_DECIM * expected_spc);
    BOOST_REQUIRE(ddc_reg_iface->write_memory.count(reg_addrs.sr_scale_iq_addr));
    const uint32_t expected_scale = reg_addrs.rb_spc ? 53687 : 26844;
    BOOST_CHECK_EQUAL(
        ddc_reg_iface->write_memory.at(reg_addrs.sr_scale_iq_addr), expected_scale);
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::INPUT_EDGE, 0}), DEFAULT_MTU);

    // Now plop it in a graph
    detail::graph_t graph{};
    detail::graph_t::graph_edge_t edge_info;
    edge_info.src_port        = 0;
    edge_info.dst_port        = 0;
    edge_info.is_forward_edge = true;
    edge_info.edge            = detail::graph_t::graph_edge_t::DYNAMIC;

    mock_terminator_t mock_source_term(1, {ACTION_KEY_TUNE_REQUEST});
    mock_terminator_t mock_sink_term(1, {ACTION_KEY_TUNE_REQUEST});

    UHD_LOG_INFO("TEST", "Priming mock source node props");
    mock_source_term.set_edge_property<std::string>(
        "type", "sc16", {res_source_info::OUTPUT_EDGE, 0});
    mock_source_term.set_edge_property<double>(
        "scaling", 1.0, {res_source_info::OUTPUT_EDGE, 0});
    mock_source_term.set_edge_property<double>(
        "samp_rate", DEFAULT_RATE, {res_source_info::OUTPUT_EDGE, 0});
    mock_source_term.set_edge_property<double>(
        "tick_rate", DEFAULT_RATE, {res_source_info::OUTPUT_EDGE, 0});
    constexpr size_t NEW_MTU = 4000;
    mock_source_term.set_edge_property<size_t>(
        "mtu", NEW_MTU, {res_source_info::OUTPUT_EDGE, 0});

    auto check_input_rate = [&mock_source_term](double req_rate) {
        BOOST_REQUIRE_CLOSE(mock_source_term.get_edge_property<double>(
                                "samp_rate", {res_source_info::OUTPUT_EDGE, 0}),
            req_rate,
            1e-6);
    };

    UHD_LOG_INFO("TEST", "Creating graph...");
    graph.connect(&mock_source_term, test_ddc.get(), edge_info);
    graph.connect(test_ddc.get(), &mock_sink_term, edge_info);
    UHD_LOG_INFO("TEST", "Committing graph...");
    graph.commit();
    UHD_LOG_INFO("TEST", "Commit complete.");
    check_input_rate(DEFAULT_RATE);
    // We need to set the decimation again, because the rates will screw it
    // change it w.r.t. to the previous setting
    test_ddc->set_property<int>("decim", TEST_DECIM, 0);
    BOOST_CHECK_EQUAL(test_ddc->get_property<int>("decim", 0), TEST_DECIM);
    BOOST_CHECK_EQUAL(ddc_reg_iface->write_memory.at(reg_addrs.sr_time_incr_addr),
        TEST_DECIM * expected_spc);
    // Changing decimation after tick_rate propagation must immediately write
    // the new time_incr rather than using the stale output rate.
    test_ddc->set_output_rate(DEFAULT_RATE / 4, 0);
    BOOST_CHECK_EQUAL(
        ddc_reg_iface->write_memory.at(reg_addrs.sr_time_incr_addr), 4 * expected_spc);
    test_ddc->set_property<int>("decim", TEST_DECIM, 0);
    BOOST_CHECK_EQUAL(ddc_reg_iface->write_memory.at(reg_addrs.sr_time_incr_addr),
        TEST_DECIM * expected_spc);
    BOOST_CHECK(mock_source_term.get_edge_property<double>(
                    "samp_rate", {res_source_info::OUTPUT_EDGE, 0})
                == mock_sink_term.get_edge_property<double>(
                       "samp_rate", {res_source_info::INPUT_EDGE, 0})
                       * TEST_DECIM);
    // Input rate should remain unchanged
    check_input_rate(DEFAULT_RATE);
    BOOST_CHECK(mock_sink_term.get_edge_property<double>(
                    "scaling", {res_source_info::INPUT_EDGE, 0})
                != 1.0);

    BOOST_CHECK_CLOSE(test_ddc->get_output_rates(0).start(),
        DEFAULT_RATE / ((1 << num_hb) * max_cic),
        1e-6);
    BOOST_CHECK_CLOSE(test_ddc->get_output_rates(0).stop(), DEFAULT_RATE, 1e-6);

    BOOST_CHECK_CLOSE(test_ddc->get_frequency_range(0).start(), -DEFAULT_RATE / 2, 1e-6);
    BOOST_CHECK_CLOSE(test_ddc->get_frequency_range(0).stop(), DEFAULT_RATE / 2, 1e-6);
    UHD_LOG_INFO("TEST",
        "Setting freq to 1/8 of input rate (to " << (DEFAULT_RATE / 8) / 1e6 << " MHz)");
    constexpr double TEST_FREQ = DEFAULT_RATE / 8;
    test_ddc->set_property<double>("freq", TEST_FREQ, 0);
    const uint32_t freq_word_1 = ddc_reg_iface->write_memory.at(reg_addrs.sr_freq_addr);
    BOOST_REQUIRE(freq_word_1 != 0);
    UHD_LOG_INFO(
        "TEST", "Doubling input rate (to " << (DEFAULT_RATE / 4) / 1e6 << " MHz)");
    // Now this should change the freq word, but not the absolute frequency
    mock_source_term.set_edge_property<double>(
        "samp_rate", DEFAULT_RATE * 2, {res_source_info::OUTPUT_EDGE, 0});
    const double freq_word_2 = ddc_reg_iface->write_memory.at(reg_addrs.sr_freq_addr);
    // The frequency word is the phase increment, which will halve. We skirt
    // around fixpoint/floating point accuracy issues by using CLOSE.
    BOOST_CHECK_CLOSE(double(freq_word_1) / double(freq_word_2), 2.0, 1e-6);

    UHD_LOG_INFO("TEST", "Testing DDC MTU propagation");
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::INPUT_EDGE, 0}), NEW_MTU);
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::OUTPUT_EDGE, 0}), NEW_MTU);
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::INPUT_EDGE, 1}), DEFAULT_MTU);
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::OUTPUT_EDGE, 1}), DEFAULT_MTU);
    mock_source_term.set_edge_property<size_t>(
        "mtu", NEW_MTU / 2, {res_source_info::OUTPUT_EDGE, 0});
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::INPUT_EDGE, 0}), NEW_MTU / 2);
    BOOST_CHECK_EQUAL(test_ddc->get_mtu({res_source_info::OUTPUT_EDGE, 0}), NEW_MTU / 2);

    // Now reset the props using set_properties
    test_ddc->set_properties(uhd::device_addr_t("decim=1,freq=0.0,foo=bar"), 0);
    BOOST_CHECK_EQUAL(test_ddc->get_property<int>("decim", 0), 1);
    BOOST_CHECK_EQUAL(test_ddc->get_property<double>("freq", 0), 0.0);

    // Check that an action originating on an input stream is forwarded to
    // the port corresponding to that stream on all output branches.
    UHD_LOG_INFO("TEST", "DDC: Testing Tune request action forwarding");
    uhd::tune_request_t tune_request(70e6, 20e6);
    auto tune_req_action = uhd::rfnoc::tune_request_action_info::make(tune_request);
    tune_req_action->tune_request = tune_request;

    node_accessor.post_action(
        &mock_source_term, {res_source_info::OUTPUT_EDGE, 0}, tune_req_action);
    BOOST_REQUIRE(!mock_sink_term.received_actions.empty());

    auto tune_req_received = std::dynamic_pointer_cast<tune_request_action_info>(
        mock_sink_term.received_actions.back());
    BOOST_CHECK(tune_req_received);
    BOOST_CHECK_EQUAL(
        tune_req_received->tune_request.target_freq, tune_request.target_freq);
    BOOST_CHECK_CLOSE(tune_req_received->tune_result.target_dsp_freq,
        tune_req_received->tune_result.actual_dsp_freq,
        1e-5);
}

BOOST_AUTO_TEST_CASE(test_ddc_compat_mismatch)
{
    constexpr size_t num_chans   = 1;
    constexpr noc_id_t noc_id    = DDC_BLOCK;
    constexpr uint16_t BAD_MAJOR = 2; // above REG_ADDRS_V1.major_compat (1)

    auto block_container =
        get_mock_block(noc_id, num_chans, num_chans, uhd::device_addr_t());
    auto& ddc_reg_iface = block_container.reg_iface;
    ddc_reg_iface->read_memory[ddc_block_control::RB_COMPAT_NUM] = (BAD_MAJOR << 16) | 0;
    ddc_reg_iface->read_memory[ddc_block_control::REG_ADDRS_V0.rb_num_hb]        = 2;
    ddc_reg_iface->read_memory[ddc_block_control::REG_ADDRS_V0.rb_cic_max_decim] = 128;

    BOOST_CHECK_THROW(block_container.get_block<ddc_block_control>(), uhd::runtime_error);
}

BOOST_AUTO_TEST_CASE(test_ddc_block)
{
    run_ddc_block_test(ddc_block_control::REG_ADDRS_V0);
}

BOOST_AUTO_TEST_CASE(test_ddc_block_ms)
{
    run_ddc_block_test(ddc_block_control::REG_ADDRS_V1);
}
