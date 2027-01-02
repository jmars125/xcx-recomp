// Checked XCX DE 2.0.0 main-menu child adapters: up to three rows after the Online row's five (a registered mod page,
// mod_menu.c, and the runtime's own two, mod_menu_runtime_row), after Intel's six Feats (feats.c) and the mods' pages
// (mod_screen.h), nine rows at most in both, and one page in Party's list, its tenth row (party_row10.h). They share one copy of
// the eight parent rows, and each list can be installed without the others. All guest access is synchronous on the menu's own thread.
#include "host.h"
#include "mod_menu.h"
#include "mod_screen.h"
#include "party_layout.h"
#include "party_row10.h"
#include "feats.h"
#include "feats_tutorial.h"
#include "ui_text.h"
#include "test_hooks.h"
#include <stdatomic.h>
#include <string.h>
#if __has_include("mod_menu_config.h")
#include "mod_menu_config.h"
#else
#define MOD_MENU_HOOKS 0
#endif
extern const char rt_game_name[];
#define MAIN 0x7000000000ull
// The game's tables (docs/menu-rows.md): eight parent rows, the Online row's five children, the Intel row's six.
#define PARENTS (MAIN+0x2763140)
#define ONLINE_KIDS (MAIN+0x2762e10)
#define INTEL_KIDS (MAIN+0x2762f00)
enum {PARTY_ROW=0,INTEL_ROW=4,ONLINE_ROW=5};
static atomic_flag init_lock=ATOMIC_FLAG_INIT;
static atomic_uintptr_t storage;
// Eight parent descriptors, the five Online children and up to three rows of ours, their copied captions and stand-in
// message words, process lifetime. The rows of ours: the registered mod page's (0), then the runtime's own in their
// order (mod_menu_runtime_row: 1 on). After them Intel's six children, Feats and the pages of mods, their
// captions and their words. A block is built for one set of rows; another set gets a new one, so a list the menu still
// holds stays as it was built.
#define PARENTS_SIZE (8*0x30)
enum {OURS=1+MOD_MENU_RUNTIME_ROWS};
#define CHILDREN_SIZE ((5+OURS)*0x30)
#define CAPTIONS (PARENTS_SIZE+CHILDREN_SIZE)
#define WORDS (CAPTIONS+OURS*48)
#define LAYOUT (WORDS+OURS*8)   // u32: the child index of each row of ours or -1, then the pages' number, Feats' and Party's
#define INTEL (LAYOUT+((OURS+3)*4+15)/16*16)
enum {INTEL_OWN=6,INTEL_MORE=1+MOD_ROWS_INTEL};
#define INTEL_CAPTION (INTEL+(INTEL_OWN+INTEL_MORE)*0x30)
#define INTEL_WORD (INTEL_CAPTION+INTEL_MORE*64)
// Then Party's nine with a mod's page after Soul Voices, its caption and its word. Return to Skell, the last, is the tenth child then.
#define PARTY (INTEL_WORD+INTEL_MORE*8)
enum {PARTY_OWN=9,PARTY_AT=7};
#define PARTY_CAPTION (PARTY+(PARTY_OWN+MOD_ROWS_PARTY)*0x30)
#define PARTY_WORD (PARTY_CAPTION+64)
#define BLOCK_SIZE (PARTY_WORD+16)   // the label setter's other hook reads the word after it (rt_load_menu_label)
_Static_assert(MOD_ROWS_PARTY==1,"the block has room for one");
// A page's row runs Intel's own plain parent handler (main+0x838fc0) with PAGE_TAG and its place among the pages as the
// `this` adjustment, for the hook at that handler's entry (rt_mod_screen_row). The game's objects lie on 8 bytes.
enum {PAGE_TAG=3,PARTY_TAG=PAGE_TAG+MOD_ROWS_INTEL};   // below them: Feats, which goes through the same handler (FEATS_ROW_TAG, rt_feats_row)
_Static_assert(!(WORDS&15)&&!(OURS*8&7)&&!((INTEL-LAYOUT)&7),"words and descriptors lie on 8 bytes");
_Static_assert(5+OURS<=9,"a list shows nine rows");
_Static_assert(PARTY_TAG+MOD_ROWS_PARTY<=8,"the tag is below the menu's alignment");
_Static_assert(INTEL_OWN+INTEL_MORE<=9,"a list shows nine rows");
_Static_assert(FEATS_ROW_TAG<PAGE_TAG,"Feats has a tag of its own");
// A row of the runtime's runs the game's plain parent handler (main+0x838fcc, which answers every op but 3) with a `this`
// adjusted by its place, one byte or two. The game's objects lie on 8 bytes, so the handler's hook (rt_mod_menu_row)
// knows the row by it and answers for it: op 0 shown, op 1 enabled (the list builder main+0x83a180 greys a row whose op 1 is
// false, main+0x66bf80, and its press guard main+0x83b998 refuses it with the game's own sound). The press itself is
// rt_mod_menu_select's, or for a row with `ended` the handler's op 6, and op 4 asks whether what it opened is over. The
// adjustment is stored shifted left by one, bit 0 clear (not virtual).
#define RUNTIME_THIS 1   // the first row's; the next ones follow
_Static_assert(RUNTIME_THIS+MOD_MENU_RUNTIME_ROWS<=8,"the tag is below the menu's alignment");
// A runtime row's op 1 as the list builder drew it (main+0x83a180 asks at main+0x83a348, returning to BUILDER_ASKS),
// -1 before a build. The row's answer can change while the list is open (co-op's range: its update runs under the
// open main menu, #687), so the press guard main+0x83b998 and rt_mod_menu_select take the drawn answer: a row drawn
// greyed is refused with the game's sound and a row drawn white is chosen. The next build asks again. A row with `ended`
// answers as it is now instead: the game draws the list again after what the row opened.
#define BUILDER_ASKS (MAIN+0x83a34c)
static atomic_int row_drawn[MOD_MENU_RUNTIME_ROWS]={-1,-1};
_Static_assert(MOD_MENU_RUNTIME_ROWS==2,"row_drawn starts at -1");
int rt_mod_menu_capable(void){return MOD_MENU_HOOKS&&!strcmp(rt_game_name,"2.0.0");}
static int readable(uint64_t p,uint64_t n){RtMemoryInfo i;return p&&n&&p<=UINT64_MAX-n&&!mem_query(p,&i)&&p>=i.base&&p-i.base<=i.size&&n<=i.size-(p-i.base)&&(i.perm&1);}
static int installed(uint64_t c,uint64_t block){return block&&readable(c,0x1568)&&LD64(c+0x10c0)==block&&LD32(c+0x10c8)==8;}
// The child index of a row of ours in a block, or -1: mod 0, the runtime's 1 on (Online).
static int row_at(uint64_t b,int which){return b?(int)(int32_t)LD32(b+LAYOUT+4*which):-1;}
static int online_matches(void){
 const uint64_t cb[]={0x838324,0x838404,0x83851c,0x838604,0x8386e4};const unsigned ids[]={0x120d,0x14cf,0x120b,0x3bf,0x14d0};
 uint64_t online=PARENTS+ONLINE_ROW*0x30;
 int ok=readable(ONLINE_KIDS,5*0x30)&&LD64(online)==MAIN+0x838fcc&&LD64(online+8)==0&&LD16(online+0x10)==0x1256&&LD64(online+0x18)==ONLINE_KIDS&&LD32(online+0x20)==5&&LD8(online+0x28)==0;
 for(int j=0;j<5&&ok;++j)ok=LD64(ONLINE_KIDS+j*0x30)==MAIN+cb[j]&&LD64(ONLINE_KIDS+j*0x30+8)==0&&LD16(ONLINE_KIDS+j*0x30+0x10)==ids[j];
 return ok;
}
// Intel's six children, built by main+0x836368; Achievements (label 0x120e) is the last.
static int intel_matches(void){
 const uint64_t cb[]={0x837ca8,0x837d28,0x837ed0,0x8380a0,0x838144,0x8381c4};const unsigned ids[]={0x3a6,0x3ad,0x3ba,0x3ae,0x1199,0x120e};
 uint64_t intel=PARENTS+INTEL_ROW*0x30;
 int ok=readable(INTEL_KIDS,6*0x30)&&LD64(intel)==MAIN+0x838fc0&&LD64(intel+8)==0&&LD16(intel+0x10)==0x3a7&&LD64(intel+0x18)==INTEL_KIDS&&LD32(intel+0x20)==6&&LD8(intel+0x28)==0;
 for(int j=0;j<6&&ok;++j)ok=LD64(INTEL_KIDS+j*0x30)==MAIN+cb[j]&&LD64(INTEL_KIDS+j*0x30+8)==0&&LD16(INTEL_KIDS+j*0x30+0x10)==ids[j];
 return ok;
}
// Party's nine: Ground Gear, Fashion Gear, the Skell gear page, Arts, Skills, Classes, Soul Voices, Status, Return to Skell. Known by where
// Soul Voices and Status stand.
static int party_matches(void){
 uint64_t party=PARENTS+PARTY_ROW*0x30,kids=LD64(party+0x18);
 return LD32(party+0x20)==PARTY_OWN&&readable(kids,PARTY_OWN*0x30)&&LD16(kids+(PARTY_AT-1)*0x30+0x10)==0x3b6&&LD64(kids+PARTY_AT*0x30)==MAIN+0x837a20&&LD64(kids+PARTY_AT*0x30+8)==0&&LD16(kids+PARTY_AT*0x30+0x10)==0x1071;
}
// How many pages Intel's list has in a block.
static int pages_of(uint64_t b){return b?(int)LD32(b+LAYOUT+4*OURS):0;}
// Whether it has the Feats row, ahead of them.
static int feats_of(uint64_t b){return b?(int)LD32(b+LAYOUT+4*OURS+4):0;}
// Whether Party's list has its page.
static int party_of(uint64_t b){return b?(int)LD32(b+LAYOUT+4*OURS+8):0;}
// UTF-8 text cut to fit n bytes with its terminator, never inside a character.
static void caption(uint64_t to,const char *s,size_t n){size_t k=strlen(s);if(k>n-1){k=n-1;while(k&&((unsigned char)s[k]&0xc0)==0x80)--k;}memcpy((void*)(uintptr_t)to,s,k);ST8(to+k,0);}
static const char *row_text(const ModMenuRow *r){return r->label?r->label:ui_text(r->text);}
void rt_mod_menu_install(uint64_t c){
 mod_menu_invalidate();for(int k=0;k<MOD_MENU_RUNTIME_ROWS;++k)atomic_store_explicit(&row_drawn[k],-1,memory_order_release);ModMenuEntry e;if(!rt_mod_menu_capable()||!readable(c,0x1568))return;
 mod_screen_rows_update();
 int mod=mod_menu_snapshot(&e),pages=mod_screen_rows(MOD_LIST_INTEL),party=mod_screen_rows(MOD_LIST_PARTY),feats=!!feats_on(),own=0;
 const ModMenuRow *rows[MOD_MENU_RUNTIME_ROWS];for(int k=0;k<MOD_MENU_RUNTIME_ROWS;++k)own+=(rows[k]=mod_menu_runtime_row_get(k))!=NULL;
 if(!mod&&!own&&!pages&&!party&&!feats)return;
 if(atomic_flag_test_and_set_explicit(&init_lock,memory_order_acquire))return;
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire);
 // The game's own table, held by the menu now or replaced by an earlier block of ours; anything else (a changed table)
 // installs nothing. The Online, the Intel and the Party rows are checked apart, so each can be installed without the others.
 uint64_t held=LD64(c+0x10c0);
 if(LD32(c+0x10c8)!=8||(held!=PARENTS&&(!b||held!=b))||!readable(PARENTS,PARENTS_SIZE))goto done;
 if((mod||own)&&!online_matches()){mod=own=0;memset(rows,0,sizeof rows);}
 if((pages||feats)&&!intel_matches()){pages=feats=0;static int said;if(!said)said=1,rt_log("mods menu: Intel's rows are not the checked 2.0.0 table; no Feats row and no row for a mod's page");}
 if(party&&!party_matches()){party=0;static int said;if(!said)said=1,rt_log("mod screen: Party's rows are not the checked 2.0.0 table; no row for a mod's page");}
 if(!mod&&!own&&!pages&&!party&&!feats)goto done;
 int same=b&&(row_at(b,0)>=0)==mod&&pages_of(b)==pages&&feats_of(b)==feats&&party_of(b)==party;
 for(int k=0;k<MOD_MENU_RUNTIME_ROWS;++k)same=same&&(row_at(b,1+k)>=0)==(rows[k]!=NULL);
 if(!same)b=0;   // another set of rows: another block
 if(!b){
  void *owned=mem_kernel_alloc(BLOCK_SIZE,16);if(!owned)goto done;
  memset(owned,0,BLOCK_SIZE);b=(uint64_t)(uintptr_t)owned;memcpy(owned,(void*)(uintptr_t)PARENTS,PARENTS_SIZE);
  int n=5;for(int which=0;which<OURS;++which)ST32(b+LAYOUT+4*which,(uint32_t)-1);
  if(mod||own){
   memcpy((char*)owned+PARENTS_SIZE,(void*)(uintptr_t)ONLINE_KIDS,5*0x30);
   if(mod){ST32(b+LAYOUT,(uint32_t)n);uint64_t row=b+PARENTS_SIZE+n++*0x30;ST64(row,MAIN+0x838fcc);ST16(row+0x10,0x1256);caption(b+CAPTIONS,e.label,48);ST64(b+WORDS,1);}
   for(int k=0;k<MOD_MENU_RUNTIME_ROWS;++k)if(rows[k]){
    ST32(b+LAYOUT+4*(1+k),(uint32_t)n);uint64_t row=b+PARENTS_SIZE+n++*0x30;
    ST64(row,MAIN+0x838fcc);ST64(row+8,(uint64_t)(RUNTIME_THIS+k)<<1);ST16(row+0x10,0x1256);ST64(b+WORDS+8*(1+k),1);
   }
   ST64(b+ONLINE_ROW*0x30+0x18,b+PARENTS_SIZE);ST32(b+ONLINE_ROW*0x30+0x20,(uint32_t)n);
   rt_log("mods menu: owned Online child descriptors ready (%d rows)",n);
  }
  if(feats||pages){
   // Feats, then the pages: the plain parent handler with a mark of ours as the this adjustment, which the hooks at its entry answer for.
   memcpy((void*)(uintptr_t)(b+INTEL),(void*)(uintptr_t)INTEL_KIDS,INTEL_OWN*0x30);
   for(int k=0;k<feats+pages;++k){
    uint64_t row=b+INTEL+(INTEL_OWN+k)*0x30,tag=k<feats?FEATS_ROW_TAG:PAGE_TAG+k-feats;
    ST64(row,MAIN+0x838fc0);ST64(row+8,tag<<1);ST16(row+0x10,0x3a7);ST64(b+INTEL_WORD+8*k,1);
   }
   ST64(b+INTEL_ROW*0x30+0x18,b+INTEL);ST32(b+INTEL_ROW*0x30+0x20,(uint32_t)(INTEL_OWN+feats+pages));
   rt_log("mods menu: owned Intel child descriptors ready (%d rows)",INTEL_OWN+feats+pages);
  }
  if(party){
   const uint64_t kids=LD64(PARENTS+PARTY_ROW*0x30+0x18),row=b+PARTY+PARTY_AT*0x30;
   memcpy((void*)(uintptr_t)(b+PARTY),(void*)(uintptr_t)kids,PARTY_AT*0x30);
   memcpy((void*)(uintptr_t)(row+0x30),(void*)(uintptr_t)(kids+PARTY_AT*0x30),(PARTY_OWN-PARTY_AT)*0x30);
   ST64(row,MAIN+0x838fc0);ST64(row+8,(uint64_t)PARTY_TAG<<1);ST16(row+0x10,0x3a7);ST64(b+PARTY_WORD,1);
   ST64(b+PARTY_ROW*0x30+0x18,b+PARTY);ST32(b+PARTY_ROW*0x30+0x20,PARTY_OWN+1);
   rt_log("mods menu: owned Party child descriptors ready (%d rows)",PARTY_OWN+1);
  }
  ST32(b+LAYOUT+4*OURS,(uint32_t)pages);ST32(b+LAYOUT+4*OURS+4,(uint32_t)feats);ST32(b+LAYOUT+4*OURS+8,(uint32_t)party);
  atomic_store_explicit(&storage,(uintptr_t)b,memory_order_release);
 }
 // each build: the game's language can have changed
 for(int k=0;k<MOD_MENU_RUNTIME_ROWS;++k)if(rows[k])caption(b+CAPTIONS+48*(1+k),row_text(rows[k]),48);
 if(feats)caption(b+INTEL_CAPTION,folder_text(&feats_row_text,0),64);
 for(int k=0;k<pages;++k)caption(b+INTEL_CAPTION+64*(feats+k),mod_screen_label(MOD_LIST_INTEL,k),64);
 if(party)caption(b+PARTY_CAPTION,mod_screen_label(MOD_LIST_PARTY,0),64);
 ST64(c+0x10c0,b);
 if(mod||own)rt_log("mods menu: installed %d extra Online row%s",mod+own,mod+own>1?"s":"");
 if(feats)rt_log("feats: installed its Intel row");
 if(pages)rt_log("mod screen: %d Intel row%s",pages,pages>1?"s":"");
 if(party)rt_log("mod screen: a Party row");
