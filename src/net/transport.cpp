#include "net/transport.hpp"

#include "net/socket_api.hpp"

#include <errno.h>
#include <time.h>

#if defined(_WIN32)
#include <iphlpapi.h>
#include <mstcpip.h>
#undef interface  // see socket_api.hpp
#include <chrono>
#elif !defined(__SWITCH__)
#include <sys/ioctl.h>
#endif

#ifdef __SWITCH__
#include <switch.h>
#endif

// Not every platform has getifaddrs(). The Switch's BSD sockets are a subset
// of the usual ones and libnx has none; Android's Bionic gained it only in API
// 24, and the companion there is built to run further back than that.
//
// Only a host enumerating its own interfaces to broadcast on needs it, and
// both of those builds are companions -- they connect out and listen for
// broadcasts -- so the one function that wants it falls back to the
// all-subnets address rather than this file being forked in two.
//
// Written as what the platform can do rather than which platform it is, so
// raising Android's floor to 24 picks the real thing up on its own.
#if defined(__SWITCH__) || defined(_WIN32)
#define DS_GETIFADDRS_AVAILABLE 0
#elif defined(__ANDROID__) && defined(__ANDROID_API__) && __ANDROID_API__ < 24
#define DS_GETIFADDRS_AVAILABLE 0
#else
#define DS_GETIFADDRS_AVAILABLE 1
#endif

#if DS_GETIFADDRS_AVAILABLE
#define DS_HAVE_GETIFADDRS 1
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#endif

// Saying which interface a beacon leaves by needs both the interface list and
// per-datagram source control. Without either, the routing table chooses.
#if DS_GETIFADDRS_AVAILABLE && defined(IP_PKTINFO)
#define DS_HAVE_SOURCE_CHOICE 1
#else
#define DS_HAVE_SOURCE_CHOICE 0
#endif

#include <algorithm>
#include <cstring>
#include <utility>

#include "util/log.hpp"

