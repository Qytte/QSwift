// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Qytte. See LICENSE.
// QSwift Unified codec - standalone C++17 port of the browser engine.
//
// Container (identical to the web app):
//   plain zstd frame                  -> no QSwift header (plain zstd won)
//   "QVM4" + method byte + payload    -> 1 reversal, 2 macro1, 3 macro2,
//                                        4 numeric, 5 reversalB, 6 macro1b, 7 binary (x86 BCJ), 8 arm64 (ARM64 BL), 9 numsplit (numbers split, Maximus)
// Files packed here unpack in the web app and vice versa. Every pack is
// verified by unpacking before it is written.
//
// Build:  g++ -O3 -std=c++17 -pthread qswift.cpp -lzstd -o qswift
// Multithreaded: the full-file baseline and Max candidate builds run on parallel threads;
// output bytes are identical to the sequential path.
// Modes:
//   --mode turbo    (default) QSWT container, routed from the file signature and one 64 KB sample:
//                   programs and general data -> one zstd level-3 frame (method 5); digit-heavy files ->
//                   numbers split out and both streams zstd level 3 (method 6).
//   --mode flash    Selective Snappy/LZ4/QLz routing (QSNP, QLZ4 or QSPL).
//   --mode qlz      Archived QLz ("QSPL", qswift_qlz.h): byte-aligned LZ, no entropy stage, fastest encode/decode.
//   --mode maximus  full QSwift search + zstd 19 ("max" is accepted as an alias).
// Every file type (QSPL, QSWT methods 0-6, QVM4, QVMM, plain zstd) is recognised automatically on -d.
// Usage:  ./qswift -e input.log -o input.qsw --mode qlz|flash|turbo|maximus
//         ./qswift -d input.qsw -o restored.log
#include <zstd.h>
#include "qswift_turbo.h"
#define QSPL_IMPLEMENTATION
#include "qswift_qlz.h"
#include "qswift_flash.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <iterator>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <filesystem>
#include <cctype>

using B = std::vector<uint8_t>;
static const uint8_t MAGIC[4] = {'Q', 'V', 'M', '4'};
static const uint8_t QST1[4] = {'Q', 'S', 'T', '1'};
static const int PROXY = 1;
static const size_t SAMPLE = 65536;

// Look-back prefix for chunked (QVMM v2) encoding: the raw tail of the previous chunk.
// Used only for full-size streams (> SAMPLE); decoders may always reference it safely.
thread_local const B* g_pre = nullptr;
template <class F> static auto withPre(F f) { const B* p = g_pre; return [p, f]() { g_pre = p; return f(); }; }
static B zc(const B& d, int level) {
  B o(ZSTD_compressBound(d.size()));
  size_t r;
  if (g_pre && !g_pre->empty() && d.size() > SAMPLE) {
    ZSTD_CCtx* c = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(c, ZSTD_c_compressionLevel, level);
    ZSTD_CCtx_refPrefix(c, g_pre->data(), g_pre->size());
    r = ZSTD_compress2(c, o.data(), o.size(), d.data(), d.size()); ZSTD_freeCCtx(c);
  } else r = ZSTD_compress(o.data(), o.size(), d.data(), d.size(), level);
  if (ZSTD_isError(r)) throw std::runtime_error(ZSTD_getErrorName(r));
  o.resize(r);
  return o;
}
static B zd(const uint8_t* p, size_t n) {
  B o;
  ZSTD_DStream* s = ZSTD_createDStream();
  ZSTD_initDStream(s);
  if (g_pre && !g_pre->empty()) ZSTD_DCtx_refPrefix(s, g_pre->data(), g_pre->size());
  ZSTD_inBuffer in{p, n, 0};
  std::vector<uint8_t> buf(ZSTD_DStreamOutSize());
  while (in.pos < in.size) {
    ZSTD_outBuffer out{buf.data(), buf.size(), 0};
    size_t r = ZSTD_decompressStream(s, &out, &in);
    if (ZSTD_isError(r)) { ZSTD_freeDStream(s); throw std::runtime_error(ZSTD_getErrorName(r)); }
    o.insert(o.end(), buf.data(), buf.data() + out.pos);
    if (r == 0 && in.pos >= in.size) break;
  }
  for (;;) {  // flush
    ZSTD_outBuffer out{buf.data(), buf.size(), 0};
    size_t r = ZSTD_decompressStream(s, &out, &in);
    if (ZSTD_isError(r)) { ZSTD_freeDStream(s); throw std::runtime_error(ZSTD_getErrorName(r)); }
    o.insert(o.end(), buf.data(), buf.data() + out.pos);
    if (out.pos == 0) break;
  }
  ZSTD_freeDStream(s);
  return o;
}
static B zd(const B& d) { return zd(d.data(), d.size()); }
static B sub(const B& d, size_t a, size_t b = SIZE_MAX) {
  a = std::min(a, d.size()); b = std::min(b, d.size());
  return B(d.begin() + a, d.begin() + std::max(a, b));
}
static void app(B& o, const B& x) { o.insert(o.end(), x.begin(), x.end()); }
static void vi(B& o, uint64_t n) { while (n >= 128) { o.push_back((n & 127) | 128); n >>= 7; } o.push_back((uint8_t)n); }
static uint64_t readvi(const B& b, size_t& p) {
  uint64_t n = 0, mul = 1;
  for (;;) {
    if (p >= b.size()) throw std::runtime_error("Truncated varint");
    uint8_t c = b[p++];
    n += (c & 127) * mul;
    if (c < 128) return n;
    mul *= 128;
  }
}
static B rev(const B& d) { return B(d.rbegin(), d.rend()); }
static B hdr(std::initializer_list<uint8_t> x) { B o(MAGIC, MAGIC + 4); o.insert(o.end(), x); return o; }

