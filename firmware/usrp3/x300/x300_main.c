// Copyright 2013-2017 Ettus Research

#include "chinch.h"
#include "cron.h"
#include "ethernet.h"
#include "x300_defs.h"
#include "x300_fw_common.h"
#include "x300_init.h"
#include "xge_phy.h"

#include <print_addrs.h>
#include <string.h>
#include <trace.h>
#include <u3_net_stack.h>
#include <udp_uart.h>
#include <wb_uart.h>
#include <wb_utils.h>

#define X300_FPGA_FLASH_SECTOR_START 32
#define X300_FPGA_FLASH_SECTOR_COUNT 122
#define X300_FPGA_FLASH_SECTOR_WORDS (131072 / sizeof(uint16_t))

static uint32_t* shmem = (uint32_t*)X300_FW_SHMEM_BASE;

/***********************************************************************
 * ARP lookup for MAC addresses for the transport adapter
 *
 * When the user programs a destination IP address, we look up the
 * corresponding MAC address from the ZPU, because there is no guarantee
 * the host is on the same subnet and can look up the MAC address.
 **********************************************************************/
void program_ta_mac(
    const x300_fw_comms_t* request, x300_fw_comms_t* reply, uint32_t* addr)
{
    // Are we on sfp0 or sfp1? Calculate base address for transport adapter
    // registers based on *addr.
    const uint32_t ta_base_addr = (*addr >= SR_ADDR(SET0_BASE, SR_SFP1_ADAPTER))
                                      ? SR_ADDR(SET0_BASE, SR_SFP1_ADAPTER)
                                      : SR_ADDR(SET0_BASE, SR_SFP0_ADAPTER);

    // Use our internal ARP cache to map IP address to MAC address
    const ip_addr_t* dst_ip       = (const ip_addr_t*)&(request->data);
    const eth_mac_addr_t* dst_mac = u3_net_stack_arp_cache_lookup(dst_ip);
    if (dst_mac) {
        wb_poke32(SR_ADDR(ta_base_addr, TA_KV_MAC_LO),
            (((uint32_t)dst_mac->addr[2]) << 24) | (((uint32_t)dst_mac->addr[3]) << 16)
                | (((uint32_t)dst_mac->addr[4]) << 8)
                | (((uint32_t)dst_mac->addr[5]) << 0));
        wb_poke32(SR_ADDR(ta_base_addr, TA_KV_MAC_HI),
            (((uint32_t)dst_mac->addr[0]) << 8) | (((uint32_t)dst_mac->addr[1]) << 0));
    } else {
        reply->flags |= X300_FW_COMMS_FLAGS_ARP_FAIL;
    }
    // Update addr so the following poke32 goes to the expected location
    *addr = SR_ADDR(ta_base_addr, TA_KV_IPV4);
    // Now, addr is equal to one of the following:
    // - SR_ADDR(SET0_BASE, SR_SFP0_ADAPTER + TA_KV_IPV4)
    // - SR_ADDR(SET0_BASE, SR_SFP1_ADAPTER + TA_KV_IPV4)
}

/***********************************************************************
 * Handler for peek and poke host packets
 **********************************************************************/
