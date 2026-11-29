/* Test unit: usbmuxd's usb.c compiled INTO this file so struct usb_device (opaque outside) and the static tx_callback are reachable. See tests/test_usbmuxd_send.c. */
#include "../third_party/usbmuxd/src/usb.c"

struct usb_device *hv_t_mkusb(int mps) {
    struct usb_device *u = calloc(1, sizeof *u);
    u->handle = (libusb_device_handle *)u; u->alive = 1; u->ep_out = 0x04; u->wMaxPacketSize = mps; u->bus = 1; u->address = 2;
    collection_init(&u->tx_xfers); collection_init(&u->rx_xfers);
    return u;
}
int hv_t_alive(struct usb_device *u) { return u->alive; }
int hv_t_pending(struct usb_device *u) { return collection_count(&u->tx_xfers); }
void hv_t_freeusb(struct usb_device *u) { collection_free(&u->tx_xfers); collection_free(&u->rx_xfers); free(u); }
