#include "Core/NetDriver.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace Pi {

namespace {

constexpr uint32_t kNetMagic = 0x54454E50u; // "PNET"
constexpr uint8_t kPktHello = 1;
constexpr uint8_t kPktWelcome = 2;
constexpr uint8_t kPktEntityState = 3;
constexpr uint8_t kPktRpc = 4;
constexpr float kReplicationIntervalSec = 1.0f / 20.0f;

#ifdef _WIN32
using PiSocket = SOCKET;
constexpr PiSocket kInvalidSocket = INVALID_SOCKET;
using SockLenT = int;

bool EnsureNetStarted() {
    static bool sStarted = false;
    static bool sOk = false;
    if (!sStarted) {
        sStarted = true;
        WSADATA wsa{};
        sOk = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    return sOk;
}

void CloseSock(PiSocket s) { closesocket(s); }

void SetNonBlocking(PiSocket s) {
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
}
#else
using PiSocket = int;
constexpr PiSocket kInvalidSocket = -1;
using SockLenT = socklen_t;

bool EnsureNetStarted() { return true; }
void CloseSock(PiSocket s) { close(s); }

void SetNonBlocking(PiSocket s) {
    const int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
}
#endif

bool SameAddr(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_family == b.sin_family &&
           a.sin_port == b.sin_port &&
           a.sin_addr.s_addr == b.sin_addr.s_addr;
}

void AppendBytes(std::vector<uint8_t>& buf, const void* ptr, size_t n) {
    const auto* p = static_cast<const uint8_t*>(ptr);
    buf.insert(buf.end(), p, p + n);
}

template <typename T>
void AppendVal(std::vector<uint8_t>& buf, const T& v) {
    AppendBytes(buf, &v, sizeof(T));
}

template <typename T>
bool ReadVal(const uint8_t* data, size_t len, size_t& off, T& out) {
    if (off + sizeof(T) > len) return false;
    std::memcpy(&out, data + off, sizeof(T));
    off += sizeof(T);
    return true;
}

void AppendStr(std::vector<uint8_t>& buf, const std::string& s) {
    const uint16_t n = static_cast<uint16_t>(std::min<size_t>(s.size(), 512));
    AppendVal(buf, n);
    if (n > 0) AppendBytes(buf, s.data(), n);
}

bool ReadStr(const uint8_t* data, size_t len, size_t& off, std::string& out) {
    uint16_t n = 0;
    if (!ReadVal(data, len, off, n) || off + n > len) return false;
    out.assign(reinterpret_cast<const char*>(data + off), n);
    off += n;
    return true;
}

} // namespace

struct NetPeer {
    uint32_t id = 0;
    sockaddr_in addr{};
};

struct NetDriver::Impl {
    PiSocket sock = kInvalidSocket;
    sockaddr_in serverAddr{};
    bool active = false;
    bool isServer = false;
    bool connected = false;
    uint16_t localPort = 0;
    uint32_t assignedPeerId = 0;
    uint32_t nextPeerId = 1;
    uint32_t packetsSent = 0;
    uint32_t packetsReceived = 0;
    float replAccum = 0.0f;
    float helloAccum = 0.0f;

    std::vector<NetPeer> peers;
    RepNotifyCallback onRepNotify;
    RpcCallback onRpc;

    void SendRawTo(const std::vector<uint8_t>& pkt, const sockaddr_in& to) {
        if (sock == kInvalidSocket || pkt.empty()) return;
        const auto sent = sendto(
            sock,
            reinterpret_cast<const char*>(pkt.data()),
#ifdef _WIN32
            static_cast<int>(pkt.size()),
#else
            pkt.size(),
#endif
            0,
            reinterpret_cast<const sockaddr*>(&to),
            sizeof(to));
        if (sent > 0) ++packetsSent;
    }

    uint32_t FindOrAddPeer(const sockaddr_in& from) {
        for (const auto& p : peers) {
            if (SameAddr(p.addr, from)) return p.id;
        }
        NetPeer np;
        np.id = nextPeerId++;
        np.addr = from;
        peers.push_back(np);
        return np.id;
    }
};

NetDriver::NetDriver() : impl_(std::make_unique<Impl>()) {}

NetDriver::~NetDriver() {
    Disconnect();
}

bool NetDriver::Host(uint16_t port, std::string& outError) {
    Disconnect();
    if (!EnsureNetStarted()) {
        outError = "Network subsystem initialization failed.";
        return false;
    }
    PiSocket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket) {
        outError = "Failed to create UDP socket.";
        return false;
    }
    SetNonBlocking(s);

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = htons(port);
    if (bind(s, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr)) < 0) {
        CloseSock(s);
        outError = "Failed to bind UDP port " + std::to_string(port);
        return false;
    }

    sockaddr_in actual{};
    SockLenT actualLen = sizeof(actual);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&actual), &actualLen) == 0) {
        impl_->localPort = ntohs(actual.sin_port);
    } else {
        impl_->localPort = port;
    }

    impl_->sock = s;
    impl_->active = true;
    impl_->isServer = true;
    impl_->connected = true;
    impl_->assignedPeerId = 0;
    impl_->nextPeerId = 1;
    return true;
}