// ---------------------------------------------------------------- macro
static B macroEncode(const B& d, const B& w, uint8_t tok, uint8_t esc) {
  B o; o.reserve(d.size() + 16);
  size_t n = d.size(), wl = w.size(), i = 0;
  while (i < n) {
    uint8_t v = d[i];
    if (wl && v == w[0] && i + wl <= n && memcmp(&d[i], w.data(), wl) == 0) { o.push_back(tok); i += wl; continue; }
    if (v == tok || v == esc) o.push_back(esc);
    o.push_back(v); i++;
  }
  return o;
}
static B macroDecode(const uint8_t* d, size_t n, const B& w, uint8_t tok, uint8_t esc) {
  B o; o.reserve(n + n / 2);
  for (size_t i = 0; i < n;) {
    // Bulk-copy the literal span up to the next token/escape byte.
    size_t j = i;
    while (j < n && d[j] != tok && d[j] != esc) j++;
    if (j > i) { o.insert(o.end(), d + i, d + j); i = j; }
    if (i >= n) break;
    uint8_t v = d[i++];
    if (v == tok) o.insert(o.end(), w.begin(), w.end());
    else { if (i >= n) throw std::runtime_error("Truncated escape"); o.push_back(d[i++]); }
  }
  return o;
}
static std::vector<B> macroWords(const B& d, std::vector<int> lengths = {3, 5, 8, 12}, size_t limit = 5, uint32_t minCount = 4) {
  B s = sub(d, 0, 65536);
  struct E { int64_t score; std::string k; };
  std::vector<E> c;
  for (int n : lengths) {
    if ((int)s.size() < n) continue;
    std::unordered_map<std::string, uint32_t> cnt;
    cnt.reserve(s.size() * 2);
    for (size_t i = 0; i + n <= s.size(); i++) cnt[std::string((const char*)&s[i], n)]++;
    for (auto& kv : cnt) if (kv.second >= minCount) c.push_back({(int64_t)kv.second * (n - 1), kv.first});
  }
  std::sort(c.begin(), c.end(), [](const E& a, const E& b) {
    if (a.score != b.score) return a.score > b.score;
    return std::lexicographical_compare(a.k.begin(), a.k.end(), b.k.begin(), b.k.end(),
                                        [](char x, char y) { return (uint8_t)x < (uint8_t)y; });
  });
  std::vector<B> o;
  for (size_t i = 0; i < c.size() && i < limit; i++) o.emplace_back(c[i].k.begin(), c[i].k.end());
  return o;
}
static B stage(const B& d, const B& w, uint8_t tok, uint8_t esc) {
  if (w.size() > 255) throw std::runtime_error("Macro word too long");
  B o(QST1, QST1 + 4);
  o.push_back(1); o.push_back(esc); o.push_back(tok); o.push_back((uint8_t)w.size());
  app(o, w); app(o, macroEncode(d, w, tok, esc));
  return o;
}
static B unstage(const B& d) {
  if (d.size() < 8 || memcmp(d.data(), QST1, 4) || d[4] != 1) throw std::runtime_error("Bad macro stage");
  uint8_t esc = d[5], tok = d[6], k = d[7];
  if (d.size() < 8u + k) throw std::runtime_error("Truncated macro word");
  return macroDecode(d.data() + 8 + k, d.size() - 8 - k, B(d.begin() + 8, d.begin() + 8 + k), tok, esc);
}

// ------------------------------------------------------- reversalB (lines)
static B reverseLines(const B& d) {
  B o; o.reserve(d.size());
  long end = (long)d.size();
  for (long i = (long)d.size() - 2; i >= -1; i--)
    if (i == -1 || d[i] == 10) { o.insert(o.end(), d.begin() + (i + 1), d.begin() + end); end = i + 1; }
  return o;
}
static B lineRevBody(const B& d, uint8_t& flag) {
  bool term = !d.empty() && d.back() == 10;
  flag = term ? 1 : 0;
  B t = d; if (!term) t.push_back(10);
  return d.empty() ? t : reverseLines(t);
}
static B lineRevDecode(uint8_t flag, const B& body) {
  if (body.empty()) return body;
  B r = reverseLines(body);
  if (!flag) r.pop_back();
  return r;
}

// ------------------------------------------------- ARM64 (BL filter)
static bool isArm64(const B& d) {
  if (d.size() < 4096) return false;
  if (d[0] == 0x7f && d[1] == 'E' && d[2] == 'L' && d[3] == 'F') return d[5] == 1 && d[18] == 0xb7 && d[19] == 0;
  return d[0] == 0xcf && d[1] == 0xfa && d[2] == 0xed && d[3] == 0xfe && d[4] == 0x0c && d[5] == 0 && d[6] == 0 && d[7] == 0x01;
}
static B bcjArm64(const B& src, bool enc) {
  B b = src; size_t n = b.size() & ~(size_t)3;
  for (size_t i = 0; i < n; i += 4) {
    if ((b[i + 3] & 0xfc) != 0x94) continue;
    uint32_t off = (uint32_t)b[i] | ((uint32_t)b[i + 1] << 8) | ((uint32_t)b[i + 2] << 16) | ((uint32_t)(b[i + 3] & 3) << 24);
    uint32_t pc = (uint32_t)(i >> 2);
    uint32_t x = (enc ? off + pc : off - pc) & 0x03ffffffu;
    b[i] = x & 255; b[i + 1] = (x >> 8) & 255; b[i + 2] = (x >> 16) & 255; b[i + 3] = (uint8_t)(0x94 | ((x >> 24) & 3));
  }
  return b;
}

// ------------------------------------------------- binary (x86 BCJ)
static bool isExecutable(const B& d) {
  if (d.size() < 4096) return false;
  if (d[0] == 0x4d && d[1] == 0x5a) return true;
  if (d[0] == 0x7f && d[1] == 'E' && d[2] == 'L' && d[3] == 'F') return true;
  uint32_t m = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
  return m == 0xfeedfaceu || m == 0xfeedfacfu || m == 0xcefaedfeu || m == 0xcffaedfeu || m == 0xcafebabeu;
}
static B bcjX86(const B& src, bool enc) {
  B b = src; size_t n = b.size();
  for (size_t i = 0; i + 5 <= n; i++) {
    uint8_t op = b[i];
    if (op != 0xe8 && op != 0xe9) continue;
    uint8_t hi = b[i + 4];
    if (hi != 0x00 && hi != 0xff) { i += 4; continue; }
    int32_t v = (int32_t)((uint32_t)b[i + 1] | ((uint32_t)b[i + 2] << 8) | ((uint32_t)b[i + 3] << 16) | ((uint32_t)b[i + 4] << 24));
    if (v < -(1 << 24) || v >= (1 << 24)) { i += 4; continue; }
    int64_t pos = (int64_t)i + 5;
    int64_t x = enc ? (int64_t)v + pos : (int64_t)v - pos;
    uint32_t u = (uint32_t)((((x + (1 << 24)) & ((1 << 25) - 1)) - (1 << 24)));
    b[i + 1] = u & 255; b[i + 2] = (u >> 8) & 255; b[i + 3] = (u >> 16) & 255; b[i + 4] = (u >> 24) & 255;
    i += 4;
  }
  return b;
}
// ------------------------------------------------- macro1b (multi-word)
static B multiEncode(const B& d, const std::vector<B>& ws, const std::vector<uint8_t>& toks, uint8_t esc) {
  bool sp[256] = {false};
  for (auto t : toks) sp[t] = true;
  sp[esc] = true;
  B o; o.reserve(d.size() + 16);
  size_t n = d.size(), i = 0;
  while (i < n) {
    uint8_t v = d[i];
    bool hit = false;
    for (size_t j = 0; j < ws.size(); j++) {
      const B& w = ws[j];
      if (v == w[0] && i + w.size() <= n && memcmp(&d[i], w.data(), w.size()) == 0) { o.push_back(toks[j]); i += w.size(); hit = true; break; }
    }
    if (hit) continue;
    if (sp[v]) o.push_back(esc);
    o.push_back(v); i++;
  }
  return o;
}
static B multiDecode(const uint8_t* d, size_t n, const std::vector<B>& ws, const std::vector<uint8_t>& toks, uint8_t esc) {
  const B* map[256] = {nullptr};
  for (size_t j = 0; j < toks.size(); j++) map[toks[j]] = &ws[j];
  B o; o.reserve(n * 2);
  for (size_t i = 0; i < n;) {
    uint8_t v = d[i++];
    if (v == esc) { if (i >= n) throw std::runtime_error("Truncated escape"); o.push_back(d[i++]); continue; }
    if (map[v]) o.insert(o.end(), map[v]->begin(), map[v]->end());
    else o.push_back(v);
  }
  return o;
}

