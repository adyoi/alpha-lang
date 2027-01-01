#include "net.h"
#include <string.h>
#include <stdio.h>
#ifdef _WIN32
  #ifndef _WIN32_WINNT
  #define _WIN32_WINNT 0x0600
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #ifdef _MSC_VER
  #pragma comment(lib, "ws2_32.lib")
  #endif
  typedef SOCKET sock_t;
  #define INVALID_SOCK INVALID_SOCKET
  static int net_inited = 0;
  int alpha_net_init(void){ if(!net_inited){ WSADATA w; if(WSAStartup(MAKEWORD(2,2),&w)!=0) return -1; net_inited=1; } return 0; }
  static void set_timeout(sock_t s, int timeout_ms){ if(timeout_ms>0){ DWORD t=(DWORD)timeout_ms; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(const char*)&t,sizeof(t)); setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,(const char*)&t,sizeof(t)); } }
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <netdb.h>
  #include <unistd.h>
  #include <arpa/inet.h>
  typedef int sock_t;
  #define INVALID_SOCK (-1)
  int alpha_net_init(void){ return 0; }
  static void set_timeout(sock_t s, int timeout_ms){ if(timeout_ms>0){ struct timeval tv; tv.tv_sec=timeout_ms/1000; tv.tv_usec=(timeout_ms%1000)*1000; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv)); setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv)); } }
  #define closesocket close
#endif

