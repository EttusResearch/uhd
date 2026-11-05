#
# Copyright 2026 Ettus Research, a National Instruments Brand
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
"""Cocotb tests for the X420 RFNoC image-core host-DMA datapath."""

from __future__ import annotations

import os
import socket
import struct
import time
from collections import deque

import cocotb
import numpy as np
from cocotb.triggers import Event, FallingEdge, First, ReadOnly, RisingEdge, Timer

CHDR_WIDTH = 512  # Bit width of the image core's CHDR interface.
CHDR_BEAT_BYTES = CHDR_WIDTH // 8  # Minimum CHDR datagram size: one beat.
DMA_BEAT_BYTES = 8  # Bytes per beat on the 64-bit host-DMA AXI stream.
CHDR_HEADER_BYTES = 8  # Leading bytes containing the CHDR packet length.
MAX_PACKET_BYTES = 8192  # Maximum CHDR datagram size accepted by the bridge.

ETHERNET_MAC = bytes.fromhex("00802f16c52f")  # Simulated internal Ethernet destination MAC.
TEST_SOURCE_MAC = bytes.fromhex("020000000001")  # Synthetic sender MAC for injected frames.
ETHERNET_IPV4_ADDRESS = "192.168.10.2"  # Destination IP inside the injected frames.

OUTPUT_DRAIN_IDLE_CYCLES = 256  # Idle DMA cycles to wait for trailing output after input ends.
UDP_BIND_ADDRESS = "127.0.0.1"  # Restrict the host UDP socket to IPv4 loopback.
UDP_PORT = 49153  # CHDR UDP port advertised by MPM.
UDP_TIMEOUT_SECONDS = 300  # Wall-clock receive timeout sized for slow RX/TX simulations.
SOCKET_POLL_INTERVAL_NS = 100  # Simulation time to advance before retrying the socket.
SHUTDOWN_PACKET = b"shutdown"  # Request to drain the bridge and stop the test.
SHUTDOWN_ACK = b"shutdown-ack"  # Reply after the bridge has drained.

TX_CAPTURE_FILE = os.environ.get("TX_CAPTURE_FILE")  # Optional .npy output for the TX check.
TX_CAPTURE_SAMPLE_COUNT = int(os.environ.get("TX_CAPTURE_SAMPLE_COUNT", "0"))  # Capture length.
RADIO0_TX_SAMPLES_PER_CYCLE = 4  # Packed complex samples in each Radio 0 data cycle.
SC16_SCALE = 32767.0  # Positive signed 16-bit full scale for normalizing I/Q samples.


def get_chdr_packet_length(packet: bytes) -> int:
    """Return the CHDR header's byte count after validating the entire datagram.

    Raise ValueError if the packet is out of bounds or its length disagrees
    with the header.
    """
    if len(packet) < CHDR_BEAT_BYTES:
        raise ValueError(f"CHDR packet is shorter than one 512-bit word: {len(packet)} bytes")

    header = int.from_bytes(packet[:CHDR_HEADER_BYTES], byteorder="little")
    packet_length = (header >> 16) & 0xFFFF
    if not CHDR_BEAT_BYTES <= packet_length <= MAX_PACKET_BYTES:
        raise ValueError(f"Invalid CHDR packet length in header: {packet_length} bytes")

    if len(packet) != packet_length:
        raise ValueError(
            f"UDP datagram has {len(packet)} bytes but CHDR header declares {packet_length}"
        )

    return packet_length


def internet_checksum(data: bytes) -> int:
    """Compute the 16-bit Internet checksum, padding odd-length input with zero."""
    if len(data) % 2:
        data += b"\x00"

    checksum_total = 0
    for byte_offset in range(0, len(data), 2):
        checksum_total += int.from_bytes(data[byte_offset : byte_offset + 2], "big")
        checksum_total = (checksum_total & 0xFFFF) + (checksum_total >> 16)
    return (~checksum_total) & 0xFFFF