// -------------------------------------------------------------- numeric
struct Parts { B a, n, l; };
static bool isL(uint8_t c) { return (c >= 65 && c <= 90) || (c >= 97 && c <= 122); }
static bool isD(uint8_t c) { return c >= 48 && c <= 57; }
static Parts numericParts(const B& d) {
  Parts p; size_t prev = 0, i = 0, N = d.size();
  while (i < N) {
    if (isD(d[i]) && (i == 0 || !isL(d[i - 1]))) {
      size_t j = i;
      while (j < N && isD(d[j])) j++;
      if (j + 1 < N && d[j] == 46 && isD(d[j + 1])) { j++; while (j < N && isD(d[j])) j++; }
      if (i > prev) { p.a.insert(p.a.end(), d.begin() + prev, d.begin() + i); vi(p.l, (i - prev) * 2); }
      p.n.insert(p.n.end(), d.begin() + i, d.begin() + j); vi(p.l, (j - i) * 2 + 1);
      prev = i = j;
    } else i++;
  }
  if (prev < N) { p.a.insert(p.a.end(), d.begin() + prev, d.end()); vi(p.l, (N - prev) * 2); }
  return p;
}
static B numericPack(const Parts& P, int level, bool r, int kind) {
  B a = r ? rev(P.a) : P.a, n = r ? rev(P.n) : P.n;
  B o = {(uint8_t)(r ? 1 : 0), (uint8_t)kind};
  if (kind == 0) {
    B x = zc(P.l, level), y = zc(a, level), w = zc(n, level);
    vi(o, x.size()); vi(o, y.size()); app(o, x); app(o, y); app(o, w);
    return o;
  }
  const B& f = kind == 1 ? a : n; const B& s = kind == 1 ? n : a;
  B raw; vi(raw, P.l.size()); vi(raw, f.size()); app(raw, P.l); app(raw, f); app(raw, s);
  app(o, zc(raw, level));
  return o;
}
static B numericUnpack(const B& p0) {
  if (p0.size() < 2) throw std::runtime_error("Truncated numeric");
  uint8_t r = p0[0], kind = p0[1];
  size_t p = 2; B l, a, n;
  if (kind == 0) {
    size_t x = readvi(p0, p), y = readvi(p0, p);
    l = zd(sub(p0, p, p + x)); a = zd(sub(p0, p + x, p + x + y)); n = zd(sub(p0, p + x + y));
  } else if (kind == 1 || kind == 2) {
    B raw = zd(sub(p0, p)); size_t q = 0;
    size_t x = readvi(raw, q), y = readvi(raw, q);
    l = sub(raw, q, q + x); q += x;
    if (kind == 1) { a = sub(raw, q, q + y); n = sub(raw, q + y); }
    else { n = sub(raw, q, q + y); a = sub(raw, q + y); }
  } else throw std::runtime_error("Unknown numeric packing");
  if (r) { std::reverse(a.begin(), a.end()); std::reverse(n.begin(), n.end()); }
  B o; o.reserve(a.size() + n.size());
  size_t ia = 0, in = 0, q = 0;
  while (q < l.size()) {
    uint64_t v = readvi(l, q); size_t len = v >> 1;
    if (v & 1) { if (in + len > n.size()) throw std::runtime_error("Numeric length mismatch"); o.insert(o.end(), n.begin() + in, n.begin() + in + len); in += len; }
    else { if (ia + len > a.size()) throw std::runtime_error("Text length mismatch"); o.insert(o.end(), a.begin() + ia, a.begin() + ia + len); ia += len; }
  }
  if (ia != a.size() || in != n.size()) throw std::runtime_error("Numeric remainder");
  return o;
}

