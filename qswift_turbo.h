// SPDX-License-Identifier: MIT
/*
 * QSwift Turbo — header-only C99 codec (no ZSTD, no entropy coder).
 * Byte-identical to src/lib/qswift-turbo.ts (the reference). (c) 2026 Qytte. Licensed under MIT; see LICENSE.
 *
 *   size_t qst_bound(size_t n);                                   // worst-case encoded size
 *   size_t qst_encode(const uint8_t *in, size_t n, uint8_t *out); // returns encoded size, 0 on allocation failure
 *   long long qst_decoded_size(const uint8_t *in, size_t n);      // -1 if not a Turbo stream
 *   long long qst_decode(const uint8_t *in, size_t n, uint8_t *out, size_t cap); // bytes written, or < 0 on error
 *
 * Define QST_MALLOC / QST_FREE to supply your own allocator.
 */
#ifndef QSWIFT_TURBO_H
#define QSWIFT_TURBO_H
#include <stdint.h>
#include <stddef.h>
#ifndef QST_NO_LIBC
#include <stdlib.h>
#include <string.h>
#endif
#ifndef QST_MALLOC
#define QST_MALLOC(n) malloc(n)
#define QST_FREE(p) free(p)
#define QST_CALLOC(n, s) calloc(n, s)
#endif
#ifndef QST_MEMCPY
#define QST_MEMCPY memcpy
#endif
#ifndef QST_MEMCHR
#define QST_MEMCHR memchr
#endif

#define QST_HASH_BITS 16
#define QST_SAMPLE 16384
#define QST_WINDOW ((1u << 21) - 1)
#define QST_MIN 4
#define QST_MINSCORE 2

static inline uint32_t qst_r32(const uint8_t *d, size_t i) { return (uint32_t)d[i] | ((uint32_t)d[i + 1] << 8) | ((uint32_t)d[i + 2] << 16) | ((uint32_t)d[i + 3] << 24); }
/* Length of the common run of a and b, starting at k, below lim. Compares 8 bytes at a time. */
static inline long long qst_mlen(const uint8_t *a, const uint8_t *b, long long k, long long lim) {
  while (k + 8 <= lim) {
    uint64_t x, y; QST_MEMCPY(&x, a + k, 8); QST_MEMCPY(&y, b + k, 8);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    if (x != y) break;
#else
    if (x != y) return k + (__builtin_ctzll(x ^ y) >> 3);
#endif
    k += 8;
  }
  while (k < lim && a[k] == b[k]) k++;
  return k;
}
static inline uint32_t qst_h(uint32_t q, int sh) { return (uint32_t)(q * 0x9e3779b1u) >> sh; }
/* Hash table size follows the input (4K..64K slots) so small inputs do not pay for clearing a large table. */
static inline int qst_hbits(size_t n) { int b = 12; while (b < QST_HASH_BITS && ((size_t)1 << b) < n) b++; return b; }
static inline size_t qst_put(uint8_t *b, size_t w, uint64_t v) { while (v >= 128) { b[w++] = (uint8_t)((v & 127) | 128); v >>= 7; } b[w++] = (uint8_t)v; return w; }
static inline int qst_vlen(uint64_t v) { return v < 128 ? 1 : v < 16384 ? 2 : 3; }
static size_t qst_lzbound(size_t n) { return n + (n >> 3) + 80; }
size_t qst_bound(size_t n) { return 2 * n + 256; }

/* LZ sequences: token = lit(3) | rep(1) | match-4(4); literals; [offset varint]; [match ext varint].
 * Encoder is single-probe (repeat offset, then one hash slot), greedy, no chains: built for speed. */