def encapsulate_chdr_packet(packet: bytes, source_udp_addr: tuple[str, int]) -> bytes:
    """Wrap a valid CHDR datagram in an Ethernet/IPv4/UDP frame for the DUT.

    Preserve the application's source IP and port so fabric replies can be
    routed back to its socket.
    """
    get_chdr_packet_length(packet)
    source_ip_addr, source_udp_port = source_udp_addr
    source_ip = socket.inet_aton(source_ip_addr)
    destination_ip = socket.inet_aton(ETHERNET_IPV4_ADDRESS)
    udp_length = 8 + len(packet)
    udp_header = struct.pack("!HHHH", source_udp_port, UDP_PORT, udp_length, 0)
    ip_header = struct.pack(
        "!BBHHHBBH4s4s",
        0x45,
        0,
        20 + udp_length,
        0,
        0x4000,
        64,
        socket.IPPROTO_UDP,
        0,
        source_ip,
        destination_ip,
    )
    ip_checksum = internet_checksum(ip_header)
    ip_header = ip_header[:10] + struct.pack("!H", ip_checksum) + ip_header[12:]
    ethernet_header = ETHERNET_MAC + TEST_SOURCE_MAC + struct.pack("!H", 0x0800)
    return ethernet_header + ip_header + udp_header + packet


def extract_chdr_packet(frame: bytes) -> tuple[bytes, tuple[str, int]] | None:
    """Return a frame's CHDR payload and destination UDP address.

    Return None for frames without a supported IPv4/UDP header. Raise
    ValueError for inconsistent IPv4/UDP lengths or an invalid CHDR payload.
    """
    if len(frame) < 14 or int.from_bytes(frame[12:14], "big") != 0x0800:
        return None

    ip_offset = 14
    ip_version = frame[ip_offset] >> 4
    ip_header_bytes = (frame[ip_offset] & 0x0F) * 4
    if ip_version != 4 or ip_header_bytes < 20 or len(frame) < ip_offset + ip_header_bytes:
        return None
    if frame[ip_offset + 9] != socket.IPPROTO_UDP:
        return None

    ip_total_length = int.from_bytes(frame[ip_offset + 2 : ip_offset + 4], "big")
    udp_offset = ip_offset + ip_header_bytes
    udp_length = int.from_bytes(frame[udp_offset + 4 : udp_offset + 6], "big")
    packet_offset = udp_offset + 8
    packet_end = udp_offset + udp_length
    ip_packet_end = ip_offset + ip_total_length
    if (
        udp_length < 8
        or ip_total_length < ip_header_bytes + 8
        or udp_length > ip_total_length - ip_header_bytes
        or packet_end > ip_packet_end
        or ip_packet_end > len(frame)
    ):
        raise ValueError("Malformed IPv4/UDP frame returned by eth_ipv4_internal")

    packet = frame[packet_offset:packet_end]
    get_chdr_packet_length(packet)
    destination_ip = socket.inet_ntoa(frame[ip_offset + 16 : ip_offset + 20])
    destination_port = struct.unpack_from("!H", frame, udp_offset + 2)[0]
    return packet, (destination_ip, destination_port)


async def receive_datagram(sock: socket.socket, dut) -> tuple[bytes, tuple[str, int]]:
    """Receive a datagram and peer from a nonblocking socket while advancing simulation.

    Log resolved radio timestamps on reception; raise TimeoutError when the
    wall-clock receive deadline expires or AssertionError for unresolved time.
    """
    deadline = time.monotonic() + UDP_TIMEOUT_SECONDS
    while True:
        try:
            packet, peer = sock.recvfrom(65535)
            radio0_time_signal = dut.radio0_time.value
            radio1_time_signal = dut.radio1_time.value
            if not radio0_time_signal.is_resolvable or not radio1_time_signal.is_resolvable:
                raise AssertionError("Radio time is unresolved while receiving a UDP packet")
            cocotb.log.info(
                "Received UDP datagram from %s:%d radio_time0=%d radio_time1=%d "
                "(%d bytes): %s",
                peer[0],
                peer[1],
                int(radio0_time_signal),
                int(radio1_time_signal),
                len(packet),
                packet.hex(),
            )
            return packet, peer
        except BlockingIOError:
            if time.monotonic() >= deadline:
                raise TimeoutError(f"No UDP datagram received within {UDP_TIMEOUT_SECONDS} seconds")
            await Timer(SOCKET_POLL_INTERVAL_NS, unit="ns")


