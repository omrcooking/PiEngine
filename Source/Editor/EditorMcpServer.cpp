#include "Editor/EditorMcpServer.hpp"
#include "Core/Logger.hpp"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QPointer>
#include <QTcpSocket>

namespace Pi {

namespace {

QJsonObject MakeToolDef(const char* name, const char* desc, const QJsonObject& properties, const QJsonArray& required = {}) {
    QJsonObject schema;
    schema["type"] = "object";
    schema["properties"] = properties;
    if (!required.isEmpty()) schema["required"] = required;
    QJsonObject t;
    t["name"] = name;
    t["description"] = desc;
    t["inputSchema"] = schema;
    return t;
}

QJsonObject PropStr(const char* desc) { return QJsonObject{{"type", "string"}, {"description", desc}}; }
QJsonObject PropNum(const char* desc) { return QJsonObject{{"type", "number"}, {"description", desc}}; }
QJsonObject PropBool(const char* desc) { return QJsonObject{{"type", "boolean"}, {"description", desc}}; }
QJsonObject PropVec3(const char* desc) {
    return QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", desc}};
}

} // namespace

EditorMcpServer::EditorMcpServer(QObject* parent) : QObject(parent) {
    connect(&server_, &QTcpServer::newConnection, this, &EditorMcpServer::OnNewConnection);
}

EditorMcpServer::~EditorMcpServer() {
    Stop();
}

bool EditorMcpServer::Start(uint16_t port, McpToolCallbacks callbacks, std::string& outError) {
    Stop();
    callbacks_ = std::move(callbacks);
    if (!server_.listen(QHostAddress::LocalHost, port)) {
        outError = "MCP server failed to bind 127.0.0.1:" + std::to_string(port) + ": " +
            server_.errorString().toStdString();
        Logger::Instance().Warn(outError);
        return false;
    }
    Logger::Instance().Info("Pi Engine AI MCP Server listening on http://127.0.0.1:" +
        std::to_string(server_.serverPort()) + "/mcp");
    return true;
}

void EditorMcpServer::Stop() {
    for (auto it = buffers_.begin(); it != buffers_.end(); ++it) {
        if (it.key()) {
            it.key()->disconnect(this);
            it.key()->deleteLater();
        }
    }
    buffers_.clear();
    if (server_.isListening()) {
        server_.close();
    }
}

void EditorMcpServer::OnNewConnection() {
    while (QTcpSocket* socket = server_.nextPendingConnection()) {
        buffers_.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { OnReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() { OnDisconnected(socket); });
    }
}

void EditorMcpServer::OnReadyRead(QTcpSocket* socket) {
    if (!socket || !buffers_.contains(socket)) return;
    QByteArray& buf = buffers_[socket];
    buf.append(socket->readAll());

    const int headerEnd = buf.indexOf("\r\n\r\n");
    if (headerEnd < 0) return;

    const QByteArray headers = buf.left(headerEnd);
    int contentLen = 0;
    for (const QByteArray& line : headers.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.toLower().startsWith("content-length:")) {
            contentLen = trimmed.mid(15).trimmed().toInt();
        }
    }
    const int totalLen = headerEnd + 4 + contentLen;
    if (buf.size() < totalLen) return;

    const QByteArray request = buf.left(totalLen);
    buf.remove(0, totalLen);
    HandleHttpRequest(socket, request);
}

void EditorMcpServer::OnDisconnected(QTcpSocket* socket) {
    buffers_.remove(socket);
    if (socket) socket->deleteLater();
}

void EditorMcpServer::SendHttpJson(QTcpSocket* socket, int statusCode, const char* statusText, const QJsonObject& body) {
    QPointer<QTcpSocket> sockGuard(socket);
    if (!sockGuard || sockGuard->state() != QAbstractSocket::ConnectedState) return;
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray resp;
    resp.append("HTTP/1.1 ");
    resp.append(QByteArray::number(statusCode));
    resp.append(' ');
    resp.append(statusText);
    resp.append("\r\nContent-Type: application/json; charset=utf-8\r\n");
    resp.append("Access-Control-Allow-Origin: *\r\n");
    resp.append("Connection: close\r\n");
    resp.append("Content-Length: ");
    resp.append(QByteArray::number(json.size()));
    resp.append("\r\n\r\n");
    resp.append(json);
    sockGuard->write(resp);
    sockGuard->flush();
    sockGuard->disconnectFromHost();
}

