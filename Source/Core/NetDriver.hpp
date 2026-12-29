#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace Pi {

enum class RpcMode : uint8_t {
    Server       = 0,
    Client       = 1,
    NetMulticast = 2
};

class NetDriver {
public:
    using RepNotifyCallback = std::function<void(uint32_t entityId, const std::array<float, 3>& pos, const std::array<float, 3>& rotDeg)>;
    using RpcCallback = std::function<void(RpcMode mode, const std::string& rpcName, const std::string& payload, uint32_t senderPeerId)>;

    NetDriver();
    ~NetDriver();

    NetDriver(const NetDriver&) = delete;
    NetDriver& operator=(const NetDriver&) = delete;

    bool Host(uint16_t port, std::string& outError);
    bool Connect(const std::string& hostIp, uint16_t port, std::string& outError);
    void Disconnect();

    void Poll(Scene& scene, float dtSec);

    bool SendRpc(RpcMode mode, const std::string& rpcName, const std::string& payload);
    void SetRepNotifyCallback(RepNotifyCallback cb);
    void SetRpcCallback(RpcCallback cb);

    bool IsActive() const;
    bool IsServer() const;
    bool IsConnected() const;
    uint16_t LocalPort() const;
    uint32_t PeerCount() const;
    uint32_t PacketsSent() const;
    uint32_t PacketsReceived() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Pi
