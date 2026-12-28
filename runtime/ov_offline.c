// Adapted from MTF Recomp runtime/ov_offline.c and runtime/ov_net.c (MIT, Copyright (c) 2026 Kayo Chiaradia and the MTF
// Recomp contributors): the online and wireless calls of the SDK, answered as a console that is offline.
//
// Local wireless (nn::ldn), sockets, nn::ssl, the network parts of nn::nifm, nn::account and nn::time, and nn::friends.
// Without an answer here the SDK asks sm: for the service and the runtime stops with a named fatal (ipc.c). Every
// feature is unavailable, lists are empty, and an asynchronous request is over at once with a failure, so the game takes
// its offline path. ov_system.c answers the names that the game also needs offline; none is in both files.
//
// A plugin that brings the network replaces the calls that it serves (docs/PLUGIN-ABI.md) and leaves the rest to these.
#include <string.h>

#include "host.h"
#include "platform/platform.h"

#define RES_UNAVAILABLE 0x2A2u   // the generic failure of a network feature that is not there
#define SK_ENETDOWN 50           // Horizon's BSD errno
#define EAI_FAIL_ 4
#define SYSTEM_EVENT_BYTES 0x80

static void nothing(Cpu *c) { (void)c; }
static void zero(Cpu *c) { ret_x(c, 0); }   // success, false or none
static void one(Cpu *c) { ret_x(c, 1); }
static void minus_one(Cpu *c) { ret_x(c, (uint64_t)-1); }
static void unavailable(Cpu *c) { ret_x(c, RES_UNAVAILABLE); }

// ---- nn::ldn: the library does not start, so no network is found or made. The state event is bound and never fires.
static void ldn_state_event(Cpu *c) {
    kern_bind_system_event(c, arg_x(c, 0), 0);
    ret_x(c, 0);
}
HOST_OVERRIDE("_ZN2nn3ldn10InitializeEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn8FinalizeEv", nothing);
HOST_OVERRIDE("_ZN2nn3ldn8GetStateEv", zero);
HOST_OVERRIDE("_ZN2nn3ldn22AttachStateChangeEventEPNS_2os15SystemEventTypeE", ldn_state_event);
HOST_OVERRIDE("_ZN2nn3ldn11SetProtocolENS0_8ProtocolE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn11OpenStationEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn12CloseStationEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn15OpenAccessPointEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn16CloseAccessPointEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn10DisconnectEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn14DestroyNetworkEv", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn4ScanEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn11ScanPrivateEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn13CreateNetworkERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_10UserConfigE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn20CreateNetworkPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiPKNS0_12AddressEntryE",
              unavailable);
HOST_OVERRIDE("_ZN2nn3ldn7ConnectERKNS0_11NetworkInfoERKNS0_14SecurityConfigERKNS0_10UserConfigEiNS0_13ConnectOptionE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn14ConnectPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiNS0_13ConnectOptionE",
              unavailable);