namespace ds::net {
namespace {

bool set_non_blocking(int descriptor) { return set_socket_non_blocking(descriptor); }

// Neither side ever sends anything the other doesn't need to reply to, so an
// idle stream is normal, not a sign of trouble -- but a peer that vanished
// without closing (a device that slept, lost Wi-Fi, or was powered off) looks
// exactly the same from here as one still there, since nothing short of a
// probe tells the two apart. Without this, that stream sits "open" forever:
// the host's one companion slot is pinned on a connection that is never
// coming back, so every real reconnect attempt after it completes its own TCP
// handshake and then just waits, since the host never calls accept() while
// the phantom still holds the slot. The OS default idle time before the first
// probe is two hours, which is not useful here, so it is shortened to notice
// within about ten seconds instead.
void enable_keepalive(int descriptor) {
    const int one = 1;
    ::setsockopt(descriptor, SOL_SOCKET, SO_KEEPALIVE, DS_SOCKOPT(&one), sizeof(one));
    // How soon the probes start and how often they repeat is a per-socket
    // option only where the TCP stack exposes one. Where it does not -- the
    // Switch's does not -- keepalive is still on, just on that stack's own
    // schedule, which is the difference between noticing a vanished peer late
    // and never noticing at all. Late means hours: the default first probe is
    // two hours away on every stack here, and a companion sitting on a dead
    // session for two hours is indistinguishable from one that has hung.
    const int idle_seconds = 3;
    const int interval_seconds = 2;
    const int probe_count = 3;
    (void)idle_seconds;
    (void)interval_seconds;
    (void)probe_count;
    // Linux's name for "seconds of quiet before the first probe".
#if defined(TCP_KEEPIDLE)
    ::setsockopt(descriptor, IPPROTO_TCP, TCP_KEEPIDLE, DS_SOCKOPT(&idle_seconds), sizeof(idle_seconds));
    // Apple's name for the same thing, and only the same thing -- the two
    // below it are spelled alike on both, which is why this is the one option
    // that needs saying twice rather than the whole block being duplicated.
#elif defined(TCP_KEEPALIVE)
    ::setsockopt(descriptor, IPPROTO_TCP, TCP_KEEPALIVE, DS_SOCKOPT(&idle_seconds), sizeof(idle_seconds));
#endif
#if defined(TCP_KEEPINTVL)
    ::setsockopt(descriptor, IPPROTO_TCP, TCP_KEEPINTVL, DS_SOCKOPT(&interval_seconds), sizeof(interval_seconds));
#endif
#if defined(TCP_KEEPCNT)
    ::setsockopt(descriptor, IPPROTO_TCP, TCP_KEEPCNT, DS_SOCKOPT(&probe_count), sizeof(probe_count));
#endif
#if defined(_WIN32)
    // And the way every Windows takes it, which the options above (Windows
    // 10 1709 on) only spell differently: in milliseconds, with the number
    // of probes fixed by Windows at ten.
    tcp_keepalive timing {};
    timing.onoff = 1;
    timing.keepalivetime = static_cast<ULONG>(idle_seconds) * 1000u;
    timing.keepaliveinterval = static_cast<ULONG>(interval_seconds) * 1000u;
    DWORD returned = 0;
    ::WSAIoctl(static_cast<SOCKET>(descriptor), SIO_KEEPALIVE_VALS, &timing, sizeof(timing), nullptr, 0, &returned,
               nullptr, nullptr);
#endif
}

// The kernel's own send queue, which nothing above this file can see.
//
// That invisibility is the whole point of bounding it. The frame publisher
// drops a frame rather than queueing it when the link is behind, so that a
// companion that cannot keep up sees dropped frames instead of mounting
// latency -- but it decides that from the bytes still sitting in *this*
// process, and bytes handed to the kernel have left. Left to autotune, that
// queue grows into the megabytes: measured on loopback, 3.9 MB -- some
// ninety-five frames of a DS screen -- was accepted before one byte backed up
// where the publisher could see it. Every one of those frames is a frame the
// player is behind, and none of them can be dropped.
//
// Small enough that what hides in it is a frame or two rather than a second
// and a half, and still several times the bandwidth-delay product of a LAN at
// the bitrates this streams at, so a healthy link stays saturated.
constexpr int kSendQueueBytes = 64 * 1024;

void bound_send_queue(int descriptor) {
    ::setsockopt(descriptor, SOL_SOCKET, SO_SNDBUF, DS_SOCKOPT(&kSendQueueBytes), sizeof(kSendQueueBytes));
}

// Writing to a socket whose peer has gone raises SIGPIPE, which by default
// ends the process. Nothing here wants that: a peer disappearing is an
// ordinary end to a session and the error return says so perfectly well.
//
// The two ways of refusing it are not interchangeable, and which one exists
// is the platform's business. Linux has a per-send flag; the BSDs, and so
// Apple's platforms, have a per-socket option instead and no flag at all --
// naming MSG_NOSIGNAL there is not a runtime difference, it is a name that
// does not compile. So the flag is defined to nothing where it is missing and
// the option is set where it exists, and between them every socket in this
// file is covered on every platform.
#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

// What a failed connect actually means, where the errno on its own misleads.
//
// macOS answers a connection to a local address that the app has not been
// allowed to make with EHOSTUNREACH -- "No route to host", a sentence that
// sends somebody to look at their router. There is nothing wrong with the
// route. Since macOS 15 an application has to be granted the local network
// before it may open one, and a refusal is reported as though the machine
// were not there.
//
// Worth catching rather than passing the errno straight through, because
// this app's whole business is connecting to a machine on the local network:
// if it cannot, that is the first thing to suspect and the last thing the
// error text suggests. It reaches the player, not just the log -- the session
// puts its failure reason on screen.
std::string explain_connect_error(int code, const std::string& address) {
    std::string reason = std::string("connect: ") + socket_error_text(code);
#if defined(__APPLE__)
    if (code == EHOSTUNREACH || code == ENETUNREACH || code == EPERM || code == EACCES) {
        reason += " (" + address +
                  " is on this network, so this is most likely macOS refusing the local network "
                  "to this app: System Settings, Privacy & Security, Local Network)";
    }
#else
    (void)address;
#endif
    return reason;
}

void refuse_sigpipe(int descriptor) {
#if defined(SO_NOSIGPIPE)
    const int one = 1;
    ::setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, DS_SOCKOPT(&one), sizeof(one));
#else
    (void)descriptor;
#endif
}

#if defined(DS_HAVE_GETIFADDRS)
bool interface_is_wireless(const char* name) {
#if defined(__linux__)
    // The kernel gives every wireless interface this directory and gives no
    // other interface one, which beats guessing from the interface's name.
    struct stat entry {};
    return ::stat((std::string("/sys/class/net/") + name + "/wireless").c_str(), &entry) == 0;
#else
    (void)name;
    return false;
#endif
}
#endif

// Sends one datagram out of a named interface with its source address set to
// that interface's, so a machine on one network twice tells companions which
// of its two addresses to come back on. Falls back to letting the routing
// table decide, which is all a platform without the controls can do.
bool send_from(int descriptor, const LocalNetwork& network, const sockaddr_in& to,
               const uint8_t* data, std::size_t size) {
#if DS_HAVE_SOURCE_CHOICE
    in_addr source {};
    const unsigned int index =
        network.interface.empty() ? 0u : ::if_nametoindex(network.interface.c_str());
    if (index != 0 && ::inet_pton(AF_INET, network.address.c_str(), &source) == 1) {
        iovec payload {const_cast<uint8_t*>(data), size};
        alignas(cmsghdr) uint8_t control[CMSG_SPACE(sizeof(in_pktinfo))] = {0};
        msghdr message {};
        message.msg_name = const_cast<sockaddr_in*>(&to);
        message.msg_namelen = sizeof(to);
        message.msg_iov = &payload;
        message.msg_iovlen = 1;
        message.msg_control = control;
        message.msg_controllen = sizeof(control);

        cmsghdr* header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = IPPROTO_IP;
        header->cmsg_type = IP_PKTINFO;
        header->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
        in_pktinfo info {};
        info.ipi_ifindex = static_cast<int>(index);
        info.ipi_spec_dst = source;
        std::memcpy(CMSG_DATA(header), &info, sizeof(info));

        return ::sendmsg(descriptor, &message, 0) == static_cast<ssize_t>(size);
    }
#endif
    (void)network;
    return ::sendto(descriptor, DS_SOCKBUF(data), static_cast<int>(size), 0,
                    reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == static_cast<ssize_t>(size);
}

// A wire beats a radio: it is the faster and steadier of the two, and unlike
// the radio it is not sharing its air with the companion at the other end.
std::vector<LocalNetwork> wired_first(std::vector<LocalNetwork> networks) {
    std::stable_sort(networks.begin(), networks.end(),
                     [](const LocalNetwork& first, const LocalNetwork& second) {
                         return !first.wireless && second.wireless;
                     });
    return networks;
}

std::string describe(const sockaddr_in& address) {
    char text[INET_ADDRSTRLEN] = {0};
    ::inet_ntop(AF_INET, &address.sin_addr, text, sizeof(text));
    return std::string(text);
}

}  // namespace

uint64_t monotonic_millis() {
#if defined(_WIN32)
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
#endif
    timespec now {};
    ::clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000u + static_cast<uint64_t>(now.tv_nsec) / 1000000u;
}

// --- TcpStream --------------------------------------------------------------

TcpStream::~TcpStream() { close(); }

TcpStream::TcpStream(TcpStream&& other) noexcept
    : descriptor_(other.descriptor_),
      connecting_(other.connecting_),
      connect_error_(other.connect_error_),
      peer_address_(std::move(other.peer_address_)),
      outbox_(std::move(other.outbox_)),
      outbox_sent_(other.outbox_sent_) {
    other.descriptor_ = -1;
    other.outbox_sent_ = 0;
}

TcpStream& TcpStream::operator=(TcpStream&& other) noexcept {
    if (this != &other) {
        close();
        descriptor_ = other.descriptor_;
        connecting_ = other.connecting_;
        connect_error_ = other.connect_error_;
        peer_address_ = std::move(other.peer_address_);
        outbox_ = std::move(other.outbox_);
        outbox_sent_ = other.outbox_sent_;
        other.descriptor_ = -1;
        other.outbox_sent_ = 0;
    }
    return *this;
}

bool connect_error_looks_like_a_permission_gate(int code) {
    return code == EHOSTUNREACH || code == ENETUNREACH || code == EPERM || code == EACCES;
}

bool connect_is_undecided(int code) {
#if defined(__APPLE__)
    return connect_error_looks_like_a_permission_gate(code);
#else
    // Nowhere else asks permission, so nowhere else has an answer pending.
    (void)code;
    return false;
#endif
}

TcpStream TcpStream::adopt(int descriptor, std::string peer_address) {
    TcpStream stream;
    stream.descriptor_ = descriptor;
    stream.peer_address_ = std::move(peer_address);
    set_non_blocking(descriptor);
    refuse_sigpipe(descriptor);
    mark_as_interactive_media(descriptor);
    const int one = 1;
    // Frames are latency-sensitive and small; waiting to coalesce them adds
    // exactly the delay this is meant to avoid.
    ::setsockopt(descriptor, IPPROTO_TCP, TCP_NODELAY, DS_SOCKOPT(&one), sizeof(one));
    bound_send_queue(descriptor);
    enable_keepalive(descriptor);
    return stream;
}

bool TcpStream::start_connect(const std::string& address, uint16_t port, std::string* error) {
    close();
    connect_error_ = 0;

    descriptor_ = open_socket(AF_INET, SOCK_STREAM, 0);
    if (descriptor_ < 0) {
        if (error != nullptr) *error = std::string("socket: ") + socket_error_text(socket_error());
        return false;
    }
    set_non_blocking(descriptor_);
    refuse_sigpipe(descriptor_);
    const int one = 1;
    ::setsockopt(descriptor_, IPPROTO_TCP, TCP_NODELAY, DS_SOCKOPT(&one), sizeof(one));
    bound_send_queue(descriptor_);
    enable_keepalive(descriptor_);
    // Control messages are small and rare, but they are also the ones a player
    // is waiting on when they press something -- see
    // mark_as_interactive_media().
    mark_as_interactive_media(descriptor_);

    sockaddr_in target {};
    target.sin_family = AF_INET;
    target.sin_port = htons(port);
    if (::inet_pton(AF_INET, address.c_str(), &target.sin_addr) != 1) {
        if (error != nullptr) *error = "not an IPv4 address: " + address;
        close();
        return false;
    }

    peer_address_ = address;
    if (::connect(descriptor_, reinterpret_cast<sockaddr*>(&target), sizeof(target)) == 0) {
        connecting_ = false;
        return true;
    }
    const int connect_code = socket_error();
    if (socket_connect_pending(connect_code)) {
        connecting_ = true;
        return true;
    }
    connect_error_ = connect_code;
    if (error != nullptr) *error = explain_connect_error(connect_error_, address);
    close();
    return false;
}

std::string TcpStream::local_address() const {
    if (descriptor_ < 0) {
        return std::string();
    }
    sockaddr_in local {};
    socklen_type length = sizeof(local);
    if (::getsockname(descriptor_, reinterpret_cast<sockaddr*>(&local), &length) != 0) {
        return std::string();
    }
    return describe(local);
}

void TcpStream::close() {
    if (descriptor_ >= 0) {
        close_socket(descriptor_);
        descriptor_ = -1;
    }
    connecting_ = false;
    outbox_.clear();
    outbox_sent_ = 0;
}

void TcpStream::send(const uint8_t* data, std::size_t size) {
    if (descriptor_ < 0 || data == nullptr || size == 0) {
        return;
    }
    outbox_.insert(outbox_.end(), data, data + size);
    queued_total_ += size;
}

// The backlog nobody can see from outside: what this process is still holding,
// plus what the kernel has accepted but not yet put on the wire.
//
// That second part matters as much as the first. A sender that decides how far
// behind it is from its own queue alone believes it is keeping up right until
// the socket buffer is full, and everything sitting in that buffer is picture
// the player has not been shown yet. SIOCOUTQ is how Linux answers it; where a
// stack does not, the bound on SO_SNDBUF is what keeps the invisible part small
// enough not to matter.
std::size_t TcpStream::backlog_bytes() const {
    std::size_t total = pending_bytes();
#if defined(SIOCOUTQ) && !defined(__SWITCH__)
    if (descriptor_ >= 0) {
        int unsent = 0;
        if (::ioctl(descriptor_, SIOCOUTQ, &unsent) == 0 && unsent > 0) {
            total += static_cast<std::size_t>(unsent);
        }
    }
#endif
    return total;
}

bool TcpStream::pump(std::vector<uint8_t>& inbox, std::string* error) {
    if (descriptor_ < 0) {
        if (error != nullptr) *error = "not connected";
        return false;
    }

    if (connecting_) {
        // SO_ERROR only means anything once the socket reports itself
        // writable, which is how a non-blocking connect says it has finished
        // -- either way. Asked before that it reads 0, which is
        // indistinguishable from success: the old code took that for a
        // completed handshake on the very first poll, milliseconds after the
        // connect started, and the hello then went into a socket still in
        // SYN_SENT. Against a host at an address this device cannot route to
        // that looks exactly like being connected, right up until the join
        // times out.
        pollfd waiting {};
        waiting.fd = descriptor_;
        waiting.events = POLLOUT;
        const int ready = poll_sockets(&waiting, 1, 0);
        if (ready < 0 && socket_error() != EINTR) {
            if (error != nullptr) *error = std::string("poll: ") + socket_error_text(socket_error());
            return false;
        }
        if (ready <= 0 || (waiting.revents & (POLLOUT | POLLERR | POLLHUP)) == 0) {
            return true;  // still handshaking
        }
        int result = 0;
        socklen_type length = sizeof(result);
        if (::getsockopt(descriptor_, SOL_SOCKET, SO_ERROR, DS_SOCKOPT_OUT(&result), &length) != 0) {
            if (error != nullptr) *error = std::string("getsockopt: ") + socket_error_text(socket_error());
            return false;
        }
        if (result != 0) {
            // The same explanation as the immediate failure above: which of
            // the two a refusal arrives through is the kernel's business, not
            // a difference worth having two messages for.
            connect_error_ = result;
            if (error != nullptr) *error = explain_connect_error(result, peer_address_);
            return false;
        }
        connecting_ = false;
    }

    // Writes first, so a frame queued this tick goes out this tick.
    while (outbox_sent_ < outbox_.size()) {
        const ssize_t written = ::send(descriptor_, DS_SOCKBUF(outbox_.data() + outbox_sent_),
                                       static_cast<int>(outbox_.size() - outbox_sent_), kSendFlags);
        if (written > 0) {
            outbox_sent_ += static_cast<std::size_t>(written);
            continue;
        }
        const int send_code = written < 0 ? socket_error() : 0;
        if (written < 0 && socket_would_block(send_code)) {
            break;  // the kernel buffer is full; the rest goes next tick
        }
        if (error != nullptr) *error = std::string("send: ") + socket_error_text(send_code);
        return false;
    }
    if (outbox_sent_ > 0) {
        outbox_.erase(outbox_.begin(), outbox_.begin() + static_cast<long>(outbox_sent_));
        outbox_sent_ = 0;
    }

    uint8_t chunk[64 * 1024];
    while (true) {
        const ssize_t read = ::recv(descriptor_, DS_SOCKBUF_OUT(chunk), sizeof(chunk), 0);
        if (read > 0) {
            inbox.insert(inbox.end(), chunk, chunk + read);
            continue;
        }
        if (read == 0) {
            if (error != nullptr) *error = "the other device disconnected";
            return false;
        }
        const int recv_code = socket_error();
        if (socket_would_block(recv_code)) {
            break;
        }
        if (recv_code == EINTR) {
            continue;
        }
        if (error != nullptr) *error = std::string("recv: ") + socket_error_text(recv_code);
        return false;
    }
    return true;
}

// --- TcpListener ------------------------------------------------------------

TcpListener::~TcpListener() { stop(); }

bool TcpListener::start(uint16_t port, std::string* error) {
    stop();

    descriptor_ = open_socket(AF_INET, SOCK_STREAM, 0);
    if (descriptor_ < 0) {
        if (error != nullptr) *error = std::string("socket: ") + socket_error_text(socket_error());
        return false;
    }
    // Lets a restarted host take its port straight back rather than waiting
    // out TIME_WAIT. Not on Windows, where SO_REUSEADDR means something else
    // entirely -- a second listener stealing a port that is still in use --
    // and a closed listener's port is free again at once anyway.
#if !defined(_WIN32)
    const int one = 1;
    ::setsockopt(descriptor_, SOL_SOCKET, SO_REUSEADDR, DS_SOCKOPT(&one), sizeof(one));
#endif
    set_non_blocking(descriptor_);
    refuse_sigpipe(descriptor_);

    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);
    if (::bind(descriptor_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        if (error != nullptr) {
            *error = "cannot listen on port " + std::to_string(port) + ": " + socket_error_text(socket_error());
        }
        stop();
        return false;
    }
    if (::listen(descriptor_, 4) != 0) {
        if (error != nullptr) *error = std::string("listen: ") + socket_error_text(socket_error());
        stop();
        return false;
    }

    // Port 0 means "any free port"; read back what we actually got.
    socklen_type length = sizeof(address);
    if (::getsockname(descriptor_, reinterpret_cast<sockaddr*>(&address), &length) == 0) {
        port_ = ntohs(address.sin_port);
    } else {
        port_ = port;
    }
    return true;
}

void TcpListener::stop() {
    if (descriptor_ >= 0) {
        close_socket(descriptor_);
        descriptor_ = -1;
    }
    port_ = 0;
}

bool TcpListener::accept(TcpStream& out) {
    if (descriptor_ < 0) {
        return false;
    }
    sockaddr_in peer {};
    socklen_type length = sizeof(peer);
    const int accepted = static_cast<int>(::accept(descriptor_, reinterpret_cast<sockaddr*>(&peer), &length));
    if (accepted < 0) {
        return false;
    }
    out = TcpStream::adopt(accepted, describe(peer));
    return true;
}

// --- UdpSocket --------------------------------------------------------------

UdpSocket::~UdpSocket() { stop(); }

// Tells the network this traffic is a live picture, not a download.
//
// This is the part of what Sunshine and Moonlight do that this app was
// missing, and it is not a tuning knob -- it is a different queue.
//
// Wifi does not treat all packets alike. Every 802.11n-or-later access point
// sorts traffic into four WMM access categories, and a station's own driver
// does the same on the way out: voice and video wait less long before trying
// the air, get a shorter contention window when they do, and -- this is the
// part that matters here -- are not held back by the power-save buffering that
// parks background traffic until the next beacon. A beacon interval is about
// 100ms, which is the size of the delay this stream keeps measuring on one
// frame in twenty, on a link that loses nothing at all and did not care when
// the bytes were cut to a third.
//
// Which category a packet lands in is decided by the DSCP bits in its IP
// header, and nothing sets those by default, so every datagram this app sends
// has been going out as best-effort -- the same class as a file copy. Marking
// it Expedited Forwarding is what Moonlight sets on its video socket and what
// Sunshine's QoS option does at the other end.
//
// Best-effort in both senses: a network that ignores DSCP is unaffected, a
// kernel that refuses the option leaves the socket exactly as it was, and
// neither is worth reporting. It costs one setsockopt and cannot make
// anything worse.
void mark_as_interactive_media(int descriptor) {
    if (descriptor < 0) {
        return;
    }
// IP_TOS comes from <netinet/in.h>, not <netinet/ip.h>. The latter holds the
// IPTOS_* names for the byte's values, which this does not use -- and libnx
// does not ship it, so including it stopped the Switch build outright.
//
// Where it has always been there, its absence is a mistake and not a platform
// fact, and the #if below would otherwise turn the marking off without a word.
#if !defined(IP_TOS) && (defined(__linux__) || defined(__APPLE__))
#error "IP_TOS should come from <netinet/in.h> here; wifi would treat the stream as a file copy"
#endif
#if defined(IP_TOS)
    // DSCP 46 (Expedited Forwarding) in the upper six bits: 46 << 2 == 0xb8.
    // The same value Moonlight uses.
    const int tos = 0xb8;
    ::setsockopt(descriptor, IPPROTO_IP, IP_TOS, DS_SOCKOPT(&tos), sizeof(tos));
#endif
#if defined(SO_PRIORITY)
    // And the local queue this leaves by, which on Linux is a separate
    // decision from what the IP header says: 6 is the band mapped to
    // interactive traffic by the default qdisc.
    const int priority = 6;
    ::setsockopt(descriptor, SOL_SOCKET, SO_PRIORITY, DS_SOCKOPT(&priority), sizeof(priority));
#endif
#if defined(SO_NET_SERVICE_TYPE) && defined(NET_SERVICE_TYPE_VI)
    // Apple's own name for the same idea, which is what actually reaches the
    // wifi driver on a Mac; the ToS byte alone does not.
    const int service = NET_SERVICE_TYPE_VI;
    ::setsockopt(descriptor, SOL_SOCKET, SO_NET_SERVICE_TYPE, DS_SOCKOPT(&service), sizeof(service));
#endif
}

bool UdpSocket::start(uint16_t listen_port, bool allow_broadcast, std::string* error) {
    stop();

    descriptor_ = open_socket(AF_INET, SOCK_DGRAM, 0);
    if (descriptor_ < 0) {
        if (error != nullptr) *error = std::string("socket: ") + socket_error_text(socket_error());
        return false;
    }
    set_non_blocking(descriptor_);
    const int one = 1;
    ::setsockopt(descriptor_, SOL_SOCKET, SO_REUSEADDR, DS_SOCKOPT(&one), sizeof(one));
    if (allow_broadcast) {
        ::setsockopt(descriptor_, SOL_SOCKET, SO_BROADCAST, DS_SOCKOPT(&one), sizeof(one));
    }
    // The same motivation as TCP's own bound_send_queue() -- see its comment
    // -- but not the same number. TCP's 64KB is fine for that connection's
    // own small, steady traffic (session state, requests, control messages);
    // it is not fine here. A UDP send that will not fit fails outright, with
    // nothing like TcpStream's outbox to hold the remainder for a later
    // pump() -- and one HostSession::publish_screens() call fragments and
    // fires off an entire H.264 frame's worth of sends back to back with no
    // pacing between them (see send_frame_fragments()). Reusing TCP's bound
    // here meant a keyframe -- the one frame in a session large enough to
    // matter, arriving right at connect and then every couple of seconds
    // after -- could fill it before its own fragments were half sent,
    // silently losing the rest to a full buffer rather than to the network
    // at all. Sized to comfortably clear a keyframe at the bitrates this
    // streams at, while still well short of the kernel's own default (which
    // is what let latency grow unseen in the first place).
    constexpr int kMediaSendQueueBytes = 512 * 1024;
    ::setsockopt(descriptor_, SOL_SOCKET, SO_SNDBUF, DS_SOCKOPT(&kMediaSendQueueBytes),
                sizeof(kMediaSendQueueBytes));
    // And the same argument for the other end of the wire, which turned out
    // to matter more. A receiving app drains this once a frame; between two
    // of those drains a whole keyframe can land, and a keyframe at these
    // bitrates is tens of kilobytes arriving as a burst of small datagrams.
    // A buffer smaller than one keyframe loses part of every keyframe --
    // which makes the receiver ask for another one, which does not fit
    // either. That is not hypothetical: a Switch, whose platform default is
    // 42 KB, sat in exactly that loop (5-8 frames lost and 7-8 keyframes
    // asked for, every second, for a whole session).
    //
    // Raising it is a request, not a demand: a platform with a lower ceiling
    // keeps whatever it allows, and one whose default is already larger keeps
    // that. Which is why the Switch build also raises the ceiling itself --
    // see socketInitialize() in the companion's main().
    constexpr int kMediaReceiveQueueBytes = 1024 * 1024;
    ::setsockopt(descriptor_, SOL_SOCKET, SO_RCVBUF, DS_SOCKOPT(&kMediaReceiveQueueBytes),
                sizeof(kMediaReceiveQueueBytes));

    mark_as_interactive_media(descriptor_);

    if (listen_port != 0) {
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(listen_port);
        if (::bind(descriptor_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
            if (error != nullptr) {
                *error = "cannot bind UDP port " + std::to_string(listen_port) + ": " +
                         socket_error_text(socket_error());
            }
            stop();
            return false;
        }
    }
    return true;
}

void UdpSocket::stop() {
    if (descriptor_ >= 0) {
        close_socket(descriptor_);
        descriptor_ = -1;
    }
    // A pin belongs to the session that set it. Left behind, it would be
    // inherited by whatever this socket is next used for -- and one of these
    // is deliberately reused rather than remade between sessions (see
    // CompanionSession::begin_search()), so this is a real path, not a
    // hypothetical one.
    source_ = LocalNetwork();
}

bool UdpSocket::broadcast(uint16_t port, const uint8_t* data, std::size_t size) {
    if (descriptor_ < 0 || data == nullptr || size == 0) {
        return false;
    }
    bool any = false;
    for (const LocalNetwork& network : announce_networks()) {
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        if (::inet_pton(AF_INET, network.broadcast.c_str(), &address.sin_addr) != 1) {
            continue;
        }
        any = send_from(descriptor_, network, address, data, size) || any;
    }
    return any;
}

void UdpSocket::set_source_address(const std::string& address) {
    source_ = LocalNetwork();
    if (address.empty()) {
        return;
    }
    // Matched against what the kernel actually reports rather than trusted as
    // given: send_from() needs the interface that owns the address, not just
    // the address, and an address this machine does not have would otherwise
    // pin sends to an interface index of zero and drop them.
    for (const LocalNetwork& network : local_networks()) {
        if (network.address == address) {
            source_ = network;
            return;
        }
    }
}

bool UdpSocket::send_to(const std::string& address, uint16_t port, const uint8_t* data,
                        std::size_t size) {
    if (descriptor_ < 0 || data == nullptr || size == 0) {
        return false;
    }
    sockaddr_in target {};
    target.sin_family = AF_INET;
    target.sin_port = htons(port);
    if (::inet_pton(AF_INET, address.c_str(), &target.sin_addr) != 1) {
        return false;
    }
    if (!source_.address.empty()) {
        // The same mechanism the beacon uses to answer on every network it is
        // on, doing the opposite job here: holding one session to one of them.
        return send_from(descriptor_, source_, target, data, size);
    }
    const ssize_t sent = ::sendto(descriptor_, DS_SOCKBUF(data), static_cast<int>(size), 0,
                                  reinterpret_cast<sockaddr*>(&target), sizeof(target));
    return sent == static_cast<ssize_t>(size);
}

bool UdpSocket::receive(std::vector<uint8_t>& out, std::string& from_address) {
    uint16_t ignored_port = 0;
    return receive(out, from_address, ignored_port);
}

bool UdpSocket::receive(std::vector<uint8_t>& out, std::string& from_address,
                        uint16_t& from_port) {
    if (descriptor_ < 0) {
        return false;
    }
    // Comfortably above kMaxMediaDatagramBytes (protocol.hpp), which is what
    // every sender in this codebase is meant to stay under -- this is a
    // safety margin against a truncated read silently corrupting a datagram
    // that overran it, not the real bound.
    uint8_t chunk[4096];
    sockaddr_in peer {};
    socklen_type length = sizeof(peer);
    const ssize_t read = ::recvfrom(descriptor_, DS_SOCKBUF_OUT(chunk), sizeof(chunk), 0,
                                    reinterpret_cast<sockaddr*>(&peer), &length);
    if (read <= 0) {
        return false;
    }
    out.assign(chunk, chunk + read);
    from_address = describe(peer);
    from_port = ntohs(peer.sin_port);
    return true;
}

bool UdpSocket::wait_readable(int timeout_ms) const {
    if (descriptor_ < 0) {
        return false;
    }
    pollfd waiting {};
    waiting.fd = descriptor_;
    waiting.events = POLLIN;
    return poll_sockets(&waiting, 1, timeout_ms) > 0 && (waiting.revents & POLLIN) != 0;
}

std::vector<LocalNetwork> local_networks() {
    std::vector<LocalNetwork> networks;

#if defined(DS_HAVE_GETIFADDRS)
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) == 0) {
        for (ifaddrs* entry = list; entry != nullptr; entry = entry->ifa_next) {
            if (entry->ifa_addr == nullptr || entry->ifa_addr->sa_family != AF_INET) {
                continue;
            }
            if ((entry->ifa_flags & IFF_UP) == 0) {
                continue;
            }
            LocalNetwork network;
            network.interface = entry->ifa_name != nullptr ? entry->ifa_name : "";
            network.address = describe(*reinterpret_cast<sockaddr_in*>(entry->ifa_addr));
            network.wireless = interface_is_wireless(network.interface.c_str());
            if (entry->ifa_netmask != nullptr && entry->ifa_netmask->sa_family == AF_INET) {
                network.netmask = describe(*reinterpret_cast<sockaddr_in*>(entry->ifa_netmask));
            }
            // Loopback is included on purpose: it is how two instances on one
            // machine find each other, which is exactly what the tests do.
            if ((entry->ifa_flags & IFF_BROADCAST) != 0 && entry->ifa_broadaddr != nullptr) {
                network.broadcast = describe(*reinterpret_cast<sockaddr_in*>(entry->ifa_broadaddr));
            } else if ((entry->ifa_flags & IFF_LOOPBACK) != 0) {
                network.broadcast = network.address;
            } else {
                continue;
            }
            networks.push_back(network);
        }
        ::freeifaddrs(list);
    }
#elif defined(_WIN32)
    // Windows's interface list. Only adapters that are up and have an IPv4
    // address; the broadcast address is worked out from the prefix length,
    // since Windows reports no broadcast address of its own.
    ensure_sockets();
    ULONG bytes = 16 * 1024;
    std::vector<uint8_t> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(bytes);
        result = ::GetAdaptersAddresses(
            AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &bytes);
    }
    if (result == NO_ERROR) {
        for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter != nullptr;
             adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp) continue;
            for (auto* unicast = adapter->FirstUnicastAddress; unicast != nullptr; unicast = unicast->Next) {
                const sockaddr* raw = unicast->Address.lpSockaddr;
                if (raw == nullptr || raw->sa_family != AF_INET) continue;
                const sockaddr_in own = *reinterpret_cast<const sockaddr_in*>(raw);
                LocalNetwork network;
                network.interface = adapter->AdapterName != nullptr ? adapter->AdapterName : "";
                network.address = describe(own);
                network.wireless = adapter->IfType == IF_TYPE_IEEE80211;
                if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
                    network.broadcast = network.address;
                } else {
                    const unsigned prefix = unicast->OnLinkPrefixLength;
                    if (prefix == 0 || prefix > 32) continue;
                    const uint32_t mask = prefix == 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> prefix);
                    sockaddr_in everyone = own;
                    everyone.sin_addr.s_addr = own.sin_addr.s_addr | htonl(~mask);
                    network.broadcast = describe(everyone);
                }
                networks.push_back(network);
            }
        }
    }
