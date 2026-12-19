#pragma once
// A mod.json's top-level members, for runtime/mod_package.c (json_manifest) and runtime/mod_library.c (script_mod):
// one reader, so the Lua host and the Mods tab agree on what names a script.
#include <stddef.h>
#include <string.h>

static inline const char *json_value(const char *s,const char *end,const char *key,int *string,size_t *n) {
    int depth=0;size_t klen=strlen(key);
    for(const char *p=s;p<end;++p){
        if(*p=='"'){const char *b=++p;while(p<end&&*p!='"'){if(*p=='\\')++p;++p;}if(p>=end)return NULL;
            if(depth==1&&(size_t)(p-b)==klen&&!memcmp(b,key,klen)){const char *q=p+1;while(q<end&&(*q==' '||*q=='\t'||*q=='\r'||*q=='\n'))++q;
                if(q<end&&*q==':'){++q;while(q<end&&(*q==' '||*q=='\t'||*q=='\r'||*q=='\n'))++q;
                    if(q<end&&*q=='"'){const char *v=++q;while(q<end&&*q!='"'){if(*q=='\\')return NULL;++q;}if(q>=end)return NULL;*string=1;*n=(size_t)(q-v);return v;}
                    const char *v=q;while(q<end&&*q>='0'&&*q<='9')++q;*string=0;*n=(size_t)(q-v);return q>v?v:NULL;}}}
        else if(*p=='{'||*p=='[')++depth;else if(*p=='}'||*p==']')--depth;
    }return NULL;
}

// 1 when the top-level "script" names a .lua file: a Lua mod described by its mod.json.
static inline int json_names_script(const char *text, size_t size) {
    int str = 0;
    size_t n = 0;
    const char *v = json_value(text, text + size, "script", &str, &n);
    return v && str && n >= 5 && !memcmp(v + n - 4, ".lua", 4);
}