void handle_udp_fw_comms(const uint8_t ethno,
    const ip_addr_t* src,
    const ip_addr_t* dst,
    const uint16_t src_port,
    const uint16_t dst_port,
    const void* buff,
    const size_t num_bytes)
{
    if (buff == NULL) {
        /* We got here from ICMP_DUR undeliverable packet */
        /* Future space for hooks to tear down streaming radios etc */
    } else {
        const x300_fw_comms_t* request = (const x300_fw_comms_t*)buff;
        x300_fw_comms_t reply;
        memcpy(&reply, buff, sizeof(reply));

        // check for error and set error flag
        if (num_bytes < sizeof(x300_fw_comms_t)) {
            reply.flags |= X300_FW_COMMS_FLAGS_ERROR;
        }
        // otherwise, run the actions set by the flags
        else {
            if (request->flags & X300_FW_COMMS_FLAGS_PEEK32) {
                if (request->addr & 0x00100000) {
                    chinch_peek32(request->addr & 0x000FFFFF, &reply.data);
                } else {
                    reply.data = wb_peek32(request->addr);
                }
            }
            if (request->flags & X300_FW_COMMS_FLAGS_POKE32) {
                uint32_t addr = request->addr;
                if (addr & 0x00100000) {
                    chinch_poke32(addr & 0x000FFFFF, request->data);
                } else {
                    // Some registers require some special handling:
                    //
                    // - User requested MAC lookup for programming TA IP address
                    if (addr == SR_ADDR(SET0_BASE, SR_SFP0_ADAPTER + TA_KV_IPV4_W_ARP)
                        || addr
                               == SR_ADDR(
                                   SET0_BASE, SR_SFP1_ADAPTER + TA_KV_IPV4_W_ARP)) {
                        program_ta_mac(request, &reply, &addr);
                    }
                    if (request->flags == reply.flags) {
                        wb_poke32(addr, request->data);
                    }
                }
            }
        }

        // send a reply if ack requested
        if (request->flags & X300_FW_COMMS_FLAGS_ACK) {
            u3_net_stack_send_udp_pkt(
                ethno, src, dst_port, src_port, &reply, sizeof(reply));
        }
    }
}

/***********************************************************************
 * Handler for FPGA programming packets
 **********************************************************************/
void handle_udp_fpga_prog(const uint8_t ethno,
    const ip_addr_t* src,
    const ip_addr_t* dst,
    const uint16_t src_port,
    const uint16_t dst_port,
    const void* buff,
    const size_t num_bytes)
{
    const x300_fpga_prog_t* request = (const x300_fpga_prog_t*)buff;
    x300_fpga_prog_flags_t reply    = {0};
    bool status                     = true;

    if (buff == NULL) {
        return;
        // size is measured in 16-bit words and must fit both the fixed request
        // buffer and the bytes actually received on the wire.
    } else if (num_bytes < offsetof(x300_fpga_prog_t, data)
               || request->size > (sizeof(request->data) / sizeof(request->data[0]))
               || num_bytes < offsetof(x300_fpga_prog_t, data)
                                  + request->size * sizeof(request->data[0])) {
        reply.flags |= X300_FPGA_PROG_FLAGS_ERROR;
    } else {
        if (request->flags & X300_FPGA_PROG_FLAGS_INIT) {
            STATUS_MERGE(chinch_flash_init(), status);
        } else if (request->flags & X300_FPGA_PROG_FLAGS_CLEANUP) {
            chinch_flash_cleanup();
        } else if (request->flags & X300_FPGA_PROG_CONFIGURE) {
            // This is a self-destructive operation and will most likely not return an
            // ack.
            chinch_start_config();
        } else if (request->flags & X300_FPGA_PROG_CONFIG_STATUS) {
            if (chinch_get_config_status() != CHINCH_CONFIG_COMPLETED)
                reply.flags |= X300_FPGA_PROG_FLAGS_ERROR;
        } else {
            // The FPGA image occupies a fixed flash partition. Keep the
            // sector and word range inside it before doing any flash access.
            if (request->sector < X300_FPGA_FLASH_SECTOR_START
                || request->sector
                       >= X300_FPGA_FLASH_SECTOR_START + X300_FPGA_FLASH_SECTOR_COUNT
                || request->index > X300_FPGA_FLASH_SECTOR_WORDS - request->size) {
                reply.flags |= X300_FPGA_PROG_FLAGS_ERROR;
                goto fpga_prog_done;
            }

            STATUS_MERGE(chinch_flash_select_sector(request->sector), status);
            if (request->flags & X300_FPGA_PROG_FLAGS_ERASE)
                STATUS_CHAIN(chinch_flash_erase_sector(), status);

            uint32_t num_buff_writes =
                (request->size / CHINCH_FLASH_MAX_BUF_WRITES)
                + (request->size % CHINCH_FLASH_MAX_BUF_WRITES == 0 ? 0 : 1);
            uint32_t data_idx = 0;
            for (uint32_t buf_wr_i = 0; (buf_wr_i < num_buff_writes) && status;
                 buf_wr_i++) {
                uint32_t wr_len = (request->size - data_idx)
                                          >= CHINCH_FLASH_MAX_BUF_WRITES
                                      ? CHINCH_FLASH_MAX_BUF_WRITES
                                      : (request->size - data_idx);

                STATUS_MERGE(chinch_flash_write_buf((request->index + data_idx) * 2,
                                 (uint16_t*)request->data + data_idx,
                                 wr_len),
                    status);
                data_idx += wr_len;
            }

            if (request->flags & X300_FPGA_PROG_FLAGS_VERIFY) {
                uint16_t data[sizeof(request->data) / sizeof(request->data[0])];
                STATUS_MERGE(
                    chinch_flash_read_buf(request->index * 2, data, request->size),
                    status);
                for (uint32_t i = 0; i < request->size; i++) {
                    status &= (data[i] == request->data[i]);
                }
            }
        }
    }
fpga_prog_done:
    if (!status)
        reply.flags |= X300_FPGA_PROG_FLAGS_ERROR;

    // send a reply if ack requested
    if (request->flags & X300_FPGA_PROG_FLAGS_ACK) {
        u3_net_stack_send_udp_pkt(ethno, src, dst_port, src_port, &reply, sizeof(reply));
    }
}