// --------------------------------------------------------------- decode
// ---- Maximus numbers split (QVM4 id 9)
static bool nsGetv(const B& b, size_t& p, size_t& v) { v = 0; int sh = 0; while (p < b.size() && sh < 63) { uint8_t c = b[p++]; v |= (size_t)(c & 127) << sh; sh += 7; if (!(c & 128)) return true; } return false; }
static void nsPutv(B& o, size_t v) { for (;;) { if (v < 128) { o.push_back((uint8_t)v); return; } o.push_back((uint8_t)((v & 127) | 128)); v >>= 7; } }
static bool nsSplit(const uint8_t* d, size_t n, B& sk, B& nu, int& mk) {
  sk.resize(n + 16); nu.resize(n * 2 + 16); std::vector<int64_t> last(65536); size_t skn = 0;
  size_t q = qst_numsplit(d, n, 1, sk.data(), &skn, nu.data(), last.data(), &mk);
  if (!q) return false; sk.resize(skn); nu.resize(q); return true;
}
static bool numsplitCandidate(const B& d, int level, B& o) {
  size_t n = d.size(); if (n < 4096 || n > ((size_t)64 << 20)) return false;
  size_t sn = std::min(n, (size_t)65536), k = 0; for (size_t i = 0; i < sn; i++) k += d[i] >= 48 && d[i] <= 57;
  if (k * 50 < sn) return false;
  B sk, nu; int mk = 0;
  if (!nsSplit(d.data(), sn, sk, nu, mk)) return false;
  size_t a = zc(B(d.begin(), d.begin() + sn), 3).size(), b = zc(sk, 3).size() + zc(nu, 3).size();
  if ((b + 8) * 100 > a * 97) return false;
  if (!nsSplit(d.data(), n, sk, nu, mk)) return false;
  B zs = zc(sk, level), zn = zc(nu, level);
  o = hdr({9, (uint8_t)mk, 1}); nsPutv(o, n); nsPutv(o, sk.size()); nsPutv(o, zs.size());
  o.insert(o.end(), zs.begin(), zs.end()); o.insert(o.end(), zn.begin(), zn.end()); return true;
}
static B decode(const B& blob) {
  if (blob.size() < 4 || memcmp(blob.data(), MAGIC, 4)) return zd(blob);
  if (blob.size() < 5) throw std::runtime_error("Truncated QSwift");
  uint8_t mid = blob[4]; B pl = sub(blob, 5);
  if (mid == 1) return rev(zd(pl));
  if (mid == 2) {
    B raw = zd(pl);
    if (raw.size() < 3) throw std::runtime_error("Truncated macro1");
    uint8_t tok = raw[0], esc = raw[1], k = raw[2];
    return macroDecode(raw.data() + 3 + k, raw.size() - 3 - k, B(raw.begin() + 3, raw.begin() + 3 + k), tok, esc);
  }
  if (mid == 3) {
    if (pl.empty()) throw std::runtime_error("Truncated macro2");
    B raw = zd(sub(pl, 1));
    for (int i = 0; i < pl[0]; i++) raw = unstage(raw);
    return raw;
  }
  if (mid == 4) return numericUnpack(pl);
  if (mid == 5) { if (pl.empty()) throw std::runtime_error("Truncated reversalB"); return lineRevDecode(pl[0], zd(sub(pl, 1))); }
  if (mid == 7) return bcjX86(zd(pl), false);
  if (mid == 8) return bcjArm64(zd(pl), false);
  if (mid == 9) {
    // mk cm varint(n) varint(skn) varint(zs) zstd(skel) zstd(nums)
    if (pl.size() < 2) throw std::runtime_error("Truncated numsplit");
    int mk = pl[0], cm = pl[1]; size_t p = 2, n, skn, zs;
    if (!nsGetv(pl, p, n) || !nsGetv(pl, p, skn) || !nsGetv(pl, p, zs) || p + zs > pl.size() || skn > n) throw std::runtime_error("Truncated numsplit");
    B sk = skn ? zd(B(pl.begin() + p, pl.begin() + p + zs)) : B();
    B nu = zd(B(pl.begin() + p + zs, pl.end()));
    if (sk.size() != skn) throw std::runtime_error("Corrupt numsplit");
    B out(n ? n : 1); std::vector<int64_t> last(65536);
    if (qst_numjoin(sk.data(), skn, nu.data(), nu.size(), mk, cm, out.data(), n, last.data()) != 0) throw std::runtime_error("Corrupt numsplit");
    out.resize(n); return out;
  }
  if (mid == 6) {
    B raw = zd(pl);
    if (raw.size() < 2) throw std::runtime_error("Truncated macro1b");
    uint8_t K = raw[0], esc = raw[1]; size_t q = 2;
    std::vector<B> ws; std::vector<uint8_t> toks;
    for (int j = 0; j < K; j++) {
      if (q + 2 > raw.size()) throw std::runtime_error("Truncated macro1b header");
      toks.push_back(raw[q]); uint8_t L = raw[q + 1];
      ws.push_back(sub(raw, q + 2, q + 2 + L)); q += 2 + L;
    }
    return multiDecode(raw.data() + q, raw.size() - q, ws, toks, esc);
  }
  throw std::runtime_error("Unknown QSwift model");
}

// --------------------------------------------------------------- encode
struct Cand { size_t size; std::function<B()> build; std::string cfg; std::string m; bool ok = false; std::shared_ptr<std::shared_future<B>> job; };
// Memoised full-file build: started at most once, on its own thread; later callers share the result.
static void launch(Cand& c) { if (!c.job) { auto fn = withPre(c.build); c.job = std::make_shared<std::shared_future<B>>(std::async(std::launch::async, fn)); } }
static B blobOf(Cand& c) { launch(c); return c.job->get(); }
static std::vector<int> rareBytes(const B& S) {
  uint32_t f[256] = {0}; for (auto c : S) f[c]++;
  std::vector<int> o(256); for (int i = 0; i < 256; i++) o[i] = i;
  std::sort(o.begin(), o.end(), [&](int x, int y) { return f[x] != f[y] ? f[x] < f[y] : x < y; });
  return o;
}
static int tierOf(const std::string& m) { return m == "reversal" ? 1 : m == "reversalB" ? 2 : m == "macro1" ? 3 : 4; }
static bool isNew(const std::string& m) { return m == "reversalB" || m == "macro1b"; }
static bool fastDec(const std::string& m) { return m == "reversal" || m == "reversalB" || m == "macro1" || m == "macro1b"; }

static Cand runMethod(const std::string& m, const B& d, int level, int passes, const B& S, bool sIsD, size_t sBase) {
  const int rank = PROXY; const bool lean = level <= 3;
  Cand best; best.m = m;
  auto offer = [&](size_t sz, std::function<B()> b, std::string cfg) { if (!best.ok || sz < best.size) { best.size = sz; best.build = b; best.cfg = cfg; best.ok = true; } };
  if (m == "reversal") {
    size_t sz = zc(rev(S), rank).size();
    if (sz < sBase) offer(sz, [&d, level] { B o = hdr({1}); app(o, zc(rev(d), level)); return o; }, "reverse");
  } else if (m == "macro1") {
    auto ord = rareBytes(S); uint8_t t = ord[0], e = ord[1];
    for (auto& w : lean ? macroWords(S, {5, 8}, 2) : macroWords(S)) {
      size_t sz = zc(macroEncode(S, w, t, e), rank).size();
      offer(sz, [&d, w, t, e, level] { B raw = {t, e, (uint8_t)w.size()}; app(raw, w); app(raw, macroEncode(d, w, t, e)); B o = hdr({2}); app(o, zc(raw, level)); return o; }, "macro1");
    }
  } else if (m == "macro2") {
    B sraw = S; size_t prev = sBase; int bestK = 0;
    struct St { B w; uint8_t t, e; };
    std::vector<St> steps;
    int maxK = std::min(passes, 4);
    for (int k = 1; k <= maxK; k++) {
      bool have = false; size_t ps = 0; St pick; B pst;
      std::vector<std::pair<uint8_t, uint8_t>> pairs = lean ? std::vector<std::pair<uint8_t, uint8_t>>{{255, 254}} : std::vector<std::pair<uint8_t, uint8_t>>{{255, 254}, {0, 1}, {252, 253}};
      for (auto& w : macroWords(sraw, {2, 4, 8}, lean ? 1 : 3, 8))
        for (auto& pe : pairs) {
          B st = stage(sraw, w, pe.first, pe.second); size_t sz = zc(st, rank).size();
          if (!have || sz < ps) { have = true; ps = sz; pick = {w, pe.first, pe.second}; pst = std::move(st); }
        }
      if (!have) break;
      sraw = std::move(pst); steps.push_back(pick);
      if (ps < prev) { prev = ps; bestK = k; }
    }
    if (bestK) {
      std::vector<St> use(steps.begin(), steps.begin() + bestK);
      offer(prev, [&d, use, bestK, level] { B raw = d; for (auto& s : use) raw = stage(raw, s.w, s.t, s.e); B o = hdr({3, (uint8_t)bestK}); app(o, zc(raw, level)); return o; }, "macro2");
    }
  } else if (m == "reversalB") {
    uint8_t f; size_t baseL = zc(S, level).size(), szL = zc(lineRevBody(S, f), level).size();
    size_t sz = (size_t)std::floor((double)szL / std::max<size_t>(1, baseL) * sBase);
    if (szL < baseL && sz < sBase) offer(sz, [&d, level] { uint8_t f; B b = lineRevBody(d, f); B o = hdr({5, f}); app(o, zc(b, level)); return o; }, "reverse-lines");
  } else if (m == "macro1b") {
    auto rare = rareBytes(S); uint8_t esc = rare[0];
    std::vector<uint8_t> pool(rare.begin() + 1, rare.begin() + 5);
    auto cands = lean ? macroWords(S, {4, 8}, 4, 8) : macroWords(S, {3, 4, 6, 8, 12}, 8, 8);
    std::vector<B> ws; size_t cur = sBase;
    for (int round = 0; round < 4 && !cands.empty(); round++) {
      int pick = -1; size_t psz = cur;
      std::vector<uint8_t> toks(pool.begin(), pool.begin() + ws.size() + 1);
      for (size_t c = 0; c < cands.size(); c++) { auto t = ws; t.push_back(cands[c]); size_t sz = zc(multiEncode(S, t, toks, esc), rank).size(); if (sz < psz) { psz = sz; pick = (int)c; } }
      if (pick < 0) break;
      ws.push_back(cands[pick]); cands.erase(cands.begin() + pick); cur = psz;
    }
    if (!ws.empty() && cur < sBase) {
      std::vector<uint8_t> toks(pool.begin(), pool.begin() + ws.size());
      offer(cur, [&d, ws, toks, esc, level] { B raw = {(uint8_t)ws.size(), esc}; for (size_t j = 0; j < ws.size(); j++) { raw.push_back(toks[j]); raw.push_back((uint8_t)ws[j].size()); app(raw, ws[j]); } app(raw, multiEncode(d, ws, toks, esc)); B o = hdr({6}); app(o, zc(raw, level)); return o; }, "macro1b");
    }
  } else if (m == "numeric") {
    Parts sp = numericParts(S);
    for (bool r : lean ? std::vector<bool>{false} : std::vector<bool>{false, true})
      for (int kind : lean ? std::vector<int>{0, 1} : std::vector<int>{0, 1, 2}) {
        size_t sz = numericPack(sp, rank, r, kind).size();
        offer(sz, [&d, sp, sIsD, r, kind, level] { B o = hdr({4}); app(o, numericPack(sIsD ? sp : numericParts(d), level, r, kind)); return o; }, "numeric");
      }
  }
  if (best.ok && best.size >= sBase) best.ok = false;
  return best;
}

