/*
 * RECEIVER — Jitter buffer + FEC recovery + proactive NACK + deduplication.
 *
 * Wire format from sender (via relay):
 *   | type (1B) | group_id (2B BE) | idx (1B) | orig_seq (4B BE) | payload (160B) |
 *
 * Type 0x01 = original frame, Type 0x02 = FEC parity
 *
 * FEC: K=2 originals per group. If we have K-1 originals + parity,
 * we can XOR-recover the missing one.
 *
 * Playout: timer-driven, outputs frame i slightly before
 *   t0 + delay_ms + i*20ms to ensure the player receives it on time.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PAYLOAD_SZ  160
#define HARNESS_PKT 164     /* 4B seq + 160B payload */
#define WIRE_HDR    8
#define WIRE_PKT    (WIRE_HDR + PAYLOAD_SZ)
#define FEC_K       2
#define JBUF_SZ     8192    /* jitter buffer slots */
#define PLAYOUT_EARLY_MS 2  /* send frames this many ms before deadline */
#define NACK_HISTORY 4096   /* track which seqs we've NACKed */

/* Jitter buffer entry */
static struct {
    int      present;
    uint32_t seq;
    unsigned char payload[PAYLOAD_SZ];
} jbuf[JBUF_SZ];

/* FEC group tracking */
#define MAX_GROUPS 4096
static struct {
    uint8_t  have_orig[FEC_K];
    uint8_t  have_parity;
    uint8_t  count_orig;
    uint8_t  recovered;
    uint32_t base_seq;
    unsigned char orig_payloads[FEC_K][PAYLOAD_SZ];
    unsigned char parity_payload[PAYLOAD_SZ];
} fec_groups[MAX_GROUPS];

/* Track NACKs sent to avoid spamming */
static uint8_t nacked[NACK_HISTORY]; /* 1 if we already NACKed this seq */

