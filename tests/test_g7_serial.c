#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/g7_serial.h"
static double g_t;
static double clk(void *c) { (void)c; return g_t; }
static void feed(G7Serial *s, const char *t) { for (; *t; t++) g7serial_byte(s, (uint8_t)*t); }
static char *slurp(FILE *f) { long n = ftell(f); rewind(f); char *b = calloc(1, n + 1); size_t r = fread(b, 1, n, f); (void)r; return b; }
int main(void) {
    int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
    { FILE *f = tmpfile(); G7Serial s; g7serial_init(&s, f, clk, NULL);
      g_t = 12.3456; feed(&s, "hello\r\nworld\n"); g_t = 20; feed(&s, "no newline"); g7serial_finish(&s);
      char *o = slurp(f);
      CHECK(strstr(o, "g7-serial: t=+12.346s hello\n"));
      CHECK(strstr(o, "g7-serial: t=+12.346s world\n"));
      CHECK(strstr(o, "g7-serial: t=+20.000s no newline\n"));
      CHECK(strstr(o, "summary bytes=") && strstr(o, "lines=3 dropped=0"));
      free(o); fclose(f); }
    { FILE *f = tmpfile(); G7Serial s; g7serial_init(&s, f, clk, NULL);
      g7serial_byte(&s, 0x1b); g7serial_byte(&s, 'A'); g7serial_byte(&s, 0x00); g7serial_byte(&s, 0xff); g7serial_byte(&s, '\n'); g7serial_finish(&s);
      char *o = slurp(f); CHECK(strstr(o, " .A..\n")); free(o); fclose(f); }
    { FILE *f = tmpfile(); G7Serial s; g7serial_init(&s, f, clk, NULL);   /* long line is split, no byte lost */
      for (int i = 0; i < G7SER_LINE * 2 + 5; i++) { g7serial_byte(&s, 'x'); }
      g7serial_byte(&s, '\n'); g7serial_finish(&s);
      char *o = slurp(f); size_t xs = 0; for (char *p = o; *p; p++) if (*p == 'x') xs++;
      CHECK(xs == (size_t)G7SER_LINE * 2 + 5); CHECK(s.truncated == 2); free(o); fclose(f); }
    { FILE *f = tmpfile(); G7Serial s; g7serial_init(&s, f, clk, NULL);   /* cap: counted, one notice */
      for (int i = 0; i < G7SER_CAP + 50; i++) { feed(&s, "a\n"); }
      g7serial_finish(&s);
      char *o = slurp(f); CHECK(s.lines == G7SER_CAP && s.dropped == 50);
      int notices = 0; for (char *p = o; (p = strstr(p, "line cap")); p++) notices++; CHECK(notices == 1); free(o); fclose(f); }
    { FILE *f = tmpfile(); G7Serial s; g7serial_init(&s, f, clk, NULL); g7serial_finish(&s);   /* silence is stated */
      char *o = slurp(f); CHECK(strstr(o, "the guest sent nothing")); free(o); fclose(f); }
    printf(fails ? "g7_serial: %d FAILED\n" : "g7_serial: all passed\n", fails);
    return fails != 0;
}