static size_t qst_lz_encode(const uint8_t *d, size_t n, uint8_t *b, int32_t *head, int32_t *prev) {
  size_t w = 0; (void)prev;
  long long last = (long long)n - QST_MIN, ip = 0, anchor = 0;
  uint32_t rep = 0, miss = 0;
  const int hb = qst_hbits(n), sh = 32 - hb;
  for (int i = 0; i < (1 << hb); i++) head[i] = -1;
  while (ip <= last) {
    uint32_t q = qst_r32(d, (size_t)ip), h = qst_h(q, sh);
    long long L = 0, O = 0, lim = (long long)n - ip;
    if (rep > 0 && (long long)rep <= ip && qst_r32(d, (size_t)(ip - rep)) == q) {
      L = qst_mlen(d + (ip - rep), d + ip, 4, lim); O = rep;
    } else {
      int32_t c = head[h];
      if (c >= 0 && ip - c <= (long long)QST_WINDOW && qst_r32(d, (size_t)c) == q) {
        long long k = qst_mlen(d + c, d + ip, 4, lim);
        if (k - qst_vlen((uint64_t)(ip - c)) >= QST_MINSCORE) { L = k; O = ip - c; }
      }
    }
    head[h] = (int32_t)ip;
    if (L < QST_MIN) { ip += 1 + (miss++ >> 5); continue; }
    miss = 0;
    size_t lit = (size_t)(ip - anchor); uint32_t isRep = (uint32_t)O == rep; long long ml = L - QST_MIN;
    b[w++] = (uint8_t)(((lit < 7 ? lit : 7) << 5) | (isRep << 4) | (ml < 15 ? ml : 15));
    if (lit >= 7) w = qst_put(b, w, lit - 7);
    if (lit <= 16 && anchor + 16 <= (long long)n) QST_MEMCPY(b + w, d + anchor, 16); else QST_MEMCPY(b + w, d + anchor, lit); /* short literal runs: one fixed copy */
    w += lit;
    if (!isRep) { w = qst_put(b, w, (uint64_t)O); rep = (uint32_t)O; }
    if (ml >= 15) w = qst_put(b, w, (uint64_t)(ml - 15));
    ip += L; anchor = ip;
    if (ip - 2 <= last) head[qst_h(qst_r32(d, (size_t)(ip - 2)), sh)] = (int32_t)(ip - 2);
  }
  if (anchor < (long long)n) {
    size_t lit = n - (size_t)anchor;
    b[w++] = (uint8_t)((lit < 7 ? lit : 7) << 5);
    if (lit >= 7) w = qst_put(b, w, lit - 7);
    QST_MEMCPY(b + w, d + anchor, lit); w += lit;
  }
  return w;
}
static inline int qst_get(const uint8_t *s, size_t end, size_t *p, uint64_t *v) {
  uint64_t r = 0; int sh = 0; uint8_t c;
  do { if (*p >= end || sh > 56) return -1; c = s[(*p)++]; r |= (uint64_t)(c & 127) << sh; sh += 7; } while (c & 128);
  *v = r; return 0;
}
#define QST_GETV(dst) do { uint64_t r_ = 0; int sh_ = 0; uint8_t c_; do { if (p >= end || sh_ > 56) return -1; c_ = s[p++]; r_ |= (uint64_t)(c_ & 127) << sh_; sh_ += 7; } while (c_ & 128); dst = r_; } while (0)
/* Decodes exactly n bytes from s[0..end). Returns 0, or -1 on corrupt input.
 * The fast loop runs while 64 bytes of slack remain on both sides and copies in 16-byte steps. */
static int qst_lz_decode(const uint8_t *s, size_t end, uint8_t *out, size_t n) {
  size_t p = 0, op = 0; uint64_t rep = 0, v;
  while (op + 64 <= n && p + 64 <= end) {
    unsigned t = s[p++];
    size_t lit = t >> 5;
    if (lit < 7) { QST_MEMCPY(out + op, s + p, 8); }
    else {
      QST_GETV(v); lit = 7 + (size_t)v;
      if (lit > end - p || lit > n - op) return -1;
      if (lit + 32 <= end - p && lit + 32 <= n - op) { for (size_t k = 0; k < lit; k += 16) QST_MEMCPY(out + op + k, s + p + k, 16); }
      else QST_MEMCPY(out + op, s + p, lit);
    }
    op += lit; p += lit;
    if (op >= n) { if (op > n) return -1; break; }
    uint64_t off;
    if (t & 16) off = rep;
    else {
      unsigned b0 = s[p];
      if (b0 < 128) { off = b0; p += 1; }
      else { unsigned b1 = s[p + 1]; if (b1 < 128) { off = (b0 & 127) | (b1 << 7); p += 2; } else { p += 2; QST_GETV(v); off = (b0 & 127) | ((b1 & 127) << 7) | (v << 14); } }
      rep = off;
    }
    size_t ml = (size_t)(t & 15) + QST_MIN;
    if ((t & 15) == 15) { QST_GETV(v); ml += (size_t)v; }
    if (off == 0 || off > op || ml > n - op) return -1;
    uint8_t *dst = out + op; const uint8_t *src = dst - off;
    if (ml + 16 <= n - op) {
      if (off >= 16) { QST_MEMCPY(dst, src, 16); for (size_t k = 16; k < ml; k += 16) QST_MEMCPY(dst + k, src + k, 16); }
      else if (off >= 8) { for (size_t k = 0; k < ml; k += 8) QST_MEMCPY(dst + k, src + k, 8); }
      else for (size_t k = 0; k < ml; k++) dst[k] = src[k];
    } else for (size_t k = 0; k < ml; k++) dst[k] = src[k];
    op += ml;
  }
  while (op < n) {
    if (p >= end) return -1;
    unsigned t = s[p++];
    size_t lit = t >> 5;
    if (lit) {
      if (lit == 7) { QST_GETV(v); lit = 7 + (size_t)v; }
      if (lit > end - p || lit > n - op) return -1;
      QST_MEMCPY(out + op, s + p, lit);
      op += lit; p += lit;
      if (op == n) break;
    }
    uint64_t off;
    if (t & 16) off = rep; else { QST_GETV(off); rep = off; }
    size_t ml = (size_t)(t & 15) + QST_MIN;
    if ((t & 15) == 15) { QST_GETV(v); ml += (size_t)v; }
    if (off == 0 || off > op || ml > n - op) return -1;
    uint8_t *dst = out + op; const uint8_t *src = dst - off;
    for (size_t k = 0; k < ml; k++) dst[k] = src[k];
    op += ml;
  }
  return 0;
}