/***********************************************************************
 * Handler for FPGA image reading packets
 **********************************************************************/
void handle_udp_fpga_read(const uint8_t ethno,
    const ip_addr_t* src,
    const ip_addr_t* dst,
    const uint16_t src_port,
    const uint16_t dst_port,
    const void* buff,
    const size_t num_bytes)
{
    const x300_fpga_read_t* request = (const x300_fpga_read_t*)buff;
    x300_fpga_read_reply_t reply    = {0};
    bool status                     = true;

    if (buff == NULL) {
        return;
        // The reply contains 128 words of storage, so never let the flash read
        // write more words than the wire format can return.
    } else if (num_bytes < sizeof(x300_fpga_read_t)
               || request->size > (sizeof(reply.data) / sizeof(reply.data[0]))) {
        reply.flags |= X300_FPGA_READ_FLAGS_ERROR;
    } else {
        if (request->flags & X300_FPGA_READ_FLAGS_INIT) {
            STATUS_MERGE(chinch_flash_init(), status);
        } else if (request->flags & X300_FPGA_READ_FLAGS_CLEANUP) {
            chinch_flash_cleanup();
        } else {
            // Keep the read entirely inside the selected image sector; this
            // also makes the index arithmetic below safe.
            if (request->sector < X300_FPGA_FLASH_SECTOR_START
                || request->sector
                       >= X300_FPGA_FLASH_SECTOR_START + X300_FPGA_FLASH_SECTOR_COUNT
                || request->index > X300_FPGA_FLASH_SECTOR_WORDS - request->size) {
                reply.flags |= X300_FPGA_READ_FLAGS_ERROR;
                goto fpga_read_done;
            }

            reply.flags |= X300_FPGA_READ_FLAGS_ACK;
            reply.sector = request->sector;
            reply.index  = request->index;
            reply.size   = request->size;

            STATUS_MERGE(chinch_flash_select_sector(request->sector), status);
            STATUS_MERGE(
                chinch_flash_read_buf(request->index * 2, reply.data, request->size),
                status);
        }
    }

fpga_read_done:
    if (!status)
        reply.flags |= X300_FPGA_READ_FLAGS_ERROR;
    u3_net_stack_send_udp_pkt(ethno, src, dst_port, src_port, &reply, sizeof(reply));
}

/***********************************************************************
 * Handler for MTU detection
 **********************************************************************/
#define X300_MTU_DETECT_MAX_REPLY_SIZE 8000

