/* Guest serial console (PL011) -> log lines with the run clock. Header only, no machine needed. Read-only toward the guest: it only formats the bytes the guest already transmits.
   Output: "g7-serial: t=+12.345s <text>" per line (non-printable bytes shown as '.', at most G7SER_LINE bytes per line, at most G7SER_CAP lines, then ONE "capped" line and
   a count at stop). Default: the UART keeps its old behaviour (raw bytes to stdout) unless g7serial_attach() is called; the runner calls it only when serial logging is requested. */
#ifndef G7_SERIAL_H
#define G7_SERIAL_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define G7SER_LINE 240
#define G7SER_CAP 20000

typedef struct G7Serial {
    FILE *out;
    double (*clock_s)(void *);   /* seconds on the run clock */
    void *clock_ctx;
    char buf[G7SER_LINE + 1];
    size_t n;
    unsigned long lines, bytes, dropped, truncated;
    int capped_said;
} G7Serial;

static inline void g7serial_init(G7Serial *s, FILE *out, double (*clock_s)(void *), void *ctx) {
    memset(s, 0, sizeof *s); s->out = out; s->clock_s = clock_s; s->clock_ctx = ctx;
}

static inline void g7serial_emit(G7Serial *s) {
    if (s->n == 0) return;
    s->buf[s->n] = 0;
    if (s->lines >= G7SER_CAP) {
        s->dropped++;
        if (!s->capped_said) { s->capped_said = 1; fprintf(s->out, "g7-serial: line cap %d reached; further lines are counted, not printed\n", G7SER_CAP); fflush(s->out); }
    } else {
        s->lines++;
        fprintf(s->out, "g7-serial: t=+%.3fs %s\n", s->clock_s ? s->clock_s(s->clock_ctx) : 0.0, s->buf);
        fflush(s->out);
    }
    s->n = 0;
}

/* HvPl011.output compatible */
static inline void g7serial_byte(void *opaque, uint8_t c) {
    G7Serial *s = (G7Serial *)opaque;
    s->bytes++;
    if (c == '\r') return;
    if (c == '\n') { g7serial_emit(s); return; }
    if (s->n >= G7SER_LINE) { s->truncated++; g7serial_emit(s); }   /* a long line is split, never lost */
    s->buf[s->n++] = (c >= 0x20 && c < 0x7f) ? (char)c : '.';
}

static inline void g7serial_finish(G7Serial *s) {
    g7serial_emit(s);   /* a last line without newline */
    fprintf(s->out, "g7-serial: summary bytes=%lu lines=%lu dropped=%lu split_long_lines=%lu%s\n", s->bytes, s->lines, s->dropped, s->truncated, s->bytes ? "" : " (the guest sent nothing on the serial console)");
    fflush(s->out);
}
#endif