#elif defined(__SWITCH__)
    // No interface list here, but the console is only ever on one network,
    // and nifm knows it. Without it a Switch hosting a game announced itself
    // on 255.255.255.255 alone -- which nothing on the network heard -- so a
    // Steam Deck looking for a game never listed it.
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        u32 address = 0;
        u32 mask = 0;
        u32 gateway = 0;
        u32 dns[2] = {0, 0};
        // All in network byte order, as an in_addr holds them.
        if (R_SUCCEEDED(nifmGetCurrentIpConfigInfo(&address, &mask, &gateway, &dns[0], &dns[1])) &&
            address != 0 && mask != 0) {
            sockaddr_in own {};
            own.sin_family = AF_INET;
            own.sin_addr.s_addr = address;
            sockaddr_in everyone = own;
            everyone.sin_addr.s_addr = address | ~mask;
            LocalNetwork network;
            network.address = describe(own);
            network.broadcast = describe(everyone);
            networks.push_back(network);
        }
        nifmExit();
    }
#endif

    return networks;
}

std::vector<std::string> neighbour_addresses(const LocalNetwork& network, std::size_t limit) {
    std::vector<std::string> addresses;
    in_addr own {};
    if (network.address == network.broadcast ||
        ::inet_pton(AF_INET, network.address.c_str(), &own) != 1) {
        return addresses;
    }
    uint32_t mask = 0xFFFFFF00u;
    in_addr given {};
    if (!network.netmask.empty() && ::inet_pton(AF_INET, network.netmask.c_str(), &given) == 1) {
        mask = ntohl(given.s_addr);
    }
    const uint32_t self = ntohl(own.s_addr);
    if (static_cast<uint64_t>(~mask) + 1 > static_cast<uint64_t>(limit) + 2) mask = 0xFFFFFF00u;
    const uint32_t first = (self & mask) + 1;
    const uint32_t last = (self | ~mask) - 1;
    for (uint32_t host = first; host <= last && host > (self & mask); ++host) {
        if (host == self) continue;
        if (addresses.size() >= limit) break;
        in_addr each {};
        each.s_addr = htonl(host);
        char text[INET_ADDRSTRLEN] = {};
        if (::inet_ntop(AF_INET, &each, text, sizeof(text)) != nullptr) addresses.push_back(text);
    }
    return addresses;
}

