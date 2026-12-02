/* CD-ROM MODE1 sync + ECC (P/Q) regeneration, as chdman's cdlz/cdzl expect. */
#include <stdint.h>
#include <string.h>
static uint8_t f_lut[256], b_lut[256]; static int init;
static void lut(void){ for(int i=0;i<256;i++){ int j=(i<<1)^((i&0x80)?0x11D:0); f_lut[i]=j&0xFF; b_lut[i^(j&0xFF)]=i; } init=1; }
static void block(const uint8_t*src,int maj,int min,int mm,int mi,uint8_t*dst){
  int size=maj*min;
  for(int a=0;a<maj;a++){ int idx=(a>>1)*mm+(a&1); uint8_t ea=0,eb=0;
    for(int b=0;b<min;b++){ uint8_t t=src[idx]; idx+=mi; if(idx>=size) idx-=size; ea^=t; eb^=t; ea=f_lut[ea]; }
    ea=b_lut[f_lut[ea]^eb]; dst[a]=ea; dst[a+maj]=ea^eb; } }
void ecc_regen(uint8_t*s){ if(!init) lut();
  static const uint8_t sync[12]={0,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0};
  memcpy(s,sync,12);
  block(s+0xC,86,24,2,86,s+0x81C);
  block(s+0xC,52,43,86,88,s+0x8C8); }
