/* Test unit: usbmuxd's device.c compiled INTO this file so the static send_packet() can be called. See tests/test_usbmuxd_send.c. */
#include "../third_party/usbmuxd/src/device.c"

struct mux_device *hv_t_mkdev(struct usb_device *u, int version) {
    struct mux_device *d = calloc(1, sizeof *d);
    d->usbdev = u; d->version = version; d->id = 1; d->rx_seq = 0xFFFF; mutex_init(&d->tx_mu);
    return d;
}
int hv_t_send(struct mux_device *d, int proto, void *hdr, const void *data, int len) { return send_packet(d, (enum mux_protocol)proto, hdr, data, len); }
uint16_t hv_t_txseq(struct mux_device *d) { return d->tx_seq; }
uint16_t hv_t_rxseq(struct mux_device *d) { return d->rx_seq; }
void hv_t_settx(struct mux_device *d, uint16_t v) { d->tx_seq = v; }
unsigned hv_t_wire_txseq(const void *b) { return ntohs(((const struct mux_header *)b)->tx_seq); }
unsigned hv_t_wire_total(const void *b) { return ntohl(((const struct mux_header *)b)->length); }