async def send_datagram(sock: socket.socket, packet: bytes, peer: tuple[str, int]) -> None:
    """Send a complete datagram, advancing simulation while the socket would block.

    Raise RuntimeError if the socket reports a partial send.
    """
    while True:
        try:
            sent = sock.sendto(packet, peer)
            if sent != len(packet):
                raise RuntimeError(f"UDP send accepted {sent} of {len(packet)} bytes")
            return
        except BlockingIOError:
            await Timer(SOCKET_POLL_INTERVAL_NS, unit="ns")


async def get_queued_item(items: deque, available: Event):
    """Wait on available until the deque has an item, then remove its oldest item."""
    while not items:
        available.clear()
        if not items:
            await available.wait()
    return items.popleft()


async def send_axi_packet(dut, packet: bytes, source_udp_addr: tuple[str, int]) -> None:
    """Encapsulate CHDR and drive one host-DMA frame, honoring AXI backpressure.

    Qualify the final beat's bytes with tkeep and mark it with tlast.
    """
    frame = encapsulate_chdr_packet(packet, source_udp_addr)

    for byte_offset in range(0, len(frame), DMA_BEAT_BYTES):
        beat = frame[byte_offset : byte_offset + DMA_BEAT_BYTES]
        valid_bytes = len(beat)
        beat = beat.ljust(DMA_BEAT_BYTES, b"\x00")
        expected_last = byte_offset + DMA_BEAT_BYTES >= len(frame)

        await FallingEdge(dut.chdr_aclk)
        dut.s_dma_tdata.value = int.from_bytes(beat, byteorder="little")
        dut.s_dma_tkeep.value = (1 << valid_bytes) - 1
        dut.s_dma_tlast.value = expected_last
        dut.s_dma_tvalid.value = 1

        while True:
            await RisingEdge(dut.chdr_aclk)
            if dut.s_dma_tready.value == 1:
                break
            await FallingEdge(dut.chdr_aclk)

    await FallingEdge(dut.chdr_aclk)
    dut.s_dma_tvalid.value = 0
    dut.s_dma_tkeep.value = 0
    dut.s_dma_tlast.value = 0
    dut.s_dma_tdata.value = 0


async def feed_axi_input(dut, input_queue: deque, input_available: Event, source_finished: Event):
    """Drive queued CHDR packets into DMA and return the number sent.

    Each item pairs a packet with its sender's UDP address. A None item ends
    input and sets source_finished after all preceding packets have been sent.
    """
    packet_count = 0

    while True:
        queued_packet = await get_queued_item(input_queue, input_available)
        if queued_packet is None:
            source_finished.set()
            return packet_count
        packet, source_udp_addr = queued_packet
        await send_axi_packet(dut, packet, source_udp_addr)
        packet_count += 1


def unpack_radio0_tx_data(packed_data: int) -> list[complex]:
    """Decode Radio 0's packed signed SC16 lanes into normalized complex samples."""
    samples = []
    for lane in range(RADIO0_TX_SAMPLES_PER_CYCLE):
        sample_word = (packed_data >> (lane * 32)) & 0xFFFFFFFF
        real = (sample_word >> 16) & 0xFFFF
        imag = sample_word & 0xFFFF
        if real & 0x8000:
            real -= 0x10000
        if imag & 0x8000:
            imag -= 0x10000
        samples.append(complex(real / SC16_SCALE, imag / SC16_SCALE))
    return samples


async def capture_radio0_tx(
    dut, stop_capture: Event, sample_count: int
) -> np.ndarray:
    """Capture active Radio 0 TX cycles as a complex64 sample array.

    Stop at sample_count samples or return a shorter capture if stop_capture
    is set. Raise AssertionError when active TX signals are unresolved.
    """
    samples = []
    while int(dut.tb_reset.value) != 0:
        await RisingEdge(dut.radio0_clk)

    while len(samples) < sample_count:
        await First(
            RisingEdge(dut.radio_tx_running_radio0),
            stop_capture.wait(),
        )
        if stop_capture.is_set():
            return np.asarray(samples, dtype=np.complex64)

        await ReadOnly()
        running_signal = dut.radio_tx_running_radio0.value
        if not running_signal.is_resolvable:
            raise AssertionError("Radio 0 TX running is unresolved")

        while int(running_signal) != 0:
            data_signal = dut.radio_tx_data_radio0.value
            if not data_signal.is_resolvable:
                raise AssertionError("Radio 0 TX data is unresolved while TX is running")
            cycle_samples = unpack_radio0_tx_data(int(data_signal))
            samples.extend(cycle_samples[: sample_count - len(samples)])
            if len(samples) == sample_count:
                return np.asarray(samples, dtype=np.complex64)

            await RisingEdge(dut.radio0_clk)
            await ReadOnly()
            if stop_capture.is_set():
                return np.asarray(samples, dtype=np.complex64)
            running_signal = dut.radio_tx_running_radio0.value
            if not running_signal.is_resolvable:
                raise AssertionError("Radio 0 TX running is unresolved")
    return np.asarray(samples, dtype=np.complex64)