void handle_udp_mtu_detect(const uint8_t ethno,
    const ip_addr_t* src,
    const ip_addr_t* dst,
    const uint16_t src_port,
    const uint16_t dst_port,
    const void* buff,
    const size_t num_bytes)
{
    x300_mtu_t request;
    x300_mtu_t reply;

    if (buff == NULL) {
        return;
    }

    reply.size  = num_bytes;
    reply.flags = 0;

    if (num_bytes < sizeof(x300_mtu_t)) {
        reply.flags = X300_MTU_DETECT_ERROR | X300_MTU_DETECT_ECHO_REPLY;
        u3_net_stack_send_udp_pkt(
            ethno, src, dst_port, src_port, &reply, sizeof(x300_mtu_t));
        return;
    }
    request = *(const x300_mtu_t*)buff;

    if (request.size < sizeof(x300_mtu_t)
        || request.size > X300_MTU_DETECT_MAX_REPLY_SIZE) {
        // Invalid requests get a fixed-size response, never attacker-sized data.
        reply.flags |= X300_MTU_DETECT_ERROR | X300_MTU_DETECT_ECHO_REPLY;
        u3_net_stack_send_udp_pkt(
            ethno, src, dst_port, src_port, &reply, sizeof(x300_mtu_t));
        return;
    }

    if (!(request.flags & X300_MTU_DETECT_ECHO_REQUEST)) {
        UHD_FW_TRACE(WARN, "MTU detect got unknown request");
        reply.flags |= X300_MTU_DETECT_ERROR;
    }

    reply.flags |= X300_MTU_DETECT_ECHO_REPLY;

    u3_net_stack_send_udp_pkt_w_padding(ethno,
        src,
        dst_port,
        src_port,
        &reply,
        sizeof(reply),
        request.size - sizeof(reply));
}


/***********************************************************************
 * Deal with host claims and claim timeout
 **********************************************************************/
static void handle_claim(uint32_t ticks_now)
{
    static const uint32_t CLAIM_TIMEOUT = 2 * CPU_CLOCK; // 2 seconds
    static uint32_t ticks_last_claim    = 0;
    static uint32_t last_time           = 0;

    // Claim status can only change if the claim is active or the claim is renewed.
    if (shmem[X300_FW_SHMEM_CLAIM_STATUS] != 0
        && (shmem[X300_FW_SHMEM_CLAIM_TIME] == 0
            || ticks_now - ticks_last_claim > CLAIM_TIMEOUT)) {
        // the claim was released or timed out
        shmem[X300_FW_SHMEM_CLAIM_STATUS] = 0;
        last_time                         = shmem[X300_FW_SHMEM_CLAIM_TIME];
    } else if (last_time != shmem[X300_FW_SHMEM_CLAIM_TIME]) {
        // claim was renewed
        shmem[X300_FW_SHMEM_CLAIM_STATUS] = 1;
        last_time                         = shmem[X300_FW_SHMEM_CLAIM_TIME];
        ticks_last_claim                  = ticks_now;
    }
}

/***********************************************************************
 * Update the 'LINK' and 'ACTIVITY' LEDs on the front panel
 **********************************************************************/
static void update_leds(void)
{
    static uint32_t last_packet_total = 0;
    const uint32_t current_total =
        u3_net_stack_get_stat_counts(0) + u3_net_stack_get_stat_counts(1);
    const bool activity = last_packet_total != current_total;
    last_packet_total   = current_total;
    const bool claimed  = shmem[X300_FW_SHMEM_CLAIM_STATUS];

    wb_poke32(SR_ADDR(SET0_BASE, SR_LEDS),
        (activity ? LED_LINKACT : 0) | (claimed ? LED_LINKSTAT : 0));
}

/***********************************************************************
 * Send periodic GARPs to keep network hardware informed
 **********************************************************************/
static void garp(void)
{
    static size_t count = 0;
    if (count++ < 3000)
        return; // 30 seconds
    count = 0;
    for (size_t e = 0; e < ethernet_ninterfaces(); e++) {
        if (wb_peek32(SR_ADDR(RB0_BASE, e == 0 ? RB_SFP0_TYPE : RB_SFP1_TYPE))
            != RB_SFP_AURORA) {
            if (!ethernet_get_link_up(e))
                continue;
            u3_net_stack_send_arp_request(e, u3_net_stack_get_ip_addr(e));
        }
    }
}

/***********************************************************************
 * UART handlers - interacts between UART and SHMEM
 **********************************************************************/