HOST_OVERRIDE("_ZN2nn3ldn14GetNetworkInfoEPNS0_11NetworkInfoE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn14GetIpv4AddressEPNS0_11Ipv4AddressEPNS0_10SubnetMaskE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn20GetSecurityParameterEPNS0_17SecurityParameterE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn16SetAdvertiseDataEPKvm", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn19GetDisconnectReasonEv", zero);
HOST_OVERRIDE("_ZN2nn3ldn20AddAcceptFilterEntryENS0_10MacAddressE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn22SetStationAcceptPolicyENS0_12AcceptPolicyE", unavailable);
HOST_OVERRIDE("_ZN2nn3ldn6RejectENS0_11Ipv4AddressE", unavailable);

// ---- nn::nifm: no address and no proxy
static void ip_config(Cpu *c) {
    for (int i = 0; i < 5; i++) {
        uint32_t *p = arg_p(c, i);
        if (p) *p = 0;
    }
    ret_x(c, RES_UNAVAILABLE);
}
HOST_OVERRIDE("_ZN2nn4nifm19SetLocalNetworkModeEb", nothing);
HOST_OVERRIDE("_ZN2nn4nifm20CancelNetworkRequestEv", nothing);
HOST_OVERRIDE("_ZN2nn4nifm22GetCurrentIpConfigInfoEPNS_6socket6InAddrES3_S3_S3_S3_", ip_config);
HOST_OVERRIDE("_ZN2nn4nifm22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_", ip_config);
HOST_OVERRIDE("_ZN2nn4nifm22GetCurrentProxySettingEPNS0_12ProxySettingE", unavailable);
HOST_OVERRIDE("_ZN2nn2oe40SendServerMaintenanceOverlayNotificationENS_4time9PosixTimeES2_", zero);

// ---- nn::socket: the library starts and no socket can be made. Event descriptors, which the game's threads also use to
// wake each other, are counters on the host.
#define EFD_BASE 0x4000
#define EFD_MAX 64
static struct { volatile int used; volatile uint64_t count; int semaphore; } efd[EFD_MAX];
static PlatMutex efd_lock = PLAT_MUTEX_INIT;
static int efd_index(int fd) {
    return fd >= EFD_BASE && fd < EFD_BASE + EFD_MAX && efd[fd - EFD_BASE].used ? fd - EFD_BASE : -1;
}
static void sk_errno(Cpu *c) { ret_x(c, SK_ENETDOWN); }
static void sk_getaddrinfo(Cpu *c) {
    uint64_t *res = arg_p(c, 3);
    if (res) *res = 0;
    ret_x(c, EAI_FAIL_);
}
static void sk_gai_text(Cpu *c) {
    static uint64_t text;
    static PlatMutex text_lock = PLAT_MUTEX_INIT;
    plat_mutex_lock(&text_lock);
    if (!text) {
        static const char msg[] = "network unavailable";
        void *p = mem_kernel_alloc(sizeof msg, 16);
        memcpy(p, msg, sizeof msg);
        text = (uint64_t)(uintptr_t)p;
    }
    plat_mutex_unlock(&text_lock);
    ret_x(c, text);
}
// int EventFd(uint64_t initial, EventFdFlags): flag 1 = semaphore
static void sk_eventfd(Cpu *c) {
    plat_mutex_lock(&efd_lock);
    int i = 0;
    while (i < EFD_MAX && efd[i].used) i++;
    if (i < EFD_MAX) efd[i].used = 1, efd[i].count = arg_x(c, 0), efd[i].semaphore = (int)(arg_x(c, 1) & 1);
    plat_mutex_unlock(&efd_lock);
    ret_x(c, i < EFD_MAX ? (uint64_t)(EFD_BASE + i) : (uint64_t)-1);
}
static void sk_eventfd_read(Cpu *c) {
    int i = efd_index((int)arg_x(c, 0));
    uint64_t *out = arg_p(c, 1), v = 0;
    int semaphore = 0;
    if (i >= 0) {
        plat_mutex_lock(&efd_lock);
        v = efd[i].count;
        semaphore = efd[i].semaphore;
        if (v) efd[i].count = semaphore ? v - 1 : 0;
        plat_mutex_unlock(&efd_lock);
    }
    if (!v) { ret_x(c, (uint64_t)-1); return; }   // EAGAIN: the game polls before it reads
    if (out) *out = semaphore ? 1 : v;
    ret_x(c, 0);
}
static void sk_eventfd_write(Cpu *c) {
    int i = efd_index((int)arg_x(c, 0));
    if (i < 0) { ret_x(c, (uint64_t)-1); return; }
    plat_mutex_lock(&efd_lock);
    efd[i].count += arg_x(c, 1);
    plat_mutex_unlock(&efd_lock);
    ret_x(c, 0);
}
static void sk_close(Cpu *c) {
    int i = efd_index((int)arg_x(c, 0));
    if (i >= 0) efd[i].used = 0;
    ret_x(c, i >= 0 ? 0 : (uint64_t)-1);
}
// int Poll(pollfd *, nfds, timeout in ms): only event descriptors are ever ready
typedef struct { int32_t fd; int16_t events, revents; } GuestPollFd;
static void sk_poll(Cpu *c) {
    GuestPollFd *p = arg_p(c, 0);
    uint64_t n = arg_x(c, 1);
    int32_t timeout = (int32_t)arg_x(c, 2);
    uint64_t deadline = kern_now_ns() + (uint64_t)(timeout < 0 ? 100 : timeout) * 1000000ull;
    for (;;) {
        int ready = 0;
        for (uint64_t k = 0; p && k < n; k++) {
            int i = efd_index(p[k].fd);
            p[k].revents = (int16_t)(i >= 0 && efd[i].count && (p[k].events & 1) ? 1 : 0);
            ready += p[k].revents != 0;
        }
        uint64_t now = kern_now_ns();
        if (ready || now >= deadline) { ret_x(c, (uint64_t)ready); return; }
        int away = kern_core_away();
        plat_wait_ns(deadline - now < 2000000 ? deadline - now : 2000000);
        kern_core_back(&away);
    }
}
HOST_OVERRIDE("_ZN2nn6socket8internal10InitializeEi", zero);
HOST_OVERRIDE("_ZN2nn6socket12SetAllocatorEPNS_14MemoryResourceE", nothing);
HOST_OVERRIDE("_ZN2nn6socket13IsInitializedEv", one);
HOST_OVERRIDE("_ZN2nn6socket12GetLastErrnoEv", sk_errno);
HOST_OVERRIDE("_ZN2nn6socket12GetLastErrorEv", sk_errno);
HOST_OVERRIDE("_ZN2nn6socket6SocketENS0_6FamilyENS0_4TypeENS0_8ProtocolE", minus_one);
HOST_OVERRIDE("_ZN2nn6socket6SocketEiii", minus_one);
HOST_OVERRIDE("_ZN2nn6socket4BindEiPK8sockaddrj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket4BindEiPKNS0_8SockAddrEj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket10SetSockOptEiNS0_5LevelENS0_6OptionEPKvj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket4RecvEiPvmNS0_7MsgFlagE", minus_one);
HOST_OVERRIDE("_ZN2nn6socket6SendToEiPKvmNS0_7MsgFlagEPKNS0_8SockAddrEj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket6SendToEiPKvmiPK8sockaddrj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket8RecvFromEiPvmNS0_7MsgFlagEPNS0_8SockAddrEPj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket8RecvFromEiPvmiP8sockaddrPj", minus_one);
HOST_OVERRIDE("_ZN2nn6socket8ShutdownEii", minus_one);
HOST_OVERRIDE("_ZN2nn6socket5CloseEi", sk_close);
HOST_OVERRIDE("_ZN2nn6socket4PollEP6pollfdmi", sk_poll);
HOST_OVERRIDE("_ZN2nn6socket7EventFdEmNS0_12EventFdFlagsE", sk_eventfd);
HOST_OVERRIDE("_ZN2nn6socket11EventFdReadEiPm", sk_eventfd_read);
HOST_OVERRIDE("_ZN2nn6socket12EventFdWriteEim", sk_eventfd_write);
HOST_OVERRIDE("_ZN2nn6socket11GetAddrInfoEPKcS2_PK8addrinfoPPS3_", sk_getaddrinfo);
HOST_OVERRIDE("_ZN2nn6socket11GetAddrInfoEPKcS2_PKNS0_8AddrInfoEPPS3_", sk_getaddrinfo);
HOST_OVERRIDE("_ZN2nn6socket12FreeAddrInfoEP8addrinfo", nothing);
HOST_OVERRIDE("_ZN2nn6socket12FreeAddrInfoEPNS0_8AddrInfoE", nothing);
HOST_OVERRIDE("_ZN2nn6socket11GAIStrErrorENS0_7AiErrnoE", sk_gai_text);
// The same library's C names, which the game's gRPC and libcurl use
HOST_OVERRIDE("nnsocketSocket", minus_one);
HOST_OVERRIDE("nnsocketAccept", minus_one);
HOST_OVERRIDE("nnsocketBind", minus_one);
HOST_OVERRIDE("nnsocketConnect", minus_one);
HOST_OVERRIDE("nnsocketFcntl", minus_one);
HOST_OVERRIDE("nnsocketGetPeerName", minus_one);
HOST_OVERRIDE("nnsocketGetSockName", minus_one);
HOST_OVERRIDE("nnsocketGetSockOpt", minus_one);
HOST_OVERRIDE("nnsocketListen", minus_one);
HOST_OVERRIDE("nnsocketRecv", minus_one);
HOST_OVERRIDE("nnsocketRecvMsg", minus_one);
HOST_OVERRIDE("nnsocketSend", minus_one);
HOST_OVERRIDE("nnsocketSendMsg", minus_one);
HOST_OVERRIDE("nnsocketSetSockOpt", minus_one);
HOST_OVERRIDE("nnsocketShutdown", minus_one);
HOST_OVERRIDE("nnsocketClose", sk_close);
HOST_OVERRIDE("nnsocketPoll", sk_poll);
HOST_OVERRIDE("nnsocketGetLastErrno", sk_errno);
HOST_OVERRIDE("nnsocketSetLastErrno", nothing);
HOST_OVERRIDE("nnsocketGetAddrInfo", sk_getaddrinfo);
HOST_OVERRIDE("nnsocketGetAddrInfoWithOptions", sk_getaddrinfo);
HOST_OVERRIDE("nnsocketFreeAddrInfo", nothing);
HOST_OVERRIDE("nnsocketGAIStrError", sk_gai_text);
HOST_OVERRIDE("nnsocketResolverGetOption", minus_one);
HOST_OVERRIDE("nnsocketResolverSetOption", minus_one);

// ---- nn::ssl: the library and contexts succeed, connecting to nothing; imports and certificates fail
static void ssl_import(Cpu *c) {
    uint64_t *id = arg_p(c, 1);
    if (id) *id = 0;
    ret_x(c, RES_UNAVAILABLE);
}
static void ssl_certs(Cpu *c) {
    uint64_t *out = arg_p(c, 0);
    if (out) *out = 0;
    ret_x(c, RES_UNAVAILABLE);
}
static void ssl_cert_size(Cpu *c) {
    uint32_t *n = arg_p(c, 0);
    if (n) *n = 0;
    ret_x(c, RES_UNAVAILABLE);
}
HOST_OVERRIDE("_ZN2nn3ssl10InitializeEv", zero);
HOST_OVERRIDE("_ZN2nn3ssl8FinalizeEv", zero);
HOST_OVERRIDE("_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", zero);
HOST_OVERRIDE("_ZN2nn3ssl7Context15ImportClientPkiEPmPKcS4_jj", ssl_import);
HOST_OVERRIDE("_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE", ssl_import);
HOST_OVERRIDE("_ZN2nn3ssl7Context9ImportCrlEPmPKcj", ssl_import);
HOST_OVERRIDE("_ZN2nn3ssl14BuiltInManager22GetBuiltInCertificatesEPPNS0_26BuiltInCertificateInfoBaseEPhjPNS0_15CaCertificateIdEj",
              ssl_certs);
HOST_OVERRIDE("_ZN2nn3ssl14BuiltInManager28GetBuiltInCertificateBufSizeEPjPNS0_15CaCertificateIdEj", ssl_cert_size);
HOST_OVERRIDE("nnsslInitialize", zero);
HOST_OVERRIDE("nnsslFinalize", zero);
HOST_OVERRIDE("nnsslContextDestroy", zero);
HOST_OVERRIDE("nnsslContextGetContextId", unavailable);
HOST_OVERRIDE("nnsslConnectionCreate", unavailable);
HOST_OVERRIDE("nnsslConnectionDestroy", zero);
HOST_OVERRIDE("nnsslConnectionDoHandshakeWithCertBuffer", unavailable);
HOST_OVERRIDE("nnsslConnectionGetConnectionId", unavailable);
HOST_OVERRIDE("nnsslConnectionGetNextAlpnProto", unavailable);
HOST_OVERRIDE("nnsslConnectionGetServerCertDetail", unavailable);
HOST_OVERRIDE("nnsslConnectionGetVerifyCertError", unavailable);
HOST_OVERRIDE("nnsslConnectionPeek", unavailable);
HOST_OVERRIDE("nnsslConnectionPending", unavailable);
HOST_OVERRIDE("nnsslConnectionRead", unavailable);
HOST_OVERRIDE("nnsslConnectionSetHostName", unavailable);
HOST_OVERRIDE("nnsslConnectionSetIoMode", unavailable);
HOST_OVERRIDE("nnsslConnectionSetNextAlpnProto", unavailable);
HOST_OVERRIDE("nnsslConnectionSetOption", unavailable);
HOST_OVERRIDE("nnsslConnectionSetServerCertBuffer", unavailable);
HOST_OVERRIDE("nnsslConnectionSetSessionCacheMode", unavailable);
HOST_OVERRIDE("nnsslConnectionSetSocketDescriptor", unavailable);
HOST_OVERRIDE("nnsslConnectionSetVerifyOption", unavailable);
HOST_OVERRIDE("nnsslConnectionWrite", unavailable);

// ---- nn::time: ensuring the network clock finishes at once and fails. The task's finish event lives on the host, one
// for each task object, and an object at the same address takes the same event again.
#define TASKS 16
static struct { uint64_t obj, event; } tasks[TASKS];
static PlatMutex task_lock = PLAT_MUTEX_INIT;
static uint64_t task_event(Cpu *c, uint64_t obj) {
    plat_mutex_lock(&task_lock);
    int i = 0;
    while (i < TASKS && tasks[i].obj && tasks[i].obj != obj) i++;
    if (i == TASKS) rt_fatal("time: more than %d network clock tasks", TASKS);
    int fresh = !tasks[i].event;
    if (fresh) tasks[i].event = (uint64_t)(uintptr_t)mem_kernel_alloc(SYSTEM_EVENT_BYTES, 16);
    tasks[i].obj = obj;
    uint64_t ev = tasks[i].event;
    if (fresh) kern_bind_system_event(c, ev, 0);
    plat_mutex_unlock(&task_lock);
    return ev;
}
static void task_forget(Cpu *c) {
    plat_mutex_lock(&task_lock);
    for (int i = 0; i < TASKS; i++)
        if (tasks[i].obj == arg_x(c, 0)) tasks[i].obj = 1;   // no object's address: the place stays for the next one
    plat_mutex_unlock(&task_lock);
}
static void task_init(Cpu *c) { task_event(c, arg_x(c, 0)); ret_x(c, 0); }
static void task_get_event(Cpu *c) { ret_x(c, task_event(c, arg_x(c, 0))); }
static void task_start(Cpu *c) { kern_signal_system_event(task_event(c, arg_x(c, 0))); ret_x(c, 0); }
HOST_OVERRIDE("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskC1Ev", nothing);
HOST_OVERRIDE("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskD1Ev", task_forget);
HOST_OVERRIDE("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask10InitializeENS_2os14EventClearModeE", task_init);
HOST_OVERRIDE("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask14GetFinishEventEv", task_get_event);
HOST_OVERRIDE("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9StartTaskEv", task_start);
HOST_OVERRIDE("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv", unavailable);

// ---- nn::account: no network service account. Every user has a 256x256 JPEG profile image and games decode it without
// checking the result (the empty buffer of a failed load makes them assert); the local user's is a plain grey baseline
// JPEG (670 bytes).
static const uint8_t profile_jpeg[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0xff, 0xdb, 0x00, 0x43,
    0x00, 0x08, 0x06, 0x06, 0x07, 0x06, 0x05, 0x08, 0x07, 0x07, 0x07, 0x09, 0x09, 0x08, 0x0a, 0x0c, 0x14, 0x0d, 0x0c, 0x0b, 0x0b, 0x0c, 0x19, 0x12,
    0x13, 0x0f, 0x14, 0x1d, 0x1a, 0x1f, 0x1e, 0x1d, 0x1a, 0x1c, 0x1c, 0x20, 0x24, 0x2e, 0x27, 0x20, 0x22, 0x2c, 0x23, 0x1c, 0x1c, 0x28, 0x37, 0x29,
    0x2c, 0x30, 0x31, 0x34, 0x34, 0x34, 0x1f, 0x27, 0x39, 0x3d, 0x38, 0x32, 0x3c, 0x2e, 0x33, 0x34, 0x32, 0xff, 0xdb, 0x00, 0x43, 0x01, 0x09, 0x09,
    0x09, 0x0c, 0x0b, 0x0c, 0x18, 0x0d, 0x0d, 0x18, 0x32, 0x21, 0x1c, 0x21, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32,
    0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32, 0xff, 0xc0, 0x00, 0x11, 0x08, 0x01, 0x00, 0x01, 0x00, 0x03,
    0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xff, 0xc4, 0x00, 0x15, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0xff, 0xc4, 0x00, 0x14, 0x10, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xc4, 0x00, 0x15, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x05, 0xff, 0xc4, 0x00, 0x14, 0x11, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00, 0x8e, 0x02, 0xe2, 0x50, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0xff, 0xd9,
};
static void put_image(Cpu *c, uint64_t *n, uint8_t *buf, uint64_t cap) {
    if (buf) memcpy(buf, profile_jpeg, cap < sizeof profile_jpeg ? cap : sizeof profile_jpeg);
    if (n) *n = sizeof profile_jpeg;
    ret_x(c, 0);
}
// Result LoadProfileImage(size_t *size, void *buf, size_t cap, const Uid &)
static void load_profile_image(Cpu *c) { put_image(c, arg_p(c, 0), arg_p(c, 1), arg_x(c, 2)); }
// Result LoadNetworkServiceAccountIdTokenCache(size_t *, char *, size_t, const UserHandle &)
static void no_token(Cpu *c) {
    uint64_t *n = arg_p(c, 0);
    if (n) *n = 0;
    ret_x(c, RES_UNAVAILABLE);
}
// AsyncContext: the host makes no IPC object; the completion event fires at once and the result is a failure
static void async_event(Cpu *c) {
    uint64_t ev = arg_x(c, 1);   // the bind calls the SDK, which leaves other values in x0-x2
    kern_bind_system_event(c, ev, 0);
    kern_signal_system_event(ev);
    ret_x(c, 0);
}
static void async_done(Cpu *c) {
    uint8_t *done = arg_p(c, 1);
    if (done) *done = 1;
    ret_x(c, 0);
}
HOST_OVERRIDE("_ZN2nn7account16LoadProfileImageEPmPvmRKNS0_3UidE", load_profile_image);
HOST_OVERRIDE("_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE", no_token);
HOST_OVERRIDE("_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE", unavailable);
HOST_OVERRIDE("_ZN2nn7account12AsyncContextC1Ev", nothing);
HOST_OVERRIDE("_ZN2nn7account12AsyncContextD1Ev", nothing);
HOST_OVERRIDE("_ZN2nn7account12AsyncContextaSEOS1_", nothing);   // returns *this, which is x0 already
HOST_OVERRIDE("_ZN2nn7account12AsyncContext14GetSystemEventEPNS_2os11SystemEventE", async_event);
HOST_OVERRIDE("_ZN2nn7account12AsyncContext6CancelEv", zero);
HOST_OVERRIDE("_ZN2nn7account12AsyncContext7HasDoneEPb", async_done);
HOST_OVERRIDE("_ZN2nn7account12AsyncContext9GetResultEv", unavailable);

// ---- nn::friends: an empty list and no play history
// Result GetFriendList(int *count, NetworkServiceAccountId *out, int offset, int n, const FriendFilter &)
static void friend_list(Cpu *c) {
    int32_t *count = arg_p(c, 0);
    if (count) *count = 0;
    ret_x(c, RES_UNAVAILABLE);
}
// Result Friend::GetProfileImage(size_t *size, void *buf, size_t cap) const
static void friend_image(Cpu *c) { put_image(c, arg_p(c, 1), arg_p(c, 2), arg_x(c, 3)); }
HOST_OVERRIDE("_ZN2nn7friends12AsyncContextC1Ev", nothing);
HOST_OVERRIDE("_ZN2nn7friends12AsyncContextD1Ev", nothing);
HOST_OVERRIDE("_ZN2nn7friends12AsyncContext6CancelEv", zero);
HOST_OVERRIDE("_ZN2nn7friends12AsyncContext7HasDoneEPb", async_done);
HOST_OVERRIDE("_ZNK2nn7friends12AsyncContext9GetResultEv", unavailable);
HOST_OVERRIDE("_ZN2nn7friends25EnsureFriendListAvailableEPNS0_12AsyncContextE", unavailable);
HOST_OVERRIDE("_ZN2nn7friends13GetFriendListEPiPNS_7account23NetworkServiceAccountIdEiiRKNS0_12FriendFilterE", friend_list);
HOST_OVERRIDE("_ZN2nn7friends16UpdateFriendInfoEPNS0_6FriendEPKNS_7account23NetworkServiceAccountIdEi", unavailable);
HOST_OVERRIDE("_ZN2nn7friends14GetProfileListEPNS0_12AsyncContextEPNS0_7ProfileEPKNS_7account23NetworkServiceAccountIdEi", unavailable);
HOST_OVERRIDE("_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyEb", unavailable);
HOST_OVERRIDE("_ZN2nn7friends14AddPlayHistoryERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameES6_", unavailable);
HOST_OVERRIDE("_ZNK2nn7friends6Friend15GetProfileImageEPmPvm", friend_image);

// ---- nn::err: the error applet is a line in the log
static void show_error_variant(Cpu *c) {
    (void)c;
    rt_log("[RED] err: the game asks to show an error (ErrorResultVariant)");
}
HOST_OVERRIDE("_ZN2nn3err9ShowErrorERKNS0_18ErrorResultVariantE", show_error_variant);
