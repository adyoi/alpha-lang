#include "proc.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
long long alpha_proc_run(const char* cmd){
    if(!cmd) return -1;
    STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si,0,sizeof(si)); si.cb=sizeof(si); memset(&pi,0,sizeof(pi));
    char *mutable = _strdup(cmd); if(!mutable) return -1;
    BOOL ok = CreateProcessA(NULL, mutable, NULL,NULL,FALSE,0,NULL,NULL,&si,&pi);
    free(mutable);
    if(!ok) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code=0; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return (long long)code;
}
long long alpha_proc_spawn(const char* cmd){
    if(!cmd) return 0;
    STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si,0,sizeof(si)); si.cb=sizeof(si); memset(&pi,0,sizeof(pi));
    char *mutable = _strdup(cmd); if(!mutable) return 0;
    BOOL ok = CreateProcessA(NULL, mutable, NULL,NULL,FALSE,0,NULL,NULL,&si,&pi);
    free(mutable);
    if(!ok) return 0;
    CloseHandle(pi.hThread);
    return (long long)(intptr_t)pi.hProcess; /* handle as id */
}
long long alpha_proc_wait(long long pid){
    if(pid==0) return -1;
    HANDLE h = (HANDLE)(intptr_t)pid;
    WaitForSingleObject(h, INFINITE);
    DWORD code=0; GetExitCodeProcess(h, &code);
    CloseHandle(h);
    return (long long)code;
}
long long alpha_proc_poll(long long pid){
    if(pid==0) return -1;
    HANDLE h = (HANDLE)(intptr_t)pid;
    DWORD r = WaitForSingleObject(h, 0);
    if(r == WAIT_TIMEOUT) return -2;
    DWORD code=0; GetExitCodeProcess(h, &code);
    CloseHandle(h);
    return (long long)code;
}
#else
#include <unistd.h>
#include <sys/wait.h>
long long alpha_proc_run(const char* cmd){
    if(!cmd) return -1;
    int r = system(cmd);
    if(r == -1) return -1;
    if(WIFEXITED(r)) return (long long)WEXITSTATUS(r);
    return -1;
}
long long alpha_proc_spawn(const char* cmd){
    if(!cmd) return 0;
    pid_t pid = fork();
    if(pid < 0) return 0;
    if(pid == 0){
        execl("/bin/sh", "sh", "-c", cmd, (char*)NULL);
        _exit(127);
    }
    return (long long)pid;
}
long long alpha_proc_wait(long long pid){
    if(pid<=0) return -1;
    int status=0; pid_t r = waitpid((pid_t)pid, &status, 0);
    if(r < 0) return -1;
    if(WIFEXITED(status)) return (long long)WEXITSTATUS(status);
    return -1;
}
long long alpha_proc_poll(long long pid){
    if(pid<=0) return -1;
    int status=0; pid_t r = waitpid((pid_t)pid, &status, WNOHANG);
    if(r == 0) return -2;
    if(r < 0) return -1;
    if(WIFEXITED(status)) return (long long)WEXITSTATUS(status);
    return -1;
}
#endif