static B encode(const B& d, bool maxMode, int passes, std::string& winner, size_t& zbytes) {
  const int level = maxMode ? 19 : 3; const bool lean = !maxMode;
  size_t smp = lean ? 16384 : SAMPLE;
  bool sIsD = !(d.size() > smp * 2);
  // Large inputs: full-file baseline runs on a background thread during the search
  // (same library + level, so bytes are identical). Mirrors the web engine.
  std::shared_future<B> bg; B baseline;
  if (!sIsD) bg = std::async(std::launch::async, withPre([&d, level] { return zc(d, level); })).share(); else baseline = zc(d, level);
  auto base = [&]() -> const B& { if (baseline.empty() && bg.valid()) baseline = bg.get(); return baseline; };
  B S = sIsD ? d : sub(d, 0, smp);
  size_t sBase = zc(S, PROXY).size();
  // profile
  B ps = sub(d, 0, SAMPLE); double n = std::max<size_t>(1, ps.size());
  uint32_t f[256] = {0}; size_t dig = 0, txt = 0;
  for (auto c : ps) { f[c]++; if (c >= 48 && c <= 57) dig++; if ((c >= 32 && c < 127) || c == 9 || c == 10 || c == 13) txt++; }
  double H = 0; for (int i = 0; i < 256; i++) if (f[i]) { double p = f[i] / (double)ps.size(); H -= p * std::log2(p); }
  double df = dig / n, tf = txt / n, ratio = sIsD ? baseline.size() / (double)std::max<size_t>(1, d.size()) : 0.0;
  std::vector<std::string> order;
  if (!(ratio > 0.97 || H > 7.8)) {
    if (tf > 0.9 && df > 0.15) order = {"numeric", "macro2", "macro1", "reversal"};
    else if (tf > 0.9) order = {"macro2", "macro1", "numeric", "reversal"};
    else order = {"reversal", "macro2", "macro1", "numeric"};
    order.push_back("reversalB"); order.push_back("macro1b");
    order.erase(std::remove_if(order.begin(), order.end(), [&](const std::string& m) { return (m == "numeric" && df < 0.05) || (m == "macro1" && tf < 0.5); }), order.end());
  }
  std::vector<std::string> classic, run;
  for (auto& m : order) if (!isNew(m)) classic.push_back(m);
  run = classic; if (lean && std::find(order.begin(), order.end(), "reversalB") != order.end()) run.push_back("reversalB");
  if (lean) {
    std::vector<std::string> set;
    auto add = [&](const std::string& m) { if (std::find(set.begin(), set.end(), m) == set.end()) set.push_back(m); };
    for (size_t i = 0; i < classic.size() && i < 2; i++) add(classic[i]);
    if (std::find(order.begin(), order.end(), "reversalB") != order.end()) add("reversalB");
    if (std::find(classic.begin(), classic.end(), "reversal") != classic.end()) add("reversal");
    auto idx = [&](const std::string& m) { return std::find(run.begin(), run.end(), m) - run.begin(); };
    std::stable_sort(set.begin(), set.end(), [&](const std::string& a, const std::string& b) { return tierOf(a) != tierOf(b) ? tierOf(a) < tierOf(b) : idx(a) < idx(b); });
    run = set;
  }
  std::vector<Cand> pool; B best; std::string bestM; bool have = false, early = false;
  for (size_t i = 0; i < run.size() && !early; i++) {
    const std::string& m = run[i];
    try { Cand c = runMethod(m, d, level, passes, S, sIsD, sBase); if (c.ok) pool.push_back(c); } catch (...) {}
    if (lean && tierOf(m) < 4 && (i + 1 == run.size() || tierOf(run[i + 1]) != tierOf(m))) {
      const Cand* tb = nullptr;
      for (auto& p : pool) if (tierOf(p.m) == tierOf(m) && (!tb || p.size < tb->size)) tb = &p;
      if (tb && tb->size < sBase * 0.99) { B blob = blobOf(pool[tb - pool.data()]); if (blob.size() < base().size()) { best = blob; bestM = tb->m; have = early = true; } }
    }
  }
  std::stable_sort(pool.begin(), pool.end(), [](const Cand& a, const Cand& b) { return a.size < b.size; });
  if (!early) {
    // Max: start the leading full-file builds in parallel; launched before the walk copies the pool so copies share the job; the walk consumes them in order.
    if (!lean) for (size_t i = 0; i < pool.size() && i < 6 && pool[i].size < sBase; i++) launch(pool[i]);
    // ...and the decode-speed hurdle partners, which may be needed after the walk.
    if (!lean) {
      for (auto& p : pool) if (fastDec(p.m) && p.size < sBase) { launch(p); break; }
      for (auto& p : pool) if (p.m == "reversal" && p.size < sBase) { launch(p); break; }
    }
    std::vector<Cand> walk;
    if (lean) {
      for (auto& p : pool) if (!isNew(p.m)) { walk.push_back(p); break; }
      for (auto& p : pool) if (isNew(p.m)) walk.push_back(p);
      std::stable_sort(walk.begin(), walk.end(), [](const Cand& a, const Cand& b) { return a.size < b.size; });
    } else walk = pool;
    for (auto& p : walk) {
      if (p.size >= (lean ? sBase * 0.99 : (double)sBase)) break;
      B blob = blobOf(p);
      double limit = (p.m == "macro2" || p.m == "numeric") ? base().size() * 0.995 : (double)base().size();
      if (blob.size() < limit && (!have || blob.size() < best.size())) { best = blob; bestM = p.m; have = true; }
      if (blob.size() < limit && !isNew(p.m)) break;
      if (lean && !isNew(p.m)) break;
    }
  }
  base(); zbytes = baseline.size();
  if (!lean && have && !fastDec(bestM)) {
    for (auto& p : pool) if (fastDec(p.m) && p.size < sBase) {
      B fb = blobOf(p);
      if (fb.size() < baseline.size() && best.size() >= fb.size() * 0.99) { best = fb; bestM = p.m; }
      break;
    }
  }
  if (!lean && have && bestM == "macro1") {
    for (auto& p : pool) if (p.m == "reversal" && p.size < sBase) {
      B rb = blobOf(p);
      if (rb.size() < baseline.size() && best.size() >= rb.size() * 0.995) { best = rb; bestM = p.m; }
      break;
    }
  }
  if (isExecutable(d)) {
    // Never-worse: kept only when it beats the current winner by >= 1 % (Fast) / 0.5 % (Max).
    B bb = hdr({7}); app(bb, zc(bcjX86(d, true), level));
    size_t cur = have ? best.size() : baseline.size();
    if ((double)bb.size() <= cur * (lean ? 0.99 : 0.995)) { best = bb; bestM = "binary"; have = true; }
  }
  if (isArm64(d)) {
    B ab = hdr({8}); app(ab, zc(bcjArm64(d, true), level));
    size_t cur = have ? best.size() : baseline.size();
    if ((double)ab.size() <= cur * (lean ? 0.99 : 0.995)) { best = ab; bestM = "arm64"; have = true; }
  }
  if (!lean) {
    // Maximus number split: Turbo's 64 KB gate, deep framing, never-worse 0.5 % margin.
    B nb;
    if (numsplitCandidate(d, level, nb)) {
      size_t cur = have ? best.size() : baseline.size();
      if ((double)nb.size() <= cur * 0.995) { best = nb; bestM = "numsplit"; have = true; }
    }
  }
  B out = have ? best : baseline;
  winner = have ? bestM : "plain_zstd";
  if (decode(out) != d) { out = baseline; winner = "plain_zstd"; if (zd(out) != d) throw std::runtime_error("Final roundtrip failed"); }
  return out;
}