/* ---- number packing ---- */
static size_t qst_numsplit(const uint8_t *d, size_t n, int ctxMode, uint8_t *sk, size_t *skn, uint8_t *nu, int64_t *last, int *mkOut) {
  uint8_t hist[256] = {0};
  for (size_t i = 0; i < n; i++) hist[d[i]] = 1;
  int mk = -1;
  for (int i = 255; i >= 0; i--) if (!hist[i]) { mk = i; break; }
  if (mk < 0) return 0;
  uint64_t seen[1024] = {0}; /* last[ctx] reads as 0 until first written; avoids clearing 512 KB per call */
  size_t w = 0, q = 0, i = 0, count = 0; uint32_t ctx = 0;
  while (i < n) {
    uint8_t c = d[i];
    if (c >= 48 && c <= 57) {
      size_t j = i + 1;
      while (j < n && d[j] >= 48 && d[j] <= 57) j++;
      size_t L = j - i;
      if (L <= 15 && (L == 1 || c != 48)) {
        int64_t v = 0;
        for (size_t k = i; k < j; k++) v = v * 10 + (d[k] - 48);
        int64_t x = v;
        if (ctxMode) { uint64_t bit = 1ull << (ctx & 63); int64_t pv = (seen[ctx >> 6] & bit) ? last[ctx] : 0; seen[ctx >> 6] |= bit; x = v - pv; last[ctx] = v; }
        q = qst_put(nu, q, x >= 0 ? (uint64_t)x * 2 : (uint64_t)(-x) * 2 - 1);
        sk[w++] = (uint8_t)mk; i = j; count++;
        continue;
      }
      for (size_t k = i; k < j; k++) { sk[w++] = d[k]; ctx = ((ctx << 8) | d[k]) & 0xffff; }
      i = j; continue;
    }
    sk[w++] = c; ctx = ((ctx << 8) | c) & 0xffff; i++;
  }
  if (count < 16) return 0;
  *skn = w; *mkOut = mk;
  return q;
}
static int qst_numjoin(const uint8_t *sk, size_t skn, const uint8_t *nu, size_t nun, int mk, int ctxMode, uint8_t *out, size_t n, int64_t *last) {
  /* last[] needs no clearing (see seen[]). Skeleton runs between markers are copied in bulk;
   * the context is the last two non-marker skeleton bytes (markers are never adjacent). */
  static const char D2[201] = "00010203040506070809101112131415161718192021222324252627282930313233343536373839404142434445464748495051525354555657585960616263646566676869707172737475767778798081828384858687888990919293949596979899";
  size_t w = 0, q = 0, i = 0; uint32_t ctx = 0; uint64_t seen[1024] = {0};
  const uint64_t ONES = 0x0101010101010101ull, HI = 0x8080808080808080ull, MK = ONES * (uint8_t)mk;
  while (i < skn) {
    /* Copy the skeleton run up to the next marker, 8 bytes at a time (SWAR marker search). */
    size_t st = i;
    for (;;) {
      if (i + 8 <= skn && w + (i - st) + 8 <= n) {
        uint64_t x; QST_MEMCPY(&x, sk + i, 8); QST_MEMCPY(out + w + (i - st), &x, 8);
        uint64_t t = x ^ MK, hz = (t - ONES) & ~t & HI;
        if (hz) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
          while (sk[i] != mk) i++;
#else
          i += (size_t)(__builtin_ctzll(hz) >> 3);
#endif
          break;
        }
        i += 8;
      } else {
        while (i < skn && sk[i] != mk) { if (w + (i - st) >= n) return -1; out[w + (i - st)] = sk[i]; i++; }
        break;
      }
    }
    size_t run = i - st;
    if (run) {
      if (run > n - w) return -1;
      w += run;
      ctx = run >= 2 ? (((uint32_t)sk[i - 2] << 8) | sk[i - 1]) : (((ctx << 8) | sk[st]) & 0xffff);
    }
    if (i >= skn) break;
    i++;
    uint64_t z;
    if (q < nun && nu[q] < 128) z = nu[q++]; else if (qst_get(nu, nun, &q, &z)) return -1;
    int64_t v = (z & 1) ? -(int64_t)((z + 1) >> 1) : (int64_t)(z >> 1);
    if (ctxMode) { uint64_t bit = 1ull << (ctx & 63); if (seen[ctx >> 6] & bit) v += last[ctx]; seen[ctx >> 6] |= bit; last[ctx] = v; }
    if (v < 0 || v > 999999999999999LL) return -1;
    uint64_t u = (uint64_t)v;
    if (u < 10) { if (w >= n) return -1; out[w++] = (uint8_t)('0' + u); continue; }
    if (u < 100) { if (n - w < 2) return -1; QST_MEMCPY(out + w, D2 + 2 * u, 2); w += 2; continue; }
    /* Count digits, then write two-digit pairs straight into the output from the right. */
    size_t len = u < 1000 ? 3 : u < 10000 ? 4 : u < 100000 ? 5 : u < 1000000 ? 6 : u < 10000000 ? 7 : u < 100000000 ? 8 :
                 u < 1000000000ull ? 9 : u < 10000000000ull ? 10 : u < 100000000000ull ? 11 : u < 1000000000000ull ? 12 :
                 u < 10000000000000ull ? 13 : u < 100000000000000ull ? 14 : 15;
    if (len > n - w) return -1;
    uint8_t *e = out + w + len;
    if (u > 0xffffffffu) { while (u >= 100000000ull) { uint32_t r = (uint32_t)(u % 100000000ull); u /= 100000000ull;
        for (int k = 0; k < 4; k++) { e -= 2; QST_MEMCPY(e, D2 + 2 * (r % 100), 2); r /= 100; } } }
    { uint32_t x = (uint32_t)u; while (x >= 100) { e -= 2; QST_MEMCPY(e, D2 + 2 * (x % 100), 2); x /= 100; }
      if (x >= 10) { e -= 2; QST_MEMCPY(e, D2 + 2 * x, 2); } else *--e = (uint8_t)('0' + x); }
    w += len;
  }
  return (w == n && q == nun) ? 0 : -1;
}

