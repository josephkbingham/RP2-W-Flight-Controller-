#ifndef GASB_ONE_LWIPOPTS_H
#define GASB_ONE_LWIPOPTS_H

/*
 * FreeRTOS owns the lwIP TCP/IP thread.  All capacities are fixed at build
 * time.  `NO_SYS == 0` means lwIP uses an operating-system integration instead
 * of being manually polled from a bare-metal loop.
 *
 * Pico SDK 2.2.0 redirects LOCK_TCPIP_CORE() to the shared cyw43 async-context
 * lock (PICO_LWIP_CUSTOM_LOCK_TCPIP_CORE in pico_lwip/arch/cc.h). The contrib
 * FreeRTOS port's LWIP_FREERTOS_CHECK_CORE_LOCKING checker must therefore stay
 * off: its holder bookkeeping lives in sys_lock_tcpip_core(), which the custom
 * lock bypasses, so arming the check would fail on every guarded call. */
#define NO_SYS 0
#define SYS_LIGHTWEIGHT_PROT 1
#define LWIP_TCPIP_CORE_LOCKING 1

#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 1
#define LWIP_ICMP 1
#define LWIP_IGMP 0
#define LWIP_DHCP 0
#define LWIP_DNS 0
#define LWIP_UDP 1
#define LWIP_TCP 1
#define LWIP_RAW 1

/*
 * This firmware provides its own DHCP server while lwIP's DHCP client is
 * disabled. Allow link-layer-addressed DHCP client packets to UDP port 67 so
 * ip4_input accepts their required 0.0.0.0 source address. The port passed by
 * lwIP is in network byte order.
 */
#define LWIP_IP_ACCEPT_UDP_PORT(port) ((port) == PP_NTOHS(67))

/* DHCP uses IPv4 limited broadcasts for both client requests and server replies. */
#define IP_SOF_BROADCAST 1
#define IP_SOF_BROADCAST_RECV 1

#define LWIP_NETCONN 1
#define LWIP_SOCKET 1
#define LWIP_NETIF_API 1
#define LWIP_COMPAT_SOCKETS 0
#define LWIP_SO_RCVTIMEO 1
#define LWIP_SO_SNDTIMEO 1
#define LWIP_SO_RCVBUF 1
/* LWIP_NETCONN_SEM_PER_THREAD must stay off. Nothing in this firmware or the
 * SDK calls netconn_thread_init(), so the port-provided per-thread semaphore
 * (FreeRTOS TLS slot 0) is never allocated; any delayed socket operation, for
 * example lwip_close() when the FIN cannot be queued immediately, would then
 * wait on a null semaphore and halt core 0 while the CYW43 keeps beaconing:
 * the AP stays joinable but DHCP, TCP, and the CLI are dead. The default
 * per-netconn completion semaphore is always valid. */
#define LWIP_NETCONN_SEM_PER_THREAD 0
#define LWIP_NETIF_HOSTNAME 1
#define LWIP_TIMEVAL_PRIVATE 0

/* Each pool below is a compile-time budget.  Increasing a count improves the
 * number of simultaneous network objects but spends scarce fixed RAM; measure
 * the workload before changing one. */
#define MEM_ALIGNMENT 4U
#define MEM_LIBC_MALLOC 0
#define MEM_SIZE (16U * 1024U)
#define MEMP_MEM_MALLOC 0
#define MEMP_NUM_PBUF 12
#define MEMP_NUM_RAW_PCB 2
#define MEMP_NUM_UDP_PCB 2
#define MEMP_NUM_TCP_PCB 6
#define MEMP_NUM_TCP_PCB_LISTEN 2
#define MEMP_NUM_TCP_SEG 16
#define MEMP_NUM_NETBUF 4
#define MEMP_NUM_NETCONN 6
#define MEMP_NUM_TCPIP_MSG_API 8
#define MEMP_NUM_TCPIP_MSG_INPKT 8
#define MEMP_NUM_SYS_TIMEOUT 12

#define PBUF_POOL_SIZE 16
#define PBUF_POOL_BUFSIZE 1536
#define TCP_LISTEN_BACKLOG 1
#define TCP_MSS 1460
#define TCP_WND (4U * TCP_MSS)
#define TCP_SND_BUF (4U * TCP_MSS)
#define TCP_SND_QUEUELEN 8
#define TCP_QUEUE_OOSEQ 0

#define TCPIP_THREAD_NAME "LwipTcpip"
#define TCPIP_THREAD_STACKSIZE 4096
#define TCPIP_THREAD_PRIO 12
#define TCPIP_MBOX_SIZE 8
#define DEFAULT_UDP_RECVMBOX_SIZE 4
#define DEFAULT_TCP_RECVMBOX_SIZE 4
#define DEFAULT_ACCEPTMBOX_SIZE 2

#define LWIP_STATS 1
#define MEM_STATS 1
#define MEMP_STATS 1
#define SYS_STATS 1
#define LINK_STATS 1
#define LWIP_DEBUG 0

#endif