done:
 atomic_flag_clear_explicit(&init_lock,memory_order_release);
}
uint64_t rt_mod_menu_message(uint64_t view,uint64_t level,uint64_t span,uint64_t offset,uint64_t original){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire),c=view-0x98;
 if(level!=1||!installed(c,b))return original;
 unsigned row=LD32(c+0x1108);
 if(row==INTEL_ROW&&span==b+INTEL_ROW*0x30+0x18&&offset>=INTEL_OWN*0x30&&offset<(uint64_t)(INTEL_OWN+feats_of(b)+pages_of(b))*0x30&&offset%0x30==0)return b+INTEL_WORD+8*(offset/0x30-INTEL_OWN);
 if(row==PARTY_ROW&&party_of(b)&&span==b+PARTY_ROW*0x30+0x18&&offset==PARTY_AT*0x30)return b+PARTY_WORD;
 if(row!=ONLINE_ROW||span!=b+ONLINE_ROW*0x30+0x18)return original;
 for(int which=0;which<OURS;++which)if(row_at(b,which)>=0&&offset==(uint64_t)row_at(b,which)*0x30)return b+WORDS+8*which;
 return original;
}
uint64_t rt_mod_menu_label(uint64_t view,uint64_t level,uint64_t visible,uint64_t message){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire),c=view-0x98;
 if(level!=1||visible>=10||!installed(c,b))return 0;
 unsigned row=LD32(c+0x1108);
 const int intel=row==INTEL_ROW,party=row==PARTY_ROW,n=intel?feats_of(b)+pages_of(b):party?party_of(b):row==ONLINE_ROW?OURS:0;
 for(int which=0;which<n;++which){
  const int at=intel?INTEL_OWN+which:party?PARTY_AT:row_at(b,which);
  if(at<0)continue;
  uint64_t word=intel?b+INTEL_WORD+8*which:party?b+PARTY_WORD:b+WORDS+8*which,cap=intel?b+INTEL_CAPTION+64*which:party?b+PARTY_CAPTION:b+CAPTIONS+48*which;
  if(message!=word&&(visible>=LD32(c+0x1188)||(int)LD32(c+0x1160+visible*4)!=at))continue;
  // The game menu reader (test hook) logs what the row shows; the label setter has just recorded the placeholder.
  if(TEST_HOOKS_ON())game_menu_label_text((uint32_t)level,(uint32_t)visible,(const char*)(uintptr_t)cap);
  return cap;
 }
 return 0;
}
int rt_mod_menu_select(uint64_t c){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire);
 if(!installed(c,b)||LD32(c+0x10b0)!=3||LD32(c+0xda8)!=1||LD32(c+0x1108)!=5)return 0;
 unsigned visible=LD32(c+0x1190);if(visible>=9||visible>=LD32(c+0x1188))return 0;
 for(int which=0;which<OURS;++which){
  int at=row_at(b,which);
  if(at<0||LD64(c+0x1198)!=b+PARENTS_SIZE+at*0x30||(int)LD32(c+0x1160+visible*4)!=at)continue;
  // Installed synthetic rows never fall into the original guest action lifecycle, even after owner loss. The game's
  // guard (main+0x83b998) has asked the row's op 1 before this and refused a greyed row with its own sound.
  if(which==0){int accepted=mod_menu_request();rt_log("mods menu: requested registered page (%s)",accepted?"accepted":"unavailable");}
  else{const ModMenuRow *own=mod_menu_runtime_row_get(which-1);int drawn=atomic_load_explicit(&row_drawn[which-1],memory_order_acquire);
   if(own&&own->ended)return 0;   // the handler's op 6 opens it, and the menu waits
   if(own&&(drawn>=0?drawn:(!own->enabled||own->enabled()))&&own->choose)own->choose();rt_log("mods menu: chose the runtime's row");}
  return 1;
 }
 return 0;
}
// The plain parent handler main+0x838fcc (hook at its entry): a row of the runtime's, known by its tag, gets its
// callbacks' answers to ops 0 and 1, and with `ended` to 6 (its press) and 4 (asked each frame while the menu waits);
// every other row the handler's own. 1 when answered, in x0.
int rt_mod_menu_row(Cpu *c){
 const int k=(int)(c->x[0]&7)-RUNTIME_THIS;
 if(k<0||k>=MOD_MENU_RUNTIME_ROWS)return 0;
 const ModMenuRow *own=mod_menu_runtime_row_get(k);unsigned op=(unsigned)c->x[1];
 int yes=op!=3;
 if(own){
  if(op==0)yes=!own->shown||own->shown();
  else if(op==1){
   if(c->x[30]==BUILDER_ASKS){yes=!own->enabled||own->enabled();atomic_store_explicit(&row_drawn[k],yes,memory_order_release);}
   else if(own->ended)yes=!own->enabled||own->enabled();   // the list is drawn again after what it opened
   else{int drawn=atomic_load_explicit(&row_drawn[k],memory_order_acquire);yes=drawn>=0?drawn:(!own->enabled||own->enabled());}
  }else if(op==6&&own->ended){rt_log("mods menu: opened the runtime's row");own->open(c);}
  else if(op==4&&own->ended)yes=own->ended(c);
 }
 c->x[0]=(uint64_t)yes;return 1;
}
// Whether Party's list has a place for the page: always with the tenth row (party_row10.c), else while one of the game's nine is not shown.
static int party_fits(Cpu *c,uint64_t menu){
 uint64_t b=atomic_load_explicit(&storage,memory_order_acquire);
 if(!installed(menu,b)||!party_of(b))return 0;
 if(party_row10_ready(menu+0x98))return 1;
 int shown=0;uint64_t saved[19],lr=c->x[30];memcpy(saved,c->x,sizeof saved);
 for(int i=0;i<=PARTY_OWN;++i){
  const uint64_t row=b+PARTY+i*0x30,adj=LD64(row+8);
  if(i!=PARTY_AT)shown+=adj&1?1:(int)(rt_call(c,LD64(row),2,menu+(adj>>1),0ull)&1);   // no row of this list has a virtual handler
 }
 memcpy(c->x,saved,sizeof saved);c->x[30]=lr;
 if(shown<9)return 1;
 static int said;if(!said)said=1,rt_log("mod screen: the Party list has no place left (nine rows shown); the mod's row is hidden%s",party_layout_next_start()?" until the game starts again":"");
 return 0;
}
// Intel's plain parent handler main+0x838fc0 (hook at its entry): a page's row, known by its tag, is answered here, its
// press too; every other row by the handler. 1 when answered, in x0.
int rt_mod_screen_row(Cpu *c){
 const int i=(int)(c->x[0]&7)-PAGE_TAG;const uint32_t op=(uint32_t)c->x[1];
 if(i==PARTY_TAG-PAGE_TAG){c->x[0]=(uint64_t)(op==0&&!party_fits(c,c->x[0]-PARTY_TAG)?0:mod_screen_answer(MOD_LIST_PARTY,0,op));return 1;}
 if(i<0||i>=MOD_ROWS_INTEL)return 0;
 c->x[0]=(uint64_t)mod_screen_answer(MOD_LIST_INTEL,i,op);return 1;
}
void rt_mod_menu_invalidate(void){mod_menu_invalidate();}