/* ---- program filters (identical to the QSwift Fast/Max filters) ---- */
static int qst_is_exe(const uint8_t *d, size_t n) {
  if (n < 4096) return 0;
  if (d[0] == 0x4d && d[1] == 0x5a) return 1;
  if (d[0] == 0x7f && d[1] == 0x45 && d[2] == 0x4c && d[3] == 0x46) return 1;
  uint32_t m = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
  return m == 0xfeedfaceu || m == 0xfeedfacfu || m == 0xcefaedfeu || m == 0xcffaedfeu || m == 0xcafebabeu;
}
static int qst_is_arm64(const uint8_t *d, size_t n) {
  if (n < 4096) return 0;
  if (d[0] == 0x7f && d[1] == 0x45 && d[2] == 0x4c && d[3] == 0x46) return d[5] == 1 && d[18] == 0xb7 && d[19] == 0;
  return d[0] == 0xcf && d[1] == 0xfa && d[2] == 0xed && d[3] == 0xfe && d[4] == 0x0c && d[5] == 0 && d[6] == 0 && d[7] == 0x01;
}
static void qst_x86(uint8_t *b, size_t n, int enc) {
  for (size_t i = 0; i + 5 <= n; i++) {
    uint8_t op = b[i];
    if (op != 0xe8 && op != 0xe9) continue;
    uint8_t hi = b[i + 4];
    if (hi != 0x00 && hi != 0xff) { i += 4; continue; }
    int32_t v = (int32_t)qst_r32(b, i + 1);
    if (v != (int32_t)((uint32_t)v << 7) >> 7) { i += 4; continue; }
    int32_t pos = (int32_t)(i + 5);
    int32_t y = enc ? (int32_t)((uint32_t)v + (uint32_t)pos) : (int32_t)((uint32_t)v - (uint32_t)pos);
    int32_t x = (int32_t)((uint32_t)y << 7) >> 7;
    b[i + 1] = (uint8_t)x; b[i + 2] = (uint8_t)(x >> 8); b[i + 3] = (uint8_t)(x >> 16); b[i + 4] = (uint8_t)((uint32_t)x >> 24);
    i += 4;
  }
}
static void qst_arm64(uint8_t *b, size_t n, int enc) {
  n &= ~(size_t)3;
  for (size_t i = 0; i < n; i += 4) {
    if ((b[i + 3] & 0xfc) != 0x94) continue;
    uint32_t off = (uint32_t)b[i] | ((uint32_t)b[i + 1] << 8) | ((uint32_t)b[i + 2] << 16) | ((uint32_t)(b[i + 3] & 3) << 24);
    uint32_t pc = (uint32_t)(i >> 2);
    uint32_t x = (enc ? off + pc : off - pc) & 0x03ffffffu;
    b[i] = (uint8_t)x; b[i + 1] = (uint8_t)(x >> 8); b[i + 2] = (uint8_t)(x >> 16); b[i + 3] = (uint8_t)(0x94 | ((x >> 24) & 3));
  }
}