static B readFile(const std::string& p) { std::ifstream f(p, std::ios::binary); if (!f) throw std::runtime_error("Cannot open " + p); return B(std::istreambuf_iterator<char>(f), {}); }
static void writeFile(const std::string& p, const B& d) { std::ofstream f(p, std::ios::binary); f.write((const char*)d.data(), d.size()); }

// --------------------------------------------------------------- QVMM multi-frame (chunk-parallel)
// "QVMM" | ver u8=1 | flags u8 (bit0 max) | chunk u32 | total u64 | N u32 | N x (csize u32, usize u32) | payloads
// Each payload is an ordinary single-frame blob (QVM4 or plain zstd) chosen per chunk.
static const uint8_t MMAGIC[4] = {'Q', 'V', 'M', 'M'};
static void put32(B& o, uint32_t v) { for (int i = 0; i < 4; i++) o.push_back((v >> (8 * i)) & 255); }
static uint64_t get(const B& b, size_t p, int n) { if (p + n > b.size()) throw std::runtime_error("Truncated QVMM"); uint64_t v = 0; for (int i = 0; i < n; i++) v |= (uint64_t)b[p + i] << (8 * i); return v; }
template <class F> static void parallelFor(size_t n, int T, F f) {
  std::atomic<size_t> next{0}; std::vector<std::thread> ts; std::exception_ptr err; std::mutex em;
  for (int t = 0; t < T; t++) ts.emplace_back([&] { for (size_t i; (i = next++) < n;) { try { f(i); } catch (...) { std::lock_guard<std::mutex> g(em); if (!err) err = std::current_exception(); } } });
  for (auto& t : ts) t.join(); if (err) std::rethrow_exception(err);
}
static const size_t OVERLAP = 8u << 20;  // look-back window into the previous chunk
static B encodeChunked(const B& d, bool maxMode, int passes, size_t chunk, int T, size_t& zbytes, size_t& n) {
  n = (d.size() + chunk - 1) / chunk; std::vector<B> parts(n); std::vector<size_t> zb(n);
  parallelFor(n, T, [&](size_t i) {
    B c(d.begin() + i * chunk, d.begin() + std::min(d.size(), (i + 1) * chunk)); std::string w;
    B pre; if (i && OVERLAP) pre.assign(d.begin() + i * chunk - std::min(chunk, OVERLAP), d.begin() + i * chunk);
    g_pre = &pre; parts[i] = encode(c, maxMode, passes, w, zb[i]); g_pre = nullptr;
  });
  B o(MMAGIC, MMAGIC + 4); o.push_back(2); o.push_back((maxMode ? 1 : 0) | 2); put32(o, (uint32_t)chunk);
  put32(o, (uint32_t)d.size()); put32(o, (uint32_t)((uint64_t)d.size() >> 32)); put32(o, (uint32_t)n);
  zbytes = 0;
  for (size_t i = 0; i < n; i++) { put32(o, (uint32_t)parts[i].size()); put32(o, (uint32_t)std::min(chunk, d.size() - i * chunk)); zbytes += zb[i]; }
  for (auto& p : parts) o.insert(o.end(), p.begin(), p.end());
  return o;
}
static B decodeAny(const B& b, int T) {
  if (b.size() < 4 || memcmp(b.data(), MMAGIC, 4)) return decode(b);
  uint64_t ver = get(b, 4, 1); if (ver != 1 && ver != 2) throw std::runtime_error("Unknown QVMM version");
  bool ov = ver == 2 && (get(b, 5, 1) & 2);
  uint64_t total = get(b, 10, 8); size_t n = get(b, 18, 4), p = 22 + 8 * n;
  std::vector<size_t> off(n), cs(n), us(n), uo(n); uint64_t ut = 0;
  for (size_t i = 0; i < n; i++) { cs[i] = get(b, 22 + 8 * i, 4); us[i] = get(b, 26 + 8 * i, 4); off[i] = p; p += cs[i]; uo[i] = ut; ut += us[i]; }
  if (p != b.size() || ut != total) throw std::runtime_error("Corrupt QVMM index");
  B o(total);
  auto one = [&](size_t i) { B r = decode(sub(b, off[i], off[i] + cs[i])); if (r.size() != us[i]) throw std::runtime_error("QVMM chunk size mismatch"); memcpy(o.data() + uo[i], r.data(), r.size()); };
  if (!ov) parallelFor(n, T, one);
  else for (size_t i = 0; i < n; i++) {  // chained: chunk i references the decoded tail of chunk i-1
    B pre; if (i) { size_t k = std::min<size_t>(us[i - 1], OVERLAP); pre.assign(o.begin() + (uo[i] - k), o.begin() + uo[i]); }
    g_pre = &pre; one(i); g_pre = nullptr;
  }
  return o;
}

