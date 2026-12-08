/* devices/virtio_net.c without a VM: the guest-visible config (MAC, link status), the TX path (12-byte header stripped, frame handed to the backend), the RX path (header contents, no buffer ->
   0, too-small buffer -> frame dropped and counted, buffer returned) and hv_virtio_net_set_link (config bytes + config-change signalling). The virtqueue is replaced by a recorder. Host (Linux). Not a guest test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../devices/virtio_net.c"

static int g_cfg_changed, g_irqs, g_rx_bufs, g_tx_pending, g_pushed_rx; static uint32_t g_rx_writable = 2048, g_pushed_len;
static uint8_t g_txbuf[4096]; static uint32_t g_txlen; static uint8_t g_rxw[4096]; static uint32_t g_rxw_len;
void hv_virtio_init(HvVirtio *v, HvMachine *m, int id, uint32_t cc, int nq, uint64_t f) { (void)id; (void)cc; (void)nq; (void)f; v->m = m; }
int hv_pcie_attach(HvPcie *p, HvPciDev *d) { (void)p; (void)d; return 0; }
void hv_virtio_config_changed(HvVirtio *v) { (void)v; g_cfg_changed++; }
void hv_virtio_interrupt(HvVirtio *v) { (void)v; g_irqs++; }
int hv_virtq_pop(HvVirtio *v, int q, HvVirtqElem *e) { (void)v; (void)e; if (q == RXQ) { if (!g_rx_bufs) return 0; g_rx_bufs--; return 1; } if (!g_tx_pending) return 0; g_tx_pending--; return 1; }
uint32_t hv_virtq_read(HvVirtio *v, const HvVirtqElem *e, uint32_t off, void *b, uint32_t cap) { (void)v; (void)e; (void)off; uint32_t n = g_txlen < cap ? g_txlen : cap; memcpy(b, g_txbuf, n); return n; }
uint32_t hv_virtq_writable(const HvVirtqElem *e) { (void)e; return g_rx_writable; }
uint32_t hv_virtq_write(HvVirtio *v, const HvVirtqElem *e, uint32_t off, const void *b, uint32_t len) { (void)v; (void)e; memcpy(g_rxw + off, b, len); if (off + len > g_rxw_len) g_rxw_len = off + len; return len; }
int hv_virtq_push(HvVirtio *v, int q, const HvVirtqElem *e, uint32_t w) { (void)v; (void)e; if (q == RXQ) { g_pushed_rx++; g_pushed_len = w; } return 0; }

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)
static uint8_t g_seen[4096]; static uint32_t g_seen_len; static int g_seen_n;
static void sink(void *o, const uint8_t *f, uint32_t l) { (void)o; memcpy(g_seen, f, l); g_seen_len = l; g_seen_n++; }

int main(void) {
    static const uint8_t mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
    HvVirtioNet *n = hv_virtio_net_create(NULL, NULL, mac);
    uint16_t st, pairs; memcpy(&st, n->vio.config + 6, 2); memcpy(&pairs, n->vio.config + 8, 2);
    EXPECT(!memcmp(n->vio.config, mac, 6) && st == 1 && pairs == 1 && n->vio.config_len == 12, "config: MAC, status LINK_UP (1), one queue pair, 12 bytes");
    /* TX */
    n->transmit = sink; n->vio.dev = n;
    g_txlen = 12 + 60; memset(g_txbuf, 0, sizeof g_txbuf); for (int i = 0; i < 60; i++) g_txbuf[12 + i] = (uint8_t)(i + 1);
    g_tx_pending = 2; notify(&n->vio, TXQ);
    EXPECT(g_seen_n == 2 && n->tx_frames == 2 && g_irqs == 1, "TX: two queued frames reach the backend once each, one interrupt for the batch (n=%d irq=%d)", g_seen_n, g_irqs);
    g_seen_n = 0; g_tx_pending = 1; notify(&n->vio, RXQ);
    EXPECT(g_seen_n == 0 && g_tx_pending == 1, "a notify on the RX queue transmits nothing");
    n->transmit = NULL; g_tx_pending = 1; notify(&n->vio, TXQ);
    EXPECT(g_tx_pending == 0 && n->tx_frames == 3, "no backend (no_net): the TX frame is consumed and dropped, not stuck");
    /* RX */
    uint8_t fr[100]; for (int i = 0; i < 100; i++) fr[i] = (uint8_t)(0xa0 + i);
    EXPECT(hv_virtio_net_receive(n, fr, sizeof fr) == 0, "RX: driver not ready (status DRIVER_OK missing) -> 0, frame kept by the caller");
    n->vio.status = 4; n->vio.q[RXQ].enabled = 1; g_rx_bufs = 0;
    EXPECT(hv_virtio_net_receive(n, fr, sizeof fr) == 0, "RX: no buffer posted -> 0 (caller retries)");
    g_rx_bufs = 1; g_rx_writable = 2048; g_rxw_len = 0; int irq0 = g_irqs;
    EXPECT(hv_virtio_net_receive(n, fr, sizeof fr) == 1 && g_pushed_len == 12 + 100 && g_rxw_len == 112 && g_irqs == irq0 + 1 && n->rx_frames == 1, "RX: delivered, used length = 12 + 100, one interrupt");
    EXPECT(g_rxw[10] == 1 && g_rxw[11] == 0 && !memcmp(g_rxw + 12, fr, 100) && g_rxw[0] == 0, "RX: virtio header zero except num_buffers = 1; frame bytes intact after the header");
    g_rx_bufs = 1; g_rx_writable = 12 + 99; n->rx_dropped = 0; int pushed = g_pushed_rx;
    EXPECT(hv_virtio_net_receive(n, fr, sizeof fr) == 1 && n->rx_dropped == 1 && g_pushed_rx == pushed + 1 && g_pushed_len == 0, "RX: buffer one byte too small -> frame dropped, counted, buffer returned with length 0, caller does not retry it");
    g_rx_bufs = 1; g_rx_writable = 12 + 100;
    EXPECT(hv_virtio_net_receive(n, fr, sizeof fr) == 1 && g_pushed_len == 112, "RX: exactly-fitting buffer is accepted");
    /* link */
    int c0 = g_cfg_changed; hv_virtio_net_set_link(n, 1);
    EXPECT(g_cfg_changed == c0, "set_link(up) while up: no change, no config interrupt");
    hv_virtio_net_set_link(n, 0); memcpy(&st, n->vio.config + 6, 2);
    EXPECT(st == 0 && g_cfg_changed == c0 + 1 && !memcmp(n->vio.config, mac, 6), "set_link(down): status 0, one config-change signal, MAC untouched");
    hv_virtio_net_set_link(n, 0);
    EXPECT(g_cfg_changed == c0 + 1, "set_link(down) again: no second signal");
    hv_virtio_net_set_link(n, 1); memcpy(&st, n->vio.config + 6, 2);
    EXPECT(st == 1 && g_cfg_changed == c0 + 2, "set_link(up): back to status 1, second signal");
    free(n);
    printf("%s\n", bad ? "VIRTIO_NET FAILED" : "VIRTIO_NET OK");
    return bad ? 1 : 0;
}