void EditorMcpServer::HandleHttpRequest(QTcpSocket* socket, const QByteArray& raw) {
    QPointer<QTcpSocket> sockGuard(socket);
    if (!sockGuard) return;
    const int headerEnd = raw.indexOf("\r\n\r\n");
    const QByteArray headerPart = raw.left(headerEnd);
    const QByteArray bodyPart = raw.mid(headerEnd + 4);
    const QList<QByteArray> lines = headerPart.split('\n');
    const QByteArray reqLine = lines.isEmpty() ? QByteArray() : lines.first().trimmed();
    const QList<QByteArray> tokens = reqLine.split(' ');
    const QByteArray method = tokens.size() > 0 ? tokens[0] : QByteArray();
    const QByteArray path = tokens.size() > 1 ? tokens[1] : QByteArray();

    if (method == "OPTIONS") {
        SendHttpJson(sockGuard.data(), 200, "OK", QJsonObject{{"ok", true}});
        return;
    }

    if (method == "GET" && (path == "/health" || path == "/")) {
        SendHttpJson(sockGuard.data(), 200, "OK", QJsonObject{
            {"ok", true},
            {"server", "pi-engine-mcp"},
            {"version", "1.0.0"}
        });
        return;
    }

    if (method == "POST" && (path == "/mcp" || path == "/rpc")) {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(bodyPart, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            SendHttpJson(sockGuard.data(), 400, "Bad Request", QJsonObject{
                {"jsonrpc", "2.0"},
                {"id", QJsonValue::Null},
                {"error", QJsonObject{{"code", -32700}, {"message", "Invalid JSON payload"}}}
            });
            return;
        }
        const QJsonObject reply = HandleJsonRpc(doc.object());
        if (!sockGuard || sockGuard->state() != QAbstractSocket::ConnectedState) return;
        SendHttpJson(sockGuard.data(), 200, "OK", reply);
        return;
    }

    SendHttpJson(sockGuard.data(), 404, "Not Found", QJsonObject{{"error", "Unknown endpoint"}});
}

QJsonObject EditorMcpServer::HandleJsonRpc(const QJsonObject& req) {
    const QJsonValue id = req.value("id");
    const QString method = req.value("method").toString();
    const QJsonObject params = req.value("params").toObject();

    auto okResp = [&](const QJsonObject& result) {
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
    };
    auto errResp = [&](int code, const QString& msg) {
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", msg}}}};
    };

    if (method == "initialize") {
        return okResp(QJsonObject{
            {"protocolVersion", "2024-11-05"},
            {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
            {"serverInfo", QJsonObject{{"name", "PiEngine"}, {"version", "1.0.0"}}}
        });
    }
    if (method == "notifications/initialized" || method == "ping") {
        return okResp(QJsonObject{});
    }
    if (method == "tools/list") {
        return okResp(QJsonObject{{"tools", BuildToolsManifest()}});
    }
    if (method == "tools/call") {
        const QString toolName = params.value("name").toString();
        const QJsonObject toolArgs = params.value("arguments").toObject();
        if (!callbacks_.callTool) {
            return errResp(-32603, "Editor tool dispatcher not wired.");
        }
        const QJsonObject res = callbacks_.callTool(toolName.toStdString(), toolArgs);
        const bool isErr = res.value("isError").toBool(false);
        const QString text = QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Indented));
        return okResp(QJsonObject{
            {"isError", isErr},
            {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}
        });
    }
    return errResp(-32601, "Unknown MCP method: " + method);
}