bool NetDriver::Connect(const std::string& hostIp, uint16_t port, std::string& outError) {
    Disconnect();
    if (!EnsureNetStarted()) {
        outError = "Network subsystem initialization failed.";
        return false;
    }
    PiSocket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket) {
        outError = "Failed to create UDP socket.";
        return false;
    }
    SetNonBlocking(s);

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = INADDR_ANY;
    local.sin_port = 0;
    if (bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0) {
        CloseSock(s);
        outError = "Failed to bind client ephemeral UDP port.";
        return false;
    }

    sockaddr_in srv{};
    srv.sin_family = AF_INET;
    srv.sin_port = htons(port);
    if (inet_pton(AF_INET, hostIp.c_str(), &srv.sin_addr) != 1) {
        CloseSock(s);
        outError = "Invalid IPv4 address: " + hostIp;
        return false;
    }

    sockaddr_in actual{};
    SockLenT actualLen = sizeof(actual);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&actual), &actualLen) == 0) {
        impl_->localPort = ntohs(actual.sin_port);
    }

    impl_->sock = s;
    impl_->serverAddr = srv;
    impl_->active = true;
    impl_->isServer = false;
    impl_->connected = false;
    impl_->helloAccum = 1.0f;

    std::vector<uint8_t> pkt;
    AppendVal(pkt, kNetMagic);
    AppendVal(pkt, kPktHello);
    impl_->SendRawTo(pkt, impl_->serverAddr);
    return true;
}

void NetDriver::Disconnect() {
    if (impl_->sock != kInvalidSocket) {
        CloseSock(impl_->sock);
        impl_->sock = kInvalidSocket;
    }
    impl_->active = false;
    impl_->isServer = false;
    impl_->connected = false;
    impl_->localPort = 0;
    impl_->assignedPeerId = 0;
    impl_->peers.clear();
    impl_->replAccum = 0.0f;
    impl_->helloAccum = 0.0f;
}