/* ---- container ---- */
static size_t qst_head(uint8_t *o, int method, size_t n) { o[0] = 'Q'; o[1] = 'S'; o[2] = 'W'; o[3] = 'T'; o[4] = 1; o[5] = (uint8_t)method; return qst_put(o, 6, n); }
static size_t qst_block(uint8_t *o, size_t w, const uint8_t *d, size_t n, uint8_t *tmp, int32_t *head, int32_t *prev) {
  size_t c = qst_lz_encode(d, n, tmp, head, prev);
  w = qst_put(o, w, n); w = qst_put(o, w, c);
  QST_MEMCPY(o + w, tmp, c); return w + c;
}
size_t qst_encode(const uint8_t *d, size_t n, uint8_t *out) {
  size_t cap = qst_bound(n);
  uint8_t *best = out, *cand = (uint8_t *)QST_MALLOC(cap), *tmp = (uint8_t *)QST_MALLOC(qst_lzbound(n));
  uint8_t *work = (uint8_t *)QST_MALLOC(n + 1), *nums = (uint8_t *)QST_MALLOC(n + 16);
  int32_t *head = (int32_t *)QST_MALLOC(sizeof(int32_t) << qst_hbits(n)), *prev = (int32_t *)QST_MALLOC(sizeof(int32_t));
  int64_t *last = (int64_t *)QST_MALLOC(sizeof(int64_t) * 65536);
  size_t bl = 0, lzLen = 0; int digitHeavy = 0; /* number packing decodes slower than plain LZ, so it must be at least 10% smaller */
  if (!cand || !tmp || !work || !nums || !head || !prev || !last) { bl = 0; goto done; }
  /* Programs go straight to their call filter; everything else starts from plain LZ. */
  { size_t k = 0; if (!qst_is_arm64(d, n) && !qst_is_exe(d, n)) for (size_t i = 0; i < n; i++) k += d[i] >= 48 && d[i] <= 57;
    digitHeavy = n > 0 && k * 50 >= n; }
  bl = (qst_is_arm64(d, n) || qst_is_exe(d, n) || (digitHeavy && n > QST_SAMPLE * 2)) ? (size_t)-1 : qst_block(best, qst_head(best, 1, n), d, n, tmp, head, prev);
#define QST_PICK(len) do { size_t L_ = (len); if (L_ && L_ < bl) { QST_MEMCPY(best, cand, L_); bl = L_; } } while (0)
  lzLen = bl;
  if (qst_is_arm64(d, n)) { QST_MEMCPY(work, d, n); qst_arm64(work, n, 1); QST_PICK(qst_block(cand, qst_head(cand, 4, n), work, n, tmp, head, prev)); }
  else if (qst_is_exe(d, n)) { QST_MEMCPY(work, d, n); qst_x86(work, n, 1); QST_PICK(qst_block(cand, qst_head(cand, 3, n), work, n, tmp, head, prev)); }
  else if (n > 0) {
    if (digitHeavy) { /* context-delta mode; raw mode (0) stays decodable */
      int useNum = 1; size_t skn = 0, nn; int mk = 0;
      if (n > QST_SAMPLE * 2) { /* large files: judge on the first QST_SAMPLE bytes so only one full encode runs */
        nn = qst_numsplit(d, QST_SAMPLE, 1, work, &skn, nums, last, &mk);
        size_t sl = qst_lz_encode(d, QST_SAMPLE, tmp, head, prev);
        size_t sn = nn ? qst_lz_encode(work, skn, tmp, head, prev) + qst_lz_encode(nums, nn, tmp, head, prev) + 8 : (size_t)-1;
        useNum = nn && sn * 10 <= sl * 9;
        if (useNum) bl = (size_t)-1; else bl = qst_block(best, qst_head(best, 1, n), d, n, tmp, head, prev);
        lzLen = (size_t)-1 / 10;
      }
      nn = useNum ? qst_numsplit(d, n, 1, work, &skn, nums, last, &mk) : 0;
      if (nn) {
        size_t w = qst_head(cand, 2, n); cand[w++] = (uint8_t)mk; cand[w++] = 1;
        w = qst_block(cand, w, work, skn, tmp, head, prev);
        w = qst_block(cand, w, nums, nn, tmp, head, prev);
        if (w * 10 <= lzLen * 9) QST_PICK(w);
      }
      if (bl == (size_t)-1) bl = qst_block(best, qst_head(best, 1, n), d, n, tmp, head, prev); /* split failed on the full file */
    }
  }
  { size_t stored = 6 + (size_t)qst_vlen(n) + n;
    if (bl >= stored) { bl = qst_head(best, 0, n); QST_MEMCPY(best + bl, d, n); bl += n; } }
#undef QST_PICK
done:
  QST_FREE(cand); QST_FREE(tmp); QST_FREE(work); QST_FREE(nums); QST_FREE(head); QST_FREE(prev); QST_FREE(last);
  return bl;
}
long long qst_decoded_size(const uint8_t *b, size_t n) {
  if (n < 7 || b[0] != 'Q' || b[1] != 'S' || b[2] != 'W' || b[3] != 'T' || b[4] != 1) return -1;
  size_t p = 6; uint64_t v; if (qst_get(b, n, &p, &v)) return -1; return (long long)v;
}
static int qst_rblock(const uint8_t *b, size_t end, size_t *p, uint8_t **outp, size_t *outn) {
  uint64_t n, c;
  if (qst_get(b, end, p, &n) || qst_get(b, end, p, &c) || c > end - *p) return -1;
  uint8_t *o = (uint8_t *)QST_MALLOC(n ? n : 1); if (!o) return -2;
  if (qst_lz_decode(b + *p, (size_t)c, o, (size_t)n)) { QST_FREE(o); return -1; }
  *p += (size_t)c; *outp = o; *outn = (size_t)n; return 0;
}
long long qst_decode(const uint8_t *b, size_t end, uint8_t *out, size_t cap) {
  long long N = qst_decoded_size(b, end); if (N < 0 || (unsigned long long)N > cap) return -1;
  size_t n = (size_t)N, p = 6; uint64_t v; qst_get(b, end, &p, &v);
  int method = b[5];
  if (method == 0) { if (end - p != n) return -1; QST_MEMCPY(out, b + p, n); return N; }
  if (method == 1 || method == 3 || method == 4) {
    uint64_t rn, c;
    if (qst_get(b, end, &p, &rn) || qst_get(b, end, &p, &c) || c != end - p || rn != n) return -1;
    if (qst_lz_decode(b + p, (size_t)c, out, n)) return -1;
    if (method == 3) qst_x86(out, n, 0); else if (method == 4) qst_arm64(out, n, 0);
    return N;
  }
  if (method == 2) {
    if (p + 2 > end) return -1;
    int mk = b[p], cm = b[p + 1]; p += 2;
    uint8_t *sk = 0, *nu = 0; size_t skn = 0, nun = 0; long long r = -1;
    int64_t *last = (int64_t *)QST_MALLOC(65536 * sizeof(int64_t));
    if (last && !qst_rblock(b, end, &p, &sk, &skn) && !qst_rblock(b, end, &p, &nu, &nun) && p == end && !qst_numjoin(sk, skn, nu, nun, mk, cm, out, n, last)) r = N;
    QST_FREE(sk); QST_FREE(nu); QST_FREE(last);
    return r;
  }
  return -1;
}
#endif
