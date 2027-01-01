#ifndef ALPHA_PROC_H
#define ALPHA_PROC_H
long long alpha_proc_run(const char* cmd);
long long alpha_proc_spawn(const char* cmd);
long long alpha_proc_wait(long long pid);
long long alpha_proc_poll(long long pid);
#endif
