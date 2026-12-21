/* sprdump <frames> <seed> <out> <luckywld.zip> <namcoc68.zip>: a bot plays without a picture; two frames in every 40, the sprite
 * list and the zoom of each road line are written, for scales.py. */
#include "lw.h"
#include "input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static FILE *D;
static inline int sx(int v,int b){int m=1<<(b-1);v&=(1<<b)-1;return (v^m)-m;}
static void dump(lw_machine*m,int f){ const u16*ram=m->v.spriteram,*L=ram+0x1000,*F=ram+0x2000; const u16*l=&m->v.road[0xfd00]; s16 h[2+224]; int n=0; static s16 o[256][10];
 int xs=sx(m->v.spr_position[1],9)+0x26, ys=sx(m->v.spr_position[0],9)+0x19;
 for(int i=0;i<256;i++){u16 w=L[i];const u16*e=&ram[(w&255)*8];int hs=e[4]&0x3ff,vs=e[5]&0x3ff,fm=e[0]&0x7ff;const u16*q=&F[fm*4];int c=q[1]>>4&15,r=q[1]&15;if(!c)c=16;if(!r)r=16;
  if(hs&&vs){int x=sx((e[2]-xs)&0x7ff,11),y=sx((e[3]-ys)&0x7ff,11);u32 zx=(hs<<16)/(c*16),zy=(vs<<16)/(r*16);int dx=((q[2]&255)*zx+0x8000)>>16,dy=((q[3]&255)*zy+0x8000)>>16;if(q[2]&0x100)dx=-dx;if(q[3]&0x100)dy=-dy;int fx=e[4]>>15,fy=e[5]>>15;int ay=y,ax=x;x+=fx?dx:-dx;y+=fy?dy:-dy;if(fx)x-=hs;if(fy)y-=vs;
   s16 v[10]={fm,e[6]&0xff,x,y,hs,vs,c*16,r*16,ax,ay};memcpy(o[n++],v,20);} if(w&0x100)break;}
 h[0]=n;h[1]=f/2;for(int y=0;y<224;y++)h[2+y]=l[0x200+y+15]&0x3ff; fwrite(h,2,226,D);fwrite(o,20,n,D);}
int main(int c, char **v) {
  int N = atoi(v[1]); srand(atoi(v[2])); static lw_roms r; static lw_machine M; lw_machine *m = &M; char e[256];
  if (!lw_load_roms(&r, v[4], v[5], e, 256)) return puts(e), 1;
  lw_machine_init(m, &r); lw_machine_reset(m); 
  static lw_controls ctl; ctl.free_play = true; ctl.drugs_message = true; ctl.gun[0].valid = true; float ax = 144, ay = 120;
  D = fopen(v[3], "wb"); for (int f = 1; f <= N; f++) {
    ctl.start1 = f > 300 && (f % 90) < 6; ctl.gas = f > 600; ctl.gun[0].trigger = f > 600 && (f / 4 & 1);
    /* aim at the biggest dark-car-sized sprite near the middle: priority 10, zoom rising; else sweep */
    ax += (144 + 90 * ((rand() % 201) - 100) / 100.0f - ax) * 0.08f; ay += (125 + 25 * ((rand() % 201) - 100) / 100.0f - ay) * 0.1f; ctl.gun[0].x = ax; ctl.gun[0].y = ay;
    /* steer: keep the near road's middle (its line 180) under the car */
    const u16 *l = &m->v.road[0xfd00]; int z = l[0x200 + 175 + 15] & 0x3ff; ctl.analog_steer_active = true; ctl.analog_steer = 0;
    if (z > 200) { int sx = l[175 + 15] & 0xfff; if (sx & 0x800) sx -= 0x1000; float mid = sx - 72 + 704 * z / 1024.0f / 2, d = (mid - 144) / 60; if (d > 1) d = 1; if (d < -1) d = -1; ctl.analog_steer = d; }
    lw_input_apply(m, &ctl, 1 / 60.0);
    lw_run_frame(m); if (f % 40 < 2) dump(m, f);
    { static s16 s[2048]; while (lw_sound_pull(s, 1024) > 0) ; }
  }
  fclose(D); return 0; }