async def save_radio0_tx_capture(tx_capture_task, sample_count: int) -> None:
    """Await TX capture, validate its size, and save a single-channel .npy array.

    Raise AssertionError on a sample-count mismatch. Emit TX_CAPTURE_COMPLETE
    only after the capture is saved to TX_CAPTURE_FILE.
    """
    tx_samples = await tx_capture_task
    if tx_samples.size != sample_count:
        raise AssertionError(
            f"Expected {sample_count} Radio 0 TX samples, captured {tx_samples.size}"
        )
    tx_samples = tx_samples.reshape(1, -1)
    np.save(TX_CAPTURE_FILE, tx_samples)
    cocotb.log.info(
        "Saved %d Radio 0 TX samples to %s", tx_samples.size, TX_CAPTURE_FILE
    )
    cocotb.log.info("TX_CAPTURE_COMPLETE samples=%d", tx_samples.size)


async def collect_axi_outputs(dut, output_queue: deque, output_available: Event, source_finished: Event):
    """Reassemble DMA output frames and queue CHDR packets with UDP destinations.

    After input finishes, drain until the configured idle-cycle limit and
    return the CHDR packet count. Reject unresolved or malformed AXI output,
    invalid packets, and a frame left incomplete at the end of draining.
    """
    packet_data = bytearray()
    cycle_count = 0
    packet_count = 0
    raw_packet_count = 0
    idle_cycles = 0

    while True:
        await FallingEdge(dut.chdr_aclk)
        dut.m_dma_tready.value = 1

        await RisingEdge(dut.chdr_aclk)
        cycle_count += 1
        valid = dut.m_dma_tvalid.value == 1
        if not valid:
            if source_finished.is_set():
                idle_cycles += 1
                if idle_cycles >= OUTPUT_DRAIN_IDLE_CYCLES:
                    break
            continue

        idle_cycles = 0
        if not dut.m_dma_tready.value:
            continue

        output_keep_signal = dut.m_dma_tkeep.value
        if not output_keep_signal.is_resolvable:
            raise AssertionError("DMA output has unresolved tkeep while tvalid is asserted")
        output_keep = int(output_keep_signal)
        valid_bytes = output_keep.bit_count()
        if output_keep != (1 << valid_bytes) - 1:
            raise AssertionError(f"DMA output has non-contiguous tkeep: 0x{output_keep:02x}")
        if valid_bytes:
            valid_output_data = dut.m_dma_tdata.value[valid_bytes * 8 - 1 : 0]
            if not valid_output_data.is_resolvable:
                raise AssertionError(
                    "DMA output has unresolved data in tkeep-qualified bytes: "
                    f"tkeep=0x{output_keep:02x}, data={dut.m_dma_tdata.value}"
                )
            packet_data.extend(
                int(valid_output_data).to_bytes(valid_bytes, byteorder="little")
            )
        output_last_signal = dut.m_dma_tlast.value
        if not output_last_signal.is_resolvable:
            raise AssertionError("DMA output has unresolved tlast while tvalid is asserted")
        if output_last_signal == 1:
            raw_packet = bytes(packet_data)
            raw_packet_count += 1
            print(
                f"COCOTB_M_DMA_RAW_PACKET[{raw_packet_count}] "
                f"bytes={len(raw_packet)} hex={raw_packet.hex()}",
                flush=True,
            )
            extracted = extract_chdr_packet(raw_packet)
            if extracted is not None:
                packet, destination_udp_addr = extracted
                packet_length = get_chdr_packet_length(packet)
                print(
                    f"COCOTB_M_DMA_PACKET[{packet_count + 1}] "
                    f"bytes={packet_length} hex={packet.hex()}",
                    flush=True,
                )
                output_queue.append((packet, destination_udp_addr))
                output_available.set()
                packet_count += 1
            packet_data.clear()

    dut.m_dma_tready.value = 1
    if packet_data:
        raise AssertionError("DMA output ended with an unterminated CHDR packet")
    return packet_count


