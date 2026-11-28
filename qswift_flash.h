// SPDX-License-Identifier: MIT
/* QSwift Flash: selective Snappy / LZ4 / QLz router. Vendor notices ship alongside this header. */
#ifndef QSWIFT_FLASH_H
#define QSWIFT_FLASH_H
#include <stddef.h>
#include <stdint.h>
#include "lz4.h"
#include "snappy/csnappy.h"
#ifndef QSWIFT_QLZ_H
#include "qswift_qlz.h"
#endif
static int qflash_route(const uint8_t *d, size_t n) {
  if (n <= 65536) return 0;
  if (n >= 4 && ((d[0]==127 && d[1]=='E' && d[2]=='L' && d[3]=='F') ||
      (d[0]==207 && d[1]==250 && d[2]==237 && d[3]==254) ||
      (d[0]==254 && d[1]==237 && d[2]==250 && d[3]==207) || (d[0]=='M' && d[1]=='Z'))) return 1;
  return 0;
}
/* Probe only text-like, non-QLz inputs. A probe is a hint, never a size guarantee. */
static int qflash_snappy_hint(const uint8_t *d, size_t n) {
  if (qflash_route(d,n) || n < 256) return 0;
  size_t k=n<2048?n:2048, text=0;
  for(size_t i=0;i<k;i++) if((d[i]>=32&&d[i]<=126)||d[i]==9||d[i]==10||d[i]==13)text++;
  if(text*100 < k*98) return 0;
  union { uint64_t align; uint8_t b[32768]; } wm;
  char sn[2500], lz[2500]; uint32_t z=0;
  csnappy_compress((const char*)d,(uint32_t)k,sn,&z,wm.b,15);
  int l=LZ4_compress_default((const char*)d,lz,(int)k,sizeof(lz));
  return l>0 && (size_t)(z+5)*100 <= (size_t)(l+8)*99;
}
static const char *qflash_method(const uint8_t *b,size_t n) {
  return n>=4 && b[1]=='S' && b[2]=='N' ? "flash_snappy" :
    n>=4 && b[1]=='S' ? "flash_qlz" : "flash_lz4";
}
static size_t qflash_bound(size_t n) { return qspl_bound(n) + n + n / 6 + n / 255 + 96; }
static size_t qflash_encode(const uint8_t *d, size_t n, uint8_t *o) {
  if (qflash_route(d,n)) return qspl_compress(d,n,o);
  if (n > LZ4_MAX_INPUT_SIZE) return 0;
  size_t sn=0;
  if(qflash_snappy_hint(d,n)) {
    union { uint64_t align; uint8_t b[32768]; } wm; uint32_t z=0;
    csnappy_compress((const char*)d,(uint32_t)n,(char*)o+5,&z,wm.b,15);
    sn=(size_t)z+5;
  }
  /* Build the classic candidate too, so introducing Snappy cannot enlarge Flash output. */
  size_t base=sn, p=5, v=n;
  uint8_t *l=o+base;
  l[0]='Q';l[1]='L';l[2]='Z';l[3]='4';l[4]=1;
  while(v>=128){l[p++]=(uint8_t)((v&127)|128);v>>=7;}l[p++]=(uint8_t)v;
  int k=LZ4_compress_default((const char*)d,(char*)l+p,(int)n,LZ4_compressBound((int)n));
  if(k<=0)return 0;
  size_t ln=p+(size_t)k;
  if(sn && sn<ln){o[0]='Q';o[1]='S';o[2]='N';o[3]='P';o[4]=1;return sn;}
  if(base)for(size_t i=0;i<ln;i++)o[i]=l[i];
  return ln;
}
static long long qflash_size(const uint8_t *b,size_t n,size_t *start) {
  if(n>=6 && b[0]=='Q'&&b[1]=='S'&&b[2]=='N'&&b[3]=='P'&&b[4]==1){
    uint32_t sz=0; if(n-5>UINT32_MAX || csnappy_get_uncompressed_length((const char*)b+5,(uint32_t)(n-5),&sz)<0 || sz>LZ4_MAX_INPUT_SIZE)return -1;
    *start=5;return sz;
  }
  if(n<6 || b[0]!='Q'||b[1]!='L'||b[2]!='Z'||b[3]!='4'||b[4]!=1)return -1;
  size_t p=5; uint64_t v=0; unsigned sh=0;
  while(p<n && sh<=28){unsigned c=b[p++];v|=(uint64_t)(c&127)<<sh;
    if(!(c&128)){if(v>LZ4_MAX_INPUT_SIZE)return -1;*start=p;return (long long)v;}sh+=7;}
  return -1;
}
static long long qflash_decode(const uint8_t *b,size_t n,uint8_t *o,size_t cap) {
  if(n>=4 && b[0]=='Q'&&b[1]=='S'&&b[2]=='P'&&b[3]=='L')return qspl_decompress(b,n,o,cap);
  size_t p=0;long long sz=qflash_size(b,n,&p);
  if(sz<0 || (uint64_t)sz>cap || n-p>2147483647)return -1;
  if(b[1]=='S'&&b[2]=='N')return csnappy_decompress((const char*)b+p,(uint32_t)(n-p),(char*)o,(uint32_t)sz)==0?sz:-1;
  int k=LZ4_decompress_safe((const char*)b+p,(char*)o,(int)(n-p),(int)sz);
  return k==sz?sz:-1;
}
#endif