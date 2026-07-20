/*
 * SENDER — FEC-based forward error correction.
 *
 * Wire format (sender → relay → receiver):
 *   | type (1B) | group_id (2B BE) | idx (1B) | orig_seq (4B BE) | payload (160B) |
 *   Total: 168 bytes
 *
 * Type 0x01 = original frame
 * Type 0x02 = XOR parity packet
 *
 * FEC scheme: every K=3 consecutive frames form a group.
 * After sending all K originals, send 1 XOR parity packet.
 * This allows the receiver to recover any single loss in the group.
 *
 * Also listens on port 47004 for NACK feedback from receiver
 * and retransmits requested frames.
 */
#include <arpa/inet.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PAYLOAD_SZ  160
#define WIRE_HDR    8       /* type(1) + group_id(2) + idx(1) + orig_seq(4) */
#define WIRE_PKT    (WIRE_HDR + PAYLOAD_SZ)  /* 168 */
#define FEC_K       2
#define MAX_HISTORY 4096    /* ring buffer for retransmit */

static unsigned char history[MAX_HISTORY][WIRE_PKT];

static void build_wire(unsigned char *out, uint8_t type, uint16_t gid,
                       uint8_t idx, uint32_t seq, const unsigned char *payload)
{
    out[0] = type;
    out[1] = (uint8_t)(gid >> 8);
    out[2] = (uint8_t)(gid & 0xFF);
    out[3] = idx;
    out[4] = (uint8_t)(seq >> 24);
    out[5] = (uint8_t)(seq >> 16);
    out[6] = (uint8_t)(seq >> 8);
    out[7] = (uint8_t)(seq);
    memcpy(out + WIRE_HDR, payload, PAYLOAD_SZ);
}

int main(void)
{
    /* Socket to receive frames from harness source (port 47010) */
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47010);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (struct sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47010");
        return 1;
    }

    /* Socket for NACK feedback from receiver via relay (port 47004) */
    int fb_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in fb_addr = {0};
    fb_addr.sin_family = AF_INET;
    fb_addr.sin_port = htons(47004);
    fb_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(fb_fd, (struct sockaddr *)&fb_addr, sizeof fb_addr) < 0) {
        perror("bind 47004");
        return 1;
    }

    /* Socket to send to relay (port 47001) */
    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in relay = {0};
    relay.sin_family = AF_INET;
    relay.sin_port = htons(47001);
    relay.sin_addr.s_addr = inet_addr("127.0.0.1");

    /* FEC group state */
    uint16_t group_id = 0;
    uint8_t  group_count = 0;
    unsigned char group_payloads[FEC_K][PAYLOAD_SZ];
    uint32_t group_seqs[FEC_K];

    struct pollfd fds[2];
    fds[0].fd = in_fd;
    fds[0].events = POLLIN;
    fds[1].fd = fb_fd;
    fds[1].events = POLLIN;

    unsigned char buf[2048];
    unsigned char wire[WIRE_PKT];

    for (;;) {
        int ret = poll(fds, 2, 100);
        if (ret < 0) continue;

        /* Handle incoming frames from harness */
        if (fds[0].revents & POLLIN) {
            ssize_t n = recvfrom(in_fd, buf, sizeof buf, 0, NULL, NULL);
            if (n < 4) continue;

            /* Parse harness frame: 4-byte BE seq + 160-byte payload */
            uint32_t seq = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                           ((uint32_t)buf[2] << 8)  | (uint32_t)buf[3];
            unsigned char *payload = buf + 4;

            /* Build and send original packet */
            build_wire(wire, 0x01, group_id, group_count, seq, payload);
            sendto(out_fd, wire, WIRE_PKT, 0,
                   (struct sockaddr *)&relay, sizeof relay);

            /* Save in history for retransmit */
            memcpy(history[seq % MAX_HISTORY], wire, WIRE_PKT);

            /* Accumulate for FEC */
            memcpy(group_payloads[group_count], payload, PAYLOAD_SZ);
            group_seqs[group_count] = seq;
            group_count++;

            if (group_count == FEC_K) {
                /* Compute XOR parity */
                unsigned char parity[PAYLOAD_SZ];
                memcpy(parity, group_payloads[0], PAYLOAD_SZ);
                for (int i = 1; i < FEC_K; i++) {
                    for (int j = 0; j < PAYLOAD_SZ; j++) {
                        parity[j] ^= group_payloads[i][j];
                    }
                }

                /* Also XOR the 4-byte sequence numbers into a recovery field.
                   We store the base seq (first seq of group) in orig_seq,
                   but actually we XOR all seqs and the receiver knows group_id
                   and can figure out seqs = group_id*K + 0,1,2 */
                uint32_t base_seq = group_seqs[0];
                build_wire(wire, 0x02, group_id, FEC_K, base_seq, parity);
                sendto(out_fd, wire, WIRE_PKT, 0,
                       (struct sockaddr *)&relay, sizeof relay);

                group_id++;
                group_count = 0;
            }
        }

        /* Handle NACK feedback */
        if (fds[1].revents & POLLIN) {
            ssize_t n = recvfrom(fb_fd, buf, sizeof buf, 0, NULL, NULL);
            if (n >= 4) {
                /* NACK format: 4-byte BE seq number to retransmit */
                uint32_t req_seq = ((uint32_t)buf[0] << 24) |
                                   ((uint32_t)buf[1] << 16) |
                                   ((uint32_t)buf[2] << 8)  |
                                   (uint32_t)buf[3];
                unsigned char *cached = history[req_seq % MAX_HISTORY];
                /* Verify it's the right seq */
                uint32_t cached_seq = ((uint32_t)cached[4] << 24) |
                                      ((uint32_t)cached[5] << 16) |
                                      ((uint32_t)cached[6] << 8)  |
                                      (uint32_t)cached[7];
                if (cached_seq == req_seq) {
                    sendto(out_fd, cached, WIRE_PKT, 0,
                           (struct sockaddr *)&relay, sizeof relay);
                }
            }
        }
    }
    return 0;
}