async def send_axi_outputs(
    sock: socket.socket, output_queue: deque, output_available: Event
):
    """Send queued CHDR replies to their UDP destinations and return the count.

    A None queue item ends output after all preceding replies have been sent.
    """
    packet_count = 0

    while True:
        queued_output = await get_queued_item(output_queue, output_available)
        if queued_output is None:
            return packet_count
        packet, destination_udp_addr = queued_output
        await send_datagram(sock, packet, destination_udp_addr)
        packet_count += 1


@cocotb.test()
async def udp_chdr_packets_through_dma(dut):
    """Bridge local UHD UDP traffic through the image core's host-DMA interface.

    Optionally capture Radio 0 TX data. On a shutdown request, drain queued
    traffic, finish capture, and acknowledge shutdown before closing the socket.
    """
    if TX_CAPTURE_FILE and TX_CAPTURE_SAMPLE_COUNT <= 0:
        raise ValueError("TX_CAPTURE_SAMPLE_COUNT must be positive when TX capture is enabled")

    dut.s_dma_tdata.value = 0
    dut.s_dma_tkeep.value = 0
    dut.s_dma_tlast.value = 0
    dut.s_dma_tvalid.value = 0
    dut.m_dma_tready.value = 1

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.setblocking(False)
    sock.bind((UDP_BIND_ADDRESS, UDP_PORT))
    cocotb.log.info("COCOTB_READY UDP %s:%d", UDP_BIND_ADDRESS, UDP_PORT)

    input_queue = deque()
    output_queue = deque()
    input_available = Event()
    output_available = Event()
    source_finished = Event()
    tx_capture_stop = Event()
    tx_capture_save_task = None
    tx_capture_task = (
        cocotb.start_soon(
            capture_radio0_tx(dut, tx_capture_stop, TX_CAPTURE_SAMPLE_COUNT)
        )
        if TX_CAPTURE_FILE
        else None
    )
    if tx_capture_task is not None:
        tx_capture_save_task = cocotb.start_soon(
            save_radio0_tx_capture(tx_capture_task, TX_CAPTURE_SAMPLE_COUNT)
        )

    source_task = cocotb.start_soon(
        feed_axi_input(dut, input_queue, input_available, source_finished)
    )
    sink_task = cocotb.start_soon(
        collect_axi_outputs(dut, output_queue, output_available, source_finished)
    )
    output_task = cocotb.start_soon(
        send_axi_outputs(sock, output_queue, output_available)
    )
    input_count = 0
    shutdown_peer = None
    try:
        while shutdown_peer is None:
            packet, source_udp_addr = await receive_datagram(sock, dut)
            if packet == SHUTDOWN_PACKET:
                shutdown_peer = source_udp_addr
                break
            get_chdr_packet_length(packet)
            input_queue.append((packet, source_udp_addr))
            input_available.set()
            input_count += 1

        input_queue.append(None)
        input_available.set()
        source_count = await source_task
        output_count = await sink_task
        output_queue.append(None)
        output_available.set()
        sent_count = await output_task

        if tx_capture_save_task is not None:
            tx_capture_stop.set()
            await tx_capture_save_task

        cocotb.log.info(
            "DMA bridge handled %d input CHDR packet(s), observed %d output packet(s), sent %d",
            source_count,
            output_count,
            sent_count,
        )
        await send_datagram(sock, SHUTDOWN_ACK, shutdown_peer)
        assert source_count == input_count
    finally:
        if tx_capture_task is not None:
            tx_capture_stop.set()
            if not tx_capture_task.done():
                tx_capture_task.cancel()
        if tx_capture_save_task is not None and not tx_capture_save_task.done():
            tx_capture_save_task.cancel()
        sock.close()