QJsonArray EditorMcpServer::BuildToolsManifest() {
    QJsonArray arr;
    arr.append(MakeToolDef("pi_scene_info", "Get live scene stats, entity count, lighting, simulation state, FPS, draws, tris.", QJsonObject{}));
    arr.append(MakeToolDef("pi_list_entities", "List all entities in the live scene with IDs, names, types, transforms, and attached assets.", QJsonObject{}));
    arr.append(MakeToolDef("pi_clear_scene", "Clear all entities from the live scene.", QJsonObject{}));
    arr.append(MakeToolDef("pi_create_entity", "Create a new entity (Cube, Sphere, Capsule, Cylinder, Pyramid, Plane, CustomMesh, DirectionalLight, PointLight, SpotLight, Camera, Empty).",
        QJsonObject{
            {"name", PropStr("Entity name")},
            {"type", PropStr("Entity type")},
            {"meshPath", PropStr("Optional .obj/.glb/.gltf/.fbx/.abc/.drc path for CustomMesh")},
            {"position", PropVec3("[x, y, z]")},
            {"rotation", PropVec3("[rx, ry, rz] degrees")},
            {"scale", PropVec3("[sx, sy, sz]")},
            {"visible", PropBool("Entity visibility")}
        }, QJsonArray{"name"}));
    arr.append(MakeToolDef("pi_set_transform", "Update an entity's position, rotation (degrees), and scale.",
        QJsonObject{
            {"target", PropStr("Entity name or numeric ID")},
            {"position", PropVec3("[x, y, z]")},
            {"rotation", PropVec3("[rx, ry, rz]")},
            {"scale", PropVec3("[sx, sy, sz]")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_material", "Update PBR material properties and textures on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"baseColor", PropVec3("[r, g, b] 0..1")},
            {"roughness", PropNum("0..1")},
            {"metallic", PropNum("0..1")},
            {"texturePath", PropStr("Albedo PNG path")},
            {"normalMapPath", PropStr("Normal map PNG path")},
            {"roughnessMapPath", PropStr("Roughness map PNG path")},
            {"aoMapPath", PropStr("AO map PNG path")},
            {"emissiveColor", PropVec3("[r, g, b]")},
            {"emissiveIntensity", PropNum("HDR emissive intensity")},
            {"noiseStrength", PropNum("Procedural noise strength")},
            {"noiseScale", PropNum("Procedural noise scale")},
            {"sssColor", PropVec3("[r, g, b]")},
            {"sssStrength", PropNum("Subsurface scattering strength")},
            {"planarReflective", PropBool("Enable planar reflection")},
            {"reflectivity", PropNum("0..1 reflectivity")},
            {"isWater", PropBool("Enable animated PBR water waves & foam")},
            {"waveSpeed", PropNum("Water wave speed")},
            {"waveScale", PropNum("Water wave scale")},
            {"waveStrength", PropNum("Water wave strength 0..2")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_physics", "Configure NVIDIA PhysX 5 rigid body physics on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable physics")},
            {"motionType", PropStr("Static | Kinematic | Dynamic")},
            {"shapeType", PropStr("Auto | Box | Sphere | Capsule | Cylinder | ConvexHull | TriangleMesh | Plane")},
            {"mass", PropNum("Mass in kg")},
            {"friction", PropNum("Friction")},
            {"restitution", PropNum("Bounciness 0..1")},
            {"linearDamping", PropNum("Linear damping")},
            {"angularDamping", PropNum("Angular damping")},
            {"isSensor", PropBool("Trigger sensor mode")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_vehicle", "Configure NVIDIA PhysX 5 wheeled vehicle controller on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable vehicle controller")},
            {"wheelRadius", PropNum("Wheel radius m")},
            {"wheelWidth", PropNum("Wheel width m")},
            {"suspensionMin", PropNum("Min suspension m")},
            {"suspensionMax", PropNum("Max suspension m")},
            {"suspensionFrequency", PropNum("Hz")},
            {"suspensionDamping", PropNum("Damping")},
            {"maxSteerAngleDeg", PropNum("Max steer degrees")},
            {"maxEngineTorque", PropNum("Engine torque Nm")},
            {"maxBrakeTorque", PropNum("Brake torque Nm")},
            {"maxHandBrakeTorque", PropNum("Handbrake torque Nm")},
            {"fourWheelDrive", PropBool("4WD")},
            {"driveFromInput", PropBool("Auto-bind SDL3 WASD/Gamepad")},
            {"wheelEntityFL", PropStr("FL wheel entity name")},
            {"wheelEntityFR", PropStr("FR wheel entity name")},
            {"wheelEntityRL", PropStr("RL wheel entity name")},
            {"wheelEntityRR", PropStr("RR wheel entity name")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_light", "Configure LightComponent (Directional/Point/Spot) on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable light")},
            {"type", PropStr("Directional | Point | Spot")},
            {"color", PropVec3("[r, g, b]")},
            {"intensity", PropNum("Intensity")},
            {"range", PropNum("Range m")},
            {"spotAngleDeg", PropNum("Spot half-angle deg")},
            {"castShadows", PropBool("Cast shadows")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_camera", "Configure CameraComponent on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable camera")},
            {"isMain", PropBool("Main play camera")},
            {"mode", PropStr("FreeOrbit | FollowChase | FirstPerson | LookAt")},
            {"targetEntityName", PropStr("Target entity to follow/look at")},
            {"followOffset", PropVec3("[x, y, z]")},
            {"lookAtOffset", PropVec3("[x, y, z]")},
            {"smoothSpeed", PropNum("Follow smoothing")},
            {"fovDeg", PropNum("Vertical FOV deg")},
            {"nearPlane", PropNum("Near clip")},
            {"farPlane", PropNum("Far clip")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_lock_camera", "Lock or unlock the editor viewport camera and/or Main Camera so it always turns to face a target entity.",
        QJsonObject{
            {"target", PropStr("Target entity name or ID (ignored when unlock=true)")},
            {"scope", PropStr("viewport | main | both (default: both)")},
            {"unlock", PropBool("Unlock camera if true")}
        }));
    arr.append(MakeToolDef("pi_set_script", "Attach a .lua or .muss script to an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable script")},
            {"scriptPath", PropStr("Path to .lua or .muss file")},
            {"runOnStart", PropBool("Run automatically on Play")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_lighting", "Update global scene lighting, fog, shadow coverage, bloom, reflection, ACES settings.",
        QJsonObject{
            {"backgroundColor", PropVec3("[r, g, b]")},
            {"ambientIntensity", PropNum("Ambient intensity")},
            {"shadowsEnabled", PropBool("Enable shadows")},
            {"shadowStrength", PropNum("Shadow strength")},
            {"shadowOrthoSize", PropNum("Shadow frustum world size")},
            {"fogDensity", PropNum("Exponential fog density")},
            {"bloomEnabled", PropBool("Enable emissive bloom")},
            {"bloomThreshold", PropNum("Bloom threshold")},
            {"bloomIntensity", PropNum("Bloom intensity")},
            {"planarReflectionEnabled", PropBool("Enable planar reflection")},
            {"acesEnabled", PropBool("Enable ACES tone mapping")},
            {"exposure", PropNum("Exposure")},
            {"timeOfDayHours", PropNum("Time of day in hours (0..24) — updates sun/sky/mood")},
            {"dayCycleEnabled", PropBool("Enable dynamic day/night cycle in Play mode")},
            {"dayCycleSpeed", PropNum("Cycle speed in hours per real second")}
        }));
    arr.append(MakeToolDef("pi_delete_entity", "Delete an entity by name or ID.",
        QJsonObject{{"target", PropStr("Entity name or ID")}}, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_select_entity", "Select and optionally focus camera on an entity.",
        QJsonObject{{"target", PropStr("Entity name or ID")}, {"focus", PropBool("Focus camera")}}, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_set_editor_camera", "Position the editor viewport camera directly (target + position).",
        QJsonObject{{"position", PropVec3("[x, y, z]")}, {"target", PropVec3("[x, y, z]")}, {"farPlane", PropNum("Far clip")}}, QJsonArray{"position", "target"}));
    arr.append(MakeToolDef("pi_save_scene", "Save live scene to a .piscene file.",
        QJsonObject{{"path", PropStr("Destination .piscene path")}}, QJsonArray{"path"}));
    arr.append(MakeToolDef("pi_open_scene", "Open a .piscene file inside the live editor.",
        QJsonObject{{"path", PropStr("Source .piscene path")}}, QJsonArray{"path"}));
    arr.append(MakeToolDef("pi_play", "Start Play mode simulation (NVIDIA PhysX 5, SDL3 input, Lua/Muss scripts, main camera).", QJsonObject{}));
    arr.append(MakeToolDef("pi_pause", "Toggle pause in Play mode.", QJsonObject{}));
    arr.append(MakeToolDef("pi_stop", "Stop Play mode and restore pre-play scene.", QJsonObject{}));
    arr.append(MakeToolDef("pi_set_input", "Feed keyboard key state into SDL3 InputSystem for automated playtesting.",
        QJsonObject{{"key", PropStr("Key name (W, A, S, D, Space, Shift, C, R)")}, {"down", PropBool("Pressed")}}, QJsonArray{"key", "down"}));
    arr.append(MakeToolDef("pi_get_vehicle_telemetry", "Read live NVIDIA PhysX 5 vehicle speed, RPM, gear, grounded wheels, and position.",
        QJsonObject{{"target", PropStr("Vehicle entity name or ID")}}, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_generate_terrain", "Generate a procedural terrain (.obj + biome albedo PNG + heightmap PNG) and spawn it in the scene.",
        QJsonObject{
            {"name", PropStr("Entity/file base name")},
            {"outputDir", PropStr("Directory to write .obj and .png files")},
            {"size", PropNum("World size X/Z in meters (default 120)")},
            {"resolution", PropNum("Grid resolution (default 96)")},
            {"maxHeight", PropNum("Peak height in meters (default 22)")},
            {"frequency", PropNum("Noise frequency (default 0.022)")},
            {"ridgeWeight", PropNum("Ridged noise blend 0..1 (default 0.35)")},
            {"seed", PropNum("RNG seed (default 1337)")},
            {"enableGrass", PropBool("Enable heightmap-aware swaying GPU grass on the generated terrain")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_generate_pbr_textures", "Generate a seamless 4-map PBR texture set (albedo/normal/roughness/AO + .pimat).",
        QJsonObject{
            {"preset", PropStr("Brick, Concrete, Asphalt, WoodPlanks, Cobblestone, SciFiPanels, Marble, or GrassSoil")},
            {"name", PropStr("Output base name")},
            {"outputDir", PropStr("Directory to write PNGs and .pimat")},
            {"resolution", PropNum("Texture resolution (default 256)")},
            {"seed", PropNum("RNG seed (default 42)")},
            {"applyToTarget", PropStr("Optional entity name to apply generated .pimat")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_scatter_props", "Scatter Rocks, PineTrees, Crates, CustomMesh, or Prefab instances across a terrain heightmap or flat area.",
        QJsonObject{
            {"groupName", PropStr("Parent Empty group name (default ScatteredProps)")},
            {"preset", PropStr("Rocks, PineTrees, Crates, CustomMesh, or Prefab")},
            {"templatePath", PropStr("Optional mesh or .piprefab path")},
            {"outputDir", PropStr("Directory for procedural rock/tree assets")},
            {"heightmapPath", PropStr("Optional terrain heightmap PNG path")},
            {"heightmapHalfExtent", PropNum("Terrain half-extent in meters (default 60)")},
            {"minY", PropNum("Heightmap min Y (default 0)")},
            {"maxY", PropNum("Heightmap max Y (default 24)")},
            {"areaHalfExtent", PropNum("Scatter area half-extent in meters (default 54)")},
            {"baseY", PropNum("Base Y when no heightmap is given (default 0)")},
            {"count", PropNum("Desired instance count (default 30)")},
            {"minSpacing", PropNum("Minimum spacing in meters (default 6)")},
            {"maxSlope", PropNum("Maximum allowed terrain slope (default 0.6)")},
            {"minHeightNorm", PropNum("Min normalized height 0..1 (default 0.0)")},
            {"maxHeightNorm", PropNum("Max normalized height 0..1 (default 0.72)")},
            {"scaleMin", PropNum("Min instance scale (default 0.85)")},
            {"scaleMax", PropNum("Max instance scale (default 1.35)")},
            {"seed", PropNum("RNG seed (default 2026)")},
            {"addPhysics", PropBool("Attach static physics colliders (default true)")},
            {"tag", PropStr("Optional entity tag")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_set_spline", "Configure a Catmull-Rom SplineComponent path on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or numeric ID")},
            {"enabled", PropBool("Enable spline")},
            {"closedLoop", PropBool("Close loop between last and first point")},
            {"followInPlay", PropBool("Move entity along spline in Play mode")},
            {"orientToPath", PropBool("Align entity yaw/pitch along curve tangent")},
            {"pingPong", PropBool("Reverse direction at endpoints (open spline)")},
            {"speed", PropNum("Travel speed in m/s")},
            {"points", QJsonObject{{"type", "array"}, {"description", "Array of [x, y, z] control points"}}}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_nav_bake", "Bake an A* NavGrid over terrain heightmap, water bodies, and static physics obstacles.",
        QJsonObject{
            {"halfExtent", PropNum("Half-extent in meters (default 60)")},
            {"cellSize", PropNum("Cell size in meters (default 1.5)")},
            {"maxSlope", PropNum("Max walkable slope (default 0.65)")},
            {"agentRadius", PropNum("Agent obstacle inflation radius (default 0.65)")},
            {"heightmapPath", PropStr("Optional heightmap PNG path")},
            {"minY", PropNum("Heightmap min Y (default 0)")},
            {"maxY", PropNum("Heightmap max Y (default 24)")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_nav_find_path", "Find a smoothed A* path across the baked NavGrid and optionally visualize it in the viewport.",
        QJsonObject{
            {"start", PropVec3("[x, y, z] start position")},
            {"goal", PropVec3("[x, y, z] goal position")},
            {"visualize", PropBool("Draw emerald debug path overlay in Edit viewport")}
        }, QJsonArray{"start", "goal"}));
    arr.append(MakeToolDef("pi_sculpt_terrain", "Sculpt the active procedural terrain heightmap, albedo, and OBJ mesh live in the viewport.",
        QJsonObject{
            {"mode", PropStr("Brush mode: raise, lower, smooth, or flatten")},
            {"x", PropNum("World X center coordinate")},
            {"z", PropNum("World Z center coordinate")},
            {"radius", PropNum("Brush radius in meters (default 10)")},
            {"strength", PropNum("Brush strength (default 4)")},
            {"targetHeight", PropNum("Optional target height for flatten mode")},
            {"entityId", PropNum("Optional target terrain entity ID")},
            {"entityName", PropStr("Optional target terrain entity name")}
        }, QJsonArray{"x", "z"}));
    arr.append(MakeToolDef("pi_set_ui", "Configure engine-native Game UI Canvas element (UiElementComponent, Scene v16) on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable UI element")},
            {"type", PropStr("panel, label, progressbar, or crosshair")},
            {"x", PropNum("Normalized screen X (0..1)")},
            {"y", PropNum("Normalized screen Y (0..1)")},
            {"width", PropNum("Normalized width (or crosshair arm length ratio)")},
            {"height", PropNum("Normalized height (or crosshair thickness ratio)")},
            {"text", PropStr("Displayed label text")},
            {"value", PropNum("Progress bar value (0..1)")},
            {"fontScale", PropNum("Font scale multiplier")},
            {"showInEdit", PropBool("Display while in Edit mode")},
            {"color", QJsonObject{{"type", "array"}, {"description", "[r,g,b,a] background color (0..1)"}}},
            {"accentColor", QJsonObject{{"type", "array"}, {"description", "[r,g,b,a] accent/text color (0..1)"}}}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_export_game", "Export a package with AES-256-GCM encrypted game.pak: Windows (.exe, playable), Android (GLES3 visual preview only — no script/physics/audio), Linux/macOS (package scaffolds only — no gameplay loop yet).",
        QJsonObject{
            {"title", PropStr("Game title / package display name")},
            {"platform", PropStr("Target platform: windows | android | linux | macos (default windows)")},
            {"androidPackageId", PropStr("Optional Android applicationId (default com.piengine.game)")},
            {"buildApk", PropBool("When platform=android and NDK+Gradle exist, run gradle assembleDebug")},
            {"outputDir", PropStr("Output folder path")},
            {"scenePath", PropStr("Startup .piscene path")},
            {"projectRootDir", PropStr("Optional project root folder")},
            {"width", PropNum("Window width (default 1280)")},
            {"height", PropNum("Window height (default 720)")},
            {"msaaSamples", PropNum("MSAA sample count (default 4)")},
            {"fullscreen", PropBool("Launch fullscreen")}
        }, QJsonArray{"outputDir"}));
    arr.append(MakeToolDef("pi_generate_spline_mesh", "Sweep a Catmull-Rom spline into a procedural Road, Bridge, StoneWall, or DirtTrail mesh (.obj + albedo PNG) and spawn it.",
        QJsonObject{
            {"target", PropStr("Spline entity name or ID")},
            {"profile", PropStr("road, bridge, wall, or trail")},
            {"width", PropNum("Mesh width in meters (default 5.0)")},
            {"thickness", PropNum("Deck/base thickness in meters (default 0.45)")},
            {"samplesPerSegment", PropNum("Curve smoothness (default 14)")},
            {"conformToTerrain", PropBool("Snap centerline Y to terrain heightmap (non-bridge)")},
            {"heightOffset", PropNum("Vertical offset above terrain (default 0.08)")},
            {"meshName", PropStr("Optional output entity/asset name")},
            {"outputDir", PropStr("Optional output folder")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_group_entities", "Group multiple entities under a new Empty parent at their world centroid.",
        QJsonObject{
            {"names", QJsonObject{{"type", "array"}, {"description", "Array of entity names to group"}}},
            {"groupName", PropStr("Name for the new parent group (default Group)")}
        }, QJsonArray{"names"}));
    arr.append(MakeToolDef("pi_import_model", "Import a 3D model or .zip archive (.zip, .gltf, .glb, .fbx, .obj, .usd*, .abc, .drc) with automatic PBR texture extraction & binding.",
        QJsonObject{
            {"path", PropStr("Input model or .zip archive path")},
            {"name", PropStr("Optional entity display name")},
            {"position", PropVec3("Optional [x, y, z] spawn position")},
            {"scale", PropVec3("Optional [sx, sy, sz] scale")}
        }, QJsonArray{"path"}));
    arr.append(MakeToolDef("pi_import_usd", "Import an OpenUSD stage (.usd/.usda/.usdc/.usdz) as a merged mesh or full scene hierarchy with materials & lights.",
        QJsonObject{
            {"path", PropStr("Input USD file path")},
            {"mode", PropStr("stage (default) or mesh")}
        }, QJsonArray{"path"}));
    arr.append(MakeToolDef("pi_export_usd", "Export the current Pi Engine scene to a native OpenUSD stage (.usda ASCII or .usdc binary Crate).",
        QJsonObject{
            {"path", PropStr("Output .usda or .usdc path")}
        }, QJsonArray{"path"}));
    arr.append(MakeToolDef("pi_generate_building", "Generate a procedural architectural building (.obj + 512px UV-atlas albedo PNG) and spawn it with collision.",
        QJsonObject{
            {"style", PropStr("cabin, watchtower, arch, or warehouse")},
            {"name", PropStr("Entity/asset base name")},
            {"position", PropVec3("[x, y, z] spawn position")},
            {"rotationY", PropNum("Yaw rotation in degrees")},
            {"width", PropNum("Width in meters")},
            {"depth", PropNum("Depth in meters")},
            {"height", PropNum("Height in meters")},
            {"outputDir", PropStr("Optional output directory")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_console_cmd", "Execute a Pi Engine console command or CVar query/set (e.g. 'cvar list', 'r.panini 0.5', 'r.lensflare 1.2', 'scalability low', 'stat fps').",
        QJsonObject{
            {"command", PropStr("Console command line")}
        }, QJsonArray{"command"}));
    arr.append(MakeToolDef("pi_set_ai", "Configure AI perception and behavior on an entity (sight cone, hearing radius, patrol/chase mode, stimulus source).",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable AI agent")},
            {"sightRange", PropNum("Sight cone range in meters")},
            {"sightHalfAngleDeg", PropNum("Sight cone half-angle in degrees")},
            {"hearingRange", PropNum("Hearing radius in meters")},
            {"moveSpeed", PropNum("Move speed in m/s")},
            {"behaviorMode", PropStr("Idle | Patrol | ChasePerceived | BehaviorTree")},
            {"isStimulusSource", PropBool("Mark entity as perceivable stimulus source")},
            {"patrolTargetName", PropStr("Patrol waypoint entity name")},
            {"teamId", PropNum("Team ID (same team ignored)")}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_erode_terrain", "Run hydraulic or thermal erosion on the active procedural terrain heightmap and hot-reload GPU mesh/texture.",
        QJsonObject{
            {"mode", PropStr("hydraulic (default) or thermal")},
            {"iterations", PropNum("Droplet count (hydraulic, default 4000) or passes (thermal, default 8)")},
            {"strength", PropNum("Erosion strength multiplier (0.05..1.0)")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_set_sprite", "Configure Paper 2D / Flipbook SpriteComponent on an entity.",
        QJsonObject{
            {"target", PropStr("Entity name or ID")},
            {"enabled", PropBool("Enable 2D sprite rendering")},
            {"texturePath", PropStr("PNG sprite or flipbook atlas path")},
            {"cols", PropNum("Atlas columns")},
            {"rows", PropNum("Atlas rows")},
            {"fps", PropNum("Playback FPS")},
            {"frame", PropNum("Static frame index")},
            {"billboard", PropBool("Face camera")},
            {"width", PropNum("World width")},
            {"height", PropNum("World height")},
            {"playing", PropBool("Animate flipbook")},
            {"tint", QJsonObject{{"type", "array"}, {"description", "[r,g,b,a] tint color"}}}
        }, QJsonArray{"target"}));
    arr.append(MakeToolDef("pi_render_movie_queue", "Render a deterministic fixed-timestep PNG frame sequence via Movie Render Queue.",
        QJsonObject{
            {"outputDir", PropStr("Directory to save frame_0000.png.. sequence")},
            {"fps", PropNum("Frames per second (default 24)")},
            {"durationSec", PropNum("Total duration in seconds (default 0.25)")},
            {"startTimeSec", PropNum("Start offset in seconds (default 0)")},
            {"prefix", PropStr("Filename prefix (default frame_)")}
        }, QJsonArray{"outputDir"}));
    arr.append(MakeToolDef("pi_render_movie_mp4", "Fly the camera along a Catmull-Rom path and encode a native H.264 MP4 video.",
        QJsonObject{
            {"outputPath", PropStr("Output .mp4 file path")},
            {"splineEntityName", PropStr("Optional scene Spline/Camera Rail entity name to fly along")},
            {"keyframes", QJsonObject{{"type", "array"}, {"description", "Array of {position:[x,y,z], target:[x,y,z], fovDeg}"}}},
            {"fps", PropNum("Frames per second (default 24)")},
            {"durationSec", PropNum("Total duration in seconds (default 2.0)")},
            {"lookMode", PropNum("0=InterpolatedTarget, 1=PathTangent, 2=TrackEntity")},
            {"trackEntityName", PropStr("Optional entity name to track when lookMode=2")},
            {"closedLoop", PropBool("Loop path smoothly")},
            {"easeInOut", PropBool("Smoothstep ease in/out (default true)")},
            {"hideEditorUi", PropBool("Hide grid/gizmo/HUD for clean cinema render (default true)")},
            {"advanceTimeOfDay", PropBool("Step sky time-of-day cycle")},
            {"bitrateMbps", PropNum("H.264 bitrate in Mbps (default 16)")}
        }, QJsonArray{"outputPath"}));
    arr.append(MakeToolDef("pi_set_msaa", "Switch MSAA sample count (1, 2, 4, 8, or 16) with automatic GPU hardware maximum probing.",
        QJsonObject{
            {"samples", PropNum("Requested MSAA sample count: 1, 2, 4, 8, or 16")}
        }, QJsonArray{"samples"}));
    arr.append(MakeToolDef("pi_set_graphics_backend", "Switch the live editor rendering backend (dx12, dx11, vulkan, opengl, metal) by recreating the viewport surface cleanly.",
        QJsonObject{
            {"backend", PropStr("Target graphics backend: dx12 | dx11 | vulkan | opengl | metal")}
        }, QJsonArray{"backend"}));
    arr.append(MakeToolDef("pi_get_busy_state", "Query the live background AsyncTaskQueue and UI busy banner state.", QJsonObject{}));
    arr.append(MakeToolDef("pi_trigger_async_job", "Dispatch a non-blocking background worker job for testing responsiveness (job: 'demo_wait' or 'self_test').",
        QJsonObject{
            {"job", PropStr("demo_wait or self_test")},
            {"durationMs", PropNum("Optional duration for demo_wait in milliseconds (default 1500)")}
        }, QJsonArray{"job"}));
    arr.append(MakeToolDef("pi_run_self_test", "Run the 34-suite automated Pi Engine self-test inside a temp directory.", QJsonObject{}));
    arr.append(MakeToolDef("pi_set_debug_view", "Toggle debug overlays or apply an atmosphere preset.",
        QJsonObject{
            {"showPhysicsColliders", PropBool("Render physics collider wireframes")},
            {"showAiDebug", PropBool("Render AI sight cones, hearing circles & noise rings (' key)")},
            {"atmospherePreset", PropNum("Atmosphere preset index (0=Midday,1=GoldenHour,2=Sunset,3=BlueHour,4=Night,5=Overcast,6=Storm)")}
        }, QJsonArray{}));
    arr.append(MakeToolDef("pi_screenshot", "Capture live DX12 viewport frame to a PNG file.",
        QJsonObject{{"path", PropStr("Output PNG path")}}, QJsonArray{"path"}));
    arr.append(MakeToolDef("pi_batch", "Execute an array of MCP tool calls in order inside one atomic request.",
        QJsonObject{{"calls", QJsonObject{{"type", "array"}, {"description", "Array of {name, arguments} objects"}}}}, QJsonArray{"calls"}));
    return arr;
}

} // namespace Pi