// Turbo method 5: QSWT header + one zstd frame. Returns restored length or -1.
static long long turboZstd(const B& b, B& out) {
  size_t p = 6; unsigned long long n = 0; int sh = 0;
  while (p < b.size()) { uint8_t c = b[p++]; n |= (unsigned long long)(c & 127) << sh; sh += 7; if (!(c & 128)) break; }
  if (n > out.size()) return -1;
  size_t r = ZSTD_decompress(out.data(), out.size(), b.data() + p, b.size() - p);
  return ZSTD_isError(r) || r != n ? -1 : (long long)r;
}

// Turbo mode (--mode turbo): routes by content without trial-compressing the whole file.
//   programs (PE/ELF/Mach-O signature)      -> Turbo method 5 (one zstd level-3 frame)
//   digit-heavy first 64 KB, file up to 64 MB -> Turbo method 6 (numbers split out, both streams zstd level 3)
//                                              when a 64 KB sample shows >= 3% gain
//   everything else                          -> Turbo method 5
// Method 6 layout: QSWT 01 06 varint(n) mk ctxMode varint(skn) varint(zs) zstd(skel) varint(nun) zstd(nums).
static void putv(B& o, size_t v) { for (;;) { if (v < 128) { o.push_back((uint8_t)v); return; } o.push_back((uint8_t)((v & 127) | 128)); v >>= 7; } }
static bool getv(const B& b, size_t& p, size_t& v) { v = 0; int sh = 0; while (p < b.size() && sh < 63) { uint8_t c = b[p++]; v |= (size_t)(c & 127) << sh; sh += 7; if (!(c & 128)) return true; } return false; }
static void zappend(B& o, const uint8_t* d, size_t n) { size_t h = o.size(); o.resize(h + ZSTD_compressBound(n)); size_t c = ZSTD_compress(o.data() + h, o.size() - h, d, n, 3); if (ZSTD_isError(c)) throw std::runtime_error("zstd failed"); o.resize(h + c); }
// Method 5 is written as the bare zstd-3 frame (no QSWT label); older labelled files still decode.
static B turboZstdFrame(const B& d) { B o; zappend(o, d.data(), d.size()); return o; }
static const size_t AUTO_SAMPLE = 65536, AUTO_MAX_NUM = (size_t)64 << 20;
static bool autoSplit(const uint8_t* d, size_t n, B& sk, B& nu, int& mk) {
  sk.resize(n + 16); nu.resize(n * 2 + 16); std::vector<int64_t> last(65536); size_t skn = 0;
  size_t q = qst_numsplit(d, n, 1, sk.data(), &skn, nu.data(), last.data(), &mk);
  if (!q) return false; sk.resize(skn); nu.resize(q); return true;
}
static B encodeAuto(const B& d, std::string& path) {
  size_t n = d.size();
  if (qst_is_arm64(d.data(), n) || qst_is_exe(d.data(), n)) { path = "program"; return turboZstdFrame(d); }
  // Only the first 64 KB is examined (digit share and trial split), so routing costs the same on any file size.
  size_t sn = std::min(n, AUTO_SAMPLE), k = 0; for (size_t i = 0; i < sn; i++) k += d[i] >= 48 && d[i] <= 57;
  if (n >= 4096 && n <= AUTO_MAX_NUM && k * 50 >= sn) {
    B sk, nu; int mk = 0;
    if (autoSplit(d.data(), sn, sk, nu, mk)) {
      B a, b; zappend(a, d.data(), sn); zappend(b, sk.data(), sk.size()); zappend(b, nu.data(), nu.size());
      if ((b.size() + 8) * 100 <= a.size() * 97 && autoSplit(d.data(), n, sk, nu, mk)) {
        B o = {0x51, 0x53, 0x57, 0x54, 1, 6}; putv(o, n); o.push_back((uint8_t)mk); o.push_back(1);
        B zs; zappend(zs, sk.data(), sk.size()); putv(o, sk.size()); putv(o, zs.size()); o.insert(o.end(), zs.begin(), zs.end());
        putv(o, nu.size()); zappend(o, nu.data(), nu.size());
        path = "numbers"; return o;
      }
    }
  }
  path = "zstd"; return turboZstdFrame(d);
}
static long long turboNumZstd(const B& b, B& out) {
  size_t p = 6, n, skn, zs, nun;
  if (!getv(b, p, n) || p + 2 > b.size() || n > out.size()) return -1;
  int mk = b[p], cm = b[p + 1]; p += 2;
  if (!getv(b, p, skn) || !getv(b, p, zs) || p + zs > b.size() || skn > n) return -1;
  B sk(skn ? skn : 1); size_t r = ZSTD_decompress(sk.data(), skn, b.data() + p, zs); if (ZSTD_isError(r) || r != skn) return -1; p += zs;
  if (!getv(b, p, nun) || nun > 2 * n + 16) return -1;
  B nu(nun ? nun : 1); r = ZSTD_decompress(nu.data(), nun, b.data() + p, b.size() - p); if (ZSTD_isError(r) || r != nun) return -1;
  std::vector<int64_t> last(65536);
  if (qst_numjoin(sk.data(), skn, nu.data(), nun, mk, cm, out.data(), n, last.data()) != 0) return -1;
  return (long long)n;
}

