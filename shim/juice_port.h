// What libjuice expects of POSIX beyond xsdk's socket headers, included ahead of each of its files.
// IPv6 is declared so the code compiles; no IPv6 socket ever opens on the console.
#ifndef LINK_JUICE_PORT_H
#define LINK_JUICE_PORT_H
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

#define AF_INET6 23
#define IPPROTO_IPV6 41
#define IPV6_V6ONLY 27
#define INET6_ADDRSTRLEN 46
#define MSG_NOSIGNAL 0
#define NI_NUMERICHOST 1
#define NI_NUMERICSERV 2
#define NI_DGRAM 4
#define NO_PMTUDISC
#define NO_ATOMICS

struct in6_addr {
	uint8_t s6_addr[16];
};
struct sockaddr_in6 {
	sa_family_t sin6_family;
	in_port_t sin6_port;
	uint32_t sin6_flowinfo;
	struct in6_addr sin6_addr;
	uint32_t sin6_scope_id;
};
int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_size, char *service,
	socklen_t service_size, int flags);
#endif