static double get_time(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void store_frame(uint32_t seq, const unsigned char *payload)
{
    int slot = seq % JBUF_SZ;
    if (jbuf[slot].present && jbuf[slot].seq == seq)
        return;
    jbuf[slot].present = 1;
    jbuf[slot].seq = seq;
    memcpy(jbuf[slot].payload, payload, PAYLOAD_SZ);
}

static int have_frame(uint32_t seq)
{
    int slot = seq % JBUF_SZ;
    return jbuf[slot].present && jbuf[slot].seq == seq;
}

static void try_fec_recover(uint16_t gid)
{
    int gi = gid % MAX_GROUPS;
    if (fec_groups[gi].recovered) return;
    if (fec_groups[gi].count_orig == FEC_K) return;
    if (fec_groups[gi].count_orig != FEC_K - 1) return;
    if (!fec_groups[gi].have_parity) return;

    int missing = -1;
    for (int i = 0; i < FEC_K; i++) {
        if (!fec_groups[gi].have_orig[i]) {
            missing = i;
            break;
        }
    }
    if (missing < 0) return;

    unsigned char recovered[PAYLOAD_SZ];
    memcpy(recovered, fec_groups[gi].parity_payload, PAYLOAD_SZ);
    for (int i = 0; i < FEC_K; i++) {
        if (i == missing) continue;
        for (int j = 0; j < PAYLOAD_SZ; j++) {
            recovered[j] ^= fec_groups[gi].orig_payloads[i][j];
        }
    }

    uint32_t recovered_seq = fec_groups[gi].base_seq + (uint32_t)missing;
    store_frame(recovered_seq, recovered);
    fec_groups[gi].recovered = 1;
}

static void send_nack(int nack_fd, struct sockaddr_in *dest, uint32_t seq)
{
    int ni = seq % NACK_HISTORY;
    if (nacked[ni]) return; /* already sent NACK for this seq */
    nacked[ni] = 1;
    unsigned char nack[4];
    nack[0] = (uint8_t)(seq >> 24);
    nack[1] = (uint8_t)(seq >> 16);
    nack[2] = (uint8_t)(seq >> 8);
    nack[3] = (uint8_t)(seq);
    sendto(nack_fd, nack, 4, 0, (struct sockaddr *)dest, sizeof(*dest));
}

int main(void)
{
    const char *t0_str = getenv("T0");
    const char *delay_str = getenv("DELAY_MS");
    if (!t0_str || !delay_str) {
        fprintf(stderr, "receiver: T0 and DELAY_MS env vars required\n");
        return 1;
    }
    double t0 = atof(t0_str);
    double delay_s = atof(delay_str) / 1000.0;
    double early_s = PLAYOUT_EARLY_MS / 1000.0;

    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47002);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (struct sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47002");
        return 1;
    }

    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in player = {0};
    player.sin_family = AF_INET;
    player.sin_port = htons(47020);
    player.sin_addr.s_addr = inet_addr("127.0.0.1");

    int nack_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in nack_dest = {0};
    nack_dest.sin_family = AF_INET;
    nack_dest.sin_port = htons(47003);
    nack_dest.sin_addr.s_addr = inet_addr("127.0.0.1");

    memset(jbuf, 0, sizeof jbuf);
    memset(fec_groups, 0, sizeof fec_groups);
    memset(nacked, 0, sizeof nacked);

    uint32_t next_playout = 0;
    uint32_t max_seq_seen = 0;

    struct pollfd fds[1];
    fds[0].fd = in_fd;
    fds[0].events = POLLIN;

    unsigned char buf[2048];
    unsigned char out_pkt[HARNESS_PKT];

    for (;;) {
        double now = get_time();
        double playout_time = t0 + delay_s + next_playout * 0.020 - early_s;
        double wait = playout_time - now;

        /* Play out all frames whose playout time has passed */
        while (wait <= 0) {
            int slot = next_playout % JBUF_SZ;
            if (jbuf[slot].present && jbuf[slot].seq == next_playout) {
                out_pkt[0] = (uint8_t)(next_playout >> 24);
                out_pkt[1] = (uint8_t)(next_playout >> 16);
                out_pkt[2] = (uint8_t)(next_playout >> 8);
                out_pkt[3] = (uint8_t)(next_playout);
                memcpy(out_pkt + 4, jbuf[slot].payload, PAYLOAD_SZ);
                sendto(out_fd, out_pkt, HARNESS_PKT, 0,
                       (struct sockaddr *)&player, sizeof player);
                jbuf[slot].present = 0;
            }
            next_playout++;
            now = get_time();
            playout_time = t0 + delay_s + next_playout * 0.020 - early_s;
            wait = playout_time - now;
        }

        int timeout_ms = (int)(wait * 1000);
        if (timeout_ms < 1) timeout_ms = 1;
        if (timeout_ms > 5) timeout_ms = 5;

        int ret = poll(fds, 1, timeout_ms);
        if (ret <= 0) continue;

        /* Read all available packets */
        for (;;) {
            ssize_t n = recvfrom(in_fd, buf, sizeof buf, MSG_DONTWAIT, NULL, NULL);
            if (n <= 0) break;
            if (n < WIRE_PKT) continue;

            uint8_t  type     = buf[0];
            uint16_t group_id = ((uint16_t)buf[1] << 8) | buf[2];
            uint8_t  idx      = buf[3];
            uint32_t orig_seq = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) |
                                ((uint32_t)buf[6] << 8)  | (uint32_t)buf[7];
            unsigned char *payload = buf + WIRE_HDR;

            int gi = group_id % MAX_GROUPS;

            if (type == 0x01 && idx < FEC_K) {
                store_frame(orig_seq, payload);

                /* Proactive gap-based NACK: if we see seq X but are missing
                   earlier seqs, NACK them immediately */
                if (orig_seq > max_seq_seen) {
                    for (uint32_t s = max_seq_seen; s < orig_seq; s++) {
                        if (!have_frame(s)) {
                            send_nack(nack_fd, &nack_dest, s);
                        }
                    }
                    max_seq_seen = orig_seq + 1;
                } else if (orig_seq + 1 > max_seq_seen) {
                    max_seq_seen = orig_seq + 1;
                }

                /* Initialize FEC group if needed */
                uint32_t expected_base = group_id * (uint32_t)FEC_K;
                if (fec_groups[gi].base_seq != expected_base) {
                    memset(&fec_groups[gi], 0, sizeof fec_groups[gi]);
                    fec_groups[gi].base_seq = expected_base;
                }
                if (!fec_groups[gi].have_orig[idx]) {
                    fec_groups[gi].have_orig[idx] = 1;
                    fec_groups[gi].count_orig++;
                    memcpy(fec_groups[gi].orig_payloads[idx], payload, PAYLOAD_SZ);
                }
                try_fec_recover(group_id);
            }
            else if (type == 0x02) {
                uint32_t base_seq = orig_seq;
                if (fec_groups[gi].base_seq != base_seq) {
                    if (fec_groups[gi].count_orig == 0) {
                        memset(&fec_groups[gi], 0, sizeof fec_groups[gi]);
                    }
                    fec_groups[gi].base_seq = base_seq;
                }
                if (!fec_groups[gi].have_parity) {
                    fec_groups[gi].have_parity = 1;
                    memcpy(fec_groups[gi].parity_payload, payload, PAYLOAD_SZ);
                }
                try_fec_recover(group_id);

                /* NACK for missing if FEC can't recover (2+ losses) */
                if (fec_groups[gi].count_orig < FEC_K - 1) {
                    for (int i = 0; i < FEC_K; i++) {
                        if (!fec_groups[gi].have_orig[i]) {
                            uint32_t miss_seq = fec_groups[gi].base_seq + (uint32_t)i;
                            send_nack(nack_fd, &nack_dest, miss_seq);
                        }
                    }
                }
            }
        }
    }
    return 0;
}
