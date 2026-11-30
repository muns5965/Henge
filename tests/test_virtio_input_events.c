/* Mouse/keyboard virtio-input event queue (devices/virtio_input.c) without a VM: order of events, SYN framing, no-buffer behaviour, ring overflow, short buffers.
   The virtqueue is replaced by a recorder: `bufs` = how many guest event buffers are posted, `bufsize` = their writable size. Guest consumption is NOT tested. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../devices/virtio_input.c"

void hv_virtio_init(HvVirtio *v, HvMachine *m, int id, uint32_t cc, int nq, uint64_t f) { (void)id; (void)cc; (void)nq; (void)f; v->m = m; }
int hv_pcie_attach(HvPcie *p, HvPciDev *d) { (void)p; (void)d; return 0; }
void hv_machine_wake(HvMachine *m) { (void)m; }
static int bufs, bufsize = 8, irqs;
static uint8_t got[8192][8]; static int ngot;
int hv_virtq_pop(HvVirtio *v, int q, HvVirtqElem *e) { (void)v; (void)q; (void)e; if (!bufs) return 0; bufs--; return 1; }
uint32_t hv_virtq_write(HvVirtio *v, const HvVirtqElem *e, uint32_t off, const void *b, uint32_t len) { (void)v; (void)e; (void)off; uint32_t n = len < (uint32_t)bufsize ? len : (uint32_t)bufsize; if (n == 8 && ngot < 8192) memcpy(got[ngot++], b, 8); return n; }
int hv_virtq_push(HvVirtio *v, int q, const HvVirtqElem *e, uint32_t w) { (void)v; (void)q; (void)e; (void)w; return 0; }
void hv_virtio_interrupt(HvVirtio *v) { (void)v; irqs++; }

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)
static HvVirtioInput *mk(void) { HvVirtioInput *d = calloc(1, sizeof *d); pthread_mutex_init(&d->mu, NULL); d->vio.status = 4; d->vio.q[EVENTQ].enabled = 1; bufs = 0; bufsize = 8; irqs = 0; ngot = 0; return d; }
static uint16_t T(int i) { uint16_t v; memcpy(&v, got[i], 2); return v; }
static uint16_t C(int i) { uint16_t v; memcpy(&v, got[i] + 2, 2); return v; }
static int32_t V(int i) { int32_t v; memcpy(&v, got[i] + 4, 4); return v; }

int main(void) {
    HvVirtioInput *d = mk();
    /* what hv_vm_mouse_move / hv_vm_mouse_button send */
    hv_virtio_input_send(d, HV_EV_REL, HV_REL_X, 5); hv_virtio_input_send(d, HV_EV_REL, HV_REL_Y, -3); hv_virtio_input_send(d, HV_EV_SYN, 0, 0);
    hv_virtio_input_send(d, HV_EV_KEY, HV_BTN_LEFT, 1); hv_virtio_input_send(d, HV_EV_SYN, 0, 0);
    hv_virtio_input_send(d, HV_EV_KEY, HV_BTN_LEFT, 0); hv_virtio_input_send(d, HV_EV_SYN, 0, 0);
    hv_virtio_input_poll(d);
    EXPECT(d->delivered == 0 && ngot == 0 && d->tail - d->head == 7 && irqs == 0, "no guest buffer posted: nothing delivered, 7 events kept in order, no interrupt");
    bufs = 100; hv_virtio_input_poll(d);
    EXPECT(d->delivered == 7 && ngot == 7 && irqs == 1, "buffers arrive: 7 events delivered in one batch, one interrupt");
    EXPECT(T(0) == HV_EV_REL && C(0) == HV_REL_X && V(0) == 5 && T(1) == HV_EV_REL && C(1) == HV_REL_Y && V(1) == -3 && T(2) == HV_EV_SYN, "move: REL_X, REL_Y (negative value kept), then SYN");
    EXPECT(T(3) == HV_EV_KEY && C(3) == HV_BTN_LEFT && V(3) == 1 && T(4) == HV_EV_SYN && T(5) == HV_EV_KEY && C(5) == HV_BTN_LEFT && V(5) == 0 && T(6) == HV_EV_SYN, "button: left down + SYN, left up + SYN, in that order");
    free(d); d = mk(); bufs = 10; bufsize = 4;
    hv_virtio_input_send(d, HV_EV_REL, HV_REL_X, 1); hv_virtio_input_poll(d);
    EXPECT(d->delivered == 0 && d->short_writes == 1 && bufs == 9, "a guest buffer smaller than 8 bytes is a short write, not a delivery (and the event is consumed)");
    free(d); d = mk();
    for (int i = 0; i < HV_VINPUT_RING + 3; i++) hv_virtio_input_send(d, HV_EV_REL, HV_REL_X, i);
    EXPECT(d->dropped == 3 && d->tail - d->head == HV_VINPUT_RING, "ring full (4096) while the guest takes nothing: the 3 OLDEST events are dropped and counted");
    bufs = 5000; hv_virtio_input_poll(d);
    EXPECT(ngot == HV_VINPUT_RING && V(0) == 3, "after the drop the first delivered event is #3 (oldest 0..2 lost)");
    free(d); d = mk();
    for (int i = 0; i < 5; i++) hv_virtio_input_send(d, HV_EV_REL, HV_REL_X, i);
    bufs = 3; hv_virtio_input_poll(d);
    EXPECT(d->delivered == 3 && hv_virtio_input_recycled(d) == 0 && d->first_empty_seen && d->delivered_at_first_empty == 3, "guest posted 3 buffers: 3 delivered, out of buffers, recycled 0 (nothing proves consumption yet)");
    bufs = 2; hv_virtio_input_poll(d);
    EXPECT(d->delivered == 5 && hv_virtio_input_recycled(d) == 2, "the guest re-posted 2 buffers after reading ours: recycled 2 (driver-level consumption evidence)");
    free(d); d = mk();
    hv_virtio_input_send(d, HV_EV_REL, HV_REL_X, 1); hv_virtio_input_poll(d);   /* no buffer before any delivery */
    bufs = 10; hv_virtio_input_poll(d);
    EXPECT(d->delivered == 1 && hv_virtio_input_recycled(d) == 0, "an empty queue BEFORE the first delivery is not counted as 'ran out' (no false recycled)");
    /* config queries: what the guest asked is recorded (counts only; answers unchanged) */
    free(d); d = mk(); d->kind = HV_VINPUT_MOUSE; d->vio.dev = d;
    config_write(&d->vio, 0, CFG_ID_NAME, 1);                    /* select only (a one-byte write at offset 0) */
    config_write(&d->vio, 0, CFG_EV_BITS | (HV_EV_REL << 8), 2); /* select + subsel in one write */
    config_write(&d->vio, 0, CFG_ABS_INFO, 1); config_write(&d->vio, 1, 0, 1);   /* ABS_INFO axis 0 asked: select, then subsel */
    EXPECT(d->config_queries == 4 && (d->select_seen & (1u << CFG_ID_NAME)) && (d->select_seen & (1u << CFG_EV_BITS)) && (d->select_seen & (1u << CFG_ABS_INFO)), "config writes counted; selects name, ev_bits, abs_info recorded");
    EXPECT(d->ev_subsel_seen == (1u << HV_EV_REL) && d->abs_info_seen == 1u, "EV_BITS asked for REL only (not KEY/ABS); ABS_INFO asked for axis 0; the select-only write recorded no subsel pair");
    EXPECT(d->vio.config[2] == 0, "ABS_INFO query still answered with size 0 (no behaviour change)");
    { char st[768]; d->vio.status = 4; d->vio.q[EVENTQ].enabled = 1; hv_virtio_input_status(d, st, sizeof st);
      EXPECT(strstr(st, "virtio-input-mouse") && strstr(st, "driver_ok=1") && strstr(st, "eventq_enabled=1") && strstr(st, "config_writes=4") && strstr(st, "ev_bits_types_asked=0x4") && strstr(st, "abs_info_axes_asked=0x1"), "status line reports driver_ok, queues and the asked types"); }
    /* ---- config answers (QEMU-shaped; what a pointer driver needs to classify the device) ---- */
    free(d); d = mk(); d->kind = HV_VINPUT_MOUSE; d->vio.dev = d;
    { HvVirtioInput *k = mk(); k->kind = HV_VINPUT_KEYBOARD; k->vio.dev = k;
#define Q(dev, sel, sub) do { (dev)->vio.config[0] = (sel); (dev)->vio.config[1] = (sub); answer(dev); } while (0)
      Q(d, CFG_ID_NAME, 0);   EXPECT(d->vio.config[2] == 13 && !memcmp(d->vio.config + 8, "HengeVM Mouse", 13), "mouse name");
      Q(k, CFG_ID_NAME, 0);   EXPECT(k->vio.config[2] == 16 && !memcmp(k->vio.config + 8, "HengeVM Keyboard", 16), "keyboard name");
      Q(d, CFG_ID_SERIAL, 0); EXPECT(d->vio.config[2] == 1, "serial answered (size 1)");
      Q(d, CFG_ID_DEVIDS, 0); { uint16_t ids[4]; memcpy(ids, d->vio.config + 8, 8); EXPECT(d->vio.config[2] == 8 && ids[0] == 6 && ids[1] == 0x627 && ids[2] == 2 && ids[3] == 1, "mouse devids = BUS_VIRTUAL, 0x627, product 2, version 1"); }
      Q(d, CFG_PROP_BITS, 0); EXPECT(d->vio.config[2] == 1 && d->vio.config[8] == 1, "mouse: INPUT_PROP_POINTER");
      Q(k, CFG_PROP_BITS, 0); EXPECT(k->vio.config[2] == 0, "keyboard: no props");
      Q(d, CFG_EV_BITS, HV_EV_KEY); EXPECT(d->vio.config[2] == HV_BTN_MIDDLE / 8 + 1 && (d->vio.config[8 + HV_BTN_LEFT / 8] & (1 << (HV_BTN_LEFT % 8))) && (d->vio.config[8 + HV_BTN_RIGHT / 8] & (1 << (HV_BTN_RIGHT % 8))) && (d->vio.config[8 + HV_BTN_MIDDLE / 8] & (1 << (HV_BTN_MIDDLE % 8))), "mouse EV_KEY: BTN_LEFT/RIGHT/MIDDLE, size covers them");
      Q(d, CFG_EV_BITS, HV_EV_REL); EXPECT(d->vio.config[2] == 2 && (d->vio.config[8] & 3) == 3 && (d->vio.config[8] & (1 << HV_REL_HWHEEL)) && (d->vio.config[9] & 1), "mouse EV_REL: X, Y, HWHEEL(6), WHEEL(8)");
      Q(d, CFG_EV_BITS, 3 /* ABS */); EXPECT(d->vio.config[2] == 0, "mouse: no EV_ABS (relative device)");
      Q(d, CFG_ABS_INFO, 0); EXPECT(d->vio.config[2] == 0, "mouse: no ABS_INFO");
      Q(k, CFG_EV_BITS, HV_EV_KEY); 
      EXPECT(k->vio.config[2] == 32 && (k->vio.config[8 + 0x1c / 8] & (1 << (0x1c % 8))), "keyboard EV_KEY: 32 bytes, KEY_ENTER set");
      Q(k, CFG_EV_BITS, HV_EV_REL); EXPECT(k->vio.config[2] == 0, "keyboard: no EV_REL");
      Q(d, 0x7f, 0); EXPECT(d->vio.config[2] == 0, "unknown select: size 0");
      Q(d, CFG_EV_BITS, 0xff); EXPECT(d->vio.config[2] == 0, "unknown EV type: size 0");
      /* select-write edge cases: a 4-byte write at offset 0 (select, subsel, and two bytes of the size field), a write of subsel alone, a write past the select/subsel bytes */
      config_write(&d->vio, 0, (uint64_t)CFG_EV_BITS | ((uint64_t)HV_EV_REL << 8) | 0xffffull << 16, 4);
      EXPECT(d->vio.config[0] == CFG_EV_BITS && d->vio.config[1] == HV_EV_REL && d->vio.config[2] == 2, "4-byte write at 0: select+subsel taken, the size bytes are NOT writable (answer stays 2)");
      config_write(&d->vio, 1, HV_EV_KEY, 1);
      EXPECT(d->vio.config[0] == CFG_EV_BITS && d->vio.config[1] == HV_EV_KEY && d->vio.config[2] == HV_BTN_MIDDLE / 8 + 1, "subsel-only write re-answers with the kept select");
      config_write(&d->vio, 8, 0x55, 1);
      EXPECT(d->vio.config[0] == CFG_EV_BITS && d->vio.config[1] == HV_EV_KEY, "a write into the data area changes neither select nor subsel");
      free(k); }
    /* ---- SYN framing of the real send sequences: every group ends in SYN and one send_group is atomic across threads ---- */
    free(d); d = mk();
    { HvVinputEvent g[3] = {{HV_EV_REL, HV_REL_X, 4}, {HV_EV_REL, HV_REL_Y, -2}, {HV_EV_SYN, 0, 0}};
      hv_virtio_input_send_group(d, g, 3); hv_virtio_input_send_group(d, NULL, 3); hv_virtio_input_send_group(d, g, 0);
      EXPECT(d->tail - d->head == 3 && d->coalesced_groups == 0, "send_group queues the group; NULL / empty is ignored"); }
    /* ---- coalescing: default OFF = event for event; ON = merged sums, never across a button / wheel, never past the cap, drop-whole-group on overflow ---- */
    free(d); d = mk();
    for (int i = 0; i < 3; i++) { HvVinputEvent g[2] = {{HV_EV_REL, HV_REL_X, 1}, {HV_EV_SYN, 0, 0}}; hv_virtio_input_send_group(d, g, 2); }
    EXPECT(d->coalesce == 0 && d->tail - d->head == 6, "coalescing is OFF by default: 3 moves stay 6 events");
    free(d); d = mk(); hv_virtio_input_set_coalesce(d, 1);
    for (int i = 0; i < 3; i++) { HvVinputEvent g[3] = {{HV_EV_REL, HV_REL_X, 5}, {HV_EV_REL, HV_REL_Y, -2}, {HV_EV_SYN, 0, 0}}; hv_virtio_input_send_group(d, g, 3); }
    EXPECT(d->tail - d->head == 3 && d->coalesced_groups == 2, "ON: 3 pending moves become one group (3 events)");
    bufs = 10; hv_virtio_input_poll(d);
    EXPECT(ngot == 3 && T(0) == HV_EV_REL && C(0) == HV_REL_X && V(0) == 15 && C(1) == HV_REL_Y && V(1) == -6 && T(2) == HV_EV_SYN, "merged sums exact: X 15, Y -6, SYN last");
    free(d); d = mk(); hv_virtio_input_set_coalesce(d, 1);
    { HvVinputEvent m[2] = {{HV_EV_REL, HV_REL_X, 3}, {HV_EV_SYN, 0, 0}}, b[2] = {{HV_EV_KEY, HV_BTN_LEFT, 1}, {HV_EV_SYN, 0, 0}}, w[2] = {{HV_EV_REL, HV_REL_WHEEL, 1}, {HV_EV_SYN, 0, 0}};
      hv_virtio_input_send_group(d, m, 2); hv_virtio_input_send_group(d, b, 2); hv_virtio_input_send_group(d, m, 2); hv_virtio_input_send_group(d, w, 2); hv_virtio_input_send_group(d, m, 2);
      EXPECT(d->tail - d->head == 10 && d->coalesced_groups == 0, "ON: moves separated by a button or a wheel group are never merged (order of edges kept)");
      hv_virtio_input_send_group(d, m, 2);
      EXPECT(d->tail - d->head == 10 && d->coalesced_groups == 1, "ON: the two adjacent trailing moves merge"); }
    free(d); d = mk(); hv_virtio_input_set_coalesce(d, 1);
    { HvVinputEvent big[2] = {{HV_EV_REL, HV_REL_X, 150}, {HV_EV_SYN, 0, 0}};
      hv_virtio_input_send_group(d, big, 2); hv_virtio_input_send_group(d, big, 2);
      EXPECT(d->tail - d->head == 4 && d->coalesced_groups == 0, "ON: a merge that would exceed +-200 on an axis is refused"); }
    free(d); d = mk(); hv_virtio_input_set_coalesce(d, 1);
    { HvVinputEvent a[2] = {{HV_EV_REL, HV_REL_X, 1}, {HV_EV_SYN, 0, 0}}, b[2] = {{HV_EV_KEY, HV_BTN_LEFT, 0}, {HV_EV_SYN, 0, 0}};
      hv_virtio_input_send_group(d, b, 2);   /* a button release at the very front */
      for (int i = 0; i < HV_VINPUT_RING / 2 + 5; i++) { HvVinputEvent w[2] = {{HV_EV_REL, HV_REL_WHEEL, 1}, {HV_EV_SYN, 0, 0}}; hv_virtio_input_send_group(d, w, 2); hv_virtio_input_send_group(d, a, 2); }   /* wheel+move alternate: nothing merges, ring overflows */
      EXPECT(d->tail - d->head <= HV_VINPUT_RING && d->dropped_motion_groups > 0, "ON, ring full: whole groups without a button edge were dropped (%llu)", (unsigned long long)d->dropped_motion_groups);
      bufs = 20000; hv_virtio_input_poll(d);
      int ok = ngot > 0 && T(0) == HV_EV_KEY && C(0) == HV_BTN_LEFT && V(0) == 0, framed = 1, groups = 0, open = 0;
      for (int i = 0; i < ngot && ngot < 8192; i++) { if (T(i) == HV_EV_SYN) { open = 0; groups++; } else open = 1; }
      framed = !open;
      EXPECT(ok && framed, "ON, after overflow: the front button release survived and the delivered stream ends on a SYN (framing intact, %d groups)", groups); }
    free(d); d = mk(); /* default OFF overflow is unchanged: oldest single events go */
    for (int i = 0; i < HV_VINPUT_RING + 2; i++) hv_virtio_input_send(d, HV_EV_REL, HV_REL_WHEEL, 1);
    EXPECT(d->dropped == 2 && d->dropped_motion_groups == 0, "OFF: overflow drops the oldest single events exactly as before");
    { char st[1024]; hv_virtio_input_status(d, st, sizeof st); EXPECT(strstr(st, "backlog: coalesce=0") && strstr(st, "dropped_events=2"), "status line shows the backlog counters"); }
    printf("note: dropping the oldest event can drop a SYN or a button edge; this only happens when the guest has not posted buffers for 4096 events.\n");
    free(d);
    printf(bad ? "FAIL: %d\n" : "ALL PASS\n", bad);
    return bad != 0;
}