long long alpha_tcp_connect(const char *host, const char *port, int timeout_ms){
    if(alpha_net_init()!=0) return -1;
    struct addrinfo hints; memset(&hints,0,sizeof(hints)); hints.ai_socktype=SOCK_STREAM; hints.ai_family=AF_UNSPEC;
    struct addrinfo *res=NULL; if(getaddrinfo(host,port,&hints,&res)!=0) return -2;
    sock_t fd=INVALID_SOCK; for(struct addrinfo *p=res;p;p=p->ai_next){ fd=socket(p->ai_family,p->ai_socktype,p->ai_protocol); if(fd==INVALID_SOCK) continue; set_timeout(fd,timeout_ms); if(connect(fd,p->ai_addr,(int)p->ai_addrlen)==0) break; closesocket(fd); fd=INVALID_SOCK; }
    freeaddrinfo(res); return (fd==INVALID_SOCK)?-3:(long long)fd;
}
long long alpha_tcp_listen(const char *host, const char *port, int backlog){
    if(alpha_net_init()!=0) return -1;
    struct addrinfo hints; memset(&hints,0,sizeof(hints)); hints.ai_socktype=SOCK_STREAM; hints.ai_family=AF_UNSPEC; hints.ai_flags=AI_PASSIVE;
    struct addrinfo *res=NULL; if(getaddrinfo(host,port,&hints,&res)!=0) return -2;
    sock_t fd=INVALID_SOCK; int yes=1;
    for(struct addrinfo *p=res;p;p=p->ai_next){ fd=socket(p->ai_family,p->ai_socktype,p->ai_protocol); if(fd==INVALID_SOCK) continue; setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,(const char*)&yes,sizeof(yes)); if(bind(fd,p->ai_addr,(int)p->ai_addrlen)==0 && listen(fd,backlog>0?backlog:16)==0) break; closesocket(fd); fd=INVALID_SOCK; }
    freeaddrinfo(res); return (fd==INVALID_SOCK)?-3:(long long)fd;
}
long long alpha_tcp_accept(long long fd, char *peer, int peer_len){
    struct sockaddr_storage ss; socklen_t sl=(socklen_t)sizeof(ss);
    sock_t c=accept((sock_t)fd,(struct sockaddr*)&ss,&sl); if(c==INVALID_SOCK) return -1;
    if(peer && peer_len>0){ peer[0]=0; char h[128]={0}, s[32]={0}; if(getnameinfo((struct sockaddr*)&ss,sl,h,sizeof(h),s,sizeof(s),NI_NUMERICHOST|NI_NUMERICSERV)==0) snprintf(peer, (size_t)peer_len, "%s:%s", h, s); }
    return (long long)c;
}
long long alpha_tcp_send(long long fd, const char *buf, long long len){
    if (len < 0) return -1;
    long long sent = 0;
    while (sent < len) {
        int n = send((sock_t)fd, buf + sent, (int)((len - sent) > 8192 ? 8192 : (len - sent)), 0);
        if (n <= 0) return -1;
        sent += n;
    }
    return sent;
}
long long alpha_tcp_recv(long long fd, char *buf, long long len){
    if (len <= 0) return -1;
    int n = recv((sock_t)fd, buf, (int)(len > 65536 ? 65536 : len), 0);
    if (n < 0) return -1;
    return (long long)n;
}
long long alpha_tcp_close(long long fd){ if(fd<0) return -1; return closesocket((sock_t)fd)==0?0:-1; }
long long alpha_udp_socket(void){ if(alpha_net_init()!=0) return -1; sock_t fd=socket(AF_INET,SOCK_DGRAM,0); return (fd==INVALID_SOCK)?-1:(long long)fd; }
long long alpha_udp_bind(long long fd, const char *host, const char *port){
    struct addrinfo hints; memset(&hints,0,sizeof(hints)); hints.ai_socktype=SOCK_DGRAM; hints.ai_family=AF_UNSPEC; hints.ai_flags=AI_PASSIVE;
    struct addrinfo *res=NULL; if(getaddrinfo(host,port,&hints,&res)!=0) return -2;
    int rc=-3; for(struct addrinfo *p=res;p;p=p->ai_next){ if(bind((sock_t)fd,p->ai_addr,(int)p->ai_addrlen)==0){ rc=0; break; } }
    freeaddrinfo(res); return rc;
}
long long alpha_udp_sendto(long long fd, const char *host, const char *port, const char *buf, long long len){
    struct addrinfo hints; memset(&hints,0,sizeof(hints)); hints.ai_socktype=SOCK_DGRAM; hints.ai_family=AF_UNSPEC;
    struct addrinfo *res=NULL; if(getaddrinfo(host,port,&hints,&res)!=0) return -2;
    long long r=-1; for(struct addrinfo *p=res;p;p=p->ai_next){ int n=sendto((sock_t)fd, buf,(int)len,0,p->ai_addr,(int)p->ai_addrlen); if(n>=0){ r=n; break; } }
    freeaddrinfo(res); return r;
}
long long alpha_udp_recvfrom(long long fd, char *buf, long long len, char *host, int host_len, char *port, int port_len){
    struct sockaddr_storage ss; socklen_t sl=(socklen_t)sizeof(ss);
    int n=recvfrom((sock_t)fd, buf, (int)(len>65536?65536:len), 0, (struct sockaddr*)&ss,&sl);
    if (n < 0) return -1;
    if (host && host_len > 0) host[0] = 0;
    if (port && port_len > 0) port[0] = 0;
    char h[128]={0}, s[32]={0}; if(getnameinfo((struct sockaddr*)&ss,sl,h,sizeof(h),s,sizeof(s),NI_NUMERICHOST|NI_NUMERICSERV)==0){ if(host&&host_len>0) snprintf(host,(size_t)host_len,"%s",h); if(port&&port_len>0) snprintf(port,(size_t)port_len,"%s",s); }
    return (long long)n;
}
long long alpha_resolve(const char *host, char *out, int out_len){
    if(alpha_net_init()!=0) return -1;
    struct addrinfo hints; memset(&hints,0,sizeof(hints)); hints.ai_family=AF_UNSPEC; hints.ai_socktype=SOCK_STREAM;
    struct addrinfo *res=NULL; if(getaddrinfo(host,NULL,&hints,&res)!=0) return -2;
    int rc=-3; for(struct addrinfo *p=res;p;p=p->ai_next){ char h[128]={0}; if(getnameinfo(p->ai_addr,(socklen_t)p->ai_addrlen,h,sizeof(h),NULL,0,NI_NUMERICHOST)==0){ snprintf(out,(size_t)out_len,"%s",h); rc=0; break; } }
    freeaddrinfo(res); return rc;
}
