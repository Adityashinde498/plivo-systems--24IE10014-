/* BASELINE SENDER (C) — naive on purpose. Rewrite it (C, C++, Go, or Rust).
 *
 * Ports (all 127.0.0.1):
 *   bind 47010  <- harness source delivers frame i here at t0 + i*20ms
 *                  (format: 4-byte big-endian seq + 160-byte payload)
 *   send 47001  -> relay uplink toward the receiver (YOUR wire format)
 *   bind 47004  <- feedback from your receiver, via the relay (optional)
 *
 * This baseline forwards each frame once, unchanged, and ignores feedback.
 * No redundancy, no retransmission. It cannot pass. That is the point.
 *
 * Env vars available if you want them: T0 (epoch seconds, float),
 * DURATION_S, DELAY_MS. The harness kills this process when the run ends,
 * so a forever-loop is fine.
 *
 * build: make        run: python3 run.py --delay_ms 60
 */
#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PAYLOAD 160

/* ring buffer so we can retransmit on NACK */
static unsigned char ring[64][PAYLOAD];
static unsigned int  ring_seq[64];
static int           ring_ok[64];
static pthread_mutex_t ring_mu = PTHREAD_MUTEX_INITIALIZER;

static int out_fd;
static struct sockaddr_in relay;

/* wire format: 1-byte type + 4-byte big-endian seq + 160-byte payload */
static void send_wire(unsigned char type, unsigned int seq, const unsigned char *pay)
{
    unsigned char pkt[165];
    pkt[0] = type;
    pkt[1] = seq >> 24; pkt[2] = seq >> 16; pkt[3] = seq >> 8; pkt[4] = seq;
    memcpy(pkt + 5, pay, PAYLOAD);
    sendto(out_fd, pkt, 165, 0, (struct sockaddr *)&relay, sizeof relay);
}

static void *fb_thread(void *arg)
{
    int fd = *(int *)arg;
    unsigned char buf[4];
    for (;;) {
        if (recvfrom(fd, buf, 4, 0, NULL, NULL) < 4) continue;
        unsigned int seq = buf[0]<<24|buf[1]<<16|buf[2]<<8|buf[3];
        pthread_mutex_lock(&ring_mu);
        int i = seq & 63;
        if (ring_ok[i] && ring_seq[i] == seq)
            send_wire(0x01, seq, ring[i]);
        pthread_mutex_unlock(&ring_mu);
    }
    return NULL;
}

int main(void) {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47010);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (struct sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47010");
        return 1;
    }

    out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&relay, 0, sizeof relay);
    relay.sin_family = AF_INET;
    relay.sin_port = htons(47001);
    relay.sin_addr.s_addr = inet_addr("127.0.0.1");

    int fb_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in fb_addr = {0};
    fb_addr.sin_family = AF_INET;
    fb_addr.sin_port = htons(47004);
    fb_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(fb_fd, (struct sockaddr *)&fb_addr, sizeof fb_addr) < 0) {
        perror("bind 47004");
        return 1;
    }

    pthread_t tid;
    pthread_create(&tid, NULL, fb_thread, &fb_fd);

    unsigned char buf[2048];
    unsigned char fec[PAYLOAD];
    unsigned int  fec_base = 0;

    for (;;) {
        ssize_t n = recvfrom(in_fd, buf, sizeof buf, 0, NULL, NULL);
        if (n < 164) continue;

        unsigned int seq = buf[0]<<24|buf[1]<<16|buf[2]<<8|buf[3];
        unsigned char *pay = buf + 4;

        /* store in ring buffer for retransmit */
        pthread_mutex_lock(&ring_mu);
        int idx = seq & 63;
        ring_seq[idx] = seq; ring_ok[idx] = 1;
        memcpy(ring[idx], pay, PAYLOAD);
        pthread_mutex_unlock(&ring_mu);

        /* your protocol design goes here; send DATA then XOR pair FEC */
        send_wire(0x01, seq, pay);

        if (seq % 2 == 0) {
            fec_base = seq;
            memcpy(fec, pay, PAYLOAD);
        } else {
            int i;
            for (i = 0; i < PAYLOAD; i++) fec[i] ^= pay[i];
            send_wire(0x02, fec_base, fec);
        }
    }
    return 0;
}