static void handle_uarts(void)
{
// pool allocations - always update shmem with location
#define NUM_POOL_WORDS32 64
    static uint32_t rxpool[NUM_POOL_WORDS32];
    static uint32_t txpool[NUM_POOL_WORDS32];
    shmem[X300_FW_SHMEM_UART_RX_ADDR] = (uint32_t)rxpool;
    shmem[X300_FW_SHMEM_UART_TX_ADDR] = (uint32_t)txpool;
    shmem[X300_FW_SHMEM_UART_WORDS32] = NUM_POOL_WORDS32;

    ////////////////////////////////////////////////////////////////////
    // RX UART - get available characters and post to the shmem buffer
    ////////////////////////////////////////////////////////////////////
    static uint32_t rxoffset = 0;
    for (int rxch = wb_uart_getc(UART0_BASE); rxch != -1;
         rxch     = wb_uart_getc(UART0_BASE)) {
        const int shift          = ((rxoffset % 4) * 8);
        static uint32_t rxword32 = 0;
        if (shift == 0)
            rxword32 = 0;
        rxword32 |= ((uint32_t)rxch & 0xFF) << shift;
        rxpool[(rxoffset / 4) % NUM_POOL_WORDS32] = rxword32;
        rxoffset++;
        shmem[X300_FW_SHMEM_UART_RX_INDEX] = rxoffset;
    }

    ////////////////////////////////////////////////////////////////////
    // TX UART - check for characters in the shmem buffer and send them
    ////////////////////////////////////////////////////////////////////
    static uint32_t txoffset = 0;
    while (txoffset != shmem[X300_FW_SHMEM_UART_TX_INDEX]) {
        const int shift = ((txoffset % 4) * 8);
        const int txch  = txpool[txoffset / 4] >> shift;
        wb_uart_putc(UART0_BASE, txch);
        txoffset = (txoffset + 1) % (NUM_POOL_WORDS32 * 4);
    }
}

/***********************************************************************
 * Main loop runs all the handlers
 **********************************************************************/
int main(void)
{
    x300_init((x300_eeprom_map_t*)&shmem[X300_FW_SHMEM_IDENT]);
    u3_net_stack_register_udp_handler(X300_FW_COMMS_UDP_PORT, &handle_udp_fw_comms);
    u3_net_stack_register_udp_handler(X300_FPGA_PROG_UDP_PORT, &handle_udp_fpga_prog);
    u3_net_stack_register_udp_handler(X300_FPGA_READ_UDP_PORT, &handle_udp_fpga_read);
    u3_net_stack_register_udp_handler(X300_MTU_DETECT_UDP_PORT, &handle_udp_mtu_detect);

    uint32_t last_cronjob = 0;

    while (true) {
        const uint32_t ticks_now = wb_peek32(SR_ADDR(RB0_BASE, RB_COUNTER));

        // handle the claim every time because any packet processed could
        // have claimed or released the device and we want the claim status
        // to be updated immediately to make it atomic from the host perspective
        handle_claim(ticks_now);

        // jobs that happen once every 10ms
        const uint32_t ticks_passed      = ticks_now - last_cronjob;
        static const uint32_t tick_delta = CPU_CLOCK / 100;
        if (ticks_passed > tick_delta) {
            poll_sfpp_status(
                0); // Every so often poll XGE Phy to look for SFP+ hotplug events.
            poll_sfpp_status(
                1); // Every so often poll XGE Phy to look for SFP+ hotplug events.
            // deal with router table update (currently disabled)
            update_leds(); // run the link and activity leds
            garp(); // send periodic garps
            last_cronjob = ticks_now;
        }

        // run the network stack - poll and handle
        u3_net_stack_handle_one();

        // run the PCIe listener - poll and fwd to wishbone
        forward_pcie_user_xact_to_wb();

        // run the udp uart handler for incoming serial data
        handle_uarts(); // udp_uart_poll();

        // always reload the compat number into the shmem to keep it persistent
        shmem[X300_FW_SHMEM_COMPAT_NUM] = (X300_FW_COMPAT_MAJOR << 16)
                                          | X300_FW_COMPAT_MINOR;
    }
    return 0;
}
