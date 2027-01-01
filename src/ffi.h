#ifndef ALPHA_FFI_H
#define ALPHA_FFI_H
#include <stdint.h>
/* Minimal C interop (zero external deps). OS loader only. */
void* alpha_dl_open(const char* path);
void* alpha_dl_sym(void* handle, const char* name);
int   alpha_dl_close(void* handle);
const char* alpha_dl_error(void);
long long alpha_ffi_call_int(void* fn, long long a0, long long a1, long long a2, long long a3, long long a4, long long a5);
double    alpha_ffi_call_double(void* fn, double a0, double a1, double a2, double a3);
const char* alpha_ffi_call_string(void* fn, const char* a0);
#endif
