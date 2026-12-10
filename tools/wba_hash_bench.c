#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static uint64_t cur(const void *p, size_t n) {
    const uint8_t *b = p;
    uint64_t h0 = 0x9E3779B97F4A7C15ull ^ n, h1 = 0xC2B2AE3D27D4EB4Full, h2 = 0x165667B19E3779F9ull, h3 = 0x27D4EB2F165667C5ull;
    size_t i = 0;
    for (; i + 32 <= n; i += 32) { uint64_t w[4]; memcpy(w, b + i, 32);
        h0 = (h0 ^ w[0]) * 0x100000001B3ull; h0 ^= h0 >> 29; h1 = (h1 ^ w[1]) * 0x100000001B3ull; h1 ^= h1 >> 29;
        h2 = (h2 ^ w[2]) * 0x100000001B3ull; h2 ^= h2 >> 29; h3 = (h3 ^ w[3]) * 0x100000001B3ull; h3 ^= h3 >> 29; }
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h0 = (h0 ^ w) * 0x100000001B3ull; h0 ^= h0 >> 29; }
    uint64_t t = 0; for (size_t k = 0; i < n; i++, k += 8) t |= (uint64_t)b[i] << k;
    h1 = (h1 ^ t) * 0x100000001B3ull;
    uint64_t h = h0 ^ (h1 * 3u) ^ (h2 * 5u) ^ (h3 * 7u); h ^= h >> 32; h *= 0xD6E8FEB86659FD93ull; h ^= h >> 32; return h;
}
#define K 0x9E3779B97F4A7C15ull
static uint64_t fast(const void *p, size_t n) {
    const uint8_t *b = p; uint64_t a[8]; for (int k = 0; k < 8; k++) a[k] = (K * (uint64_t)(k + 1)) ^ n;
    size_t i = 0;
    for (; i + 64 <= n; i += 64) { uint64_t w[8]; memcpy(w, b + i, 64);
        for (int k = 0; k < 8; k++) { a[k] += w[k] * 0xC2B2AE3D27D4EB4Full; a[k] = (a[k] << 31 | a[k] >> 33) * K; } }
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); a[0] += w * 0xC2B2AE3D27D4EB4Full; a[0] = (a[0] << 31 | a[0] >> 33) * K; }
    uint64_t t = 0; for (size_t k = 0; i < n; i++, k += 8) t |= (uint64_t)b[i] << k;
    a[1] += t * 0xC2B2AE3D27D4EB4Full; a[1] = (a[1] << 31 | a[1] >> 33) * K;
    uint64_t h = 0; for (int k = 0; k < 8; k++) h = (h ^ a[k]) * 0x100000001B3ull, h ^= h >> 29;
    h ^= h >> 32; h *= 0xD6E8FEB86659FD93ull; h ^= h >> 32; return h;
}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
int main(void){ size_t N=8<<20, row=7680; uint8_t*m=malloc(N); for(size_t i=0;i<N;i++)m[i]=(uint8_t)(i*2654435761u>>13);
 uint64_t s=0; double t0=now(); for(int r=0;r<20;r++) for(size_t o=0;o+row<=N;o+=row) s^=cur(m+o,row); double t1=now();
 for(int r=0;r<20;r++) for(size_t o=0;o+row<=N;o+=row) s^=fast(m+o,row); double t2=now();
 printf("cur %.0f MB/s  fast %.0f MB/s (%llx)\n",160/(t1-t0),160/(t2-t1),(unsigned long long)s);
 /* single-word-change detection */ int miss=0; for(int k=0;k<20000;k++){ uint8_t*q=m+(k*977u%(N-row)); uint64_t a=fast(q,row); q[k%row]^=1u<<(k&7); if(fast(q,row)==a)miss++; q[k%row]^=1u<<(k&7);} printf("miss=%d\n",miss); return 0;}
