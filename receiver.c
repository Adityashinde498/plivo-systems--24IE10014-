/* BASELINE RECEIVER (C) — naive on purpose. Rewrite it (C, C++, Go, or Rust).
 *
 * Ports (all 127.0.0.1):
 *   bind 47002  <- media from your sender, via the hostile relay
 *   send 47020  -> harness player. MUST be: 4-byte big-endian seq +
 *                  160-byte payload. Frame i counts only if it arrives
 *                  BEFORE its deadline t0 + DELAY_MS + i*20ms.
 *   send 47003  -> feedback to your sender, via the relay (optional)
 *
 * This baseline forwards whatever arrives straight to the player: lost
 * frames stay lost, late frames stay late, duplicates are re-sent
 * harmlessly. All yours to fix — jitter buffer, reordering, recovery.
 *
 * Env vars available: T0, DURATION_S, DELAY_MS. Harness kills the process
 * at run end; a forever-loop is fine.
 */
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PAYLOAD 160
#define BUFSZ   128

typedef struct { unsigned char pay[PAYLOAD]; unsigned int seq; int ok; } Frame;
static Frame jbuf[BUFSZ];   /* DATA frames, for XOR reconstruction */
static Frame fpar[BUFSZ];   /* FEC parities, indexed by pair_base % BUFSZ */

/* dedup: track which seqs have already been sent to the player */
static unsigned char delivered[BUFSZ];
static unsigned int  del_seq[BUFSZ];

static int out_fd, fb_fd;
static struct sockaddr_in player, relay_fb;

static void send_nack(unsigned int seq) {
    unsigned char p[4];
    p[0]=seq>>24; p[1]=seq>>16; p[2]=seq>>8; p[3]=seq;
    sendto(fb_fd, p, 4, 0, (struct sockaddr *)&relay_fb, sizeof relay_fb);
}

static void deliver(unsigned int seq, const unsigned char *pay) {
    int idx = seq % BUFSZ;
    if (delivered[idx] && del_seq[idx] == seq) return;
    delivered[idx] = 1; del_seq[idx] = seq;
    unsigned char out[164];
    out[0]=seq>>24; out[1]=seq>>16; out[2]=seq>>8; out[3]=seq;
    memcpy(out + 4, pay, PAYLOAD);
    sendto(out_fd, out, 164, 0, (struct sockaddr *)&player, sizeof player);
}

/*
 * Attempt FEC reconstruction for the pair {base, base+1}.
 * Called both when FEC parity arrives AND when a DATA frame arrives,
 * because the relay can deliver FEC before the partner data frame.
 */
static void try_fec(unsigned int base) {
    int fidx = base % BUFSZ;
    if (!fpar[fidx].ok || fpar[fidx].seq != base) return;
    unsigned char rec[PAYLOAD];
    int miss = -1, mcnt = 0, k, j;
    memcpy(rec, fpar[fidx].pay, PAYLOAD);
    for (k = 0; k < 2; k++) {
        unsigned int s = base + k;
        int idx = s % BUFSZ;
        if (jbuf[idx].ok && jbuf[idx].seq == s) {
            for (j = 0; j < PAYLOAD; j++) rec[j] ^= jbuf[idx].pay[j];
        } else { miss = k; mcnt++; }
    }
    if (mcnt == 1) {
        unsigned int ms = base + miss;
        int idx = ms % BUFSZ;
        if (!jbuf[idx].ok || jbuf[idx].seq != ms) {
            jbuf[idx].seq = ms; jbuf[idx].ok = 1;
            memcpy(jbuf[idx].pay, rec, PAYLOAD);
        }
        deliver(ms, rec);
    }
}

int main(void) {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47002);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (struct sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47002");
        return 1;
    }

    out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&player, 0, sizeof player);
    player.sin_family = AF_INET;
    player.sin_port = htons(47020);
    player.sin_addr.s_addr = inet_addr("127.0.0.1");

    fb_fd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&relay_fb, 0, sizeof relay_fb);
    relay_fb.sin_family = AF_INET;
    relay_fb.sin_port = htons(47003);
    relay_fb.sin_addr.s_addr = inet_addr("127.0.0.1");

    memset(jbuf,      0, sizeof jbuf);
    memset(fpar,      0, sizeof fpar);
    memset(delivered, 0, sizeof delivered);
    memset(del_seq,   0, sizeof del_seq);

    unsigned int maxseq = 0;
    int started = 0;
    unsigned char buf[2048];

    for (;;) {
        ssize_t n = recvfrom(in_fd, buf, sizeof buf, 0, NULL, NULL);
        if (n < 165) continue;

        unsigned char type = buf[0];
        unsigned int  seq  = buf[1]<<24|buf[2]<<16|buf[3]<<8|buf[4];
        unsigned char *pay = buf + 5;

        /* jitter buffer / reorder / recovery logic goes here */
        if (type == 0x01) {
            int idx = seq % BUFSZ;
            if (!jbuf[idx].ok || jbuf[idx].seq != seq) {
                jbuf[idx].seq = seq; jbuf[idx].ok = 1;
                memcpy(jbuf[idx].pay, pay, PAYLOAD);
            }
            deliver(seq, pay);
            /* retry FEC for the pair containing this frame */
            try_fec(seq & ~1U);
            /* NACK missing seqs we can detect */
            if (started && seq > maxseq + 1) {
                unsigned int s;
                for (s = maxseq + 1; s < seq && s + 32 > seq; s++) {
                    int midx = s % BUFSZ;
                    if (!delivered[midx] || del_seq[midx] != s)
                        send_nack(s);
                }
            }
            if (!started || seq > maxseq) maxseq = seq;
            started = 1;
        } else if (type == 0x02) {
            /* store parity and attempt reconstruction now */
            int fidx = seq % BUFSZ;
            fpar[fidx].seq = seq; fpar[fidx].ok = 1;
            memcpy(fpar[fidx].pay, pay, PAYLOAD);
            try_fec(seq);
        }
    }
    return 0;
}