int main(int argc, char** argv) {
  std::string enc, dec, out, mode = "turbo"; int passes = 8, threads = 0; size_t chunkMB = 0;
  try {
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto nx = [&] { if (i + 1 >= argc) throw std::runtime_error("missing value for " + a); return std::string(argv[++i]); };
    if (a == "-e" || a == "--encode") enc = nx();
    else if (a == "-d" || a == "--decode") dec = nx();
    else if (a == "-o" || a == "--output") out = nx();
    else if (a == "--mode") mode = nx();
    else if (a == "--passes") passes = std::max(1, std::min(16, std::stoi(nx())));
    else if (a == "-T" || a == "--threads") threads = std::max(0, std::min(256, std::stoi(nx())));
    else if (a == "-C" || a == "--chunk") chunkMB = std::max(0, std::min(2048, std::stoi(nx())));
    else throw std::runtime_error("Unsupported option: " + a);
  }
  } catch (const std::exception& e) { fprintf(stderr, "error: %s\n", e.what()); return 2; }
  if (threads == 0) threads = std::max(1u, std::thread::hardware_concurrency());
  if (mode == "maximus") mode = "max";
  if ((enc.empty() == dec.empty()) || out.empty() || (mode != "flash" && mode != "qlz" && mode != "max" && mode != "turbo")) {
    fprintf(stderr, "usage: qswift -e FILE -o OUT [--mode qlz|flash|turbo|maximus] [--passes N] [-C CHUNK_MB] [-T THREADS]\n       qswift -d FILE -o OUT [-T THREADS]\n  -C splits files larger than CHUNK_MB into a QVMM multi-frame file (0 = off, default)\n");
    return 2;
  }
  try {
    auto t = std::chrono::steady_clock::now();
    auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); };
    if (!enc.empty() && mode == "turbo") {
      B d = readFile(enc); std::string path; B o = encodeAuto(d, path);
      double el = ms(); B r(d.size() ? d.size() : 1);
      auto t2 = std::chrono::steady_clock::now();
      long long k = qst_decoded_size(o.data(), o.size()) >= 0 ? turboNumZstd(o, r) : (long long)ZSTD_decompress(r.data(), r.size(), o.data(), o.size());
      double dl = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
      if (k != (long long)d.size() || memcmp(r.data(), d.data(), d.size())) throw std::runtime_error("Turbo round-trip failed");
      writeFile(out, o);
      printf("input %zu B | QSwift Turbo %zu B | path %s | %.1f%% smaller | encode %.2f ms | decode %.2f ms\n", d.size(), o.size(), path.c_str(), 100.0 * (1.0 - (double)o.size() / std::max<size_t>(1, d.size())), el, dl);
    } else if (!enc.empty() && mode == "flash") {
      B d=readFile(enc); B o(qflash_bound(d.size())); size_t k=qflash_encode(d.data(),d.size(),o.data());
      if(!k)throw std::runtime_error("Flash encoding failed");o.resize(k); double el=ms(); B r(d.size()?d.size():1);
      auto t2=std::chrono::steady_clock::now();long long n=qflash_decode(o.data(),o.size(),r.data(),d.size());
      double dl=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t2).count();
      if(n!=(long long)d.size()||memcmp(r.data(),d.data(),d.size()))throw std::runtime_error("Flash round-trip failed");
      writeFile(out,o);printf("input %zu B | QSwift Flash %zu B | path %s | encode %.2f ms | decode %.2f ms\n",d.size(),o.size(),qflash_method(o.data(),o.size()),el,dl);
    } else if (!enc.empty() && mode == "qlz") {
      B d = readFile(enc); B o(qspl_bound(d.size())); o.resize(qspl_compress(d.data(), d.size(), o.data()));
      double el = ms(); B r(d.size() ? d.size() : 1);
      auto t2 = std::chrono::steady_clock::now();
      long long k = qspl_decompress(o.data(), o.size(), r.data(), r.size());
      double dl = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
      if (k != (long long)d.size() || memcmp(r.data(), d.data(), d.size())) throw std::runtime_error("QLz round-trip failed");
      writeFile(out, o);
      printf("input %zu B | QSwift QLz %zu B | %.1f%% smaller | encode %.2f ms | decode %.2f ms\n", d.size(), o.size(), 100.0 * (1.0 - (double)o.size() / std::max<size_t>(1, d.size())), el, dl);
    } else if (!enc.empty()) {
      B d = readFile(enc); std::string w; size_t zb;
      size_t chunk = chunkMB << 20, n = 0; B o;
      if (chunk && d.size() > chunk) { o = encodeChunked(d, mode == "max", passes, chunk, threads, zb, n); w = "QVMM " + std::to_string(n) + " chunks x" + std::to_string(threads) + " threads"; }
      else o = encode(d, mode == "max", passes, w, zb);
      double el = ms(); writeFile(out, o);
      printf("input %zu B | zstd %zu B | QSwift %zu B | winner %s | %.1f%% vs zstd | %.2f ms\n", d.size(), zb, o.size(), w.c_str(), 100.0 * ((double)zb - o.size()) / std::max<size_t>(1, zb), el);
    } else {
      B b = readFile(dec); B d;
      if (b.size() >= 4 && (!memcmp(b.data(), "QSM1", 4) || !memcmp(b.data(), "QSM2", 4))) throw std::runtime_error("Profile streams require the licensed Qstream integration");
      long long tn = qst_decoded_size(b.data(), b.size()), qn = qspl_size(b.data(), b.size());
      size_t fp=0; long long fn=qflash_size(b.data(),b.size(),&fp);
      if(b.size()>=4 && (!memcmp(b.data(),"QLZ4",4)||!memcmp(b.data(),"QSNP",4))){if(fn<0)throw std::runtime_error("Corrupt Flash header");d.resize(fn?(size_t)fn:1);if(qflash_decode(b.data(),b.size(),d.data(),(size_t)fn)!=fn)throw std::runtime_error("Corrupt Flash file");d.resize((size_t)fn);}
      else if (qn >= 0) { d.resize(qn ? (size_t)qn : 1); if (qspl_decompress(b.data(), b.size(), d.data(), (size_t)qn) != qn) throw std::runtime_error("Corrupt QSwift QLz file"); d.resize((size_t)qn); }
      else if (tn >= 0 && b[5] == 6) { d.resize(tn ? (size_t)tn : 1); if (turboNumZstd(b, d) != tn) throw std::runtime_error("Corrupt QSwift Turbo file"); d.resize((size_t)tn); }
      else if (tn >= 0 && b[5] == 5) { d.resize(tn ? (size_t)tn : 1); if (turboZstd(b, d) != tn) throw std::runtime_error("Corrupt QSwift Turbo file"); d.resize((size_t)tn); }
      else if (tn >= 0) { d.resize(tn ? (size_t)tn : 1); if (qst_decode(b.data(), b.size(), d.data(), (size_t)tn) != tn) throw std::runtime_error("Corrupt QSwift Turbo file"); d.resize((size_t)tn); }
      else d = decodeAny(b, threads);
      double el = ms(); writeFile(out, d);
      printf("restored %zu B | %.2f ms\n", d.size(), el);
    }
  } catch (std::exception& e) { fprintf(stderr, "error: %s\n", e.what()); return 1; }
  return 0;
}