void NetDriver::Poll(Scene& scene, float dtSec) {
    if (!impl_->active || impl_->sock == kInvalidSocket) return;

    uint8_t rx[1500]{};
    for (int guard = 0; guard < 128; ++guard) {
        sockaddr_in from{};
        SockLenT fromLen = sizeof(from);
        const auto n = recvfrom(
            impl_->sock,
            reinterpret_cast<char*>(rx),
#ifdef _WIN32
            static_cast<int>(sizeof(rx)),
#else
            sizeof(rx),
#endif
            0,
            reinterpret_cast<sockaddr*>(&from),
            &fromLen);
        if (n < 0) {
#ifdef _WIN32
            const int err = WSAGetLastError();
            if (err == WSAECONNRESET || err == WSAEMSGSIZE) continue;
            break;
#else
            break;
#endif
        }
        if (n == 0) break;
        const size_t len = static_cast<size_t>(n);
        size_t off = 0;
        uint32_t magic = 0;
        uint8_t pktType = 0;
        if (!ReadVal(rx, len, off, magic) || magic != kNetMagic || !ReadVal(rx, len, off, pktType)) {
            continue;
        }
        ++impl_->packetsReceived;

        if (pktType == kPktHello && impl_->isServer) {
            const uint32_t pid = impl_->FindOrAddPeer(from);
            std::vector<uint8_t> reply;
            AppendVal(reply, kNetMagic);
            AppendVal(reply, kPktWelcome);
            AppendVal(reply, pid);
            impl_->SendRawTo(reply, from);
        } else if (pktType == kPktWelcome && !impl_->isServer) {
            uint32_t pid = 0;
            if (ReadVal(rx, len, off, pid)) {
                impl_->assignedPeerId = pid;
                impl_->connected = true;
            }
        } else if (pktType == kPktEntityState && !impl_->isServer) {
            uint16_t count = 0;
            if (!ReadVal(rx, len, off, count)) continue;
            for (uint16_t i = 0; i < count; ++i) {
                std::string name;
                std::array<float, 3> pos{}, rot{};
                if (!ReadStr(rx, len, off, name) ||
                    !ReadVal(rx, len, off, pos) ||
                    !ReadVal(rx, len, off, rot)) {
                    break;
                }
                if (Entity* e = scene.FindEntityByName(name)) {
                    const bool changed =
                        std::fabs(e->transform.position[0] - pos[0]) > 1e-4f ||
                        std::fabs(e->transform.position[1] - pos[1]) > 1e-4f ||
                        std::fabs(e->transform.position[2] - pos[2]) > 1e-4f;
                    e->transform.position = pos;
                    e->transform.rotationDeg = rot;
                    if (changed && impl_->onRepNotify) {
                        impl_->onRepNotify(e->id, pos, rot);
                    }
                }
            }
        } else if (pktType == kPktRpc) {
            uint8_t modeByte = 0;
            uint32_t senderId = 0;
            std::string rpcName, payload;
            if (!ReadVal(rx, len, off, modeByte) ||
                !ReadVal(rx, len, off, senderId) ||
                !ReadStr(rx, len, off, rpcName) ||
                !ReadStr(rx, len, off, payload)) {
                continue;
            }
            const RpcMode mode = static_cast<RpcMode>(std::min<uint8_t>(modeByte, 2));
            if (impl_->isServer) {
                senderId = impl_->FindOrAddPeer(from);
                if (mode == RpcMode::NetMulticast) {
                    std::vector<uint8_t> fwd;
                    AppendVal(fwd, kNetMagic);
                    AppendVal(fwd, kPktRpc);
                    AppendVal(fwd, static_cast<uint8_t>(RpcMode::NetMulticast));
                    AppendVal(fwd, senderId);
                    AppendStr(fwd, rpcName);
                    AppendStr(fwd, payload);
                    for (const auto& p : impl_->peers) {
                        impl_->SendRawTo(fwd, p.addr);
                    }
                }
            }
            if (impl_->onRpc) {
                impl_->onRpc(mode, rpcName, payload, senderId);
            }
        }
    }

    if (!impl_->isServer && !impl_->connected) {
        impl_->helloAccum += dtSec;
        if (impl_->helloAccum >= 0.25f) {
            impl_->helloAccum = 0.0f;
            std::vector<uint8_t> pkt;
            AppendVal(pkt, kNetMagic);
            AppendVal(pkt, kPktHello);
            impl_->SendRawTo(pkt, impl_->serverAddr);
        }
    }

    if (impl_->isServer && !impl_->peers.empty()) {
        impl_->replAccum += dtSec;
        if (impl_->replAccum >= kReplicationIntervalSec) {
            impl_->replAccum = 0.0f;
            std::vector<const Entity*> repl;
            for (const Entity& e : scene.Entities()) {
                if (e.tag == "Net" || (e.physics.enabled && e.physics.motionType != PhysicsMotionType::Static)) {
                    repl.push_back(&e);
                    if (repl.size() >= 24) break;
                }
            }
            if (!repl.empty()) {
                constexpr size_t kMaxDatagramBytes = 1200;
                size_t idx = 0;
                while (idx < repl.size()) {
                    std::vector<uint8_t> pkt;
                    AppendVal(pkt, kNetMagic);
                    AppendVal(pkt, kPktEntityState);
                    const size_t countPos = pkt.size();
                    AppendVal(pkt, static_cast<uint16_t>(0));
                    uint16_t chunkCount = 0;
                    while (idx < repl.size()) {
                        const Entity* e = repl[idx];
                        const size_t entrySize = sizeof(uint16_t) + e->name.size() + sizeof(e->transform.position) + sizeof(e->transform.rotationDeg);
                        if (chunkCount > 0 && pkt.size() + entrySize > kMaxDatagramBytes) break;
                        AppendStr(pkt, e->name);
                        AppendVal(pkt, e->transform.position);
                        AppendVal(pkt, e->transform.rotationDeg);
                        ++chunkCount;
                        ++idx;
                    }
                    std::memcpy(pkt.data() + countPos, &chunkCount, sizeof(chunkCount));
                    for (const auto& p : impl_->peers) {
                        impl_->SendRawTo(pkt, p.addr);
                    }
                }
            }
        }
    }
}

bool NetDriver::SendRpc(RpcMode mode, const std::string& rpcName, const std::string& payload) {
    if (!impl_->active || impl_->sock == kInvalidSocket) return false;
    std::vector<uint8_t> pkt;
    AppendVal(pkt, kNetMagic);
    AppendVal(pkt, kPktRpc);
    AppendVal(pkt, static_cast<uint8_t>(mode));
    AppendVal(pkt, impl_->assignedPeerId);
    AppendStr(pkt, rpcName);
    AppendStr(pkt, payload);

    if (impl_->isServer) {
        if (mode == RpcMode::Server) {
            if (impl_->onRpc) impl_->onRpc(mode, rpcName, payload, 0);
            return true;
        }
        for (const auto& p : impl_->peers) {
            impl_->SendRawTo(pkt, p.addr);
        }
        if (mode == RpcMode::NetMulticast && impl_->onRpc) {
            impl_->onRpc(mode, rpcName, payload, 0);
        }
        return true;
    }

    impl_->SendRawTo(pkt, impl_->serverAddr);
    return true;
}

void NetDriver::SetRepNotifyCallback(RepNotifyCallback cb) { impl_->onRepNotify = std::move(cb); }
void NetDriver::SetRpcCallback(RpcCallback cb) { impl_->onRpc = std::move(cb); }

bool NetDriver::IsActive() const { return impl_->active; }
bool NetDriver::IsServer() const { return impl_->isServer; }
bool NetDriver::IsConnected() const { return impl_->connected; }
uint16_t NetDriver::LocalPort() const { return impl_->localPort; }
uint32_t NetDriver::PeerCount() const { return static_cast<uint32_t>(impl_->peers.size()); }
uint32_t NetDriver::PacketsSent() const { return impl_->packetsSent; }
uint32_t NetDriver::PacketsReceived() const { return impl_->packetsReceived; }

} // namespace Pi