std::vector<LocalNetwork> announce_networks() { return announce_networks(local_networks()); }

std::vector<LocalNetwork> announce_networks(const std::vector<LocalNetwork>& networks) {
    std::vector<LocalNetwork> announce;
    for (const LocalNetwork& network : wired_first(networks)) {
        const bool seen = std::any_of(announce.begin(), announce.end(),
                                      [&network](const LocalNetwork& already) {
                                          return already.broadcast == network.broadcast;
                                      });
        if (!seen) {
            announce.push_back(network);
        }
    }
#ifdef __SWITCH__
    // As well as the network's own, not instead: which of the two Nintendo's
    // sockets actually put on the air is not something to bet discovery on.
    const bool always_everywhere = true;
#else
    const bool always_everywhere = false;
#endif
    if (announce.empty() || always_everywhere) {
        LocalNetwork everywhere;
        everywhere.broadcast = "255.255.255.255";
        announce.push_back(everywhere);
    }
    return announce;
}

std::string shared_network_warning(const std::vector<LocalNetwork>& given) {
    const std::vector<LocalNetwork> networks = wired_first(given);
    for (std::size_t first = 0; first < networks.size(); ++first) {
        std::vector<std::string> sharing;
        for (const LocalNetwork& network : networks) {
            if (network.broadcast == networks[first].broadcast) {
                sharing.push_back(network.interface + " (" + network.address + ")");
            }
        }
        if (sharing.size() < 2) {
            continue;
        }
        // Only the first such network is reported: a machine on one network
        // twice is already the whole of what the reader has to go and fix.
        std::string named;
        for (std::size_t index = 0; index < sharing.size(); ++index) {
            if (index > 0) named += index + 1 == sharing.size() ? " and " : ", ";
            named += sharing[index];
        }
        return named + " are on the same network; companions are pointed at " +
               networks[first].interface +
               ", but this machine still answers on the others and streaming can be uneven "
               "until they are off";
    }
    return std::string();
}

}  // namespace ds::net
