#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>

#include <cstdint>
#include <functional>
#include <string>

class QTcpSocket;

namespace Pi {

struct McpToolCallbacks {
    std::function<QJsonObject(const std::string& name, const QJsonObject& args)> callTool;
};

// Embedded localhost HTTP/JSON-RPC 2.0 MCP Server inside PiEngine.exe.
// Listens on 127.0.0.1:<port> (default 17788) on the Qt main GUI thread so all
// scene, physics, script, camera, input, and screenshot operations are thread-safe.
class EditorMcpServer : public QObject {
    Q_OBJECT

public:
    explicit EditorMcpServer(QObject* parent = nullptr);
    ~EditorMcpServer() override;

    bool Start(uint16_t port, McpToolCallbacks callbacks, std::string& outError);
    void Stop();

    bool IsRunning() const { return server_.isListening(); }
    uint16_t Port() const { return server_.serverPort(); }

private slots:
    void OnNewConnection();
    void OnReadyRead(QTcpSocket* socket);
    void OnDisconnected(QTcpSocket* socket);

private:
    void HandleHttpRequest(QTcpSocket* socket, const QByteArray& raw);
    void SendHttpJson(QTcpSocket* socket, int statusCode, const char* statusText, const QJsonObject& body);
    QJsonObject HandleJsonRpc(const QJsonObject& req);
    static QJsonArray BuildToolsManifest();

    QTcpServer server_;
    McpToolCallbacks callbacks_;
    QHash<QTcpSocket*, QByteArray> buffers_;
};

} // namespace Pi
