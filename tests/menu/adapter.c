// Synthetic descriptor fixtures and real generated selection/text functions, without game descriptor bytes.
#define _GNU_SOURCE
#include "host.h"
#include "mod_menu.h"
#include "mod_settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
void f_700083aa70(Cpu *);void f_700066bee8(Cpu *);void f_7000838fc0(Cpu *);
unsigned guard=1,feedback,transition,raw_calls,message_calls,shown;
static int en,chosen;static int enabled(void){return en;}static void choose(void){++chosen;}
static int opened,over;static int lit=1;static int last_on(void){return lit;}static void opens(Cpu *c){(void)c;++opened;}static int ends(Cpu *c){(void)c;return over;}
volatile int g_fnprof;const char rt_game_name[]="2.0.0";
static uint8_t object[0x1600],other[0x1600];static uint64_t block;
void fnprof_hit(uint64_t a,uint64_t b,uint64_t c){(void)a;(void)b;(void)c;}
int party,row10;int party_row10_ready(uint64_t v){(void)v;return row10;}int party_layout_next_start(void){return 0;}
void rt_dispatch(Cpu *c){(void)c;abort();}
void rt_log(const char *s,...){(void)s;}
uint32_t mem_query(uint64_t p,RtMemoryInfo *i){i->base=p;i->size=0x100000;i->perm=3;return 0;}
void *mem_kernel_alloc(uint64_t n,uint64_t align){(void)n;(void)align;static uint64_t next=0x7010000000;block=next;next+=0x10000;assert(mmap((void*)block,4096,3,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==(void*)block);return (void*)block;}
static void page(uint64_t p,size_t n){assert(mmap((void*)p,n,3,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==(void*)p);}
static void initial(uint8_t *o){ST64((uint64_t)o+0x10c0,0x7002763140);ST32((uint64_t)o+0x10c8,8);}
static void selected(uint8_t *o){uint64_t c=(uint64_t)o;ST32(c+0x10b0,3);ST32(c+0xda8,1);ST32(c+0x1108,5);ST32(c+0x1190,5);ST32(c+0x1188,6);ST32(c+0x1160+5*4,5);ST64(c+0x1198,block+8*0x30+5*0x30);}
static void publish(int state){ModView v={0};strcpy(v.id,"alpha");strcpy(v.page_id,"preferences");v.status=state;mod_ui_publish(&v);}
static void cpu(Cpu *c,uint64_t o,uint8_t *stack){*c=(Cpu){0};rt_fpcr_threshold(c);c->x[0]=o;c->sp=(uint64_t)(stack+4096);c->x[30]=0x1234;for(int i=19;i<30;++i)c->x[i]=0x123400+i;}
uint64_t rt_call(Cpu *c,uint64_t f,int n,...){(void)n;for(int i=0;i<19;++i)c->x[i]=0xdead;c->x[30]=0xdead;const unsigned k=f==0x7000837a20?7:(unsigned)(f-0x7000001000);assert(k<9);extern unsigned game_shows;return k<game_shows;}
unsigned game_shows;   // the game's Party rows that answer "shown"
int main(void){page(0x7002762000,8192);page(0x7001d57000,4096);uint8_t flag=1;ST64(0x7001d57590,(uint64_t)&flag);
 uint64_t parents=0x7002763140,online=parents+5*0x30,children=0x7002762e10;for(int i=0;i<8*0x30;++i)((uint8_t*)parents)[i]=(uint8_t)i;for(int i=0;i<5*0x30;++i)((uint8_t*)children)[i]=(uint8_t)(i+7);
 ST64(online,0x7000838fcc);ST64(online+8,0);ST16(online+0x10,0x1256);ST64(online+0x18,children);ST32(online+0x20,5);ST8(online+0x28,0);
 uint64_t cb[]={0x838324,0x838404,0x83851c,0x838604,0x8386e4};unsigned ids[]={0x120d,0x14cf,0x120b,0x3bf,0x14d0};for(int i=0;i<5;++i){ST64(children+i*0x30,0x7000000000+cb[i]);ST64(children+i*0x30+8,0);ST16(children+i*0x30+0x10,ids[i]);}
 uint8_t original[8*0x30];memcpy(original,(void*)parents,sizeof original);mod_ui_reset("");mod_menu_reset();initial(object);rt_mod_menu_install((uint64_t)object);assert(LD64((uint64_t)object+0x10c0)==parents);assert(!block);
 mod_menu_support(1);ModMenuEntry e={0},got;strcpy(e.owner,"alpha");strcpy(e.entry,"entry");strcpy(e.page,"preferences");strcpy(e.label,"Original label");assert(!mod_menu_register(&e));assert(!strcmp(mod_menu_register(&e),"full"));publish(MOD_LOADED);rt_mod_menu_install((uint64_t)object);assert(block);assert(LD32(block+5*0x30+0x20)==6);assert(!memcmp((void*)(block+8*0x30),(void*)children,5*0x30));for(int i=0;i<8;++i)if(i!=5)assert(!memcmp((void*)(block+i*0x30),original+i*0x30,0x30));assert(!memcmp((void*)parents,original,sizeof original));
 initial(other);rt_mod_menu_install((uint64_t)other);assert(LD64((uint64_t)other+0x10c0)==block);selected(object);
 uint8_t stack[4096] __attribute__((aligned(16)));for(int mode=0;mode<4;++mode){Cpu c;cpu(&c,(uint64_t)object,stack);Cpu before=c;selected(object);guard=mode!=1;feedback=transition=0;if(mode==2)ST64((uint64_t)object+0x1198,children);if(mode==3)publish(MOD_FAULTED);f_700083aa70(&c);assert(c.x[0]==1&&c.sp==before.sp&&c.x[30]==before.x[30]);for(int i=19;i<30;++i)assert(c.x[i]==before.x[i]);assert(feedback==(unsigned)(mode==2)&&transition==(unsigned)(mode==2));if(mode==0){assert(mod_menu_take(&got));assert(!strcmp(got.owner,"alpha"));}else assert(!mod_menu_take(&got));}
 publish(MOD_LOADED);selected(object);uint64_t view=(uint64_t)object+0x98;ST64(view+0x680+5*0xb8+0x10,0xabc);uint64_t message[2]={1,0x1256};for(unsigned refresh=0;refresh<3;++refresh){Cpu c;cpu(&c,view,stack);c.x[1]=1;c.x[2]=5;c.x[3]=(uint64_t)message;if(refresh==0){ST32((uint64_t)object+0x1188,5);ST32((uint64_t)object+0x1160+5*4,0);c.x[3]=rt_mod_menu_message(view,1,block+5*0x30+0x18,5*0x30,(uint64_t)message);assert(c.x[3]!=(uint64_t)message);}else selected(object);Cpu before=c;f_700066bee8(&c);assert(c.sp==before.sp&&c.x[30]==before.x[30]);for(int i=19;i<30;++i)assert(c.x[i]==before.x[i]);}assert(raw_calls==3&&message_calls==0&&shown>=3);
 ST64(view+0x680+0x10,0xdef);Cpu c;cpu(&c,view,stack);c.x[1]=1;c.x[2]=0;c.x[3]=(uint64_t)message;f_700066bee8(&c);assert(message_calls==1&&raw_calls==3);
 assert(mod_menu_request());assert(!mod_menu_request());rt_mod_menu_invalidate();assert(!mod_menu_take(&got));publish(MOD_FAULTED);initial(other);rt_mod_menu_install((uint64_t)other);assert(LD64((uint64_t)other+0x10c0)==parents);mod_menu_support(0);assert(!mod_menu_snapshot(&got));
 // The runtime's row (mod_menu_runtime_row): a block with it alone, its handler answers, its press; then both rows.
 ModMenuRow row={.label="Return to Squad Leader",.enabled=enabled,.choose=choose};mod_menu_runtime_row(MOD_MENU_ROW_RETURN,&row);
 initial(other);rt_mod_menu_install((uint64_t)other);uint64_t solo=block;assert(LD64((uint64_t)other+0x10c0)==solo&&solo!=parents);assert(LD32(solo+5*0x30+0x20)==6);
 uint64_t own=solo+0x180+5*0x30;assert(LD64(own)==0x7000838fcc&&LD64(own+8)==2&&LD16(own+0x10)==0x1256);assert(!strcmp((const char*)(solo+0x300+48),"Return to Squad Leader"));assert(!memcmp((void*)parents,original,sizeof original));
 {Cpu r={0};r.x[0]=(uint64_t)other+1;r.x[1]=1;en=0;assert(rt_mod_menu_row(&r)&&r.x[0]==0);r.x[0]=(uint64_t)other+1;en=1;assert(rt_mod_menu_row(&r)&&r.x[0]==1);
  r.x[0]=(uint64_t)other+1;r.x[1]=0;assert(rt_mod_menu_row(&r)&&r.x[0]==1);r.x[0]=(uint64_t)other+1;r.x[1]=3;assert(rt_mod_menu_row(&r)&&r.x[0]==0);r.x[0]=(uint64_t)other;assert(!rt_mod_menu_row(&r));
  // op 1 as the list builder drew it: the guard (and any other asker) gets the drawn answer until the next build
  r.x[30]=0x700083a34c;r.x[1]=1;r.x[0]=(uint64_t)other+1;en=1;assert(rt_mod_menu_row(&r)&&r.x[0]==1);
  r.x[30]=0x700083b9e0;r.x[0]=(uint64_t)other+1;en=0;assert(rt_mod_menu_row(&r)&&r.x[0]==1);
  r.x[30]=0x700083a34c;r.x[0]=(uint64_t)other+1;assert(rt_mod_menu_row(&r)&&r.x[0]==0);
  r.x[30]=0x700083b9e0;r.x[0]=(uint64_t)other+1;en=1;assert(rt_mod_menu_row(&r)&&r.x[0]==0);}
 {uint64_t o=(uint64_t)other,v=o+0x98;ST32(o+0x10b0,3);ST32(o+0xda8,1);ST32(o+0x1108,5);ST32(o+0x1190,5);ST32(o+0x1188,6);ST32(o+0x1160+5*4,5);ST64(o+0x1198,own);
  assert(rt_mod_menu_label(v,1,5,0)==solo+0x300+48);assert(rt_mod_menu_message(v,1,solo+5*0x30+0x18,5*0x30,0x77)==solo+0x390+8);
  Cpu d={0};d.x[1]=1;d.x[30]=0x700083a34c;en=0;chosen=0;d.x[0]=o+1;rt_mod_menu_row(&d);assert(rt_mod_menu_select(o)&&!chosen);en=1;assert(rt_mod_menu_select(o)&&!chosen);d.x[0]=o+1;rt_mod_menu_row(&d);en=0;assert(rt_mod_menu_select(o)&&chosen==1);ST32(o+0x1190,4);assert(!rt_mod_menu_select(o));
  mod_menu_support(1);publish(MOD_LOADED);rt_mod_menu_install(o);uint64_t both=block;assert(both!=solo&&LD64(o+0x10c0)==both&&LD32(both+5*0x30+0x20)==7);
  assert(LD64(both+0x180+5*0x30+8)==0&&LD64(both+0x180+6*0x30+8)==2);assert(!strcmp((const char*)(both+0x300),"Original label")&&!strcmp((const char*)(both+0x300+48),"Return to Squad Leader"));
  ST32(o+0x1188,7);ST32(o+0x1160+5*4,5);ST32(o+0x1160+6*4,6);assert(rt_mod_menu_label(v,1,6,0)==both+0x300+48&&rt_mod_menu_label(v,1,5,0)==both+0x300);
  en=1;ST32(o+0x1190,6);ST64(o+0x1198,both+0x180+6*0x30);chosen=0;assert(rt_mod_menu_select(o)&&chosen==1&&!mod_menu_take(&got));
  ST32(o+0x1190,5);ST64(o+0x1198,both+0x180+5*0x30);assert(rt_mod_menu_select(o)&&chosen==1&&mod_menu_take(&got));
  rt_mod_menu_install(o);assert(block==both&&LD64(o+0x10c0)==both);}
 // A row with `ended` (Disconnect): last of three, its text the catalog's, its press the handler's op 6; the menu waits on op 4.
 {ModMenuRow last={.text=UI_NATIVE_DISCONNECT,.enabled=last_on,.open=opens,.ended=ends};uint64_t o=(uint64_t)other,v=o+0x98,was=block;
  mod_menu_runtime_row(MOD_MENU_ROW_DISCONNECT,&last);rt_mod_menu_install(o);uint64_t all=block,own=all+0x180+7*0x30;
  assert(all!=was&&LD32(all+5*0x30+0x20)==8&&LD64(own)==0x7000838fcc&&LD64(own+8)==2<<1&&LD64(own-0x30+8)==1<<1&&LD64(own-0x60+8)==0);
  ST32(o+0x1188,8);ST32(o+0x1160+7*4,7);ST32(o+0x1190,7);ST64(o+0x1198,own);
  uint64_t text=rt_mod_menu_label(v,1,7,0);assert(text==all+0x300+2*48&&!strcmp((const char*)text,"Disconnect")&&rt_mod_menu_label(v,1,6,0)==all+0x300+48);
  assert(rt_mod_menu_message(v,1,all+5*0x30+0x18,7*0x30,0x77)==all+0x390+16);
  Cpu r={0};r.x[30]=0x700083a34c;r.x[0]=o+1;r.x[1]=1;en=0;assert(rt_mod_menu_row(&r)&&r.x[0]==0);r.x[0]=o+2;assert(rt_mod_menu_row(&r)&&r.x[0]==1);   // each row its own answer
  r.x[30]=0x700083b9e0;r.x[0]=o+1;assert(rt_mod_menu_row(&r)&&r.x[0]==0);r.x[0]=o+2;assert(rt_mod_menu_row(&r)&&r.x[0]==1);
  lit=0;r.x[0]=o+2;assert(rt_mod_menu_row(&r)&&r.x[0]==0);lit=1;   // and as it is now, not as drawn
  chosen=opened=0;assert(!rt_mod_menu_select(o)&&!chosen&&!opened);r.x[0]=o+2;r.x[1]=6;assert(rt_mod_menu_row(&r)&&r.x[0]==1&&opened==1);
  over=0;r.x[0]=o+2;r.x[1]=4;assert(rt_mod_menu_row(&r)&&r.x[0]==0);over=1;r.x[0]=o+2;assert(rt_mod_menu_row(&r)&&r.x[0]==1);
  r.x[0]=o+1;r.x[1]=6;assert(rt_mod_menu_row(&r)&&r.x[0]==1&&opened==1);r.x[0]=o+3;assert(!rt_mod_menu_row(&r));
  mod_menu_runtime_row(MOD_MENU_ROW_RETURN,NULL);rt_mod_menu_install(o);assert(LD32(block+5*0x30+0x20)==7&&LD64(block+0x180+6*0x30+8)==2<<1);   // without the row before it
  mod_menu_runtime_row(MOD_MENU_ROW_DISCONNECT,NULL);mod_menu_runtime_row(MOD_MENU_ROW_RETURN,&row);rt_mod_menu_install(o);assert(LD32(block+5*0x30+0x20)==7&&LD64(block+0x180+6*0x30+8)==1<<1);}
 // Rows of mods' pages in Intel's list (mod_screen.h): beside the Online rows, then alone; the Online rows as before.
 {extern int pages;extern int answered[3];uint64_t o=(uint64_t)other,v=o+0x98,intel=0x7002763140+4*0x30,kids=0x7002762f00;pages=2;
  uint64_t was=block;rt_mod_menu_install(o);assert(block==was);   // the Intel table isn't the checked one here: no row for a page, the Online rows stay
  const uint64_t icb[]={0x837ca8,0x837d28,0x837ed0,0x8380a0,0x838144,0x8381c4};const unsigned iid[]={0x3a6,0x3ad,0x3ba,0x3ae,0x1199,0x120e};
  ST64(intel,0x7000838fc0);ST64(intel+8,0);ST16(intel+0x10,0x3a7);ST64(intel+0x18,kids);ST32(intel+0x20,6);ST8(intel+0x28,0);
  for(int j=0;j<6;++j){ST64(kids+j*0x30,0x7000000000+icb[j]);ST64(kids+j*0x30+8,0);ST16(kids+j*0x30+0x10,iid[j]);}
  rt_mod_menu_install(o);uint64_t all=block;assert(all!=was&&LD64(o+0x10c0)==all&&LD32(all+5*0x30+0x20)==7&&LD32(all+4*0x30+0x20)==8&&LD32(intel+0x20)==6);
  uint64_t list=LD64(all+4*0x30+0x18);assert(list!=kids&&!memcmp((void*)list,(void*)kids,6*0x30));
  for(int k=0;k<2;++k){uint64_t row=list+(6+k)*0x30;assert(LD64(row)==0x7000838fc0&&LD64(row+8)==(uint64_t)(3+k)<<1&&LD16(row+0x10)==0x3a7);}
  ST32(o+0x1108,4);ST32(o+0x1190,6);ST32(o+0x1188,8);ST32(o+0x1160+6*4,6);ST32(o+0x1160+7*4,7);ST64(o+0x1198,list+6*0x30);
  uint64_t cap=rt_mod_menu_label(v,1,6,0),second=rt_mod_menu_label(v,1,7,0);assert(cap&&second&&!strcmp((const char*)cap,"Page 0")&&!rt_mod_menu_label(v,1,5,0));
  assert(strlen((const char*)second)==62&&!strncmp((const char*)second,"Page 1 ",7));   // cut to its 64 bytes, before the letter that would not fit
  assert(rt_mod_menu_message(v,1,all+4*0x30+0x18,6*0x30,0x77)!=0x77&&rt_mod_menu_message(v,1,all+4*0x30+0x18,5*0x30,0x77)==0x77&&rt_mod_menu_message(v,1,all+4*0x30+0x18,8*0x30,0x77)==0x77);
  chosen=0;assert(!rt_mod_menu_select(o)&&!chosen);   // its press is the handler's (rt_mod_screen_row)
  for(int k=0;k<2;++k){Cpu r={0};r.x[0]=o+3+k;r.x[1]=6;assert(rt_mod_screen_row(&r)&&r.x[0]==42&&answered[0]==0&&answered[1]==k&&answered[2]==6);}
  {Cpu r={0};r.x[0]=o;r.x[1]=6;answered[1]=9;assert(!rt_mod_screen_row(&r)&&r.x[0]==o);for(int t=1;t<8;++t)if(t<3||t>5){r.x[0]=o+t;assert(!rt_mod_screen_row(&r)&&r.x[0]==o+t&&answered[1]==9);}}   // 1 and 2 are other rows' marks
  ST32(o+0x1108,5);assert(rt_mod_menu_label(v,1,6,0)==all+0x300+48&&rt_mod_menu_label(v,1,5,0)==all+0x300);
  mod_menu_support(0);mod_menu_runtime_row(MOD_MENU_ROW_RETURN,NULL);rt_mod_menu_install(o);assert(block!=all&&LD32(block+4*0x30+0x20)==8&&LD32(block+5*0x30+0x20)==5&&LD64(block+5*0x30+0x18)==0x7002762e10);
  uint64_t two=block;pages=1;rt_mod_menu_install(o);assert(block!=two&&LD32(block+4*0x30+0x20)==7&&LD64(o+0x10c0)==block);   // one was turned off
  // the hook stands before the handler: a page's row never reaches it, another row does
  Cpu r;cpu(&r,o+3,stack);r.x[1]=0;f_7000838fc0(&r);assert(r.x[0]==42);cpu(&r,o,stack);r.x[1]=3;f_7000838fc0(&r);assert(r.x[0]==0);cpu(&r,o,stack);r.x[1]=1;f_7000838fc0(&r);assert(r.x[0]==1);
  pages=0;
  // A page in Party's list: after Soul Voices, with Status and Return to Skell behind it; beside Intel's, then alone.
  extern int party,row10;const uint64_t list9=0x7002762010,par=0x7002763140;party=1;uint64_t before=block;
  rt_mod_menu_install(o);assert(block==before&&LD64(o+0x10c0)==before);   // Party's table isn't the checked one here either
  for(int j=0;j<9;++j){ST64(list9+j*0x30,0x7000001000+j);ST64(list9+j*0x30+8,0);ST16(list9+j*0x30+0x10,0x100+j);}
  ST16(list9+6*0x30+0x10,0x3b6);ST64(list9+7*0x30,0x7000837a20);ST16(list9+7*0x30+0x10,0x1071);ST64(par+0x18,list9);ST32(par+0x20,9);
  rt_mod_menu_install(o);uint64_t pb=block,ten=LD64(pb+0x18);assert(pb!=before&&LD64(o+0x10c0)==pb&&LD32(pb+0x20)==10&&LD32(par+0x20)==9&&LD32(pb+4*0x30+0x20)==6);
  assert(!memcmp((void*)ten,(void*)list9,7*0x30)&&!memcmp((void*)(ten+8*0x30),(void*)(list9+7*0x30),2*0x30));
  assert(LD64(ten+7*0x30)==0x7000838fc0&&LD64(ten+7*0x30+8)==5<<1&&LD16(ten+7*0x30+0x10)==0x3a7);
  ST32(o+0x1108,0);ST32(o+0x1188,10);for(unsigned j=0;j<10;++j)ST32(o+0x1160+j*4,j);
  assert(!strcmp((const char*)rt_mod_menu_label(v,1,7,0),"Page 0")&&!rt_mod_menu_label(v,1,6,0)&&!rt_mod_menu_label(v,1,9,0)&&!rt_mod_menu_label(v,1,10,0));
  ST32(o+0x1160+6*4,7);assert(rt_mod_menu_label(v,1,6,0));   // one of the game's is hidden: a row further up
  assert(rt_mod_menu_message(v,1,pb+0x18,7*0x30,0x77)!=0x77&&rt_mod_menu_message(v,1,pb+0x18,6*0x30,0x77)==0x77&&rt_mod_menu_message(v,1,pb+0x18,8*0x30,0x77)==0x77);
  for(int t=0;t<3;++t){   // shown: with the tenth row; without it only while the game shows eight or fewer
   row10=t==0;game_shows=t==2?8:9;Cpu r={0};r.x[0]=o+5;r.x[1]=0;r.x[18]=18;r.x[30]=30;assert(rt_mod_screen_row(&r)&&r.x[0]==(t==1?0:42)&&r.x[18]==18&&r.x[30]==30);}
  {Cpu r={0};r.x[0]=o+5;r.x[1]=6;assert(rt_mod_screen_row(&r)&&r.x[0]==42&&answered[0]==1&&answered[1]==0&&answered[2]==6);}
  party=0;initial(other);rt_mod_menu_install(o);assert(LD64(o+0x10c0)==par);}
 // Feats' row stands ahead of the pages, with its own mark; with both pages the list has the nine rows it shows.
 {extern int feats,pages;extern int answered[3];uint64_t o=(uint64_t)other,v=o+0x98;feats=1;pages=0;
  rt_mod_menu_install(o);uint64_t lone=block,list=LD64(lone+4*0x30+0x18);assert(LD32(lone+4*0x30+0x20)==7&&LD64(list+6*0x30)==0x7000838fc0&&LD64(list+6*0x30+8)==2<<1);
  ST32(o+0x1108,4);ST32(o+0x1188,7);ST32(o+0x1160+6*4,6);const char *cap=(const char*)rt_mod_menu_label(v,1,6,0);assert(cap&&!strcmp(cap,"Feats"));
  pages=2;rt_mod_menu_install(o);uint64_t full=block;list=LD64(full+4*0x30+0x18);assert(full!=lone&&LD32(full+4*0x30+0x20)==9);
  for(int k=0;k<3;++k)assert(LD64(list+(6+k)*0x30)==0x7000838fc0&&LD64(list+(6+k)*0x30+8)==(uint64_t)(2+k)<<1);
  ST32(o+0x1188,9);for(int k=6;k<9;++k)ST32(o+0x1160+k*4,(uint32_t)k);
  assert(!strcmp((const char*)rt_mod_menu_label(v,1,6,0),"Feats")&&!strcmp((const char*)rt_mod_menu_label(v,1,7,0),"Page 0")&&!strncmp((const char*)rt_mod_menu_label(v,1,8,0),"Page 1 ",7));
  assert(rt_mod_menu_message(v,1,full+4*0x30+0x18,8*0x30,0x77)!=0x77&&rt_mod_menu_message(v,1,full+4*0x30+0x18,9*0x30,0x77)==0x77);
  {   // and a page in Party's list with them: each list has its rows and marks, each row its words
   extern int party,row10;party=row10=1;rt_mod_menu_install(o);const uint64_t all=block,intel=LD64(all+4*0x30+0x18),ten=LD64(all+0x18);
   assert(all!=full&&LD64(o+0x10c0)==all&&LD32(all+4*0x30+0x20)==9&&LD32(all+0x20)==10&&LD64(ten+7*0x30)==0x7000838fc0&&LD64(ten+7*0x30+8)==5<<1);
   for(int k=0;k<3;++k)assert(LD64(intel+(6+k)*0x30)==0x7000838fc0&&LD64(intel+(6+k)*0x30+8)==(uint64_t)(2+k)<<1);
   assert(!strcmp((const char*)rt_mod_menu_label(v,1,6,0),"Feats")&&!strcmp((const char*)rt_mod_menu_label(v,1,7,0),"Page 0")&&!strncmp((const char*)rt_mod_menu_label(v,1,8,0),"Page 1 ",7));
   ST32(o+0x1108,0);ST32(o+0x1188,10);for(unsigned k=0;k<10;++k)ST32(o+0x1160+k*4,k);
   assert(!strcmp((const char*)rt_mod_menu_label(v,1,7,0),"Page 0")&&!rt_mod_menu_label(v,1,6,0)&&!rt_mod_menu_label(v,1,8,0));
   assert(rt_mod_menu_message(v,1,all+0x18,7*0x30,0x77)!=0x77&&rt_mod_menu_message(v,1,all+4*0x30+0x18,8*0x30,0x77)==0x77);   // of the open list alone
   ST32(o+0x1108,4);assert(rt_mod_menu_message(v,1,all+4*0x30+0x18,8*0x30,0x77)!=0x77&&rt_mod_menu_message(v,1,all+0x18,7*0x30,0x77)==0x77);
   // every row there is: the Online row's three beside Feats, both pages and Party's page; no list's words or captions reach into another's
   ModMenuRow last={.text=UI_NATIVE_DISCONNECT};mod_menu_support(1);publish(MOD_LOADED);mod_menu_runtime_row(MOD_MENU_ROW_RETURN,&row);mod_menu_runtime_row(MOD_MENU_ROW_DISCONNECT,&last);
   rt_mod_menu_install(o);const uint64_t most=block;rt_mod_menu_install(o);assert(most!=all&&block==most&&LD64(o+0x10c0)==most);   // the same rows: the same block
   assert(LD32(most+5*0x30+0x20)==8&&LD32(most+4*0x30+0x20)==9&&LD32(most+0x20)==10);
   static const struct {unsigned row,at,n;const char *text;} each[]={{5,5,8,"Original label"},{5,6,8,"Return to Squad Leader"},{5,7,8,"Disconnect"},{4,6,9,"Feats"},{4,7,9,"Page 0"},{4,8,9,"Page 1 "},{0,7,10,"Page 0"}};
   uint64_t words[7];
   for(int k=0;k<7;++k){
    ST32(o+0x1108,each[k].row);ST32(o+0x1188,each[k].n);for(unsigned j=0;j<each[k].n;++j)ST32(o+0x1160+j*4,j);
    const char *t=(const char*)rt_mod_menu_label(v,1,each[k].at,0);assert(t&&!strncmp(t,each[k].text,strlen(each[k].text)));
    words[k]=rt_mod_menu_message(v,1,most+each[k].row*0x30+0x18,each[k].at*0x30,0x77);assert(words[k]!=0x77&&!(words[k]&7)&&LD64(words[k])==1);
    for(int j=0;j<k;++j)assert(words[j]!=words[k]);}
   mod_menu_support(0);mod_menu_runtime_row(MOD_MENU_ROW_DISCONNECT,NULL);mod_menu_runtime_row(MOD_MENU_ROW_RETURN,NULL);ST32(o+0x1108,4);ST32(o+0x1188,9);
   party=0;rt_mod_menu_install(o);}
  {Cpu r={0};r.x[0]=o+3;r.x[1]=6;assert(rt_mod_screen_row(&r)&&answered[1]==0);r.x[0]=o+2;assert(!rt_mod_screen_row(&r)&&r.x[0]==o+2);}   // the first page is page 0 still; Feats' press is rt_feats_row's
  for(uint64_t t=2;t<4;++t){Cpu r;cpu(&r,o+t,stack);r.x[1]=6;f_7000838fc0(&r);assert(r.x[0]==(t==2?43:42));}   // both hooks stand there, each for its own rows
  feats=0;rt_mod_menu_install(o);assert(block!=full&&LD32(block+4*0x30+0x20)==8);   // Feats was turned off, the pages stay
  pages=0;}
 mod_menu_runtime_row(MOD_MENU_ROW_RETURN,NULL);
 puts("menu adapter: mods' pages beside the Online rows and alone, runtime row alone and beside the mod row, its handler answers and press; disabled five rows, immutable six, originals intact, selection guards, owner fault, labels/refresh, cancellation, X19-X30/SP passed");
}
