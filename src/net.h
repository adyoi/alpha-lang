#ifndef ALPHA_NET_H
#define ALPHA_NET_H
/* Minimal cross-platform TCP/UDP primitives for Alpha (zero external deps). */
int alpha_net_init(void); /* idempotent; needed on Windows */
long long alpha_tcp_connect(const char *host, const char *port, int timeout_ms);
long long alpha_tcp_listen(const char *host, const char *port, int backlog);
long long alpha_tcp_accept(long long fd, char *peer, int peer_len);
long long alpha_tcp_send(long long fd, const char *buf, long long len);
long long alpha_tcp_recv(long long fd, char *buf, long long len);
long long alpha_tcp_close(long long fd);
long long alpha_udp_socket(void);
long long alpha_udp_bind(long long fd, const char *host, const char *port);
long long alpha_udp_sendto(long long fd, const char *host, const char *port, const char *buf, long long len);
long long alpha_udp_recvfrom(long long fd, char *buf, long long len, char *host, int host_len, char *port, int port_len);
long long alpha_resolve(const char *host, char *out, int out_len); /* returns 0 ok */
#endif
