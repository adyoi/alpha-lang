#include "ffi.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static char* alpha_deps_lookup(const char* name){
    /* minimal manifest: alpha.deps lines "name = value" */
    FILE* f = fopen("alpha.deps","rb");
    if(!f) return NULL;
    static char val[1024];
    char line[1200];
    while(fgets(line,sizeof(line),f)){
        char* p=line; while(*p==' '||*p=='\t') p++;
        if(*p=='#' || *p=='\n' || *p==0) continue;
        char* eq=strchr(p,'='); if(!eq) continue;
        *eq=0; char* k=p; char* v=eq+1;
        /* trim */
        char* ke=eq-1; while(ke>=k && (*ke==' '||*ke=='\t'||*ke=='\r'||*ke=='\n')) *ke--=0;
        while(*v==' '||*v=='\t') v++;
        char* ve=v+strlen(v); while(ve>v && (ve[-1]==' '||ve[-1]=='\t'||ve[-1]=='\r'||ve[-1]=='\n'||ve[-1]=='"')) { ve--; *ve=0; }
        if(*v=='"') v++;
        if(strcmp(k,name)==0){ snprintf(val,sizeof(val),"%s",v); fclose(f); return val; }
    }
    fclose(f); return NULL;
}
#ifdef _WIN32
#include <windows.h>
static char g_err[256];
static void set_err(const char* msg){ snprintf(g_err,sizeof(g_err),"%s",msg?msg:"error"); }
const char* alpha_dl_error(void){ return g_err; }
static void* try_open_abs(const char* path){ HMODULE h = LoadLibraryA(path); if(h) g_err[0]=0; return (void*)h; }
static void* try_open_with_ext(const char* base){
    void* h = try_open_abs(base); if(h) return h;
    /* if no obvious extension, try common ones */
    const char* dot = strrchr(base, '.');
    const char* slash = strrchr(base, '\\');
    if(!slash) slash = strrchr(base, '/');
    if(!dot || (slash && dot < slash)){
        char buf[1200];
        snprintf(buf,sizeof(buf),"%s.dll",base); h=try_open_abs(buf); if(h) return h;
    }
    return NULL;
}
void* alpha_dl_open(const char* path){
    void* h = try_open_with_ext(path);
    if(h) return h;
    /* manifest lookup */
    {
        char* mv = alpha_deps_lookup(path);
        if(mv){ h = try_open_with_ext(mv); if(h) return h; }
    }
    /* search ALPHA_LIB_PATH (semicolon-separated) for bare names */
    const char* lp = getenv("ALPHA_LIB_PATH");
    if(lp && lp[0] && path && !strchr(path,'/') && !strchr(path,'\\')){
        size_t pl = strlen(path);
        char full[2048];
        const char* p = lp;
        while(*p){
            const char* sep=p; while(*sep && *sep!=';') sep++;
            size_t n=(size_t)(sep-p);
            if(n>0 && pl < sizeof(full)-2 && n < sizeof(full)-pl-2){
                snprintf(full,sizeof(full),"%.*s\\%s",(int)n,p,path);
                h = try_open_with_ext(full); if(h) return h;
            }
            if(!*sep) break;
            p=sep+1;
        }
    }
    set_err("LoadLibrary failed"); return NULL;
}
void* alpha_dl_sym(void* handle, const char* name){ FARPROC p = GetProcAddress((HMODULE)handle, name); if(!p) set_err("GetProcAddress failed"); else g_err[0]=0; return (void*)(intptr_t)p; }
int alpha_dl_close(void* handle){ if(!handle) return -1; return FreeLibrary((HMODULE)handle) ? 0 : -1; }
#else
#include <dlfcn.h>
const char* alpha_dl_error(void){ const char* e = dlerror(); return e?e:""; }
static void* try_open_abs(const char* path){ dlerror(); return dlopen(path, RTLD_NOW|RTLD_LOCAL); }
static void* try_open_with_ext(const char* base){
    void* h = try_open_abs(base); if(h) return h;
    const char* dot = strrchr(base, '.');
    const char* slash = strrchr(base, '/');
    if(!dot || (slash && dot < slash)){
        char buf[1200];
        snprintf(buf,sizeof(buf),"%s.so",base); h=try_open_abs(buf); if(h) return h;
        snprintf(buf,sizeof(buf),"lib%s.so",base); h=try_open_abs(buf); if(h) return h;
        snprintf(buf,sizeof(buf),"%s.dylib",base); h=try_open_abs(buf); if(h) return h;
        snprintf(buf,sizeof(buf),"lib%s.dylib",base); h=try_open_abs(buf); if(h) return h;
    }
    return NULL;
}
void* alpha_dl_open(const char* path){
    void* h = try_open_with_ext(path);
    if(h) return h;
    {
        char* mv = alpha_deps_lookup(path);
        if(mv){ h = try_open_with_ext(mv); if(h) return h; }
    }
    const char* lp = getenv("ALPHA_LIB_PATH");
    if(lp && lp[0] && path && !strchr(path,'/')){
        size_t pl = strlen(path);
        char full[2048];
        const char* p = lp;
        while(*p){
            const char* sep=p; while(*sep && *sep!=':' && *sep!=';') sep++;
            size_t n=(size_t)(sep-p);
            if(n>0 && pl < sizeof(full)-2 && n < sizeof(full)-pl-2){
                snprintf(full,sizeof(full),"%.*s/%s",(int)n,p,path);
                h = try_open_with_ext(full); if(h) return h;
            }
            if(!*sep) break;
            p=sep+1;
        }
    }
    return NULL;
}
void* alpha_dl_sym(void* handle, const char* name){ dlerror(); return dlsym(handle, name); }
int alpha_dl_close(void* handle){ if(!handle) return -1; return dlclose(handle); }
#endif

long long alpha_ffi_call_int(void* fn, long long a0, long long a1, long long a2, long long a3, long long a4, long long a5){
    typedef long long (*F)(long long,long long,long long,long long,long long,long long);
    if(!fn) return 0;
    return ((F)fn)(a0,a1,a2,a3,a4,a5);
}
double alpha_ffi_call_double(void* fn, double a0, double a1, double a2, double a3){
    typedef double (*F)(double,double,double,double);
    if(!fn) return 0.0;
    return ((F)fn)(a0,a1,a2,a3);
}
const char* alpha_ffi_call_string(void* fn, const char* a0){
    typedef const char* (*F)(const char*);
    if(!fn) return "";
    const char* r = ((F)fn)(a0);
    return r ? r : "";
}
