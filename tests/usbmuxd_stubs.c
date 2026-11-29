/* Link-only stubs for the usbmuxd send-path test (see test_usbmuxd_send.c): what usb.c and device.c reference but the test never reaches. No libusb.h here on purpose. */
/* what usb.c and device.c link against but this test never reaches */
#define STUB0(name) int name() { return -1; }
STUB0(libusb_cancel_transfer) STUB0(libusb_claim_interface) STUB0(libusb_close) STUB0(libusb_detach_kernel_driver) STUB0(libusb_exit) STUB0(libusb_free_config_descriptor)
STUB0(libusb_free_device_list) STUB0(libusb_get_bus_number) STUB0(libusb_get_config_descriptor_by_value) STUB0(libusb_get_configuration) STUB0(libusb_get_device_address)
STUB0(libusb_get_device_descriptor) STUB0(libusb_get_device_list) STUB0(libusb_get_device_speed) STUB0(libusb_get_max_packet_size) STUB0(libusb_get_next_timeout)
STUB0(libusb_get_pollfds) STUB0(libusb_get_version) STUB0(libusb_handle_events_timeout) STUB0(libusb_has_capability) STUB0(libusb_hotplug_deregister_callback)
STUB0(libusb_hotplug_register_callback) STUB0(libusb_init) STUB0(libusb_kernel_driver_active) STUB0(libusb_open) STUB0(libusb_release_interface)
STUB0(libusb_set_configuration) STUB0(libusb_set_option) STUB0(client_close) STUB0(client_device_remove) STUB0(client_notify_connect) STUB0(client_read) STUB0(client_set_events)
STUB0(client_write) STUB0(preflight_device_remove_cb) STUB0(preflight_worker_device_add) STUB0(fdlist_add) 
int log_level = 0; void usbmuxd_log(int l, const char *f, ...) { (void)l; (void)f; }
long get_tick_count(void) { return 0; } long mstime64(void) { return 0; }

