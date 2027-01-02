#include "Editor/AssetPlacementDialog.hpp"
#include "Editor/MainWindow.hpp"
#include "Core/EngineVersion.hpp"
#include "Editor/MaterialIcons.hpp"
#include "Editor/MaterialPreviewWidget.hpp"
#include "Editor/AudioMixerWidget.hpp"
#include "Editor/BlueprintEditorDialog.hpp"
#include "Editor/CommandPaletteDialog.hpp"
#include "Editor/CustomTitleBar.hpp"
#include "Editor/DX12ViewportWindow.hpp"
#include "Editor/EditorMcpServer.hpp"
#include "Editor/ExportGameDialog.hpp"
#include "Editor/MovieMakerDialog.hpp"
#include "Editor/FilePanelWidget.hpp"
#include "Editor/HistoryWidget.hpp"
#include "Editor/ProfilerWidget.hpp"
#include "Editor/SceneStatsWidget.hpp"
#include "Editor/ProjectManager.hpp"
#include "Editor/ProjectSettingsDialog.hpp"
#include "Editor/ScriptEditorDialog.hpp"
#include "Editor/SplashScreen.hpp"
#include "Editor/TerrainSculptDialog.hpp"
#include "Editor/TimelineWidget.hpp"

#include "Core/AreaLightLtc.hpp"
#include "Core/AtlasToolkit.hpp"
#include "Core/Blueprint.hpp"
#include "Core/BuildingGenerator.hpp"
#include "Core/CameraPath.hpp"
#include "Core/ConsoleVars.hpp"
#include "Core/CryptoToolkit.hpp"
#include "Core/DataToolkit.hpp"
#include "Core/EngineSelfTest.hpp"
#include "Core/EnvironmentScatter.hpp"
#include "Core/GlslangCompiler.hpp"
#include "Core/DX12Renderer.hpp"
#include "Core/IRenderer.hpp"
#include "Core/ImageIO.hpp"
#include "Core/JpegCodec.hpp"
#include "Core/MaterialAsset.hpp"
#include "Core/MeshCompressor.hpp"
#include "Core/MeshToolkit.hpp"
#include "Core/ModelImporter.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/MovieRenderQueue.hpp"
#include "Core/Phase16Toolkit.hpp"
#include "Core/Phase17Toolkit.hpp"
#include "Core/Phase19Toolkit.hpp"
#include "Core/Physics2DWorld.hpp"
#include "Core/RecastNavMesh.hpp"
#include "Core/RenderDocHook.hpp"
#include "Core/ShaderCrossCompiler.hpp"
#include "Core/TextShaper.hpp"
#include "Core/TextureCompressToolkit.hpp"
#include "Core/UtilityToolkit.hpp"
#include "Core/WebmToolkit.hpp"
#ifdef _WIN32
#include <DirectXTex.h>
#endif
#include "Core/VideoEncoder.hpp"
#include "Core/Parci.hpp"
#include "Core/PbrTextureGenerator.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/SplineMeshGenerator.hpp"
#include "Core/TerrainGenerator.hpp"
#include "Core/TerrainSculptor.hpp"
#include "Core/TransformGizmo.hpp"
#include "Core/UsdLoader.hpp"
#include "Packer/Packer.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDateTime>
#include <QSettings>
#include <QStandardPaths>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QKeyEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMetaObject>
#include <QPalette>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryFile>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <dwmapi.h>
#include <windows.h>
#include <windowsx.h>
#endif

namespace Pi {

namespace {

QColor ArrayToQColor(const std::array<float, 3>& rgb) {
    return QColor::fromRgbF(
        std::clamp(rgb[0], 0.0f, 1.0f),
        std::clamp(rgb[1], 0.0f, 1.0f),
        std::clamp(rgb[2], 0.0f, 1.0f));
}

std::array<float, 3> QColorToArray(const QColor& c) {
    return {
        static_cast<float>(c.redF()),
        static_cast<float>(c.greenF()),
        static_cast<float>(c.blueF())
    };
}

QDoubleSpinBox* MakeSpin(double minVal, double maxVal, double step, int decimals = 2) {
    auto* spin = new QDoubleSpinBox();
    spin->setRange(minVal, maxVal);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->setKeyboardTracking(false);
    return spin;
}

QWidget* MakeVec3Row(
    std::array<QDoubleSpinBox*, 3>& spins,
    double minVal,
    double maxVal,
    double step,
    const std::function<void()>& onChanged) {
    auto* row = new QWidget();
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    static constexpr const char* kAxisLabels[3]{"X", "Y", "Z"};
    static constexpr const char* kAxisColors[3]{"#e05d5d", "#5cb870", "#558ee6"};

    for (int i = 0; i < 3; ++i) {
        auto* axis = new QLabel(kAxisLabels[i]);
        axis->setStyleSheet(QString("color: %1; font-weight: 600; min-width: 10px;").arg(kAxisColors[i]));
        auto* spin = MakeSpin(minVal, maxVal, step, 2);
        spins[i] = spin;
        QObject::connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            [onChanged](double) { onChanged(); });
        layout->addWidget(axis);
        layout->addWidget(spin, 1);
    }
    return row;
}

const char* SimStateLabel(SimulationState state) {
    switch (state) {
    case SimulationState::Edit:    return "Edit";
    case SimulationState::Playing: return "Playing";
    case SimulationState::Paused:  return "Paused";
    default:                       return "Edit";
    }
}

// Official Google Material Design Icons SVGs (Apache 2.0, google/material-design-icons)
QIcon MakeMaterialPlayIcon(const QColor& color) {
    return MaterialIcons::Get("play_arrow", color, 26);
}

QIcon MakeMaterialStopIcon(const QColor& color) {
    return MaterialIcons::Get("stop", color, 26);
}

QIcon MakeMaterialPauseIcon(const QColor& color) {
    return MaterialIcons::Get("pause", color, 24);
}

// Godot-style per-node / per-component icons using official Google Material Design Icons SVGs.
QIcon EntityNodeIcon(const Entity& e, int size = 16) {
    if (e.camera.enabled)       return MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), size);
    if (e.light.enabled) {
        return MaterialIcons::Get(
            e.light.type == LightType::Directional ? "wb_sunny" : "light_mode",
            QColor("#facc15"), size);
    }
    if (e.sprite.enabled)       return MaterialIcons::Get("insert_photo", QColor("#4ade80"), size);
    if (e.audio.enabled)        return MaterialIcons::Get("volume_up", QColor("#c084fc"), size);
    if (e.parci.enabled)        return MaterialIcons::Get("auto_awesome", QColor("#fb923c"), size);
    if (e.vehicle.enabled)      return MaterialIcons::Get("directions_car", QColor("#f97316"), size);
    if (e.character.enabled)    return MaterialIcons::Get("person", QColor("#2dd4bf"), size);
    if (e.ui.enabled)           return MaterialIcons::Get("subtitles", QColor("#38bdf8"), size);
    if (e.spline.enabled)       return MaterialIcons::Get("timeline", QColor("#f472b6"), size);
    if (e.ai.enabled)           return MaterialIcons::Get("bug_report", QColor("#fb7185"), size);
    if (e.physics.enabled && e.physics.isSensor) {
        return MaterialIcons::Get("check_box_outline_blank", QColor("#fde047"), size);
    }
    if (e.material.isWater)     return MaterialIcons::Get("layers", QColor("#38bdf8"), size);
    if (e.primitive == PrimitiveType::Empty) {
        return MaterialIcons::Get("folder", QColor("#9ca3af"), size);
    }
    if (e.primitive == PrimitiveType::CustomMesh) {
        return MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), size);
    }
    return MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), size);
}

} // namespace

MainWindow::MainWindow(SplashScreen* splash, QWidget* parent, GraphicsBackend initialBackend)
    : QMainWindow(parent), activeBackend_(initialBackend) {
    auto report = [splash](int pct, const QString& text, const QString& detail = QString()) {
        if (!splash) return;
        splash->SetProgress(pct, text);
        if (!detail.isEmpty()) splash->SetDetail(detail);
    };
    report(8, "Initializing Workspace...", "Layout & controls");
    ApplyDarkTheme();

    // Custom UE5-style unified title bar hosting menus + scene name + window buttons.
    titleBar_ = new CustomTitleBar(this);
    setMenuWidget(titleBar_);
    connect(titleBar_, &CustomTitleBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(titleBar_, &CustomTitleBar::maximizeRestoreRequested, this, [this]() {
        if (isMaximized()) {
            showNormal();
        } else {
            showMaximized();
        }
    });
    connect(titleBar_, &CustomTitleBar::closeRequested, this, &QWidget::close);

#ifdef _WIN32
    // Enable native Windows 11 drop shadow & frame styling while removing the standard caption via WM_NCCALCSIZE.
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU);
    const MARGINS margins{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    const BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
    const UINT cornerPref = 2 /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
#endif

    // Central native viewport hosted in QWindow container (supports DX12, DX11, Vulkan, OpenGL, Metal).
    CreateViewportForBackend(activeBackend_);

    // Initialize SDL3 input system (gamepads + keyboard/mouse state bridge).
    report(18, "Initializing Input...", "Gamepads, joysticks & keyboard");
    {
        std::string inputErr;
        if (!inputSystem_.Initialize(inputErr)) {
            Logger::Instance().Warn("SDL3 input unavailable: " + inputErr);
        }
    }
    viewportWindow_->SetInputSystem(&inputSystem_);

    // Initialize miniaudio engine.
    report(30, "Initializing Audio...", "3D spatial playback");
    {
        std::string audioErr;
        if (!audioEngine_.Initialize(audioErr)) {
            Logger::Instance().Warn("Audio playback unavailable: " + audioErr);
        }
    }

    // Initialize scripting (Muss 0.5.0 toolchain + embedded Lua 5.4.7 VM).
    report(42, "Initializing Scripting...", "Per-entity environments");
    scriptEngine_.BindContext(&scene_, &physicsWorld_, &audioEngine_, &inputSystem_);
    scriptEngine_.SetSceneChangedCallback([this]() {
        RebuildHierarchy();
        RefreshInspector();
        RefreshWorldControls();
        if (simState_ == SimulationState::Edit) {
            MarkDirty(true);
        }
    });
    scriptEngine_.SetParticleCallback([this](const ScriptParticleParams& p) {
        if (!viewportWindow_) return;
        ParticleDesc d{};
        d.position = {p.position[0], p.position[1], p.position[2]};
        d.velocity = {p.velocity[0], p.velocity[1], p.velocity[2]};
        d.colorStart = {p.colorStart[0], p.colorStart[1], p.colorStart[2], p.colorStart[3]};
        d.colorEnd = {p.colorEnd[0], p.colorEnd[1], p.colorEnd[2], p.colorEnd[3]};
        d.sizeStart = p.sizeStart;
        d.sizeEnd = p.sizeEnd;
        d.lifeSec = p.lifeSec;
        d.gravity = p.gravity;
        d.drag = p.drag;
        d.additive = p.additive;
        viewportWindow_->EmitParticle(d);
    });
    scriptEngine_.SetHudCallback([this](const ScriptHudCmd& c) {
        if (!viewportWindow_) return;
        HudDrawCmd d{};
        d.kind = static_cast<HudCmdKind>(std::clamp(c.kind, 0, 4));
        d.x = c.x; d.y = c.y; d.w = c.w; d.h = c.h;
        d.r = c.r; d.g = c.g; d.b = c.b; d.a = c.a;
        d.p0 = c.p0; d.p1 = c.p1; d.p2 = c.p2;
        d.segments = c.segments;
        d.text = c.text;
        viewportWindow_->AddGameHudCmd(d);
    });
    scriptEngine_.SetViewportSizeCallback([this]() -> std::pair<float, float> {
        if (!viewportWindow_) return {1280.0f, 720.0f};
        const auto& st = viewportWindow_->RendererStats();
        return {
            static_cast<float>(st.viewportWidth > 0 ? st.viewportWidth : 1280),
            static_cast<float>(st.viewportHeight > 0 ? st.viewportHeight : 720)
        };
    });
    scriptEngine_.SetRainCallback([this](float amount) {
        if (viewportWindow_) viewportWindow_->SetRainIntensity(amount);
    });
    scriptEngine_.SetPostFxCallback([this](float radialBlur, float chroma, float vignette) {
        if (viewportWindow_) viewportWindow_->SetPostEffects(radialBlur, chroma, vignette);
    });
    scriptEngine_.SetTechniqueCallback([this](uint32_t idx, bool enabled) {
        if (viewportWindow_) viewportWindow_->SetTechniqueEnabled(idx, enabled);
    });
    scriptEngine_.SetGrassCallbacks(
        [this](bool enabled) {
            if (viewportWindow_) viewportWindow_->SetGrassEnabled(enabled);
        },
        [this](float x, float z, float r, float dx, float dz) {
            if (viewportWindow_) viewportWindow_->StampGrass(x, z, r, dx, dz);
        },
        [this](const std::string& path, float halfExtent) {
            if (viewportWindow_) viewportWindow_->SetGrassMask(path, halfExtent);
        },
        [this](const std::string& path, float halfExtent, float minY, float maxY) {
            if (viewportWindow_) viewportWindow_->SetGrassHeightmap(path, halfExtent, minY, maxY);
        });
    scriptEngine_.SetMirrorCallback([this](bool en, const std::array<float, 3>& eye, const std::array<float, 3>& tgt,
                                           float rx, float ry, float rw, float rh,
                                           const std::vector<std::string>& excludeNames) {
        if (viewportWindow_) viewportWindow_->SetMirrorView(en, eye, tgt, rx, ry, rw, rh, excludeNames);
    });
    scriptEngine_.SetDeformCallbacks(
        [this](uint32_t id, const std::string& path, const std::array<float, 3>& at, const std::array<float, 3>& dir,
               float radius, float depth) {
            return viewportWindow_ ? viewportWindow_->DeformEntityMesh(id, path, at, dir, radius, depth) : false;
        },
        [this](uint32_t id) {
            if (viewportWindow_) viewportWindow_->ResetEntityDeform(id);
        });
    scriptEngine_.SetParciCallbacks(
        [this](const Entity& e, uint32_t count) {
            if (viewportWindow_) viewportWindow_->TriggerParciBurst(e, count);
        },
        [this]() -> uint32_t {
            return viewportWindow_ ? viewportWindow_->ParciActiveCount() : 0u;
        });
    scriptEngine_.SetLoadSceneCallback([this](const std::string& path) {
        QTimer::singleShot(0, this, [this, path]() {
            if (path.empty()) return;
            const bool wasPlaying = (simState_ == SimulationState::Playing);
            if (wasPlaying) OnStopSimulation();
            OpenScenePath(path);
            if (wasPlaying) OnPlayToggle();
        });
    });
    scriptEngine_.SetAnimSetTimeCallback([this](uint32_t entityId, float t) {
        animPlayer_.SetEntityTime(entityId, t);
    });
    scriptEngine_.SetCameraShakeCallback([this](float trauma, float dur) {
        if (viewportWindow_) viewportWindow_->AddCameraShake(trauma, dur);
    });
    scriptEngine_.SetNavGrid(&navGrid_);
    scriptEngine_.SetAiSystem(&aiSystem_);
    scriptEngine_.SetEnhancedInput(&enhancedInput_);
    scriptEngine_.SetSaveGame(&saveGame_);
    scriptEngine_.SetNetDriver(&netDriver_);
    aiSystem_.SetPerceptionCallback([this](uint32_t observerId, const AiPerceptionRecord& rec) {
        const Entity* obs = scene_.FindEntity(observerId);
        const Entity* tgt = scene_.FindEntity(rec.targetId);
        if (obs && rec.perceived) {
            Logger::Instance().Info(std::string("AI Perception: ") + obs->name +
                (rec.sense == AiSenseKind::Sight ? " saw " : " heard ") +
                (tgt ? tgt->name : "noise"));
        }
    });
    {
        std::string luaErr;
        scriptEngine_.InitializeLua(luaErr);
        Logger::Instance().Info("Muss Rust FFI linked: " + scriptEngine_.MussFfiVersion());
        const std::string mussLib = scriptEngine_.FindMussLibDir();
        if (!mussLib.empty()) {
            Logger::Instance().Info("Muss engine library: " + mussLib + "\\pi_engine.muss");
        }
        if (scriptEngine_.IsMussAvailable()) {
            Logger::Instance().Info("Muss CLI runner: " + scriptEngine_.FindMussExecutable());
        }
        if (UsdLoader::IsAvailable()) {
            Logger::Instance().Info("OpenUSD SDK linked: " + UsdLoader::GetSdkVersion());
        } else {
            Logger::Instance().Warn("OpenUSD SDK bridge unavailable.");
        }
    }

    // Wire NVIDIA PhysX 5 collision events to real console log output for crisp impacts.
    physicsWorld_.SetCollisionCallback([this](const CollisionEvent& ev) {
        if (ev.impactSpeed < 1.8f) {
            return;
        }
        const Entity* a = scene_.FindEntity(ev.entityA);
        const Entity* b = scene_.FindEntity(ev.entityB);
        if (!a || !b) {
            return;
        }
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
            "Collision: %s <-> %s (%.2f m/s)",
            a->name.c_str(), b->name.c_str(), ev.impactSpeed);
        Logger::Instance().Info(buf);
    });

    BuildHierarchyDock();
    BuildInspectorDock();
    BuildConsoleDock();
    BuildFilePanelDock();
    BuildTimelineDock();
    BuildProfilerDock();
    BuildHistoryDock();
    BuildAudioMixerDock();
    BuildSceneStatsDock();
    BuildFilmRailDock();
    BuildActionsAndMenus();

    ConsoleVars::Instance().SetStatProvider([this](const std::string& kind) -> std::string {
        const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        std::ostringstream os;
        if (kind == "fps") {
            os << std::fixed << std::setprecision(1) << s.fps << " FPS ("
               << std::setprecision(2) << s.frameTimeMs << " ms) | "
               << s.renderWidth << "x" << s.renderHeight << " -> " << s.viewportWidth << "x" << s.viewportHeight;
            return os.str();
        }
        if (kind == "unit") {
            os << "Frame: " << std::fixed << std::setprecision(2) << s.frameTimeMs
               << " ms | Draws: " << s.drawCalls << " | Tris: " << s.triangles
               << " | Vis/Culled: " << s.visibleEntities << "/" << s.culledEntities
               << " | PhysBodies: " << physicsWorld_.ActiveBodyCount() << "/" << physicsWorld_.BodyCount()
               << " | Parci: " << (viewportWindow_ ? viewportWindow_->ParciActiveCount() : 0u);
            return os.str();
        }
        if (kind == "scene") {
            uint32_t lights = 0, scripts = 0, uiEls = 0;
            for (const Entity& e : scene_.Entities()) {
                if (e.light.enabled) ++lights;
                if (!e.script.scriptPath.empty()) ++scripts;
                if (e.ui.enabled) ++uiEls;
            }
            os << "Entities: " << scene_.Entities().size()
               << " | Lights: " << lights << " | Scripts: " << scripts << " | UI: " << uiEls
               << " | Meshes: " << s.loadedCustomMeshes << " | Textures: " << s.loadedTextures
               << " | RAM: " << std::fixed << std::setprecision(0) << ProfilerWidget::QueryProcessRamMB() << " MB";
            return os.str();
        }
        return {};
    });
    ConsoleVars::Instance().SetChangeCallback([this](const std::string& cvarName, float) {
        if (cvarName == "r.scalability") UpdateScalabilityChecks();
        if (viewportWindow_) viewportWindow_->RequestRender();
    });
    BuildToolBar();
    BuildStatusBar();

    setAcceptDrops(true);
    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    resize(1440, 860);
    if (hierarchyDock_ && inspectorDock_) {
        resizeDocks({inspectorDock_}, {385}, Qt::Horizontal);
        resizeDocks({hierarchyDock_, inspectorDock_}, {250, 480}, Qt::Vertical);
    }
    if (consoleDock_) {
        resizeDocks({consoleDock_}, {210}, Qt::Vertical);
    }
    if (QScreen* primary = QGuiApplication::primaryScreen()) {
        const QRect avail = primary->availableGeometry();
        move(avail.left() + (avail.width() - width()) / 2,
             avail.top() + (avail.height() - height()) / 2);
    }

    // Subscribe to real engine log stream.
    loggerListenerId_ = Logger::Instance().AddListener([this](const LogEntry& entry) {
        QMetaObject::invokeMethod(this, [this, entry]() {
            AppendLogEntry(entry);
        }, Qt::QueuedConnection);
    });
    OnRebuildConsoleView();

    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    UpdateSimulationUiState();

    if (!scene_.Entities().empty()) {
        uint32_t defaultId = scene_.Entities().front().id;
        for (const Entity& e : scene_.Entities()) {
            if (e.primitive == PrimitiveType::Cube) {
                defaultId = e.id;
                break;
            }
        }
        SelectEntity(defaultId, true);
    } else {
        SelectEntity(0, true);
    }

    UpdateWindowTitle();
    UpdateHudOverlayText();

    // Pre-initialize DirectX 12, NVIDIA DLSS NGX, HLSL shaders, FreeType atlas & first frame
    // right behind the SplashScreen so the central viewport appears instantly with no blank delay.
    report(60, "Initializing Renderer...", "Shaders, shadows & reflections");
    if (viewportWindow_) {
        viewportWindow_->PreInitialize(830, 492);
    }
    report(92, "Preparing Editor...", "Synchronizing scene");
    UpdateHudOverlayText();
    OnRefreshStatusBar();

    connect(&statusTimer_, &QTimer::timeout, this, &MainWindow::OnRefreshStatusBar);
    statusTimer_.start(120);

    lastMainHeartbeat_ = std::chrono::steady_clock::now();
    connect(&busyUiTimer_, &QTimer::timeout, this, &MainWindow::OnRefreshBusyUi);
    busyUiTimer_.start(80);

    {
        QSettings settings("PiEngine", "Editor");
        autoSaveIntervalSec_ = settings.value("autosave/intervalSec", 120).toInt();
        lastAutoSavePath_ = settings.value("autosave/lastPath").toString().toStdString();
        connect(&autoSaveTimer_, &QTimer::timeout, this, &MainWindow::OnAutoSaveTimeout);
        if (autoSaveIntervalSec_ > 0) {
            autoSaveTimer_.start(autoSaveIntervalSec_ * 1000);
        }
    }

    // Start embedded AI MCP server on 127.0.0.1:17788 (or PI_MCP_PORT env var).
    {
        uint16_t mcpPort = 17788;
        if (const QByteArray envPort = qgetenv("PI_MCP_PORT"); !envPort.isEmpty()) {
            const int parsed = envPort.toInt();
            if (parsed > 1024 && parsed < 65535) mcpPort = static_cast<uint16_t>(parsed);
        }
        mcpServer_ = new EditorMcpServer(this);
        std::string mcpErr;
        mcpServer_->Start(mcpPort, {
            [this](const std::string& name, const QJsonObject& args) {
                return DispatchMcpTool(name, args);
            }
        }, mcpErr);
    }
}

MainWindow::~MainWindow() {
    autoSaveTimer_.stop();
    busyUiTimer_.stop();
    asyncTasks_.Shutdown();
    ConsoleVars::Instance().SetStatProvider({});
    ConsoleVars::Instance().SetChangeCallback({});
    if (mcpServer_) mcpServer_->Stop();
    for (auto& [path, ed] : openScriptEditors_) {
        (void)path;
        if (ed) ed->close();
    }
    openScriptEditors_.clear();
    for (auto& [path, ed] : openBlueprintEditors_) {
        (void)path;
        if (ed) ed->close();
    }
    openBlueprintEditors_.clear();
    statusTimer_.stop();
    physicsWorld_.Stop();
    scriptEngine_.ShutdownLua();
    audioEngine_.Shutdown();
    if (loggerListenerId_ != 0) {
        Logger::Instance().RemoveListener(loggerListenerId_);
        loggerListenerId_ = 0;
    }
    if (viewportWindow_) {
        viewportWindow_->ShutdownRenderer();
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    if (!ConfirmDiscardChanges()) {
        event->ignore();
        return;
    }
    if (mcpServer_) mcpServer_->Stop();
    for (auto& [path, ed] : openScriptEditors_) {
        (void)path;
        if (ed) ed->close();
    }
    openScriptEditors_.clear();
    for (auto& [path, ed] : openBlueprintEditors_) {
        (void)path;
        if (ed) ed->close();
    }
    openBlueprintEditors_.clear();
    statusTimer_.stop();
    physicsWorld_.Stop();
    scriptEngine_.ShutdownLua();
    audioEngine_.Shutdown();
    if (viewportWindow_) {
        viewportWindow_->ShutdownRenderer();
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowStateChange && titleBar_) {
        titleBar_->SetMaximized(isMaximized());
    }
    QMainWindow::changeEvent(event);
}

bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        MSG* msg = static_cast<MSG*>(message);
        if (msg->message == WM_NCCALCSIZE && msg->wParam == TRUE) {
            // Remove standard OS title bar while keeping full native resize/snap/shadow behavior.
            if (IsZoomed(msg->hwnd)) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
                const HMONITOR mon = MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) {
                    params->rgrc[0] = mi.rcWork;
                }
            }
            *result = 0;
            return true;
        }
        if (msg->message == WM_NCHITTEST && titleBar_) {
            const POINT screenPt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
            RECT winRect{};
            GetWindowRect(msg->hwnd, &winRect);

            if (!IsZoomed(msg->hwnd)) {
                const int border = static_cast<int>(qRound(6.0 * devicePixelRatioF()));
                const bool left = screenPt.x >= winRect.left && screenPt.x < winRect.left + border;
                const bool right = screenPt.x < winRect.right && screenPt.x >= winRect.right - border;
                const bool top = screenPt.y >= winRect.top && screenPt.y < winRect.top + border;
                const bool bottom = screenPt.y < winRect.bottom && screenPt.y >= winRect.bottom - border;

                if (top && left)     { *result = HTTOPLEFT; return true; }
                if (top && right)    { *result = HTTOPRIGHT; return true; }
                if (bottom && left)  { *result = HTBOTTOMLEFT; return true; }
                if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
                if (left)            { *result = HTLEFT; return true; }
                if (right)           { *result = HTRIGHT; return true; }
                if (top)             { *result = HTTOP; return true; }
                if (bottom)          { *result = HTBOTTOM; return true; }
            }

            const qreal dpr = qMax(1.0, devicePixelRatioF());
            const QPoint localInWindow(
                qRound((screenPt.x - winRect.left) / dpr),
                qRound((screenPt.y - winRect.top) / dpr));
            const QPoint localInBar = titleBar_->mapFrom(this, localInWindow);
            if (titleBar_->IsDraggableAt(localInBar)) {
                *result = HTCAPTION;
                return true;
            }
        }
    }
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
    Q_UNUSED(result);
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::ApplyDarkTheme() {
    QPalette pal;
    pal.setColor(QPalette::Window, QColor(0x0c, 0x0d, 0x0c));
    pal.setColor(QPalette::WindowText, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::Base, QColor(0x0c, 0x0d, 0x0c));
    pal.setColor(QPalette::AlternateBase, QColor(0x12, 0x13, 0x12));
    pal.setColor(QPalette::ToolTipBase, QColor(0x1a, 0x1a, 0x1a));
    pal.setColor(QPalette::ToolTipText, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::Text, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::Button, QColor(0x1a, 0x1a, 0x1a));
    pal.setColor(QPalette::ButtonText, QColor(0xe4, 0xe7, 0xec));
    pal.setColor(QPalette::BrightText, QColor(0xff, 0xff, 0xff));
    pal.setColor(QPalette::Highlight, QColor(0x39, 0x75, 0xd6));
    pal.setColor(QPalette::HighlightedText, QColor(0xff, 0xff, 0xff));
    pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6c, 0x73, 0x80));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6c, 0x73, 0x80));
    qApp->setPalette(pal);

    setStyleSheet(R"(
        QMainWindow {
            background-color: #0c0d0c;
        }
        QMenuBar {
            background-color: #0c0d0c;
            border-bottom: 1px solid #222422;
            padding: 2px 4px;
        }
        QMenuBar::item {
            padding: 4px 10px;
            background: transparent;
            border-radius: 3px;
        }
        QMenuBar::item:selected {
            background-color: #1a1a1a;
        }
        QMenu {
            background-color: #121312;
            border: 1px solid #222422;
            padding: 4px;
        }
        QMenu::item {
            padding: 5px 22px 5px 12px;
            border-radius: 3px;
        }
        QMenu::item:selected {
            background-color: #3975d6;
            color: #ffffff;
        }
        QMenu::separator {
            height: 1px;
            background-color: #222422;
            margin: 4px 8px;
        }
        QToolBar {
            background-color: #0c0d0c;
            border-bottom: 1px solid #222422;
            spacing: 4px;
            padding: 4px 6px;
        }
        QToolButton {
            background-color: #1a1a1a;
            border: none;
            border-radius: 5px;
            padding: 5px 10px;
            color: #e4e7ec;
        }
        QToolButton:hover {
            background-color: #262626;
        }
        QToolButton:pressed {
            background-color: #3975d6;
            color: #ffffff;
        }
        QToolButton:checked {
            background-color: #3975d6;
            color: #ffffff;
        }
        QToolButton:disabled {
            color: #5f6673;
            background-color: #141414;
        }
        QDockWidget {
            titlebar-close-icon: none;
            font-weight: 600;
            color: #dce0e8;
        }
        QDockWidget::title {
            background-color: #0c0d0c;
            border: 1px solid #222422;
            padding: 6px 8px;
            text-align: left;
        }
        QTreeWidget, QPlainTextEdit {
            background-color: #0c0d0c;
            border: 1px solid #222422;
            selection-background-color: #3975d6;
            alternate-background-color: #121312;
        }
        QTreeWidget::item {
            padding: 3px 4px;
        }
        QLineEdit, QDoubleSpinBox, QComboBox {
            background-color: #121312;
            border: 1px solid #222422;
            border-radius: 4px;
            padding: 3px 6px;
            color: #e4e7ec;
        }
        QLineEdit:focus, QDoubleSpinBox:focus, QComboBox:focus {
            border-color: #3975d6;
        }
        QPushButton {
            background-color: #1a1a1a;
            border: none;
            border-radius: 5px;
            padding: 5px 11px;
            color: #e4e7ec;
        }
        QPushButton:hover {
            background-color: #262626;
        }
        QPushButton:pressed {
            background-color: #3975d6;
            color: #ffffff;
        }
        QPushButton:disabled {
            color: #5f6673;
            background-color: #141414;
        }
        QGroupBox {
            border: 1px solid #222422;
            border-radius: 5px;
            margin-top: 10px;
            padding-top: 10px;
            font-weight: 600;
            color: #c8cdd8;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 8px;
            padding: 0 4px;
        }
        QTabWidget::pane {
            border: 1px solid #222422;
            background-color: #0c0d0c;
        }
        QTabBar::tab {
            background-color: #121312;
            border: none;
            border-bottom: 2px solid transparent;
            padding: 6px 12px;
            margin-right: 2px;
        }
        QTabBar::tab:selected {
            background-color: #0c0d0c;
            color: #ffffff;
            border-bottom: 2px solid #3975d6;
        }
        QStatusBar {
            background-color: #0c0d0c;
            border-top: 1px solid #222422;
            color: #b7becb;
        }
        QStatusBar QLabel {
            padding: 0 8px;
        }
        QSplitter::handle {
            background-color: #222422;
        }
        QScrollArea {
            border: none;
            background-color: #0c0d0c;
        }
    )");
}

void MainWindow::BuildActionsAndMenus() {
    QMenuBar* mb = titleBar_ ? titleBar_->MenuBar() : menuBar();

    // File Menu
    QMenu* fileMenu = mb->addMenu("File");

    QAction* newAction = fileMenu->addAction("New Scene");
    newAction->setShortcut(QKeySequence::New);
    connect(newAction, &QAction::triggered, this, &MainWindow::OnNewScene);

    QAction* openAction = fileMenu->addAction("Open Scene...");
    openAction->setShortcut(QKeySequence::Open);
    connect(openAction, &QAction::triggered, this, &MainWindow::OnOpenScene);

    QAction* saveAction = fileMenu->addAction("Save Scene");
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, &MainWindow::OnSaveScene);

    QAction* saveAsAction = fileMenu->addAction("Save Scene As...");
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    connect(saveAsAction, &QAction::triggered, this, &MainWindow::OnSaveSceneAs);

    QMenu* autoSaveMenu = fileMenu->addMenu("Auto-Save");
    auto* autoSaveGroup = new QActionGroup(this);
    autoSaveGroup->setExclusive(true);
    const std::pair<const char*, int> autoSaveOpts[5]{
        {"Off", 0}, {"Every 1 min", 60}, {"Every 2 min", 120}, {"Every 5 min", 300}, {"Every 10 min", 600}
    };
    const int savedInterval = QSettings("PiEngine", "Editor").value("autosave/intervalSec", 120).toInt();
    for (int i = 0; i < 5; ++i) {
        QAction* act = autoSaveMenu->addAction(autoSaveOpts[i].first);
        act->setCheckable(true);
        act->setChecked(savedInterval == autoSaveOpts[i].second);
        autoSaveGroup->addAction(act);
        autoSaveActions_[i] = act;
        const int sec = autoSaveOpts[i].second;
        connect(act, &QAction::triggered, this, [this, sec]() {
            autoSaveIntervalSec_ = sec;
            QSettings("PiEngine", "Editor").setValue("autosave/intervalSec", sec);
            if (sec > 0) {
                autoSaveTimer_.start(sec * 1000);
                Logger::Instance().Info("[AutoSave] Enabled (every " + std::to_string(sec / 60) + " min).");
            } else {
                autoSaveTimer_.stop();
                Logger::Instance().Info("[AutoSave] Disabled.");
            }
        });
    }
    autoSaveMenu->addSeparator();
    connect(autoSaveMenu->addAction("Restore Last Auto-Save..."), &QAction::triggered, this, &MainWindow::OnRestoreAutoSave);

    fileMenu->addSeparator();

    QAction* exportGameAction = fileMenu->addAction("Export Game (Standalone)...");
    exportGameAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    connect(exportGameAction, &QAction::triggered, this, &MainWindow::OnExportStandaloneGame);

    QAction* mrqAction = fileMenu->addAction(MaterialIcons::Get("movie", QColor("#dce0e8"), 16), "Film / Camera Rail (MP4)...");
    connect(mrqAction, &QAction::triggered, this, &MainWindow::OnOpenMovieRenderQueue);

    QAction* exportPakAction = fileMenu->addAction("Export Package (.pipak)...");
    exportPakAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    connect(exportPakAction, &QAction::triggered, this, &MainWindow::OnExportPackage);

    screenshotAction_ = fileMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#dce0e8"), 16), "Save Screenshot (PNG)...");
    screenshotAction_->setShortcut(QKeySequence(Qt::Key_F12));
    connect(screenshotAction_, &QAction::triggered, this, &MainWindow::OnSaveScreenshot);

    fileMenu->addSeparator();

    QAction* launcherAction = fileMenu->addAction("Project Launcher...");
    connect(launcherAction, &QAction::triggered, this, [this]() {
        if (!ConfirmDiscardChanges()) return;
        returnToLauncher_ = true;
        close();
    });

    QAction* projectSettingsAction = fileMenu->addAction(MaterialIcons::Get("settings", QColor("#dce0e8"), 16), "Project Settings...");
    connect(projectSettingsAction, &QAction::triggered, this, &MainWindow::OnProjectSettings);

    QAction* selfTestAction = fileMenu->addAction(MaterialIcons::Get("bug_report", QColor("#dce0e8"), 16), "Run Engine Self-Test");
    connect(selfTestAction, &QAction::triggered, this, &MainWindow::OnRunSelfTest);

    fileMenu->addSeparator();
    connect(fileMenu->addAction("Import OpenUSD Stage (.usd/.usda/.usdc)..."), &QAction::triggered, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, "Import OpenUSD Stage", QString(),
            "OpenUSD Stages (*.usd *.usda *.usdc *.usdz);;All Files (*.*)");
        if (path.isEmpty()) return;
        const QString expDir = !currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/USD")
            : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets/USD") : QDir::tempPath());
        uint32_t created = 0;
        std::string err;
        PushUndoSnapshot("Import OpenUSD Stage");
        if (!UsdLoader::ImportStageIntoScene(path.toStdString(), scene_, expDir.toStdString(), created, err)) {
            QMessageBox::warning(this, "OpenUSD Import Failed", QString::fromStdString(err));
            return;
        }
        MarkDirty(true);
        RebuildHierarchy();
        Logger::Instance().Info("Imported OpenUSD stage '" + path.toStdString() + "' (" + std::to_string(created) + " entities).");
    });
    connect(fileMenu->addAction("Export Scene to OpenUSD (.usda/.usdc)..."), &QAction::triggered, this, [this]() {
        const QString path = QFileDialog::getSaveFileName(
            this, "Export Scene to OpenUSD", "scene.usda",
            "OpenUSD ASCII (*.usda);;OpenUSD Crate (*.usdc);;USD (*.usd)");
        if (path.isEmpty()) return;
        std::string err;
        if (!UsdLoader::ExportSceneToUsd(scene_, path.toStdString(), err)) {
            QMessageBox::warning(this, "OpenUSD Export Failed", QString::fromStdString(err));
            return;
        }
        Logger::Instance().Info("Exported OpenUSD stage: " + path.toStdString());
    });

    QAction* exitAction = fileMenu->addAction("Exit");
    exitAction->setShortcut(QKeySequence::Quit);
    connect(exitAction, &QAction::triggered, this, &QWidget::close);

    // Edit Menu (Undo / Redo)
    QMenu* editMenu = mb->addMenu("Edit");

    undoAction_ = editMenu->addAction(MaterialIcons::Get("undo", QColor("#dce0e8"), 16), "Undo");
    undoAction_->setShortcut(QKeySequence::Undo);
    undoAction_->setEnabled(false);
    connect(undoAction_, &QAction::triggered, this, &MainWindow::OnUndo);

    redoAction_ = editMenu->addAction(MaterialIcons::Get("redo", QColor("#dce0e8"), 16), "Redo");
    redoAction_->setShortcut(QKeySequence::Redo);
    redoAction_->setEnabled(false);
    connect(redoAction_, &QAction::triggered, this, &MainWindow::OnRedo);

    editMenu->addSeparator();
    QAction* copyEntAct = editMenu->addAction("Copy Entity");
    copyEntAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_C));
    copyEntAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(copyEntAct, &QAction::triggered, this, &MainWindow::OnCopySelected);
    QAction* groupEntAct = editMenu->addAction("Group Selected");
    groupEntAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
    groupEntAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(groupEntAct, &QAction::triggered, this, &MainWindow::OnGroupSelected);
    QAction* pasteEntAct = editMenu->addAction("Paste Entity");
    pasteEntAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_V));
    pasteEntAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(pasteEntAct, &QAction::triggered, this, &MainWindow::OnPasteEntity);

    editMenu->addSeparator();
    QAction* paletteAct = editMenu->addAction(MaterialIcons::Get("search", QColor("#dce0e8"), 16), "Command Palette...");
    paletteAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    connect(paletteAct, &QAction::triggered, this, &MainWindow::OpenCommandPalette);

    // Simulation Menu
    QMenu* simMenu = mb->addMenu("Simulation");

    playAction_ = simMenu->addAction(MakeMaterialPlayIcon(QColor(0x22, 0xc5, 0x5e)), "Play");
    playAction_->setToolTip("Play / Stop Simulation (F5)");
    playAction_->setShortcut(QKeySequence(Qt::Key_F5));
    connect(playAction_, &QAction::triggered, this, &MainWindow::OnPlayToggle);

    pauseAction_ = simMenu->addAction(MakeMaterialPauseIcon(QColor(0xdc, 0xe0, 0xe8)), "Pause");
    pauseAction_->setCheckable(true);
    pauseAction_->setToolTip("Pause / Resume Simulation (F6)");
    pauseAction_->setShortcut(QKeySequence(Qt::Key_F6));
    connect(pauseAction_, &QAction::triggered, this, &MainWindow::OnPauseToggle);

    stopAction_ = simMenu->addAction(MakeMaterialStopIcon(QColor(0xef, 0x44, 0x44)), "Stop");
    stopAction_->setToolTip("Stop Simulation (Shift+F5)");
    stopAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F5));
    connect(stopAction_, &QAction::triggered, this, &MainWindow::OnStopSimulation);

    // Entity Menu
    QMenu* entityMenu = mb->addMenu("Entity");

    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Cube"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cube); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Sphere"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Sphere); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Capsule"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Capsule); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Cylinder"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cylinder); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Pyramid"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Pyramid); });
    connect(entityMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Add Plane"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Plane); });
    entityMenu->addSeparator();
    connect(entityMenu->addAction(MaterialIcons::Get("wb_sunny", QColor("#facc15"), 16), "Add Directional Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Directional); });
    connect(entityMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Add Point Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Point); });
    connect(entityMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Add Spot Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Spot); });
    entityMenu->addSeparator();
    connect(entityMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), 16), "Add Camera"), &QAction::triggered, this, &MainWindow::OnAddCameraEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("folder", QColor("#9ca3af"), 16), "Add Empty"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Empty); });
    connect(entityMenu->addAction(MaterialIcons::Get("check_box_outline_blank", QColor("#fde047"), 16), "Add Trigger Zone"), &QAction::triggered, this, &MainWindow::OnAddTriggerEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("volume_up", QColor("#c084fc"), 16), "Add Audio Source"), &QAction::triggered, this, &MainWindow::OnAddAudioSourceEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("auto_awesome", QColor("#fb923c"), 16), "Add Parci Particle Emitter"), &QAction::triggered, this, &MainWindow::OnAddParciEmitterEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("timeline", QColor("#f472b6"), 16), "Add Spline Path"), &QAction::triggered, this, &MainWindow::OnAddSplineEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("layers", QColor("#38bdf8"), 16), "Add Water Plane"), &QAction::triggered, this, &MainWindow::OnAddWaterEntity);
    connect(entityMenu->addAction(MaterialIcons::Get("insert_photo", QColor("#4ade80"), 16), "Add Sprite 3D"), &QAction::triggered, this, &MainWindow::OnAddSpriteEntity);
    QMenu* uiSubMenu = entityMenu->addMenu("UI Canvas");
    connect(uiSubMenu->addAction("Add UI Panel"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::Panel); });
    connect(uiSubMenu->addAction("Add UI Label"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::Label); });
    connect(uiSubMenu->addAction("Add UI Progress Bar"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::ProgressBar); });
    connect(uiSubMenu->addAction("Add UI Crosshair"), &QAction::triggered, this, [this]() { OnAddUiElement(UiElementType::Crosshair); });
    connect(entityMenu->addAction("Bake Navigation Grid"), &QAction::triggered, this, &MainWindow::OnBakeNavGrid);

    entityMenu->addSeparator();

    connect(entityMenu->addAction("Import Model..."), &QAction::triggered, this, &MainWindow::OnImportModel);
    connect(entityMenu->addAction("Import Fab / Unreal Asset (.uasset / .zip)..."), &QAction::triggered, this, &MainWindow::OnImportModel);
    connect(entityMenu->addAction("Generate Procedural Terrain..."), &QAction::triggered, this, &MainWindow::OnGenerateProceduralTerrain);
    connect(entityMenu->addAction("Terrain Sculpt Brush..."), &QAction::triggered, this, &MainWindow::OnOpenTerrainSculptDialog);
    connect(entityMenu->addAction("Asset Placement Brush..."), &QAction::triggered, this, &MainWindow::OnOpenAssetPlacementDialog);
    connect(entityMenu->addAction("Generate Spline Mesh..."), &QAction::triggered, this, &MainWindow::OnGenerateSplineMeshDialog);
    connect(entityMenu->addAction("Generate Procedural Building..."), &QAction::triggered, this, &MainWindow::OnGenerateBuildingDialog);
    connect(entityMenu->addAction("Generate Procedural PBR Textures..."), &QAction::triggered, this, &MainWindow::OnGeneratePbrTextures);
    connect(entityMenu->addAction("Scatter Props on Terrain..."), &QAction::triggered, this, &MainWindow::OnScatterProps);
    QAction* snapGroundAct = entityMenu->addAction("Snap to Ground");
    snapGroundAct->setShortcut(QKeySequence(Qt::Key_End));
    connect(snapGroundAct, &QAction::triggered, this, &MainWindow::OnSnapSelectedToGround);
    compressMeshAction_ = entityMenu->addAction("Compress Mesh (.drc)...");
    connect(compressMeshAction_, &QAction::triggered, this, &MainWindow::OnCompressSelectedMeshDraco);

    entityMenu->addSeparator();

    duplicateAction_ = entityMenu->addAction(MaterialIcons::Get("content_copy", QColor("#dce0e8"), 16), "Duplicate Selected");
    duplicateAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    connect(duplicateAction_, &QAction::triggered, this, &MainWindow::OnDuplicateSelected);

    deleteAction_ = entityMenu->addAction(MaterialIcons::Get("delete", QColor("#dce0e8"), 16), "Delete Selected");
    connect(deleteAction_, &QAction::triggered, this, &MainWindow::OnDeleteSelected);

    // View Menu
    QMenu* viewMenu = mb->addMenu("View");

    focusAction_ = viewMenu->addAction(MaterialIcons::Get("center_focus_strong", QColor("#dce0e8"), 16), "Focus");
    connect(focusAction_, &QAction::triggered, this, &MainWindow::OnFocusSelected);

    QAction* resetCamAction = viewMenu->addAction("Reset Camera");
    connect(resetCamAction, &QAction::triggered, this, &MainWindow::OnResetCamera);

    viewMenu->addSeparator();

    toggleGridAction_ = viewMenu->addAction(MaterialIcons::Get("grid_on", QColor("#dce0e8"), 16), "Grid");
    toggleGridAction_->setCheckable(true);
    toggleGridAction_->setChecked(true);
    connect(toggleGridAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowGrid(checked);
    });

    toggleBoundsAction_ = viewMenu->addAction(MaterialIcons::Get("check_box_outline_blank", QColor("#dce0e8"), 16), "Bounds");
    toggleBoundsAction_->setCheckable(true);
    toggleBoundsAction_->setChecked(true);
    connect(toggleBoundsAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowSelectionBounds(checked);
    });

    toggleCollidersAction_ = viewMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#dce0e8"), 16), "Colliders");
    toggleCollidersAction_->setCheckable(true);
    toggleCollidersAction_->setChecked(false);
    connect(toggleCollidersAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowPhysicsColliders(checked);
    });

    toggleAiDebugAction_ = viewMenu->addAction("AI Debug (')");
    toggleAiDebugAction_->setCheckable(true);
    toggleAiDebugAction_->setChecked(false);
    connect(toggleAiDebugAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowAiDebug(checked);
        aiSystem_.Step(scene_, navGrid_.IsBaked() ? &navGrid_ : nullptr, 0.0f);
        PushAiDebugToViewport();
    });

    toggleHudAction_ = viewMenu->addAction(MaterialIcons::Get("subtitles", QColor("#dce0e8"), 16), "HUD");
    toggleHudAction_->setCheckable(true);
    toggleHudAction_->setChecked(false);
    connect(toggleHudAction_, &QAction::toggled, this, [this](bool checked) {
        viewportWindow_->SetShowHud(checked);
    });

    lockCamAction_ = viewMenu->addAction(MaterialIcons::Get("lock", QColor("#dce0e8"), 16), "Lock Camera to Selected");
    lockCamAction_->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
    lockCamAction_->setCheckable(true);
    lockCamAction_->setChecked(false);
    connect(lockCamAction_, &QAction::triggered, this, &MainWindow::OnToggleLockViewportCamera);

    QMenu* backendMenu = viewMenu->addMenu("Graphics Backend");
    auto* backendGroup = new QActionGroup(this);
    backendGroup->setExclusive(true);
    const std::pair<const char*, GraphicsBackend> backendOptions[4]{
        {"DirectX 12 (Primary — Full PBR/DXR/Shadows/Clouds)", GraphicsBackend::DX12},
        {"DirectX 11 (PBR/2048 Shadows/IBL/Mipmaps)", GraphicsBackend::DX11},
        {"Vulkan (PBR/2048 Shadows/Sky/IBL/Mipmaps)", GraphicsBackend::Vulkan},
        {"OpenGL (PBR/2048 Shadows/Sky/IBL/Mipmaps)", GraphicsBackend::OpenGL}
    };
    for (int i = 0; i < 5; ++i) backendActions_[i] = nullptr;
    for (int idx = 0; idx < 4; ++idx) {
        const auto& [label, bk] = backendOptions[idx];
        QAction* act = backendMenu->addAction(label);
        act->setCheckable(true);
        const bool avail = IsGraphicsBackendAvailableOnHost(bk);
        act->setEnabled(avail);
        if (!avail) {
            act->setToolTip(QString("%1 is not available on this OS/build.").arg(GraphicsBackendName(bk)));
        }
        backendGroup->addAction(act);
        backendActions_[idx] = act;
        connect(act, &QAction::triggered, this, [this, bk]() {
            std::string err;
            if (!SwitchGraphicsBackend(bk, err)) {
                QMessageBox::warning(this, "Graphics Backend Switch Failed", QString::fromStdString(err));
            }
        });
    }
    UpdateBackendMenuChecks();

    QAction* rayTracingAct = viewMenu->addAction("Ray Tracing (DXR 1.1)");
    rayTracingAct->setCheckable(true);
    rayTracingAct->setChecked(ConsoleVars::Instance().GetBool("r.raytracing", true));
    rayTracingAct->setToolTip("Hardware DXR 1.1 Inline Ray Tracing (RayQuery shadows & hemisphere AO). Requires DX12 + 1x MSAA / DLSS.");
    connect(rayTracingAct, &QAction::toggled, this, [this](bool on) {
        ConsoleVars::Instance().SetFloat("r.raytracing", on ? 1.0f : 0.0f);
        const uint32_t msaa = viewportWindow_ ? viewportWindow_->GetMsaaSamples() : 4u;
        if (on && msaa > 1u) {
            statusBar()->showMessage("DXR 1.1 enabled — switch Anti-Aliasing to Off (1x) or enable DLSS to trace rays.", 6000);
        } else {
            statusBar()->showMessage(on ? "DXR 1.1 Hardware Ray Tracing ON" : "DXR 1.1 Hardware Ray Tracing OFF", 4000);
        }
        Logger::Instance().Info(on
            ? "[DXR] Hardware Ray Tracing enabled (r.raytracing 1; active in 1x MSAA / DLSS mode on DXR 1.1 GPUs)."
            : "[DXR] Hardware Ray Tracing disabled (r.raytracing 0).");
    });

    QAction* rtReflAct = viewMenu->addAction("RT Reflections (DXR 1.1)");
    rtReflAct->setCheckable(true);
    rtReflAct->setChecked(ConsoleVars::Instance().GetBool("r.rt.reflections", true));
    rtReflAct->setToolTip("Hardware DXR 1.1 hit-colored reflection rays (r.rt.reflections).");
    connect(rtReflAct, &QAction::toggled, this, [](bool on) {
        ConsoleVars::Instance().SetFloat("r.rt.reflections", on ? 1.0f : 0.0f);
        Logger::Instance().Info(on
            ? "[DXR] Ray-Traced Reflections enabled (r.rt.reflections 1)."
            : "[DXR] Ray-Traced Reflections disabled (r.rt.reflections 0).");
    });

    QMenu* aaMenu = viewMenu->addMenu("Anti-Aliasing");
    auto* aaGroup = new QActionGroup(this);
    aaGroup->setExclusive(true);
    const std::pair<const char*, uint32_t> aaOptions[5]{
        {"Off (1x)", 1u},
        {"2x MSAA",  2u},
        {"4x MSAA",  4u},
        {"8x MSAA",  8u},
        {"16x MSAA", 16u}
    };
    for (int idx = 0; idx < 5; ++idx) {
        const auto& [label, samples] = aaOptions[idx];
        QAction* act = aaMenu->addAction(label);
        act->setCheckable(true);
        if (samples == 4u) act->setChecked(true);
        aaGroup->addAction(act);
        msaaActions_[idx] = act;
        connect(act, &QAction::triggered, this, [this, samples]() {
            if (!viewportWindow_) return;
            viewportWindow_->SetMsaaSamples(samples);
            const uint32_t active = viewportWindow_->GetMsaaSamples();
            static constexpr uint32_t kVals[5]{1u, 2u, 4u, 8u, 16u};
            for (int k = 0; k < 5; ++k) {
                if (msaaActions_[k]) {
                    const bool blk = msaaActions_[k]->blockSignals(true);
                    msaaActions_[k]->setChecked(kVals[k] == active);
                    msaaActions_[k]->blockSignals(blk);
                }
            }
            UpdateHudOverlayText();
        });
    }

    QMenu* dlssMenu = viewMenu->addMenu("NVIDIA DLSS");
    auto* dlssGroup = new QActionGroup(this);
    dlssGroup->setExclusive(true);
    const std::pair<const char*, DlssMode> dlssOptions[6]{
        {"Off",               DlssMode::Off},
        {"DLAA",              DlssMode::DLAA},
        {"Quality",           DlssMode::Quality},
        {"Balanced",          DlssMode::Balanced},
        {"Performance",       DlssMode::Performance},
        {"Ultra Performance", DlssMode::UltraPerformance}
    };
    QAction* dlssOffAct = nullptr;
    for (const auto& [label, mode] : dlssOptions) {
        QAction* act = dlssMenu->addAction(label);
        act->setCheckable(true);
        if (mode == DlssMode::Off) {
            act->setChecked(true);
            dlssOffAct = act;
        }
        dlssGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, mode, act, dlssOffAct]() {
            if (viewportWindow_) {
                if (!viewportWindow_->SetDlssMode(mode) && mode != DlssMode::Off) {
                    act->setChecked(false);
                    if (dlssOffAct) dlssOffAct->setChecked(true);
                    std::string reason = viewportWindow_->GetDlssStatus();
                    if (reason.empty()) {
                        reason = "nvngx_dlss.dll not found next to the executable. Place nvngx_dlss.dll beside PiEngine.exe to enable NVIDIA DLSS.";
                    }
                    const QString qReason = QString::fromStdString(reason);
                    statusBar()->showMessage("NVIDIA DLSS unavailable: " + qReason, 8000);
                    QMessageBox::warning(this, "NVIDIA DLSS Unavailable", qReason);
                }
                UpdateHudOverlayText();
            }
        });
    }

    viewMenu->addSeparator();
    QMenu* scalMenu = viewMenu->addMenu("Scalability");
    auto* scalGroup = new QActionGroup(this);
    scalGroup->setExclusive(true);
    for (int i = 0; i < 5; ++i) {
        QAction* act = scalMenu->addAction(ConsoleVars::ScalabilityPresetName(i));
        act->setCheckable(true);
        if (i == ConsoleVars::Instance().GetInt("r.scalability", 2)) act->setChecked(true);
        scalGroup->addAction(act);
        scalabilityActions_[i] = act;
        connect(act, &QAction::triggered, this, [this, i]() {
            std::string msg;
            ConsoleVars::Instance().ApplyScalabilityPreset(i, &msg);
            Logger::Instance().Info(msg);
            UpdateScalabilityChecks();
            if (viewportWindow_) viewportWindow_->RequestRender();
        });
    }

    viewMenu->addSeparator();
    QAction* cullingAct = viewMenu->addAction("Frustum Culling");
    cullingAct->setCheckable(true);
    cullingAct->setChecked(true);
    connect(cullingAct, &QAction::toggled, this, [this](bool checked) {
        if (viewportWindow_) viewportWindow_->SetFrustumCulling(checked);
    });
    auto* gizmoGroup = new QActionGroup(this);
    gizmoGroup->setExclusive(true);

    gizmoMoveAction_ = viewMenu->addAction("Move");
    gizmoMoveAction_->setCheckable(true);
    gizmoMoveAction_->setChecked(true);
    gizmoMoveAction_->setToolTip("Move Gizmo (1)");
    gizmoGroup->addAction(gizmoMoveAction_);
    connect(gizmoMoveAction_, &QAction::triggered, this, [this]() {
        viewportWindow_->SetGizmoMode(GizmoMode::Translate);
    });

    gizmoRotateAction_ = viewMenu->addAction("Rotate");
    gizmoRotateAction_->setCheckable(true);
    gizmoRotateAction_->setToolTip("Rotate Gizmo (2)");
    gizmoGroup->addAction(gizmoRotateAction_);
    connect(gizmoRotateAction_, &QAction::triggered, this, [this]() {
        viewportWindow_->SetGizmoMode(GizmoMode::Rotate);
    });

    gizmoScaleAction_ = viewMenu->addAction("Scale");
    gizmoScaleAction_->setCheckable(true);
    gizmoScaleAction_->setToolTip("Scale Gizmo (3)");
    gizmoGroup->addAction(gizmoScaleAction_);
    connect(gizmoScaleAction_, &QAction::triggered, this, [this]() {
        viewportWindow_->SetGizmoMode(GizmoMode::Scale);
    });

    viewMenu->addSeparator();
    viewMenu->addAction(hierarchyDock_->toggleViewAction());
    viewMenu->addAction(inspectorDock_->toggleViewAction());
    viewMenu->addAction(consoleDock_->toggleViewAction());
    if (fileDock_) viewMenu->addAction(fileDock_->toggleViewAction());
    if (timelineDock_) viewMenu->addAction(timelineDock_->toggleViewAction());
    if (profilerDock_) viewMenu->addAction(profilerDock_->toggleViewAction());
    if (historyDock_) viewMenu->addAction(historyDock_->toggleViewAction());
    if (audioMixerDock_) viewMenu->addAction(audioMixerDock_->toggleViewAction());
    if (sceneStatsDock_) viewMenu->addAction(sceneStatsDock_->toggleViewAction());
    if (filmRailDock_) viewMenu->addAction(filmRailDock_->toggleViewAction());

    viewMenu->addSeparator();
    auto addViewModeAction = [this, viewMenu](const char* label, ViewportViewMode mode, const char* shortcut) {
        QAction* act = viewMenu->addAction(label);
        act->setShortcut(QKeySequence(shortcut));
        connect(act, &QAction::triggered, this, [this, mode]() {
            if (viewportWindow_) viewportWindow_->SetViewMode(mode);
            if (vpViewModeCombo_) {
                const int idx = vpViewModeCombo_->findData(static_cast<int>(mode));
                if (idx >= 0) {
                    const bool blocked = vpViewModeCombo_->blockSignals(true);
                    vpViewModeCombo_->setCurrentIndex(idx);
                    vpViewModeCombo_->blockSignals(blocked);
                }
            }
        });
    };
    addViewModeAction("View Mode: Wireframe", ViewportViewMode::Wireframe, "Alt+2");
    addViewModeAction("View Mode: Unlit", ViewportViewMode::Unlit, "Alt+3");
    addViewModeAction("View Mode: Lit", ViewportViewMode::Lit, "Alt+4");
    addViewModeAction("View Mode: Normals", ViewportViewMode::Normals, "Alt+5");

    viewMenu->addSeparator();
    QAction* maxVpAct = viewMenu->addAction("Maximize Viewport");
    maxVpAct->setShortcut(QKeySequence("Ctrl+Shift+F"));
    connect(maxVpAct, &QAction::triggered, this, &MainWindow::ToggleMaximizeViewport);
    connect(viewMenu->addAction("Reset UE5 Layout"), &QAction::triggered, this, &MainWindow::ResetUe5Layout);

    viewMenu->addSeparator();
    QMenu* bmMenu = viewMenu->addMenu("Camera Bookmarks");
    for (int i = 0; i < 5; ++i) {
        connect(bmMenu->addAction(QString("Save Bookmark %1").arg(i + 1)), &QAction::triggered, this, [this, i]() { SaveCameraBookmark(i); });
    }
    bmMenu->addSeparator();
    for (int i = 0; i < 5; ++i) {
        connect(bmMenu->addAction(QString("Jump to Bookmark %1").arg(i + 1)), &QAction::triggered, this, [this, i]() { JumpCameraBookmark(i); });
    }

    QMenu* toolsMenu = mb->addMenu("Tools");
    connect(toolsMenu->addAction("Optimize Selected Mesh (meshoptimizer + MikkTSpace)"), &QAction::triggered, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) {
            statusBar()->showMessage("Select an entity with a mesh first.", 4000);
            return;
        }
        MeshData mesh;
        std::string err;
        if (!e->meshPath.empty()) {
            const std::filesystem::path p(e->meshPath);
            const std::string resolved = (p.is_absolute() || currentProjectDir_.empty())
                ? e->meshPath
                : (std::filesystem::path(currentProjectDir_) / p).string();
            if (!ModelLoader::LoadFromFile(resolved, mesh, err)) {
                Logger::Instance().Error("[MeshTools] Failed to load mesh: " + err);
                statusBar()->showMessage("Failed to load mesh.", 4000);
                return;
            }
        } else {
            mesh = MeshGenerator::CreateCube();
        }
        MeshOptStats opt{};
        const bool okOpt = MeshToolkit::OptimizeMesh(mesh, &opt);
        std::vector<std::array<float, 4>> tangents;
        const bool okTan = MeshToolkit::GenerateTangents(mesh, tangents);
        const QString msg = QString("MeshOpt=%1 (verts %2, tris %3, ACMR %4->%5) | MikkTSpace=%6 (%7 tangents)")
            .arg(okOpt ? "OK" : "FAIL")
            .arg(opt.optimizedVertices)
            .arg(opt.optimizedIndices / 3)
            .arg(opt.acmrBefore, 0, 'f', 2)
            .arg(opt.acmrAfter, 0, 'f', 2)
            .arg(okTan ? "OK" : "FAIL")
            .arg(static_cast<qulonglong>(tangents.size()));
        Logger::Instance().Info("[MeshTools] " + msg.toStdString());
        statusBar()->showMessage(msg, 6000);
    });

    connect(toolsMenu->addAction("Generate Lightmap UV2 Atlas (xatlas)"), &QAction::triggered, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        MeshData mesh;
        std::string err;
        if (e && !e->meshPath.empty()) {
            const std::filesystem::path p(e->meshPath);
            const std::string resolved = (p.is_absolute() || currentProjectDir_.empty())
                ? e->meshPath
                : (std::filesystem::path(currentProjectDir_) / p).string();
            if (!ModelLoader::LoadFromFile(resolved, mesh, err)) {
                Logger::Instance().Error("[xatlas] Failed to load mesh: " + err);
                return;
            }
        } else {
            mesh = MeshGenerator::CreateCube();
        }
        LightmapAtlasResult atlas;
        if (AtlasToolkit::GenerateLightmapAtlas(mesh, atlas)) {
            const QString msg = QString("xatlas UV2 Atlas: %1x%2, %3 charts, %4 vertices")
                .arg(atlas.atlasWidth).arg(atlas.atlasHeight).arg(atlas.chartCount).arg(static_cast<qulonglong>(atlas.uv2.size()));
            Logger::Instance().Info("[xatlas] " + msg.toStdString());
            statusBar()->showMessage(msg, 6000);
        } else {
            Logger::Instance().Error("[xatlas] Failed to generate UV2 lightmap atlas.");
            statusBar()->showMessage("xatlas failed.", 4000);
        }
    });

    connect(toolsMenu->addAction("Build 3D NavMesh (Recast && Detour)"), &QAction::triggered, this, [this]() {
        std::vector<float> verts;
        std::vector<int> tris;
        const MeshData cube = MeshGenerator::CreateCube();
        int builtEntities = 0;
        for (const Entity& ent : scene_.Entities()) {
            if (!ent.visible) continue;
            const int base = static_cast<int>(verts.size() / 3);
            for (const auto& v : cube.vertices) {
                verts.push_back(v.position[0] * ent.transform.scale[0] + ent.transform.position[0]);
                verts.push_back(v.position[1] * ent.transform.scale[1] + ent.transform.position[1]);
                verts.push_back(v.position[2] * ent.transform.scale[2] + ent.transform.position[2]);
            }
            for (uint32_t idx : cube.indices) {
                tris.push_back(base + static_cast<int>(idx));
            }
            ++builtEntities;
        }
        if (navMesh3D_.Build(verts, tris)) {
            aiSystem_.SetNavMesh3D(&navMesh3D_);
            const QString msg = QString("Recast 3D NavMesh built & bound to AiSystem (%1 entities, %2 tris).").arg(builtEntities).arg(static_cast<int>(tris.size() / 3));
            Logger::Instance().Info("[RecastNavMesh] " + msg.toStdString());
            statusBar()->showMessage(msg, 6000);
        } else {
            aiSystem_.SetNavMesh3D(nullptr);
            Logger::Instance().Warn("[RecastNavMesh] No walkable geometry found for 3D NavMesh.");
            statusBar()->showMessage("Recast 3D NavMesh: no walkable geometry.", 5000);
        }
    });

    connect(toolsMenu->addAction("Validate Shader Pipeline (glslang + SPIRV-Cross)"), &QAction::triggered, this, [this]() {
        const std::string vs =
            "#version 450\n"
            "layout(location = 0) in vec3 inPos;\n"
            "layout(location = 0) out vec3 outColor;\n"
            "void main() { outColor = inPos * 0.5 + 0.5; gl_Position = vec4(inPos, 1.0); }\n";
        std::vector<uint32_t> spv;
        std::string err, glsl, hlsl, msl;
        if (!GlslangCompiler::CompileGlslToSpirv(ShaderStage::Vertex, vs, spv, &err)) {
            Logger::Instance().Error("[ShaderPipeline] glslang failed: " + err);
            statusBar()->showMessage("Shader pipeline failed.", 5000);
            return;
        }
        const bool gOk = ShaderCrossCompiler::SpirvToGlsl(spv.data(), spv.size(), glsl, &err, 450, false);
        const bool hOk = ShaderCrossCompiler::SpirvToHlsl(spv.data(), spv.size(), hlsl, &err, 60);
        const bool mOk = ShaderCrossCompiler::SpirvToMsl(spv.data(), spv.size(), msl, &err);
        std::vector<uint8_t> spvBytes(reinterpret_cast<const uint8_t*>(spv.data()), reinterpret_cast<const uint8_t*>(spv.data() + spv.size()));
        std::vector<uint8_t> smol;
        MeshToolkit::CompressSpirv(spvBytes, smol);
        bool lmdbOk = false;
        if (!currentProjectDir_.empty() && !smol.empty()) {
            const std::filesystem::path cacheDir = std::filesystem::path(currentProjectDir_) / "Intermediate" / "ShaderLmdbCache";
            std::error_code ec;
            std::filesystem::create_directories(cacheDir, ec);
            LmdbCache cache;
            if (cache.Open(cacheDir.string()) && cache.Put("pi_test_vs_smolv", smol)) {
                std::vector<uint8_t> verify;
                lmdbOk = cache.Get("pi_test_vs_smolv", verify) && (verify == smol);
            }
        }
        const QString msg = QString("Shader Pipeline OK | SPIR-V %1B (SMOL-V %2B) | GLSL:%3B HLSL:%4B MSL:%5B | LMDB:%6")
            .arg(static_cast<qulonglong>(spvBytes.size()))
            .arg(static_cast<qulonglong>(smol.size()))
            .arg(gOk ? static_cast<qulonglong>(glsl.size()) : 0)
            .arg(hOk ? static_cast<qulonglong>(hlsl.size()) : 0)
            .arg(mOk ? static_cast<qulonglong>(msl.size()) : 0)
            .arg(lmdbOk ? "CACHED" : "SKIP");
        Logger::Instance().Info("[ShaderPipeline] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Shape Sample Text (HarfBuzz + Inter.ttf)"), &QAction::triggered, this, [this]() {
        const QString fontPath = QCoreApplication::applicationDirPath() + "/Resources/Inter.ttf";
        std::vector<ShapedGlyph> glyphs;
        if (TextShaper::ShapeUtf8WithFontFile(fontPath.toStdString(), "Pi Engine \xC4\x9F\xC3\xBC\xC5\x9F\x69\xC3\xB6\xC3\xA7", 24.0f, glyphs)) {
            float totalAdv = 0.0f;
            for (const auto& g : glyphs) totalAdv += g.xAdvance;
            const QString msg = QString("HarfBuzz shaped %1 glyphs (advance %2 px) using Inter.ttf").arg(static_cast<qulonglong>(glyphs.size())).arg(totalAdv, 0, 'f', 1);
            Logger::Instance().Info("[HarfBuzz] " + msg.toStdString());
            statusBar()->showMessage(msg, 6000);
        } else {
            Logger::Instance().Error("[HarfBuzz] Failed to load Inter.ttf at " + fontPath.toStdString());
        }
    });

    connect(toolsMenu->addAction("Asset Hash && Compression Report (LZ4/Brotli/SHA-256)"), &QAction::triggered, this, [this]() {
        const std::string sample = "PiEngine v2027.1.0f25 Asset Cache Payload - PhysX 5.13.0 - Multi-Backend RHI";
        const std::vector<uint8_t> src(sample.begin(), sample.end());
        std::vector<uint8_t> lz4Out, brOut;
        DataToolkit::CompressLz4(src, lz4Out);
        Phase16Toolkit::CompressBrotli(src, brOut, 5);
        const uint32_t crc = Phase17Toolkit::ComputeCrc32String(sample);
        const uint64_t xxh = DataToolkit::HashString64(sample);
        const std::string sha1 = DataToolkit::Sha1StringHex(sample);
        const std::string sha256 = CryptoToolkit::Sha256StringHex(sample);
        const QString msg = QString("Raw %1B | LZ4 %2B | Brotli %3B | CRC32 0x%4 | XXH64 0x%5")
            .arg(static_cast<qulonglong>(src.size()))
            .arg(static_cast<qulonglong>(lz4Out.size()))
            .arg(static_cast<qulonglong>(brOut.size()))
            .arg(crc, 8, 16, QChar('0'))
            .arg(xxh, 16, 16, QChar('0'));
        Logger::Instance().Info("[DataTools] " + msg.toStdString() + " | SHA1=" + sha1.substr(0, 12) + "... | SHA256=" + sha256.substr(0, 12) + "...");
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Compress Texture Benchmark (BC7 / ETC2 / ASTC 4x4)"), &QAction::triggered, this, [this]() {
        const uint32_t w = 64, h = 64;
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u, 255);
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
                rgba[i + 0] = static_cast<uint8_t>((x * 4) & 0xFF);
                rgba[i + 1] = static_cast<uint8_t>((y * 4) & 0xFF);
                rgba[i + 2] = static_cast<uint8_t>(((x + y) * 2) & 0xFF);
                rgba[i + 3] = 255;
            }
        }
        std::vector<uint8_t> bc7, etc2, astc;
        const bool bOk = TextureCompressToolkit::CompressBc7(rgba.data(), w, h, bc7);
        const bool eOk = TextureCompressToolkit::CompressEtc2Rgb(rgba.data(), w, h, etc2);
        const bool aOk = TextureCompressToolkit::CompressAstc4x4(rgba.data(), w, h, astc);
        size_t dxTexMips = 0;
#ifdef _WIN32
        DirectX::Image dxImg{};
        dxImg.width = w;
        dxImg.height = h;
        dxImg.format = DXGI_FORMAT_R8G8B8A8_UNORM;
        dxImg.rowPitch = w * 4;
        dxImg.slicePitch = w * h * 4;
        dxImg.pixels = rgba.data();
        DirectX::ScratchImage mipChain;
        if (SUCCEEDED(DirectX::GenerateMipMaps(dxImg, DirectX::TEX_FILTER_DEFAULT, 0, mipChain))) {
            dxTexMips = mipChain.GetImageCount();
        }
#endif
        const QString msg = QString("TexCompress 64x64 (%1B) | BC7=%2 (%3B) | ETC2=%4 (%5B) | ASTC4x4=%6 (%7B) | DirectXTex mips=%8 | TurboJPEG=%9B")
            .arg(static_cast<qulonglong>(rgba.size()))
            .arg(bOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(bc7.size()))
            .arg(eOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(etc2.size()))
            .arg(aOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(astc.size()))
            .arg(static_cast<qulonglong>(dxTexMips))
            .arg([&]() {
                std::vector<uint8_t> jpg;
                return JpegCodec::EncodeRgba(rgba.data(), static_cast<int>(w), static_cast<int>(h), 90, jpg)
                    ? static_cast<qulonglong>(jpg.size()) : 0ULL;
            }());
        Logger::Instance().Info("[TexCompress] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Validate Project Manifest (RapidJSON + utfcpp)"), &QAction::triggered, this, [this]() {
        if (currentProjectDir_.empty()) {
            statusBar()->showMessage("No active project open.", 4000);
            return;
        }
        const std::filesystem::path projFile = std::filesystem::path(currentProjectDir_) / "project.piproj";
        QFile f(QString::fromStdString(projFile.string()));
        if (!f.open(QIODevice::ReadOnly)) {
            Logger::Instance().Error("[ManifestCheck] Could not open: " + projFile.string());
            statusBar()->showMessage("project.piproj not found.", 4000);
            return;
        }
        const std::string text = f.readAll().toStdString();
        std::string err, nameVal;
        const bool jsonOk = DataToolkit::ValidateJson(text, err);
        const bool utf8Ok = DataToolkit::IsValidUtf8(text);
        const size_t cps = DataToolkit::Utf8CodepointCount(text);
        DataToolkit::GetJsonStringField(text, "name", nameVal);
        const QString msg = QString("Manifest %1 | UTF-8=%2 (%3 codepoints) | name=\"%4\"")
            .arg(jsonOk ? "VALID JSON" : QString("INVALID (%1)").arg(QString::fromStdString(err)))
            .arg(utf8Ok ? "OK" : "BAD")
            .arg(static_cast<qulonglong>(cps))
            .arg(QString::fromStdString(nameVal));
        Logger::Instance().Info("[ManifestCheck] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Run Runtime Diagnostics (PhysX / Box2D / TLSF)"), &QAction::triggered, this, [this]() {
        Physics2DWorld p2d(0.0f, -9.81f);
        p2d.CreateBoxBody(0.0f, -1.0f, 10.0f, 1.0f, false);
        b2Body* body = p2d.CreateBoxBody(0.0f, 5.0f, 0.5f, 0.5f, true, 1.0f, 0.2f);
        for (int i = 0; i < 30; ++i) p2d.Step(1.0f / 60.0f);
        const auto p = p2d.GetBodyPosition(body);
        p2d.DestroyBody(body);

        TlsfPool pool(64 * 1024);
        void* mem = pool.Allocate(1024);
        const bool tlsfOk = (mem != nullptr);
        pool.Free(mem);

        const QString msg = QString("3D=PhysX 5.13.0 | 2D=Box2D y=%1m | TLSF=%2 | LTC=%3x%3 (mag=%4) | Active Entities=%5")
            .arg(p[1], 0, 'f', 2)
            .arg(tlsfOk ? "OK" : "FAIL")
            .arg(AreaLightLtc::TableSize())
            .arg(AreaLightLtc::SampleMagnitudeGGX(0.8f, 0.5f), 0, 'f', 3)
            .arg(static_cast<int>(scene_.Entities().size()));
        Logger::Instance().Info("[Diagnostics] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Test 2D Geometry && Atlas (libtess2 / Voronoi / Clipper2 / MaxRects)"), &QAction::triggered, this, [this]() {
        const std::vector<std::array<float, 2>> lShape = {
            {0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 2.0f}, {0.0f, 2.0f}
        };
        std::vector<std::array<float, 2>> verts;
        std::vector<uint32_t> indices;
        const bool tessOk = Geometry2DToolkit::TriangulatePolygon(lShape, verts, indices);

        const std::vector<std::array<float, 2>> sites = {{0.2f, 0.2f}, {0.8f, 0.2f}, {0.5f, 0.8f}, {0.3f, 0.6f}};
        std::vector<std::array<float, 4>> edges;
        const size_t edgeCount = Geometry2DToolkit::GenerateVoronoiSiteEdges(sites, 0.0f, 0.0f, 1.0f, 1.0f, edges);

        const std::vector<std::array<double, 2>> sq = {{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}};
        std::vector<std::array<double, 2>> inflated;
        const bool clipOk = Phase16Toolkit::InflatePolygon2D(sq, 2.0, inflated);

        const auto packed = AtlasToolkit::PackRectangles(128, 128, {{64, 64}, {32, 64}, {48, 32}, {16, 16}}, false);
        int packedCount = 0;
        for (const auto& r : packed) if (r.packed) ++packedCount;

        const QString msg = QString("libtess2=%1 (%2 tris) | Voronoi=%3 edges | Clipper2=%4 (%5 pts) | MaxRects=%6/%7")
            .arg(tessOk ? "OK" : "FAIL").arg(static_cast<int>(indices.size() / 3))
            .arg(static_cast<qulonglong>(edgeCount))
            .arg(clipOk ? "OK" : "FAIL").arg(static_cast<qulonglong>(inflated.size()))
            .arg(packedCount).arg(static_cast<int>(packed.size()));
        Logger::Instance().Info("[Geom2D] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Test UI / Net / Audio / Video (Yoga / Asio / libvorbis / libwebm)"), &QAction::triggered, this, [this]() {
        const auto rects = Phase17Toolkit::ComputeFlexRowLayout(400.0f, 100.0f, 10.0f, 10.0f, {1.0f, 2.0f});
        const int asioVal = Phase19Toolkit::RunAsioPostCheck(10);
        const bool vorbisOk = Phase19Toolkit::VerifyVorbisEncoderInit(2, 48000, 0.4f);
        std::vector<uint8_t> webmHdr;
        const bool webmOk = WebmToolkit::CreateMinimalWebmHeader(1280, 720, webmHdr);
        const QString msg = QString("Yoga=%1 rects (w0=%2, w1=%3) | Asio=%4 | libvorbisenc=%5 | libwebm=%6 (%7B)")
            .arg(static_cast<int>(rects.size()))
            .arg(rects.size() >= 1 ? rects[0].width : 0.0f, 0, 'f', 1)
            .arg(rects.size() >= 2 ? rects[1].width : 0.0f, 0, 'f', 1)
            .arg(asioVal == 37 ? "OK" : "FAIL")
            .arg(vorbisOk ? "OK (48kHz stereo)" : "FAIL")
            .arg(webmOk ? "OK" : "FAIL")
            .arg(static_cast<qulonglong>(webmHdr.size()));
        Logger::Instance().Info("[Subsystems] " + msg.toStdString());
        statusBar()->showMessage(msg, 7000);
    });

    connect(toolsMenu->addAction("Capture GPU Frame (RenderDoc)"), &QAction::triggered, this, [this]() {
        if (RenderDocHook::TriggerCapture()) {
            Logger::Instance().Info("[RenderDoc] Triggered live GPU frame capture.");
            statusBar()->showMessage("RenderDoc: GPU frame capture triggered.", 5000);
        } else {
            Logger::Instance().Info("[RenderDoc] Not attached (launch PiEngine.exe under RenderDoc to capture).");
            statusBar()->showMessage("RenderDoc not attached — launch editor under RenderDoc.", 5000);
        }
    });
}

void MainWindow::BuildToolBar() {
    QToolBar* tb = addToolBar("Main Toolbar");
    tb->setObjectName("MainToolBar");
    tb->setMovable(false);
    tb->setIconSize(QSize(18, 18));
    tb->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    // Primary Play/Stop toggle button shows large green Material Play icon in Edit mode,
    // and switches to large red Material Stop square icon while playing/paused.
    tb->addAction(playAction_);
    if (QToolButton* playBtn = qobject_cast<QToolButton*>(tb->widgetForAction(playAction_))) {
        playBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        playBtn->setIconSize(QSize(26, 26));
        playBtn->setFixedSize(40, 34);
        playBtn->setStyleSheet("QToolButton { padding: 0px; margin: 0px; border: none; border-radius: 6px; }");
    }
    tb->addAction(pauseAction_);
    if (QToolButton* pauseBtn = qobject_cast<QToolButton*>(tb->widgetForAction(pauseAction_))) {
        pauseBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        pauseBtn->setIconSize(QSize(24, 24));
        pauseBtn->setFixedSize(36, 34);
        pauseBtn->setStyleSheet("QToolButton { padding: 0px; margin: 0px; border: none; border-radius: 6px; }");
    }
    tb->addSeparator();

    gizmoMoveAction_->setIcon(MaterialIcons::Get("open_with", QColor("#dce0e8"), 18));
    gizmoRotateAction_->setIcon(MaterialIcons::Get("rotate_right", QColor("#dce0e8"), 18));
    gizmoScaleAction_->setIcon(MaterialIcons::Get("aspect_ratio", QColor("#dce0e8"), 18));
    tb->addAction(gizmoMoveAction_);
    tb->addAction(gizmoRotateAction_);
    tb->addAction(gizmoScaleAction_);
    for (QAction* a : {gizmoMoveAction_, gizmoRotateAction_, gizmoScaleAction_}) {
        if (QToolButton* btn = qobject_cast<QToolButton*>(tb->widgetForAction(a))) {
            btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
            btn->setFixedSize(32, 30);
        }
    }
    tb->addSeparator();

    toggleSnapAction_ = new QAction(MaterialIcons::Get("straighten", QColor("#dce0e8"), 18), "Snap", this);
    toggleSnapAction_->setCheckable(true);
    toggleSnapAction_->setChecked(false);
    toggleSnapAction_->setToolTip("Toggle Gizmo Snapping (or hold Ctrl while dragging)");
    tb->addAction(toggleSnapAction_);
    if (QToolButton* snapBtn = qobject_cast<QToolButton*>(tb->widgetForAction(toggleSnapAction_))) {
        snapBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        snapBtn->setFixedSize(32, 30);
    }
    snapStepCombo_ = new QComboBox();
    snapStepCombo_->addItem("0.25m", 0.25);
    snapStepCombo_->addItem("0.5m", 0.50);
    snapStepCombo_->addItem("1.0m", 1.00);
    snapStepCombo_->addItem("2.0m", 2.00);
    snapStepCombo_->setCurrentIndex(1);
    snapStepCombo_->setFixedWidth(64);
    tb->addWidget(snapStepCombo_);
    auto applySnap = [this]() {
        if (!viewportWindow_) return;
        GizmoSnapSettings s = viewportWindow_->GetGizmoSnap();
        s.enabled = toggleSnapAction_ && toggleSnapAction_->isChecked();
        s.moveStep = snapStepCombo_ ? static_cast<float>(snapStepCombo_->currentData().toDouble()) : 0.5f;
        viewportWindow_->SetGizmoSnap(s);
    };
    connect(toggleSnapAction_, &QAction::toggled, this, applySnap);
    connect(snapStepCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, applySnap);
    tb->addSeparator();

    camSpeedSpin_ = new QDoubleSpinBox();
    camSpeedSpin_->setRange(0.5, 250.0);
    camSpeedSpin_->setSingleStep(1.0);
    camSpeedSpin_->setDecimals(1);
    camSpeedSpin_->setSuffix(" m/s");
    camSpeedSpin_->setValue(viewportWindow_ ? viewportWindow_->MoveSpeed() : 12.0);
    camSpeedSpin_->setFixedWidth(82);
    camSpeedSpin_->setToolTip("Camera Move Speed (WASD / Arrows / Q-E-Space-C · Shift 3x · RMB Fly-Look · Alt+LMB Orbit · MMB Pan · RMB+Wheel Speed)");
    tb->addWidget(camSpeedSpin_);
    connect(camSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (viewportWindow_) viewportWindow_->SetMoveSpeed(static_cast<float>(v));
    });
    if (viewportWindow_) {
        connect(viewportWindow_, &DX12ViewportWindow::moveSpeedChanged, this, [this](float spd) {
            if (camSpeedSpin_) {
                camSpeedSpin_->blockSignals(true);
                camSpeedSpin_->setValue(spd);
                camSpeedSpin_->blockSignals(false);
            }
        });
    }

    auto* spacer = new QWidget();
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);

    QAction* bpAction = tb->addAction(MaterialIcons::Get("account_tree", QColor("#dce0e8"), 18), "Blueprint");
    bpAction->setToolTip("Open Blueprint Editor");
    connect(bpAction, &QAction::triggered, this, [this]() {
        if (const Entity* sel = scene_.FindEntity(selectedEntityId_); sel &&
            QString::fromStdString(sel->script.scriptPath).endsWith(".piblueprint", Qt::CaseInsensitive)) {
            OpenBlueprintEditor(sel->script.scriptPath);
        } else {
            OpenBlueprintEditor({});
        }
    });
}

void MainWindow::BuildHierarchyDock() {
    hierarchyDock_ = new QDockWidget("Outliner", this);
    hierarchyDock_->setObjectName("HierarchyDock");
    hierarchyDock_->setMinimumWidth(240);

    auto* container = new QWidget();
    auto* layout = new QVBoxLayout(container);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    hierarchySearchEdit_ = new QLineEdit();
    hierarchySearchEdit_->setPlaceholderText("Search name or #tag...");
    hierarchySearchEdit_->setClearButtonEnabled(true);
    connect(hierarchySearchEdit_, &QLineEdit::textChanged, this, [this]() { RebuildHierarchy(); });
    layout->addWidget(hierarchySearchEdit_);

    class HierarchyTreeWidget : public QTreeWidget {
    public:
        std::function<void()> onRowsDropped;
        explicit HierarchyTreeWidget(QWidget* parent = nullptr) : QTreeWidget(parent) {}
    protected:
        void dropEvent(QDropEvent* e) override {
            QTreeWidget::dropEvent(e);
            if (onRowsDropped) onRowsDropped();
        }
    };

    auto* hTree = new HierarchyTreeWidget();
    hTree->onRowsDropped = [this]() { SyncHierarchyParentsFromTree(); };
    hierarchyTree_ = hTree;
    hierarchyTree_->setHeaderLabels({"Name", "Type"});
    hierarchyTree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    hierarchyTree_->setAlternatingRowColors(true);
    hierarchyTree_->setRootIsDecorated(true);
    hierarchyTree_->setDragEnabled(true);
    hierarchyTree_->setAcceptDrops(true);
    hierarchyTree_->setDropIndicatorShown(true);
    hierarchyTree_->setDragDropMode(QAbstractItemView::InternalMove);
    hierarchyTree_->setDefaultDropAction(Qt::MoveAction);
    hierarchyTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    hierarchyTree_->header()->setStretchLastSection(false);
    hierarchyTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    hierarchyTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);

    connect(hierarchyTree_, &QTreeWidget::itemSelectionChanged, this, &MainWindow::OnHierarchySelectionChanged);
    connect(hierarchyTree_, &QTreeWidget::itemChanged, this, &MainWindow::OnHierarchyItemChanged);
    connect(hierarchyTree_, &QTreeWidget::customContextMenuRequested, this, &MainWindow::OnHierarchyContextMenu);

    auto* treeDeleteShortcut = new QShortcut(QKeySequence(Qt::Key_Delete), hierarchyTree_);
    treeDeleteShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(treeDeleteShortcut, &QShortcut::activated, this, &MainWindow::OnDeleteSelected);

    auto* treeFocusShortcut = new QShortcut(QKeySequence(Qt::Key_F), hierarchyTree_);
    treeFocusShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(treeFocusShortcut, &QShortcut::activated, this, &MainWindow::OnFocusSelected);

    layout->addWidget(hierarchyTree_, 1);

    hierarchyDock_->setWidget(container);
    addDockWidget(Qt::RightDockWidgetArea, hierarchyDock_);
}

void MainWindow::BuildInspectorDock() {
    inspectorDock_ = new QDockWidget("Details", this);
    inspectorDock_->setObjectName("InspectorDock");
    inspectorDock_->setMinimumWidth(360);

    auto* tabs = new QTabWidget();

    // --- Tab 1: Entity ---
    auto* entityScroll = new QScrollArea();
    entityScroll->setWidgetResizable(true);
    entityInspectorStack_ = new QStackedWidget();

    auto* emptyPage = new QWidget();
    auto* emptyLayout = new QVBoxLayout(emptyPage);
    emptyLayout->setContentsMargins(12, 16, 12, 12);
    auto* hintLabel = new QLabel("Select an entity in the Hierarchy or click one in the viewport.");
    hintLabel->setWordWrap(true);
    hintLabel->setStyleSheet("color: #9aa3b2;");
    emptyLayout->addWidget(hintLabel);
    emptyLayout->addStretch(1);
    entityInspectorStack_->addWidget(emptyPage);

    auto* detailPage = new QWidget();
    auto* detailLayout = new QVBoxLayout(detailPage);
    detailLayout->setContentsMargins(8, 8, 8, 8);
    detailLayout->setSpacing(8);

    // Identity
    auto* identityGroup = new QGroupBox("Entity");
    auto* identityForm = new QFormLayout(identityGroup);
    entityNameEdit_ = new QLineEdit();
    entityTagEdit_ = new QLineEdit();
    entityTagEdit_->setPlaceholderText("e.g. Player, Enemy, Prop");
    auto* parentRow = new QHBoxLayout();
    parentRow->setContentsMargins(0, 0, 0, 0);
    parentRow->setSpacing(4);
    entityParentCombo_ = new QComboBox();
    entityParentCombo_->setToolTip("Assign parent entity (this entity becomes its child)");
    auto* addChildQuickBtn = new QPushButton("+ Child");
    addChildQuickBtn->setIcon(MaterialIcons::Get("subdirectory_arrow_right", QColor("#e4e7ec"), 14));
    addChildQuickBtn->setIconSize(QSize(14, 14));
    addChildQuickBtn->setFixedHeight(24);
    addChildQuickBtn->setToolTip("Create a new child entity under this entity");
    parentRow->addWidget(entityParentCombo_, 1);
    parentRow->addWidget(addChildQuickBtn);
    connect(addChildQuickBtn, &QPushButton::clicked, this, [this]() {
        if (simState_ != SimulationState::Edit || selectedEntityId_ == 0) return;
        PushUndoSnapshot("Add Child");
        const uint32_t parentId = selectedEntityId_;
        Entity& ch = scene_.CreateEntity("Child", PrimitiveType::Empty);
        scene_.SetParent(ch.id, parentId);
        ch.transform.position = {0.0f, 0.0f, 0.0f};
        MarkDirty(true);
        RebuildHierarchy();
        SelectEntity(ch.id, true);
    });
    connect(entityParentCombo_, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (updatingUi_ || simState_ != SimulationState::Edit || selectedEntityId_ == 0 || idx < 0) return;
        const uint32_t newParentId = entityParentCombo_->itemData(idx).toUInt();
        Entity* sel = scene_.FindEntity(selectedEntityId_);
        if (!sel || sel->parentId == newParentId) return;
        PushUndoSnapshot("Reparent Entity");
        if (scene_.SetParent(sel->id, newParentId)) {
            MarkDirty(true);
            RebuildHierarchy();
            RefreshInspector();
        }
    });
    entityVisibleCheck_ = new QCheckBox("Visible");
    entityPrimitiveCombo_ = new QComboBox();
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Cube");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Sphere");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Pyramid");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Plane");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 14), "Custom Mesh");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Capsule");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 14), "Cylinder");
    entityPrimitiveCombo_->addItem(MaterialIcons::Get("folder", QColor("#9ca3af"), 14), "Empty");
    entityModelPathLabel_ = new QLabel("Model");
    entityModelPathEdit_ = new QLineEdit();
    entityModelPathEdit_->setReadOnly(true);
    identityForm->addRow("Name", entityNameEdit_);
    identityForm->addRow("Tag", entityTagEdit_);
    identityForm->addRow("Parent", parentRow);
    identityForm->addRow("State", entityVisibleCheck_);
    identityForm->addRow("Mesh", entityPrimitiveCombo_);
    identityForm->addRow(entityModelPathLabel_, entityModelPathEdit_);
    detailLayout->addWidget(identityGroup);

    connect(entityNameEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnEntityNameEdited);
    connect(entityTagEdit_, &QLineEdit::editingFinished, this, [this]() {
        if (updatingUi_) return;
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            const std::string t = entityTagEdit_->text().trimmed().toStdString();
            if (t != e->tag) {
                e->tag = t;
                if (simState_ == SimulationState::Edit) MarkDirty(true);
                RebuildHierarchy();
            }
        }
    });
    connect(entityVisibleCheck_, &QCheckBox::toggled, this, &MainWindow::OnEntityVisibleToggled);
    connect(entityPrimitiveCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, &MainWindow::OnEntityPrimitiveChanged);

    // Transform
    auto* transformGroup = new QGroupBox("Transform");
    auto* transformForm = new QFormLayout(transformGroup);
    auto transformCb = [this]() { OnTransformChanged(); };
    transformForm->addRow("Position", MakeVec3Row(posSpins_, -1000.0, 1000.0, 0.1, transformCb));
    transformForm->addRow("Rotation", MakeVec3Row(rotSpins_, -3600.0, 3600.0, 1.0, transformCb));
    transformForm->addRow("Scale", MakeVec3Row(scaleSpins_, 0.01, 100.0, 0.1, transformCb));
    detailLayout->addWidget(transformGroup);

    // Material
    auto* materialGroup = new QGroupBox("Material");
    auto* matForm = new QFormLayout(materialGroup);

    auto* matAssetRow = new QWidget();
    auto* matAssetHl = new QHBoxLayout(matAssetRow);
    matAssetHl->setContentsMargins(0, 0, 0, 0);
    matAssetHl->setSpacing(4);
    matAssetPathEdit_ = new QLineEdit();
    matAssetPathEdit_->setPlaceholderText(".pimat asset");
    matAssetLoadBtn_ = new QPushButton("Load");
    matAssetSaveBtn_ = new QPushButton("Save");
    matAssetHl->addWidget(matAssetPathEdit_, 1);
    matAssetHl->addWidget(matAssetLoadBtn_);
    matAssetHl->addWidget(matAssetSaveBtn_);
    matForm->addRow("Asset", matAssetRow);

    connect(matAssetLoadBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const QString startDir = currentProjectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(currentProjectDir_)).filePath("Materials");
        const QString path = QFileDialog::getOpenFileName(this, "Load Material Asset", startDir, "Pi Material (*.pimat)");
        if (path.isEmpty()) return;
        PushUndoSnapshot();
        std::string err;
        if (!MaterialAsset::ApplyToEntity(*e, QDir::cleanPath(path).toStdString(), err)) {
            QMessageBox::warning(this, "Load Material", QString::fromStdString(err));
            return;
        }
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RefreshInspector();
    });
    connect(matAssetSaveBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        QString startDir = currentProjectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(currentProjectDir_)).filePath("Materials");
        QDir().mkpath(startDir);
        QString defPath = QDir(startDir).filePath(QString::fromStdString(e->name) + ".pimat");
        QString path = QFileDialog::getSaveFileName(this, "Save Material Asset", defPath, "Pi Material (*.pimat)");
        if (path.isEmpty()) return;
        if (!path.endsWith(".pimat", Qt::CaseInsensitive)) path += ".pimat";
        std::string err;
        if (!MaterialAsset::SaveToFile(e->material, QDir::cleanPath(path).toStdString(), err)) {
            QMessageBox::warning(this, "Save Material", QString::fromStdString(err));
            return;
        }
        e->material.materialAssetPath = QDir::cleanPath(path).toStdString();
        if (filePanel_) filePanel_->Refresh();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RefreshInspector();
    });

    auto* matPreviewRow = new QWidget();
    auto* matPreviewLayout = new QHBoxLayout(matPreviewRow);
    matPreviewLayout->setContentsMargins(0, 0, 0, 0);
    matPreviewLayout->setSpacing(10);
    materialPreview_ = new MaterialPreviewWidget();
    materialPreview_->setFixedSize(112, 112);
    auto* openMatViewerBtn = new QPushButton(MaterialIcons::Get("visibility", QColor("#eef0f3"), 16), " Open Material Viewer");
    openMatViewerBtn->setMinimumHeight(30);
    connect(openMatViewerBtn, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        MaterialViewerDialog dlg(e->material, QString::fromStdString(currentProjectDir_), QString::fromStdString(e->material.materialAssetPath), this);
        connect(&dlg, &MaterialViewerDialog::materialChanged, this, [this, id = e->id](const MaterialComponent& updated) {
            if (Entity* cur = scene_.FindEntity(id)) {
                cur->material = updated;
                if (materialPreview_) materialPreview_->SetMaterial(cur->material, QString::fromStdString(currentProjectDir_));
            }
        });
        const MaterialComponent prev = e->material;
        if (dlg.exec() == QDialog::Accepted && dlg.ApplyRequested()) {
            PushUndoSnapshot();
            e->material = dlg.ResultMaterial();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
        } else {
            e->material = prev;
            if (materialPreview_) materialPreview_->SetMaterial(prev, QString::fromStdString(currentProjectDir_));
        }
    });
    auto* matPreviewMeta = new QVBoxLayout();
    matPreviewMeta->setSpacing(6);
    auto* matHint = new QLabel("Drag sphere to orbit light.\nLive GGX PBR + ACES preview.");
    matHint->setStyleSheet("color: #8a92a0; font-size: 11px;");
    matPreviewMeta->addWidget(openMatViewerBtn);
    matPreviewMeta->addWidget(matHint);
    matPreviewMeta->addStretch(1);
    matPreviewLayout->addWidget(materialPreview_);
    matPreviewLayout->addLayout(matPreviewMeta, 1);
    matForm->addRow("Preview", matPreviewRow);

    baseColorBtn_ = new QPushButton();
    baseColorBtn_->setFixedHeight(24);
    connect(baseColorBtn_, &QPushButton::clicked, this, &MainWindow::OnMaterialColorClicked);
    matForm->addRow("Base Color", baseColorBtn_);

    auto* texRow = new QWidget();
    auto* texLayout = new QHBoxLayout(texRow);
    texLayout->setContentsMargins(0, 0, 0, 0);
    texLayout->setSpacing(4);
    texturePathEdit_ = new QLineEdit();
    textureBrowseBtn_ = new QPushButton("PNG...");
    textureClearBtn_ = new QPushButton("Clear");
    texLayout->addWidget(texturePathEdit_, 1);
    texLayout->addWidget(textureBrowseBtn_);
    texLayout->addWidget(textureClearBtn_);
    matForm->addRow("Texture", texRow);

    connect(texturePathEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnTexturePathEdited);
    connect(textureBrowseBtn_, &QPushButton::clicked, this, &MainWindow::OnBrowseTexture);
    connect(textureClearBtn_, &QPushButton::clicked, this, &MainWindow::OnClearTexture);

    auto makeFactorRow = [](QSlider*& slider, QDoubleSpinBox*& spin, double minVal) {
        auto* row = new QWidget();
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(6);
        slider = new QSlider(Qt::Horizontal);
        slider->setRange(static_cast<int>(minVal * 100.0), 100);
        spin = MakeSpin(minVal, 1.0, 0.02, 2);
        spin->setFixedWidth(56);
        hl->addWidget(slider, 1);
        hl->addWidget(spin);
        return row;
    };

    matForm->addRow("Roughness", makeFactorRow(roughnessSlider_, roughnessSpin_, 0.04));
    matForm->addRow("Metallic", makeFactorRow(metallicSlider_, metallicSpin_, 0.0));

    auto makeMapRow = [this](QLineEdit*& edit) {
        auto* row = new QWidget();
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(4);
        edit = new QLineEdit();
        auto* btn = new QPushButton("PNG...");
        connect(edit, &QLineEdit::editingFinished, this, &MainWindow::OnMaterialExtendedChanged);
        connect(btn, &QPushButton::clicked, this, [this, edit]() {
            const QString p = QFileDialog::getOpenFileName(this, "Select PNG Map", QString(), "PNG Image (*.png)");
            if (!p.isEmpty()) { edit->setText(p); OnMaterialExtendedChanged(); }
        });
        hl->addWidget(edit, 1);
        hl->addWidget(btn);
        return row;
    };

    matForm->addRow("Normal Map", makeMapRow(normalMapEdit_));
    matForm->addRow("Rough Map", makeMapRow(roughMapEdit_));
    matForm->addRow("AO Map", makeMapRow(aoMapEdit_));

    emissiveColorBtn_ = new QPushButton();
    emissiveColorBtn_->setFixedHeight(22);
    emissiveIntSpin_ = MakeSpin(0.0, 20.0, 0.1, 2);
    noiseStrSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    noiseScaleSpin_ = MakeSpin(0.1, 50.0, 0.5, 1);
    sssColorBtn_ = new QPushButton();
    sssColorBtn_->setFixedHeight(22);
    sssStrSpin_ = MakeSpin(0.0, 3.0, 0.05, 2);
    planarReflCheck_ = new QCheckBox("Reflective Plane");
    reflectivitySpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    isWaterCheck_ = new QCheckBox("Animated Water");
    waveSpeedSpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    waveScaleSpin_ = MakeSpin(0.02, 5.0, 0.05, 2);
    waveStrengthSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);

    matForm->addRow("Emissive", emissiveColorBtn_);
    matForm->addRow("Emissive Int", emissiveIntSpin_);
    matForm->addRow("Noise Str", noiseStrSpin_);
    matForm->addRow("Noise Scale", noiseScaleSpin_);
    matForm->addRow("SSS Color", sssColorBtn_);
    matForm->addRow("SSS Strength", sssStrSpin_);
    matForm->addRow("Planar Refl", planarReflCheck_);
    matForm->addRow("Reflectivity", reflectivitySpin_);
    matForm->addRow("Water", isWaterCheck_);
    matForm->addRow("Wave Speed", waveSpeedSpin_);
    matForm->addRow("Wave Scale", waveScaleSpin_);
    matForm->addRow("Wave Strength", waveStrengthSpin_);
    detailLayout->addWidget(materialGroup);

    connect(emissiveColorBtn_, &QPushButton::clicked, this, &MainWindow::OnEmissiveColorClicked);
    connect(sssColorBtn_, &QPushButton::clicked, this, &MainWindow::OnSssColorClicked);
    connect(emissiveIntSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(noiseStrSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(noiseScaleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(sssStrSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(planarReflCheck_, &QCheckBox::toggled, this, &MainWindow::OnMaterialExtendedChanged);
    connect(reflectivitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(isWaterCheck_, &QCheckBox::toggled, this, &MainWindow::OnMaterialExtendedChanged);
    connect(waveSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(waveScaleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);
    connect(waveStrengthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMaterialExtendedChanged);

    connect(roughnessSlider_, &QSlider::valueChanged, this, &MainWindow::OnRoughnessSliderChanged);
    connect(roughnessSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnRoughnessSpinChanged);
    connect(metallicSlider_, &QSlider::valueChanged, this, &MainWindow::OnMetallicSliderChanged);
    connect(metallicSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMetallicSpinChanged);

    // Physics (NVIDIA PhysX 5)
    auto* physicsGroup = new QGroupBox("Physics (NVIDIA PhysX 5)");
    auto* physForm = new QFormLayout(physicsGroup);
    physEnabledCheck_ = new QCheckBox("Enabled");
    physMotionCombo_ = new QComboBox();
    physMotionCombo_->addItems({"Static", "Kinematic", "Dynamic"});
    physMassSpin_ = MakeSpin(0.01, 10000.0, 0.25, 2);
    physFrictionSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    physRestitutionSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    physLinearDampSpin_ = MakeSpin(0.0, 10.0, 0.02, 2);
    physAngularDampSpin_ = MakeSpin(0.0, 10.0, 0.02, 2);
    physShapeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(PhysicsShapeType::Plane); ++i) {
        physShapeCombo_->addItem(PhysicsShapeTypeName(static_cast<PhysicsShapeType>(i)));
    }
    physSensorCheck_ = new QCheckBox("Sensor (Trigger)");
    physGravityFactorSpin_ = MakeSpin(-5.0, 5.0, 0.1, 2);
    physSleepCheck_ = new QCheckBox("Allow Sleeping");
    physBuoyancyCheck_ = new QCheckBox("Buoyancy");
    physBuoyancyYSpin_ = MakeSpin(-100.0, 100.0, 0.1, 2);
    physBuoyancyFactorSpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    physImpulseBtn_ = new QPushButton("Apply Impulse +Y");

    physForm->addRow("Rigid Body", physEnabledCheck_);
    physForm->addRow("Motion", physMotionCombo_);
    physForm->addRow("Shape", physShapeCombo_);
    physForm->addRow("Mass (kg)", physMassSpin_);
    physForm->addRow("Friction", physFrictionSpin_);
    physForm->addRow("Restitution", physRestitutionSpin_);
    physForm->addRow("Linear Damp", physLinearDampSpin_);
    physForm->addRow("Angular Damp", physAngularDampSpin_);
    physForm->addRow("Gravity Scale", physGravityFactorSpin_);
    physForm->addRow("Flags", physSensorCheck_);
    physForm->addRow("Sleep", physSleepCheck_);
    physForm->addRow("Water", physBuoyancyCheck_);
    physForm->addRow("Water Y", physBuoyancyYSpin_);
    physForm->addRow("Buoyancy", physBuoyancyFactorSpin_);
    physForm->addRow(physImpulseBtn_);
    detailLayout->addWidget(physicsGroup);

    connect(physEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physMotionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physShapeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physMassSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physFrictionSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physRestitutionSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physLinearDampSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physAngularDampSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physSensorCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physGravityFactorSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physSleepCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physBuoyancyCheck_, &QCheckBox::toggled, this, &MainWindow::OnPhysicsChanged);
    connect(physBuoyancyYSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physBuoyancyFactorSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnPhysicsChanged);
    connect(physImpulseBtn_, &QPushButton::clicked, this, &MainWindow::OnApplyUpwardImpulse);

    // Vehicle (NVIDIA PhysX 5)
    auto* vehGroup = new QGroupBox("Vehicle (PhysX Wheeled)");
    auto* vehForm = new QFormLayout(vehGroup);
    vehEnabledCheck_ = new QCheckBox("Enabled");
    veh4wdCheck_ = new QCheckBox("4WD");
    vehDriveInputCheck_ = new QCheckBox("Drive w/ SDL3 Input");
    vehWheelRadiusSpin_ = MakeSpin(0.1, 2.0, 0.02, 2);
    vehMaxSteerSpin_ = MakeSpin(5.0, 60.0, 1.0, 1);
    vehTorqueSpin_ = MakeSpin(50.0, 5000.0, 25.0, 0);
    vehBrakeSpin_ = MakeSpin(100.0, 10000.0, 50.0, 0);
    vehWheelFLEdit_ = new QLineEdit();
    vehWheelFREdit_ = new QLineEdit();
    vehWheelRLEdit_ = new QLineEdit();
    vehWheelRREdit_ = new QLineEdit();
    vehForm->addRow("Vehicle", vehEnabledCheck_);
    vehForm->addRow("Drivetrain", veh4wdCheck_);
    vehForm->addRow("Input", vehDriveInputCheck_);
    vehForm->addRow("Wheel R", vehWheelRadiusSpin_);
    vehForm->addRow("Max Steer", vehMaxSteerSpin_);
    vehForm->addRow("Torque", vehTorqueSpin_);
    vehForm->addRow("Brake", vehBrakeSpin_);
    vehForm->addRow("Wheel FL", vehWheelFLEdit_);
    vehForm->addRow("Wheel FR", vehWheelFREdit_);
    vehForm->addRow("Wheel RL", vehWheelRLEdit_);
    vehForm->addRow("Wheel RR", vehWheelRREdit_);
    detailLayout->addWidget(vehGroup);

    connect(vehEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnVehicleChanged);
    connect(veh4wdCheck_, &QCheckBox::toggled, this, &MainWindow::OnVehicleChanged);
    connect(vehDriveInputCheck_, &QCheckBox::toggled, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehMaxSteerSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehTorqueSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehBrakeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnVehicleChanged);
    connect(vehWheelFLEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelFREdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelRLEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);
    connect(vehWheelRREdit_, &QLineEdit::editingFinished, this, &MainWindow::OnVehicleChanged);

    // Character (NVIDIA PhysX 5)
    auto* charGroup = new QGroupBox("Character (PhysX Controller)");
    auto* charForm = new QFormLayout(charGroup);
    charEnabledCheck_ = new QCheckBox("Enabled");
    charDriveInputCheck_ = new QCheckBox("Drive w/ SDL3 Input");
    charRadiusSpin_ = MakeSpin(0.1, 2.0, 0.05, 2);
    charHeightSpin_ = MakeSpin(0.5, 4.0, 0.1, 2);
    charSpeedSpin_ = MakeSpin(0.5, 30.0, 0.5, 1);
    charJumpSpin_ = MakeSpin(0.5, 25.0, 0.5, 1);
    charForm->addRow("Character", charEnabledCheck_);
    charForm->addRow("Input", charDriveInputCheck_);
    charForm->addRow("Radius", charRadiusSpin_);
    charForm->addRow("Height", charHeightSpin_);
    charForm->addRow("Speed", charSpeedSpin_);
    charForm->addRow("Jump", charJumpSpin_);
    detailLayout->addWidget(charGroup);

    connect(charEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnCharacterChanged);
    connect(charDriveInputCheck_, &QCheckBox::toggled, this, &MainWindow::OnCharacterChanged);
    connect(charRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);
    connect(charHeightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);
    connect(charSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);
    connect(charJumpSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCharacterChanged);

    // Soft Body (PhysX Cloth)
    auto* softGroup = new QGroupBox("Soft Body (PhysX Cloth)");
    auto* softForm = new QFormLayout(softGroup);
    softEnabledCheck_ = new QCheckBox("Enabled");
    softWidthSpin_ = MakeSpin(2.0, 16.0, 1.0, 0);
    softHeightSpin_ = MakeSpin(2.0, 16.0, 1.0, 0);
    softSpacingSpin_ = MakeSpin(0.05, 2.0, 0.05, 2);
    softPinCheck_ = new QCheckBox("Pin Top Corners");
    softForm->addRow("Soft Body", softEnabledCheck_);
    softForm->addRow("Grid W", softWidthSpin_);
    softForm->addRow("Grid H", softHeightSpin_);
    softForm->addRow("Spacing", softSpacingSpin_);
    softForm->addRow("Anchor", softPinCheck_);
    detailLayout->addWidget(softGroup);

    connect(softEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnSoftBodyChanged);
    connect(softWidthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSoftBodyChanged);
    connect(softHeightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSoftBodyChanged);
    connect(softSpacingSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSoftBodyChanged);
    connect(softPinCheck_, &QCheckBox::toggled, this, &MainWindow::OnSoftBodyChanged);

    // Constraint (NVIDIA PhysX 5)
    auto* ctGroup = new QGroupBox("Constraint (PhysX)");
    auto* ctForm = new QFormLayout(ctGroup);
    ctEnabledCheck_ = new QCheckBox("Enabled");
    ctTypeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ConstraintType::SixDOF); ++i) {
        ctTypeCombo_->addItem(ConstraintTypeName(static_cast<ConstraintType>(i)));
    }
    ctTargetEdit_ = new QLineEdit();
    ctLimitMinSpin_ = MakeSpin(-360.0, 360.0, 1.0, 1);
    ctLimitMaxSpin_ = MakeSpin(-360.0, 360.0, 1.0, 1);
    auto ctAxisCb = [this]() { OnConstraintChanged(); };
    ctForm->addRow("Constraint", ctEnabledCheck_);
    ctForm->addRow("Type", ctTypeCombo_);
    ctForm->addRow("Target", ctTargetEdit_);
    ctForm->addRow("Axis", MakeVec3Row(ctAxisSpins_, -1.0, 1.0, 0.1, ctAxisCb));
    ctForm->addRow("Limit Min", ctLimitMinSpin_);
    ctForm->addRow("Limit Max", ctLimitMaxSpin_);
    detailLayout->addWidget(ctGroup);

    connect(ctEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnConstraintChanged);
    connect(ctTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnConstraintChanged);
    connect(ctTargetEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnConstraintChanged);
    connect(ctLimitMinSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnConstraintChanged);
    connect(ctLimitMaxSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnConstraintChanged);

    // Camera Component
    auto* camGroup = new QGroupBox("Camera");
    auto* camForm = new QFormLayout(camGroup);
    camEnabledCheck_ = new QCheckBox("Enabled");
    camMainCheck_ = new QCheckBox("Main Camera");
    camModeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(CameraMode::LookAt); ++i) {
        camModeCombo_->addItem(CameraModeName(static_cast<CameraMode>(i)));
    }
    camFovSpin_ = MakeSpin(20.0, 120.0, 1.0, 1);
    camTargetCombo_ = new QComboBox();
    camTargetCombo_->setEditable(true);
    if (camTargetCombo_->lineEdit()) {
        camTargetCombo_->lineEdit()->setPlaceholderText("(None — pick entity to lock)");
    }
    camSmoothSpin_ = MakeSpin(0.1, 30.0, 0.5, 1);
    auto camCb = [this]() { OnCameraComponentChanged(); };
    camForm->addRow("Camera", camEnabledCheck_);
    camForm->addRow("Active", camMainCheck_);
    camForm->addRow("Mode", camModeCombo_);
    camForm->addRow("FOV (deg)", camFovSpin_);
    camForm->addRow("Target", camTargetCombo_);
    camForm->addRow("Offset", MakeVec3Row(camOffsetSpins_, -100.0, 100.0, 0.2, camCb));
    camForm->addRow("Look At", MakeVec3Row(camLookOffsetSpins_, -100.0, 100.0, 0.2, camCb));
    camForm->addRow("Smooth", camSmoothSpin_);
    detailLayout->addWidget(camGroup);

    connect(camEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnCameraComponentChanged);
    connect(camMainCheck_, &QCheckBox::toggled, this, &MainWindow::OnCameraComponentChanged);
    connect(camModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnCameraComponentChanged);
    connect(camFovSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCameraComponentChanged);
    connect(camTargetCombo_, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::OnCameraComponentChanged);
    if (camTargetCombo_->lineEdit()) {
        connect(camTargetCombo_->lineEdit(), &QLineEdit::editingFinished, this, &MainWindow::OnCameraComponentChanged);
    }
    connect(camSmoothSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnCameraComponentChanged);

    // Light Component (Directional / Point / Spot)
    auto* lightCompGroup = new QGroupBox("Light");
    auto* lcForm = new QFormLayout(lightCompGroup);
    lightEnabledCheck_ = new QCheckBox("Enabled");
    lightTypeCombo_ = new QComboBox();
    lightTypeCombo_->addItems({"Directional", "Point", "Spot"});
    lightColorBtn_ = new QPushButton();
    lightColorBtn_->setFixedHeight(22);
    lightIntensitySpin_ = MakeSpin(0.0, 50.0, 0.2, 2);
    lightRangeSpin_ = MakeSpin(0.5, 200.0, 0.5, 1);
    lightSpotAngleSpin_ = MakeSpin(5.0, 85.0, 1.0, 1);
    lightCastShadowsCheck_ = new QCheckBox("Cast Shadows");
    lcForm->addRow("Light", lightEnabledCheck_);
    lcForm->addRow("Type", lightTypeCombo_);
    lcForm->addRow("Color", lightColorBtn_);
    lcForm->addRow("Intensity", lightIntensitySpin_);
    lcForm->addRow("Range", lightRangeSpin_);
    lcForm->addRow("Spot Angle", lightSpotAngleSpin_);
    lcForm->addRow("Shadows", lightCastShadowsCheck_);
    detailLayout->addWidget(lightCompGroup);

    connect(lightEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightComponentChanged);
    connect(lightTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightColorBtn_, &QPushButton::clicked, this, &MainWindow::OnLightColorClicked);
    connect(lightIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightRangeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightSpotAngleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightComponentChanged);
    connect(lightCastShadowsCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightComponentChanged);

    // Audio (miniaudio)
    auto* audioGroup = new QGroupBox("Audio (miniaudio)");
    auto* audioForm = new QFormLayout(audioGroup);
    audioEnabledCheck_ = new QCheckBox("Enabled");
    auto* clipRow = new QWidget();
    auto* clipLayout = new QHBoxLayout(clipRow);
    clipLayout->setContentsMargins(0, 0, 0, 0);
    clipLayout->setSpacing(4);
    audioClipEdit_ = new QLineEdit();
    audioBrowseBtn_ = new QPushButton("Browse...");
    clipLayout->addWidget(audioClipEdit_, 1);
    clipLayout->addWidget(audioBrowseBtn_);

    audioVolumeSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    audioPitchSpin_ = MakeSpin(0.1, 4.0, 0.05, 2);
    audioLoopCheck_ = new QCheckBox("Loop");
    audioPlayOnStartCheck_ = new QCheckBox("Play on Start");
    audioSpatialCheck_ = new QCheckBox("3D Spatial");
    audioMinDistSpin_ = MakeSpin(0.05, 200.0, 0.5, 2);
    audioMaxDistSpin_ = MakeSpin(0.5, 500.0, 1.0, 2);

    auto* audioBtnRow = new QWidget();
    auto* audioBtnLayout = new QHBoxLayout(audioBtnRow);
    audioBtnLayout->setContentsMargins(0, 0, 0, 0);
    audioBtnLayout->setSpacing(4);
    audioPlayBtn_ = new QPushButton("Play Clip");
    audioStopBtn_ = new QPushButton("Stop");
    audioBtnLayout->addWidget(audioPlayBtn_);
    audioBtnLayout->addWidget(audioStopBtn_);

    auto* audioOptsWidget = new QWidget();
    auto* audioOptsLayout = new QVBoxLayout(audioOptsWidget);
    audioOptsLayout->setContentsMargins(0, 0, 0, 0);
    audioOptsLayout->setSpacing(2);
    audioOptsLayout->addWidget(audioLoopCheck_);
    audioOptsLayout->addWidget(audioPlayOnStartCheck_);
    audioOptsLayout->addWidget(audioSpatialCheck_);

    audioForm->addRow("Source", audioEnabledCheck_);
    audioForm->addRow("Clip", clipRow);
    audioForm->addRow("Volume", audioVolumeSpin_);
    audioForm->addRow("Pitch", audioPitchSpin_);
    audioForm->addRow("Options", audioOptsWidget);
    audioForm->addRow("Min Dist", audioMinDistSpin_);
    audioForm->addRow("Max Dist", audioMaxDistSpin_);
    audioForm->addRow(audioBtnRow);
    detailLayout->addWidget(audioGroup);

    connect(audioEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioClipEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnAudioChanged);
    connect(audioBrowseBtn_, &QPushButton::clicked, this, &MainWindow::OnBrowseAudioClip);
    connect(audioVolumeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioPitchSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioLoopCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioPlayOnStartCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioSpatialCheck_, &QCheckBox::toggled, this, &MainWindow::OnAudioChanged);
    connect(audioMinDistSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioMaxDistSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAudioChanged);
    connect(audioPlayBtn_, &QPushButton::clicked, this, &MainWindow::OnPlayEntityAudio);
    connect(audioStopBtn_, &QPushButton::clicked, this, &MainWindow::OnStopEntityAudio);

    // Script (Lua / Muss / Blueprint)
    auto* scriptGroup = new QGroupBox("Script (Lua / Muss / Blueprint)");
    auto* scriptForm = new QFormLayout(scriptGroup);
    scriptEnabledCheck_ = new QCheckBox("Enabled");
    auto* scriptRow = new QWidget();
    auto* scriptRowLayout = new QHBoxLayout(scriptRow);
    scriptRowLayout->setContentsMargins(0, 0, 0, 0);
    scriptRowLayout->setSpacing(4);
    scriptPathEdit_ = new QLineEdit();
    scriptBrowseBtn_ = new QPushButton("Browse...");
    scriptNewBtn_ = new QPushButton("New...");
    scriptEditBtn_ = new QPushButton("Edit");
    scriptRowLayout->addWidget(scriptPathEdit_, 1);
    scriptRowLayout->addWidget(scriptBrowseBtn_);
    scriptRowLayout->addWidget(scriptNewBtn_);
    scriptRowLayout->addWidget(scriptEditBtn_);

    scriptRunOnStartCheck_ = new QCheckBox("Run on Start");
    auto* scriptBtnRow = new QWidget();
    auto* scriptBtnLayout = new QHBoxLayout(scriptBtnRow);
    scriptBtnLayout->setContentsMargins(0, 0, 0, 0);
    scriptBtnLayout->setSpacing(4);
    scriptRunBtn_ = new QPushButton("Run");
    scriptCheckBtn_ = new QPushButton("Check");
    scriptEmitIrBtn_ = new QPushButton("Emit IR");
    scriptBtnLayout->addWidget(scriptRunBtn_);
    scriptBtnLayout->addWidget(scriptCheckBtn_);
    scriptBtnLayout->addWidget(scriptEmitIrBtn_);

    scriptForm->addRow("Script", scriptEnabledCheck_);
    scriptForm->addRow("File", scriptRow);
    scriptForm->addRow("Start", scriptRunOnStartCheck_);
    scriptForm->addRow(scriptBtnRow);
    detailLayout->addWidget(scriptGroup);

    connect(scriptEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnScriptChanged);
    connect(scriptPathEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnScriptChanged);
    connect(scriptBrowseBtn_, &QPushButton::clicked, this, &MainWindow::OnBrowseScript);
    connect(scriptNewBtn_, &QPushButton::clicked, this, [this]() {
        QMenu m(this);
        connect(m.addAction("New Blueprint (.piblueprint)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Blueprint); });
        connect(m.addAction("New Lua Script (.lua)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Lua); });
        connect(m.addAction("New Muss Script (.muss)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Muss); });
        m.exec(QCursor::pos());
    });
    connect(scriptEditBtn_, &QPushButton::clicked, this, &MainWindow::OnEditEntityScript);
    connect(scriptRunOnStartCheck_, &QCheckBox::toggled, this, &MainWindow::OnScriptChanged);
    connect(scriptRunBtn_, &QPushButton::clicked, this, &MainWindow::OnRunEntityScript);
    connect(scriptCheckBtn_, &QPushButton::clicked, this, &MainWindow::OnCheckEntityScript);
    connect(scriptEmitIrBtn_, &QPushButton::clicked, this, &MainWindow::OnEmitMussIr);

    // Parci Particle Engine
    auto* parciGroup = new QGroupBox("Parci Particle Engine");
    auto* parciForm = new QFormLayout(parciGroup);
    parciEnabledCheck_ = new QCheckBox("Enabled");
    parciEditPreviewCheck_ = new QCheckBox("Preview in Edit Mode");
    parciPresetCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ParciPreset::Custom); ++i) {
        parciPresetCombo_->addItem(ParciPresetName(static_cast<ParciPreset>(i)));
    }
    parciEmitShapeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ParciEmitShape::Ring); ++i) {
        parciEmitShapeCombo_->addItem(ParciEmitShapeName(static_cast<ParciEmitShape>(i)));
    }
    parciParticleShapeCombo_ = new QComboBox();
    for (int i = 0; i <= static_cast<int>(ParciParticleShape::StarFlare); ++i) {
        parciParticleShapeCombo_->addItem(ParciParticleShapeName(static_cast<ParciParticleShape>(i)));
    }
    parciRateSpin_ = MakeSpin(0.0, 2000.0, 5.0, 1);
    parciRadiusSpin_ = MakeSpin(0.0, 50.0, 0.05, 2);
    parciSpeedMinSpin_ = MakeSpin(0.0, 80.0, 0.2, 2);
    parciSpeedMaxSpin_ = MakeSpin(0.0, 80.0, 0.2, 2);
    parciSizeStartSpin_ = MakeSpin(0.01, 20.0, 0.05, 2);
    parciSizeEndSpin_ = MakeSpin(0.01, 20.0, 0.05, 2);
    parciGravitySpin_ = MakeSpin(-40.0, 40.0, 0.25, 2);
    parciTurbulenceSpin_ = MakeSpin(0.0, 20.0, 0.1, 2);
    parciBounceSpin_ = MakeSpin(0.0, 0.98, 0.05, 2);
    parciStretchSpin_ = MakeSpin(0.0, 1.0, 0.01, 3);
    parciAdditiveCheck_ = new QCheckBox("Additive (HDR Glow)");
    parciStartColorBtn_ = new QPushButton("Start Color");
    parciEndColorBtn_ = new QPushButton("End Color");
    parciBurstBtn_ = new QPushButton("Burst Now");

    auto* parciColorRow = new QWidget();
    auto* parciColorLayout = new QHBoxLayout(parciColorRow);
    parciColorLayout->setContentsMargins(0, 0, 0, 0);
    parciColorLayout->setSpacing(4);
    parciColorLayout->addWidget(parciStartColorBtn_);
    parciColorLayout->addWidget(parciEndColorBtn_);

    auto* parciPresetRow = new QWidget();
    auto* parciPresetLayout = new QHBoxLayout(parciPresetRow);
    parciPresetLayout->setContentsMargins(0, 0, 0, 0);
    parciPresetLayout->setSpacing(4);
    parciPresetLayout->addWidget(parciPresetCombo_, 1);
    parciPresetLayout->addWidget(parciBurstBtn_);

    parciForm->addRow("Parci", parciEnabledCheck_);
    parciForm->addRow("", parciEditPreviewCheck_);
    parciForm->addRow("Preset", parciPresetRow);
    parciForm->addRow("Emit Shape", parciEmitShapeCombo_);
    parciForm->addRow("Particle", parciParticleShapeCombo_);
    parciForm->addRow("Rate (/s)", parciRateSpin_);
    parciForm->addRow("Radius", parciRadiusSpin_);
    parciForm->addRow("Speed Min", parciSpeedMinSpin_);
    parciForm->addRow("Speed Max", parciSpeedMaxSpin_);
    parciForm->addRow("Size Start", parciSizeStartSpin_);
    parciForm->addRow("Size End", parciSizeEndSpin_);
    parciForm->addRow("Gravity", parciGravitySpin_);
    parciForm->addRow("Turbulence", parciTurbulenceSpin_);
    parciForm->addRow("Bounce", parciBounceSpin_);
    parciForm->addRow("Stretch", parciStretchSpin_);
    parciForm->addRow("Blend", parciAdditiveCheck_);
    parciForm->addRow("Colors", parciColorRow);
    detailLayout->addWidget(parciGroup);

    connect(parciEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnParciChanged);
    connect(parciEditPreviewCheck_, &QCheckBox::toggled, this, &MainWindow::OnParciChanged);
    connect(parciPresetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnParciPresetChanged);
    connect(parciEmitShapeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnParciChanged);
    connect(parciParticleShapeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnParciChanged);
    connect(parciRateSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSpeedMinSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSpeedMaxSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSizeStartSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciSizeEndSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciGravitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciTurbulenceSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciBounceSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciStretchSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnParciChanged);
    connect(parciAdditiveCheck_, &QCheckBox::toggled, this, &MainWindow::OnParciChanged);
    connect(parciBurstBtn_, &QPushButton::clicked, this, &MainWindow::OnParciBurstClicked);
    connect(parciStartColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const auto& c = e->parci.colorStart;
        const QColor init(qBound(0, int(c[0] * 80.0f), 255), qBound(0, int(c[1] * 80.0f), 255), qBound(0, int(c[2] * 80.0f), 255));
        const QColor chosen = QColorDialog::getColor(init, this, "Parci Start Color");
        if (chosen.isValid()) {
            const float hdrGain = e->parci.additive ? 3.2f : 1.0f;
            e->parci.colorStart = {chosen.redF() * hdrGain, chosen.greenF() * hdrGain, chosen.blueF() * hdrGain, c[3]};
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    });
    connect(parciEndColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const auto& c = e->parci.colorEnd;
        const QColor init(qBound(0, int(c[0] * 255.0f), 255), qBound(0, int(c[1] * 255.0f), 255), qBound(0, int(c[2] * 255.0f), 255));
        const QColor chosen = QColorDialog::getColor(init, this, "Parci End Color");
        if (chosen.isValid()) {
            e->parci.colorEnd = {chosen.redF(), chosen.greenF(), chosen.blueF(), c[3]};
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    });

    // Animation (.pianim)
    auto* animGroup = new QGroupBox("Animation (.pianim)");
    auto* animForm = new QFormLayout(animGroup);
    animEnabledCheck_ = new QCheckBox("Enabled");
    auto* animPathRow = new QWidget();
    auto* animPathLayout = new QHBoxLayout(animPathRow);
    animPathLayout->setContentsMargins(0, 0, 0, 0);
    animPathLayout->setSpacing(4);
    animClipPathEdit_ = new QLineEdit();
    animBrowseBtn_ = new QPushButton("...");
    animBrowseBtn_->setFixedWidth(28);
    animOpenTimelineBtn_ = new QPushButton("Timeline");
    animPathLayout->addWidget(animClipPathEdit_, 1);
    animPathLayout->addWidget(animBrowseBtn_);
    animPathLayout->addWidget(animOpenTimelineBtn_);
    animPlayOnStartCheck_ = new QCheckBox("Play on Start");
    animLoopCheck_ = new QCheckBox("Loop");
    animSpeedSpin_ = MakeSpin(0.0, 16.0, 0.1, 2);
    animForm->addRow("State", animEnabledCheck_);
    animForm->addRow("Clip", animPathRow);
    animForm->addRow("Startup", animPlayOnStartCheck_);
    animForm->addRow("Playback", animLoopCheck_);
    animForm->addRow("Speed", animSpeedSpin_);
    detailLayout->addWidget(animGroup);

    auto applyAnim = [this]() {
        if (updatingUi_) return;
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            e->animation.enabled = animEnabledCheck_->isChecked();
            e->animation.clipPath = animClipPathEdit_->text().trimmed().toStdString();
            e->animation.playOnStart = animPlayOnStartCheck_->isChecked();
            e->animation.loop = animLoopCheck_->isChecked();
            e->animation.speed = static_cast<float>(animSpeedSpin_->value());
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    };
    connect(animEnabledCheck_, &QCheckBox::toggled, this, applyAnim);
    connect(animClipPathEdit_, &QLineEdit::editingFinished, this, applyAnim);
    connect(animPlayOnStartCheck_, &QCheckBox::toggled, this, applyAnim);
    connect(animLoopCheck_, &QCheckBox::toggled, this, applyAnim);
    connect(animSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyAnim);
    connect(animBrowseBtn_, &QPushButton::clicked, this, [this]() {
        const QString startDir = currentProjectDir_.empty()
            ? QDir::currentPath()
            : QDir(QString::fromStdString(currentProjectDir_)).filePath("Animations");
        const QString path = QFileDialog::getOpenFileName(this, "Choose Animation Clip", startDir, "Pi Animation (*.pianim)");
        if (!path.isEmpty()) {
            animClipPathEdit_->setText(QDir::cleanPath(path));
            animEnabledCheck_->setChecked(true);
            if (timelineWidget_) timelineWidget_->LoadClipFile(QDir::cleanPath(path).toStdString());
        }
    });
    connect(animOpenTimelineBtn_, &QPushButton::clicked, this, [this]() {
        if (timelineDock_) { timelineDock_->show(); timelineDock_->raise(); }
        if (timelineWidget_) {
            timelineWidget_->SetSceneContext(&scene_, selectedEntityId_);
            const std::string p = animClipPathEdit_->text().trimmed().toStdString();
            if (!p.empty()) timelineWidget_->LoadClipFile(p);
        }
    });

    // Spline Path (Catmull-Rom)
    auto* splineGroup = new QGroupBox("Spline Path");
    auto* splineForm = new QFormLayout(splineGroup);
    splineEnabledCheck_ = new QCheckBox("Enabled");
    splineClosedCheck_ = new QCheckBox("Closed Loop");
    splineFollowCheck_ = new QCheckBox("Follow in Play");
    splineOrientCheck_ = new QCheckBox("Orient to Path");
    splinePingPongCheck_ = new QCheckBox("Ping-Pong");
    splineSpeedSpin_ = MakeSpin(0.0, 100.0, 0.5, 2);
    splinePointsLabel_ = new QLabel("0 points");
    auto* spBtns = new QHBoxLayout();
    auto* spAddPtBtn = new QPushButton("+ Point");
    auto* spLoopBtn = new QPushButton("Sample Loop");
    auto* spClearBtn = new QPushButton("Clear");
    spBtns->addWidget(spAddPtBtn);
    spBtns->addWidget(spLoopBtn);
    spBtns->addWidget(spClearBtn);
    splineForm->addRow("State", splineEnabledCheck_);
    splineForm->addRow("Loop", splineClosedCheck_);
    splineForm->addRow("Follow", splineFollowCheck_);
    splineForm->addRow("Orient", splineOrientCheck_);
    splineForm->addRow("Bounce", splinePingPongCheck_);
    splineForm->addRow("Speed", splineSpeedSpin_);
    splineForm->addRow("Control Pts", splinePointsLabel_);
    splineForm->addRow(spBtns);
    detailLayout->addWidget(splineGroup);

    // Engine-native Game UI Canvas (Scene v16)
    auto* uiGroup = new QGroupBox("UI Canvas (HUD)");
    auto* uiForm = new QFormLayout(uiGroup);
    uiEnabledCheck_ = new QCheckBox("Enabled");
    uiTypeCombo_ = new QComboBox();
    uiTypeCombo_->addItem("Panel", static_cast<int>(UiElementType::Panel));
    uiTypeCombo_->addItem("Label", static_cast<int>(UiElementType::Label));
    uiTypeCombo_->addItem("Progress Bar", static_cast<int>(UiElementType::ProgressBar));
    uiTypeCombo_->addItem("Crosshair", static_cast<int>(UiElementType::Crosshair));
    uiXSpin_ = MakeSpin(0.0, 1.0, 0.01, 3);
    uiYSpin_ = MakeSpin(0.0, 1.0, 0.01, 3);
    uiWSpin_ = MakeSpin(0.001, 1.0, 0.01, 3);
    uiHSpin_ = MakeSpin(0.001, 1.0, 0.005, 3);
    uiTextEdit_ = new QLineEdit();
    uiValueSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    uiFontScaleSpin_ = MakeSpin(0.25, 6.0, 0.1, 2);
    uiShowInEditCheck_ = new QCheckBox("Show in Edit Viewport");
    uiBgColorBtn_ = new QPushButton("BG Color");
    uiAccentColorBtn_ = new QPushButton("Accent Color");
    auto* uiPosRow = new QHBoxLayout();
    uiPosRow->addWidget(uiXSpin_); uiPosRow->addWidget(uiYSpin_);
    auto* uiSizeRow = new QHBoxLayout();
    uiSizeRow->addWidget(uiWSpin_); uiSizeRow->addWidget(uiHSpin_);
    auto* uiColRow = new QHBoxLayout();
    uiColRow->addWidget(uiBgColorBtn_); uiColRow->addWidget(uiAccentColorBtn_);
    uiForm->addRow("State", uiEnabledCheck_);
    uiForm->addRow("Type", uiTypeCombo_);
    uiForm->addRow("Pos (X, Y)", uiPosRow);
    uiForm->addRow("Size (W, H)", uiSizeRow);
    uiForm->addRow("Text", uiTextEdit_);
    uiForm->addRow("Value", uiValueSpin_);
    uiForm->addRow("Font Scale", uiFontScaleSpin_);
    uiForm->addRow("", uiShowInEditCheck_);
    uiForm->addRow("Colors", uiColRow);
    detailLayout->addWidget(uiGroup);

    connect(uiEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnUiElementChanged);
    connect(uiTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiXSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiYSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiWSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiHSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiTextEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnUiElementChanged);
    connect(uiValueSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiFontScaleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnUiElementChanged);
    connect(uiShowInEditCheck_, &QCheckBox::toggled, this, &MainWindow::OnUiElementChanged);
    connect(uiBgColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const QColor cur = QColor::fromRgbF(e->ui.color[0], e->ui.color[1], e->ui.color[2], e->ui.color[3]);
        const QColor picked = QColorDialog::getColor(cur, this, "UI Background Color", QColorDialog::ShowAlphaChannel);
        if (picked.isValid()) {
            e->ui.color = {static_cast<float>(picked.redF()), static_cast<float>(picked.greenF()), static_cast<float>(picked.blueF()), static_cast<float>(picked.alphaF())};
            MarkDirty(true);
            RefreshInspector();
        }
    });
    connect(uiAccentColorBtn_, &QPushButton::clicked, this, [this]() {
        Entity* e = scene_.FindEntity(selectedEntityId_);
        if (!e) return;
        const QColor cur = QColor::fromRgbF(e->ui.accentColor[0], e->ui.accentColor[1], e->ui.accentColor[2], e->ui.accentColor[3]);
        const QColor picked = QColorDialog::getColor(cur, this, "UI Accent Color", QColorDialog::ShowAlphaChannel);
        if (picked.isValid()) {
            e->ui.accentColor = {static_cast<float>(picked.redF()), static_cast<float>(picked.greenF()), static_cast<float>(picked.blueF()), static_cast<float>(picked.alphaF())};
            MarkDirty(true);
            RefreshInspector();
        }
    });

    auto* aiGroup = new QGroupBox("AI & Perception");
    auto* aiForm = new QFormLayout(aiGroup);
    aiEnabledCheck_ = new QCheckBox("Enable AI Agent");
    aiBehaviorCombo_ = new QComboBox();
    aiBehaviorCombo_->addItems({"Idle", "Patrol", "Chase Perceived", "Behavior Tree"});
    aiSightRangeSpin_ = new QDoubleSpinBox(); aiSightRangeSpin_->setRange(0.5, 200.0); aiSightRangeSpin_->setDecimals(1);
    aiSightAngleSpin_ = new QDoubleSpinBox(); aiSightAngleSpin_->setRange(5.0, 180.0); aiSightAngleSpin_->setDecimals(1);
    aiHearingRangeSpin_ = new QDoubleSpinBox(); aiHearingRangeSpin_->setRange(0.0, 200.0); aiHearingRangeSpin_->setDecimals(1);
    aiMoveSpeedSpin_ = new QDoubleSpinBox(); aiMoveSpeedSpin_->setRange(0.0, 50.0); aiMoveSpeedSpin_->setDecimals(1);
    aiStimulusCheck_ = new QCheckBox("Stimulus Source (Perceivable)");
    aiPatrolTargetEdit_ = new QLineEdit(); aiPatrolTargetEdit_->setPlaceholderText("Waypoint entity name");
    aiTeamSpin_ = new QSpinBox(); aiTeamSpin_->setRange(0, 16);
    aiForm->addRow("", aiEnabledCheck_);
    aiForm->addRow("Behavior", aiBehaviorCombo_);
    aiForm->addRow("Sight Range (m)", aiSightRangeSpin_);
    aiForm->addRow("Sight Half-Angle", aiSightAngleSpin_);
    aiForm->addRow("Hearing Range (m)", aiHearingRangeSpin_);
    aiForm->addRow("Move Speed", aiMoveSpeedSpin_);
    aiForm->addRow("", aiStimulusCheck_);
    aiForm->addRow("Patrol Target", aiPatrolTargetEdit_);
    aiForm->addRow("Team ID", aiTeamSpin_);
    detailLayout->addWidget(aiGroup);

    connect(aiEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnAiComponentChanged);
    connect(aiBehaviorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiSightRangeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiSightAngleSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiHearingRangeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiMoveSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);
    connect(aiStimulusCheck_, &QCheckBox::toggled, this, &MainWindow::OnAiComponentChanged);
    connect(aiPatrolTargetEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnAiComponentChanged);
    connect(aiTeamSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnAiComponentChanged);

    auto* spGroup = new QGroupBox("Paper 2D Sprite");
    auto* spForm = new QFormLayout(spGroup);
    spEnabledCheck_ = new QCheckBox("Enable 2D Sprite");
    spTexEdit_ = new QLineEdit(); spTexEdit_->setPlaceholderText("PNG texture / flipbook sheet");
    auto* spTexBrowse = new QPushButton("PNG...");
    auto* spTexRow = new QHBoxLayout(); spTexRow->addWidget(spTexEdit_, 1); spTexRow->addWidget(spTexBrowse);
    spColsSpin_ = new QSpinBox(); spColsSpin_->setRange(1, 64); spColsSpin_->setValue(1);
    spRowsSpin_ = new QSpinBox(); spRowsSpin_->setRange(1, 64); spRowsSpin_->setValue(1);
    spFpsSpin_ = new QDoubleSpinBox(); spFpsSpin_->setRange(0.0, 120.0); spFpsSpin_->setValue(8.0);
    spFrameSpin_ = new QSpinBox(); spFrameSpin_->setRange(0, 4096); spFrameSpin_->setValue(0);
    spWidthSpin_ = new QDoubleSpinBox(); spWidthSpin_->setRange(0.05, 100.0); spWidthSpin_->setValue(2.0);
    spHeightSpin_ = new QDoubleSpinBox(); spHeightSpin_->setRange(0.05, 100.0); spHeightSpin_->setValue(2.0);
    spBillboardCheck_ = new QCheckBox("Billboard (Face Camera)"); spBillboardCheck_->setChecked(true);
    spPlayingCheck_ = new QCheckBox("Play Flipbook"); spPlayingCheck_->setChecked(true);
    spForm->addRow("", spEnabledCheck_);
    spForm->addRow("Texture", spTexRow);
    spForm->addRow("Cols", spColsSpin_);
    spForm->addRow("Rows", spRowsSpin_);
    spForm->addRow("FPS", spFpsSpin_);
    spForm->addRow("Frame", spFrameSpin_);
    spForm->addRow("Width", spWidthSpin_);
    spForm->addRow("Height", spHeightSpin_);
    spForm->addRow("", spBillboardCheck_);
    spForm->addRow("", spPlayingCheck_);
    detailLayout->addWidget(spGroup);

    connect(spEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnSpriteComponentChanged);
    connect(spTexEdit_, &QLineEdit::editingFinished, this, &MainWindow::OnSpriteComponentChanged);
    connect(spTexBrowse, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getOpenFileName(this, "Select Sprite PNG", QString(), "PNG Images (*.png);;All Files (*.*)");
        if (!p.isEmpty()) { spTexEdit_->setText(p); OnSpriteComponentChanged(); }
    });
    connect(spColsSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spRowsSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spFpsSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spFrameSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spWidthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spHeightSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnSpriteComponentChanged);
    connect(spBillboardCheck_, &QCheckBox::toggled, this, &MainWindow::OnSpriteComponentChanged);
    connect(spPlayingCheck_, &QCheckBox::toggled, this, &MainWindow::OnSpriteComponentChanged);

    auto applySpline = [this]() {
        if (updatingUi_) return;
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            e->spline.enabled = splineEnabledCheck_->isChecked();
            e->spline.closedLoop = splineClosedCheck_->isChecked();
            e->spline.followInPlay = splineFollowCheck_->isChecked();
            e->spline.orientToPath = splineOrientCheck_->isChecked();
            e->spline.pingPong = splinePingPongCheck_->isChecked();
            e->spline.speed = static_cast<float>(splineSpeedSpin_->value());
            if (simState_ == SimulationState::Edit) MarkDirty(true);
        }
    };
    connect(splineEnabledCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineClosedCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineFollowCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineOrientCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splinePingPongCheck_, &QCheckBox::toggled, this, applySpline);
    connect(splineSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applySpline);
    connect(spAddPtBtn, &QPushButton::clicked, this, [this]() {
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot("Add Spline Point");
            e->spline.enabled = true;
            e->spline.points.push_back(e->transform.position);
            MarkDirty(true);
            RefreshInspector();
        }
    });
    connect(spLoopBtn, &QPushButton::clicked, this, [this]() {
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot("Create Sample Spline Loop");
            const auto p = e->transform.position;
            e->spline.enabled = true;
            e->spline.closedLoop = true;
            e->spline.followInPlay = true;
            e->spline.orientToPath = true;
            e->spline.points = {
                {p[0] - 8.0f, p[1], p[2] - 8.0f},
                {p[0] + 8.0f, p[1] + 2.0f, p[2] - 8.0f},
                {p[0] + 8.0f, p[1], p[2] + 8.0f},
                {p[0] - 8.0f, p[1] + 2.0f, p[2] + 8.0f}
            };
            MarkDirty(true);
            RefreshInspector();
        }
    });
    connect(spClearBtn, &QPushButton::clicked, this, [this]() {
        if (Entity* e = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot("Clear Spline Points");
            e->spline.points.clear();
            MarkDirty(true);
            RefreshInspector();
        }
    });

    detailLayout->addStretch(1);

    entityInspectorStack_->addWidget(detailPage);
    entityScroll->setWidget(entityInspectorStack_);
    tabs->addTab(entityScroll, "Entity");

    // --- Tab 2: Lighting ---
    auto* lightScroll = new QScrollArea();
    lightScroll->setWidgetResizable(true);
    auto* lightPage = new QWidget();
    auto* lightLayout = new QVBoxLayout(lightPage);
    lightLayout->setContentsMargins(8, 8, 8, 8);
    lightLayout->setSpacing(8);

    auto* presetGroup = new QGroupBox("Atmosphere Presets");
    auto* presetRow = new QHBoxLayout(presetGroup);
    atmospherePresetCombo_ = new QComboBox();
    atmospherePresetCombo_->addItems({"Midday Clear", "Golden Hour", "Sunset", "Blue Hour", "Night Moonlit", "Overcast", "Storm"});
    auto* applyPresetBtn = new QPushButton("Apply");
    presetRow->addWidget(atmospherePresetCombo_, 1);
    presetRow->addWidget(applyPresetBtn);
    lightLayout->addWidget(presetGroup);
    connect(applyPresetBtn, &QPushButton::clicked, this, [this]() {
        ApplyAtmospherePreset(atmospherePresetCombo_->currentIndex());
    });

    auto* todGroup = new QGroupBox("Time of Day & Day/Night Cycle");
    auto* todForm = new QFormLayout(todGroup);
    timeOfDaySpin_ = MakeSpin(0.0, 24.0, 0.25, 2);
    timeOfDaySpin_->setSuffix(" h");
    dayCycleCheck_ = new QCheckBox("Enable Dynamic Cycle in Play Mode");
    dayCycleSpeedSpin_ = MakeSpin(0.0, 12.0, 0.05, 2);
    dayCycleSpeedSpin_->setSuffix(" h/s");
    todForm->addRow("Hour", timeOfDaySpin_);
    todForm->addRow("Cycle", dayCycleCheck_);
    todForm->addRow("Speed", dayCycleSpeedSpin_);
    lightLayout->addWidget(todGroup);
    connect(timeOfDaySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (updatingUi_) return;
        scene_.Lighting().timeOfDayHours = static_cast<float>(v);
        TimeOfDay::ApplyToLighting(scene_.Lighting(), &scene_);
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RefreshLightingControls();
    });
    connect(dayCycleCheck_, &QCheckBox::toggled, this, [this](bool on) {
        if (updatingUi_) return;
        scene_.Lighting().dayCycleEnabled = on;
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(dayCycleSpeedSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (updatingUi_) return;
        scene_.Lighting().dayCycleSpeed = static_cast<float>(v);
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });

    auto* sunGroup = new QGroupBox("Directional Sun & Environment");
    auto* lightForm = new QFormLayout(sunGroup);

    sunAzimuthSpin_ = MakeSpin(-360.0, 360.0, 2.0, 1);
    sunElevationSpin_ = MakeSpin(5.0, 89.0, 2.0, 1);
    sunColorBtn_ = new QPushButton();
    sunColorBtn_->setFixedHeight(24);
    sunIntensitySpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    ambientIntensitySpin_ = MakeSpin(0.0, 3.0, 0.05, 2);
    bgColorBtn_ = new QPushButton();
    bgColorBtn_->setFixedHeight(24);

    lightForm->addRow("Azimuth (deg)", sunAzimuthSpin_);
    lightForm->addRow("Elevation (deg)", sunElevationSpin_);
    lightForm->addRow("Sun Color", sunColorBtn_);
    lightForm->addRow("Sun Intensity", sunIntensitySpin_);
    lightForm->addRow("Ambient", ambientIntensitySpin_);
    lightForm->addRow("Background", bgColorBtn_);
    lightLayout->addWidget(sunGroup);

    auto* postGroup = new QGroupBox("Shadows, Bloom & Tone Mapping");
    auto* postForm = new QFormLayout(postGroup);
    shadowsEnabledCheck_ = new QCheckBox("Soft Shadows (PCF)");
    shadowStrengthSpin_ = MakeSpin(0.0, 1.0, 0.05, 2);
    bloomEnabledCheck_ = new QCheckBox("Emissive Bloom");
    bloomThresholdSpin_ = MakeSpin(0.0, 10.0, 0.1, 2);
    bloomIntensitySpin_ = MakeSpin(0.0, 3.0, 0.05, 2);
    planarReflGlobalCheck_ = new QCheckBox("Planar Reflections");
    acesEnabledCheck_ = new QCheckBox("ACES Filmic");
    exposureSpin_ = MakeSpin(0.1, 5.0, 0.05, 2);

    postForm->addRow("Shadows", shadowsEnabledCheck_);
    postForm->addRow("Shadow Str", shadowStrengthSpin_);
    postForm->addRow("Bloom", bloomEnabledCheck_);
    postForm->addRow("Bloom Thr", bloomThresholdSpin_);
    postForm->addRow("Bloom Int", bloomIntensitySpin_);
    postForm->addRow("Reflections", planarReflGlobalCheck_);
    postForm->addRow("Tone Map", acesEnabledCheck_);
    postForm->addRow("Exposure", exposureSpin_);
    lightLayout->addWidget(postGroup);

    auto* skyGroup = new QGroupBox("Atmosphere & Volumetric Clouds");
    auto* skyForm = new QFormLayout(skyGroup);
    skyEnabledCheck_ = new QCheckBox("Physical Sky (Rayleigh + Mie)");
    cloudsEnabledCheck_ = new QCheckBox("Procedural 3D Clouds");
    cloudCoverageSpin_ = MakeSpin(0.0, 1.0, 0.02, 2);
    cloudDensitySpin_ = MakeSpin(0.05, 2.5, 0.05, 2);
    cloudAltitudeSpin_ = MakeSpin(400.0, 5000.0, 100.0, 0);
    cloudWindSpin_ = MakeSpin(0.0, 80.0, 1.0, 1);
    skyForm->addRow("Sky", skyEnabledCheck_);
    skyForm->addRow("Clouds", cloudsEnabledCheck_);
    skyForm->addRow("Coverage", cloudCoverageSpin_);
    skyForm->addRow("Density", cloudDensitySpin_);
    skyForm->addRow("Altitude (m)", cloudAltitudeSpin_);
    skyForm->addRow("Wind (m/s)", cloudWindSpin_);
    lightLayout->addWidget(skyGroup);

    auto* gradeGroup = new QGroupBox("Color Grading, SSAO & Sun Shafts");
    auto* gradeForm = new QFormLayout(gradeGroup);
    ssaoEnabledCheck_ = new QCheckBox("Enabled");
    ssaoIntensitySpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    ssaoRadiusSpin_ = MakeSpin(0.15, 4.0, 0.05, 2);
    colorSaturationSpin_ = MakeSpin(0.0, 2.5, 0.05, 2);
    colorContrastSpin_ = MakeSpin(0.25, 2.5, 0.05, 2);
    colorTempSpin_ = MakeSpin(-1.0, 1.0, 0.05, 2);
    vignetteSpin_ = MakeSpin(0.0, 1.0, 0.02, 2);
    sunShaftSpin_ = MakeSpin(0.0, 2.0, 0.02, 2);
    gradeForm->addRow("SSAO", ssaoEnabledCheck_);
    gradeForm->addRow("SSAO Int", ssaoIntensitySpin_);
    gradeForm->addRow("SSAO Radius", ssaoRadiusSpin_);
    gradeForm->addRow("Saturation", colorSaturationSpin_);
    gradeForm->addRow("Contrast", colorContrastSpin_);
    gradeForm->addRow("Temperature", colorTempSpin_);
    gradeForm->addRow("Vignette", vignetteSpin_);
    gradeForm->addRow("Sun Shafts", sunShaftSpin_);
    lightLayout->addWidget(gradeGroup);
    lightLayout->addStretch(1);

    connect(ssaoEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(ssaoIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(ssaoRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(colorSaturationSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(colorContrastSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(colorTempSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(vignetteSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunShaftSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);

    connect(skyEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(cloudsEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(cloudCoverageSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(cloudDensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(cloudAltitudeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(cloudWindSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);

    connect(shadowsEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(shadowStrengthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(bloomEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(bloomThresholdSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(bloomIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(planarReflGlobalCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(acesEnabledCheck_, &QCheckBox::toggled, this, &MainWindow::OnLightingChanged);
    connect(exposureSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);

    connect(sunAzimuthSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunElevationSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(ambientIntensitySpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnLightingChanged);
    connect(sunColorBtn_, &QPushButton::clicked, this, &MainWindow::OnSunColorClicked);
    connect(bgColorBtn_, &QPushButton::clicked, this, &MainWindow::OnBackgroundColorClicked);

    lightScroll->setWidget(lightPage);
    tabs->addTab(lightScroll, "Lighting");

    // --- Tab 3: World (NVIDIA PhysX 5 + miniaudio) ---
    auto* worldPage = new QWidget();
    auto* worldLayout = new QVBoxLayout(worldPage);
    worldLayout->setContentsMargins(8, 8, 8, 8);
    worldLayout->setSpacing(8);

    auto* worldPhysGroup = new QGroupBox("Physics (NVIDIA PhysX 5)");
    auto* worldPhysForm = new QFormLayout(worldPhysGroup);
    worldSimStateLabel_ = new QLabel("Edit");
    worldBodiesLabel_ = new QLabel("0");
    worldPhysXExtraLabel_ = new QLabel("0 veh | 0 char | 0 sb | 0 ct | 0 rag");
    worldPhysXExtraLabel_->setWordWrap(true);
    spawnRagdollBtn_ = new QPushButton("Spawn Ragdoll");
    auto gravityCb = [this]() { OnGravityChanged(); };
    worldPhysForm->addRow("State", worldSimStateLabel_);
    worldPhysForm->addRow("Bodies", worldBodiesLabel_);
    worldPhysForm->addRow("Modules", worldPhysXExtraLabel_);
    worldPhysForm->addRow("Gravity", MakeVec3Row(gravitySpins_, -100.0, 100.0, 0.5, gravityCb));
    worldPhysForm->addRow(spawnRagdollBtn_);
    worldLayout->addWidget(worldPhysGroup);
    connect(spawnRagdollBtn_, &QPushButton::clicked, this, &MainWindow::OnSpawnRagdoll);

    auto* worldInputGroup = new QGroupBox("Input (SDL3)");
    auto* worldInputForm = new QFormLayout(worldInputGroup);
    inputStatusLabel_ = new QLabel();
    inputGamepadLabel_ = new QLabel("None");
    inputGamepadLabel_->setWordWrap(true);
    worldInputForm->addRow("Backend", inputStatusLabel_);
    worldInputForm->addRow("Gamepad", inputGamepadLabel_);
    worldLayout->addWidget(worldInputGroup);

    auto* worldAudioGroup = new QGroupBox("Audio (miniaudio 0.11)");
    auto* worldAudioForm = new QFormLayout(worldAudioGroup);
    audioDeviceLabel_ = new QLabel();
    audioDeviceLabel_->setWordWrap(true);
    audioFormatLabel_ = new QLabel();

    auto* masterRow = new QWidget();
    auto* masterLayout = new QHBoxLayout(masterRow);
    masterLayout->setContentsMargins(0, 0, 0, 0);
    masterLayout->setSpacing(6);
    masterVolumeSlider_ = new QSlider(Qt::Horizontal);
    masterVolumeSlider_->setRange(0, 200);
    masterVolumeSpin_ = MakeSpin(0.0, 2.0, 0.05, 2);
    masterVolumeSpin_->setFixedWidth(56);
    masterLayout->addWidget(masterVolumeSlider_, 1);
    masterLayout->addWidget(masterVolumeSpin_);

    auto* worldAudioBtns = new QWidget();
    auto* worldAudioBtnsLayout = new QHBoxLayout(worldAudioBtns);
    worldAudioBtnsLayout->setContentsMargins(0, 0, 0, 0);
    worldAudioBtnsLayout->setSpacing(4);
    testToneBtn_ = new QPushButton("Test Tone (440 Hz)");
    stopAllAudioBtn_ = new QPushButton("Stop All");
    worldAudioBtnsLayout->addWidget(testToneBtn_);
    worldAudioBtnsLayout->addWidget(stopAllAudioBtn_);

    worldAudioForm->addRow("Device", audioDeviceLabel_);
    worldAudioForm->addRow("Format", audioFormatLabel_);
    worldAudioForm->addRow("Master Vol", masterRow);
    worldAudioForm->addRow(worldAudioBtns);
    worldLayout->addWidget(worldAudioGroup);

    auto* worldScriptGroup = new QGroupBox("Scripting (Muss & Lua)");
    auto* worldScriptForm = new QFormLayout(worldScriptGroup);
    mussStatusLabel_ = new QLabel();
    mussStatusLabel_->setWordWrap(true);
    luaStatusLabel_ = new QLabel();
    worldScriptForm->addRow("Muss", mussStatusLabel_);
    worldScriptForm->addRow("Lua", luaStatusLabel_);
    worldLayout->addWidget(worldScriptGroup);

    worldLayout->addStretch(1);

    connect(masterVolumeSlider_, &QSlider::valueChanged, this, &MainWindow::OnMasterVolumeSliderChanged);
    connect(masterVolumeSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &MainWindow::OnMasterVolumeSpinChanged);
    connect(testToneBtn_, &QPushButton::clicked, this, &MainWindow::OnPlayTestTone);
    connect(stopAllAudioBtn_, &QPushButton::clicked, this, &MainWindow::OnStopAllAudio);

    tabs->addTab(worldPage, "World");

    inspectorDock_->setWidget(tabs);
    addDockWidget(Qt::RightDockWidgetArea, inspectorDock_);
    if (hierarchyDock_) {
        splitDockWidget(hierarchyDock_, inspectorDock_, Qt::Vertical);
    }
}

void MainWindow::BuildConsoleDock() {
    consoleDock_ = new QDockWidget("Console", this);
    consoleDock_->setObjectName("ConsoleDock");
    consoleDock_->setMinimumHeight(130);

    auto* container = new QWidget();
    auto* layout = new QVBoxLayout(container);
    layout->setContentsMargins(6, 4, 6, 6);
    layout->setSpacing(4);

    auto* bar = new QHBoxLayout();
    filterInfo_ = new QCheckBox("Info");
    filterWarn_ = new QCheckBox("Warn");
    filterError_ = new QCheckBox("Error");
    filterInfo_->setChecked(true);
    filterWarn_->setChecked(true);
    filterError_->setChecked(true);

    auto* clearBtn = new QPushButton("Clear");
    connect(filterInfo_, &QCheckBox::toggled, this, &MainWindow::OnRebuildConsoleView);
    connect(filterWarn_, &QCheckBox::toggled, this, &MainWindow::OnRebuildConsoleView);
    connect(filterError_, &QCheckBox::toggled, this, &MainWindow::OnRebuildConsoleView);
    connect(clearBtn, &QPushButton::clicked, this, &MainWindow::OnClearConsole);

    bar->addWidget(filterInfo_);
    bar->addWidget(filterWarn_);
    bar->addWidget(filterError_);
    bar->addStretch(1);
    bar->addWidget(clearBtn);
    layout->addLayout(bar);

    consoleOutput_ = new QPlainTextEdit();
    consoleOutput_->setReadOnly(true);
    consoleOutput_->setMaximumBlockCount(1000);
    QFont mono("Consolas");
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    consoleOutput_->setFont(mono);
    layout->addWidget(consoleOutput_, 1);

    auto* replBar = new QHBoxLayout();
    replBar->setSpacing(6);
    auto* replPrompt = new QLabel("Lua >");
    replPrompt->setFont(mono);
    replPrompt->setStyleSheet("QLabel { color: #3975d6; font-weight: 700; }");
    luaReplInput_ = new QLineEdit();
    luaReplInput_->setFont(mono);
    luaReplInput_->setPlaceholderText("Run Lua command (e.g. log(\"hello\"), world_set_time_of_day(23), =1+2)...");
    luaReplInput_->installEventFilter(this);
    auto* replRunBtn = new QPushButton("Run");
    connect(luaReplInput_, &QLineEdit::returnPressed, this, &MainWindow::OnRunLuaReplCommand);
    connect(replRunBtn, &QPushButton::clicked, this, &MainWindow::OnRunLuaReplCommand);
    replBar->addWidget(replPrompt);
    replBar->addWidget(luaReplInput_, 1);
    replBar->addWidget(replRunBtn);
    layout->addLayout(replBar);

    scriptWatcher_ = new QFileSystemWatcher(this);
    connect(scriptWatcher_, &QFileSystemWatcher::fileChanged, this, &MainWindow::OnWatchedScriptChanged);

    consoleDock_->setWidget(container);
    addDockWidget(Qt::BottomDockWidgetArea, consoleDock_);
}

void MainWindow::BuildFilePanelDock() {
    fileDock_ = new QDockWidget("Files", this);
    fileDock_->setObjectName("FilesDock");
    fileDock_->setMinimumHeight(180);

    filePanel_ = new FilePanelWidget(this);
    const QString initialRoot = !currentProjectDir_.empty()
        ? QString::fromStdString(currentProjectDir_)
        : ProjectManager::DefaultProjectsRoot();
    filePanel_->SetRootDirectory(initialRoot);

    connect(filePanel_, &FilePanelWidget::openSceneRequested, this, [this](const QString& path) {
        if (ConfirmDiscardChanges()) OpenScenePath(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::openBlueprintRequested, this, [this](const QString& path) {
        OpenBlueprintEditor(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::openPrefabRequested, this, [this](const QString& path) {
        SpawnPrefabFromPath(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::openAnimationRequested, this, [this](const QString& path) {
        if (timelineDock_) { timelineDock_->show(); timelineDock_->raise(); }
        if (timelineWidget_) {
            timelineWidget_->SetSceneContext(&scene_, selectedEntityId_);
            timelineWidget_->LoadClipFile(path.toStdString());
        }
    });
    connect(filePanel_, &FilePanelWidget::applyMaterialRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            std::string err;
            if (!MaterialAsset::ApplyToEntity(*sel, path.toStdString(), err)) {
                QMessageBox::warning(this, "Apply Material", QString::fromStdString(err));
                return;
            }
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
            Logger::Instance().Info("Applied material '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });
    connect(filePanel_, &FilePanelWidget::previewMaterialRequested, this, [this](const QString& path) {
        MaterialComponent mat;
        std::string err;
        if (!MaterialAsset::LoadFromFileOrPak(mat, path.toStdString(), err)) {
            QMessageBox::warning(this, "Material Viewer", QString::fromStdString(err));
            return;
        }
        MaterialViewerDialog dlg(mat, QString::fromStdString(currentProjectDir_), path, this);
        if (dlg.exec() == QDialog::Accepted && dlg.ApplyRequested()) {
            if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
                PushUndoSnapshot();
                sel->material = dlg.ResultMaterial();
                sel->material.materialAssetPath = QDir::cleanPath(path).toStdString();
                if (simState_ == SimulationState::Edit) MarkDirty(true);
                RefreshInspector();
            }
        }
    });
    connect(filePanel_, &FilePanelWidget::openScriptRequested, this, [this](const QString& path) {
        const std::string p = path.toStdString();
        if (auto it = openScriptEditors_.find(p); it != openScriptEditors_.end() && it->second) {
            if (it->second->isMinimized()) it->second->showNormal();
            it->second->raise();
            it->second->activateWindow();
            return;
        }
        const Entity* sel = scene_.FindEntity(selectedEntityId_);
        auto* editor = new ScriptEditorDialog(&scriptEngine_, sel ? sel->id : 0u, sel ? sel->name : "Entity", p, nullptr);
        openScriptEditors_[p] = editor;
        editor->showMaximized();
    });
    connect(filePanel_, &FilePanelWidget::spawnModelRequested, this, [this](const QString& path) {
        SpawnModelFromPath(path.toStdString());
    });
    connect(filePanel_, &FilePanelWidget::applyTextureRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            sel->material.texturePath = path.toStdString();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
            Logger::Instance().Info("Applied texture '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });
    connect(filePanel_, &FilePanelWidget::attachAudioRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            sel->audio.enabled = true;
            sel->audio.clipPath = path.toStdString();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RefreshInspector();
            Logger::Instance().Info("Attached audio '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });
    connect(filePanel_, &FilePanelWidget::attachScriptOrBlueprintRequested, this, [this](const QString& path) {
        if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            PushUndoSnapshot();
            sel->script.enabled = true;
            sel->script.runOnStart = true;
            sel->script.scriptPath = path.toStdString();
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            RebuildHierarchy();
            RefreshInspector();
            Logger::Instance().Info("Attached '" + path.toStdString() + "' to '" + sel->name + "'.");
        }
    });

    fileDock_->setWidget(filePanel_);
    addDockWidget(Qt::BottomDockWidgetArea, fileDock_);
    if (consoleDock_) {
        tabifyDockWidget(consoleDock_, fileDock_);
        fileDock_->raise();
    }
}

void MainWindow::BuildTimelineDock() {
    timelineDock_ = new QDockWidget("Timeline", this);
    timelineDock_->setObjectName("TimelineDock");
    timelineDock_->setMinimumHeight(180);

    timelineWidget_ = new TimelineWidget(this);
    if (!currentProjectDir_.empty()) {
        timelineWidget_->SetProjectDirectory(currentProjectDir_);
    }
    timelineWidget_->SetSceneContext(&scene_, selectedEntityId_);

    connect(timelineWidget_, &TimelineWidget::sceneModified, this, [this]() {
        RefreshEntityTransformReadout();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(timelineWidget_, &TimelineWidget::clipAssignedToEntity, this, [this](uint32_t entityId, const QString&) {
        if (filePanel_) filePanel_->Refresh();
        if (entityId == selectedEntityId_) RefreshInspector();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });

    timelineDock_->setWidget(timelineWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, timelineDock_);
    if (fileDock_) {
        tabifyDockWidget(fileDock_, timelineDock_);
        fileDock_->raise();
    } else if (consoleDock_) {
        tabifyDockWidget(consoleDock_, timelineDock_);
    }
}

void MainWindow::BuildProfilerDock() {
    profilerDock_ = new QDockWidget("Profiler", this);
    profilerDock_->setObjectName("ProfilerDock");
    profilerDock_->setMinimumHeight(180);

    profilerWidget_ = new ProfilerWidget(this);
    profilerDock_->setWidget(profilerWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, profilerDock_);
    if (timelineDock_) {
        tabifyDockWidget(timelineDock_, profilerDock_);
    } else if (fileDock_) {
        tabifyDockWidget(fileDock_, profilerDock_);
    } else if (consoleDock_) {
        tabifyDockWidget(consoleDock_, profilerDock_);
    }
    if (fileDock_) fileDock_->raise();
}

void MainWindow::BuildHistoryDock() {
    historyDock_ = new QDockWidget("History", this);
    historyDock_->setObjectName("HistoryDock");
    historyDock_->setMinimumHeight(180);

    historyWidget_ = new HistoryWidget(this);
    connect(historyWidget_, &HistoryWidget::undoRequested, this, &MainWindow::OnUndo);
    connect(historyWidget_, &HistoryWidget::redoRequested, this, &MainWindow::OnRedo);
    connect(historyWidget_, &HistoryWidget::clearRequested, this, [this]() {
        undoStack_.clear();
        redoStack_.clear();
        UpdateUndoRedoActions();
        RefreshHistoryView();
    });
    connect(historyWidget_, &HistoryWidget::jumpToUndoIndex, this, [this](int idx) {
        if (simState_ != SimulationState::Edit || idx < 0 || idx >= static_cast<int>(undoStack_.size())) return;
        const int steps = static_cast<int>(undoStack_.size()) - idx;
        for (int i = 0; i < steps; ++i) OnUndo();
    });
    connect(historyWidget_, &HistoryWidget::jumpToRedoIndex, this, [this](int idx) {
        if (simState_ != SimulationState::Edit || idx < 0 || idx >= static_cast<int>(redoStack_.size())) return;
        const int steps = static_cast<int>(redoStack_.size()) - idx;
        for (int i = 0; i < steps; ++i) OnRedo();
    });

    historyDock_->setWidget(historyWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, historyDock_);
    if (profilerDock_) tabifyDockWidget(profilerDock_, historyDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, historyDock_);
    if (fileDock_) fileDock_->raise();
    RefreshHistoryView();
}

void MainWindow::BuildAudioMixerDock() {
    audioMixerDock_ = new QDockWidget("Audio Mixer", this);
    audioMixerDock_->setObjectName("AudioMixerDock");
    audioMixerDock_->setMinimumHeight(180);

    audioMixerWidget_ = new AudioMixerWidget(this);
    connect(audioMixerWidget_, &AudioMixerWidget::MasterVolumeChanged, this, [this](float vol) {
        audioEngine_.SetMasterVolume(vol);
        RefreshWorldControls();
    });
    connect(audioMixerWidget_, &AudioMixerWidget::BusVolumeChanged, this, [this](AudioBus bus, float vol) {
        audioEngine_.SetBusVolume(bus, vol);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::ReverbMixChanged, this, [this](float mix01) {
        audioEngine_.SetReverbMix(mix01);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::LowPassChanged, this, [this](float hz) {
        audioEngine_.SetLowPassHz(hz);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::TestToneRequested, this, &MainWindow::OnPlayTestTone);
    connect(audioMixerWidget_, &AudioMixerWidget::StopAllRequested, this, &MainWindow::OnStopAllAudio);
    connect(audioMixerWidget_, &AudioMixerWidget::PlayEntityRequested, this, [this](uint32_t eid) {
        if (const Entity* e = scene_.FindEntity(eid)) {
            std::string err;
            audioEngine_.PlayEntityClip(*e, err);
        }
    });
    connect(audioMixerWidget_, &AudioMixerWidget::StopEntityRequested, this, [this](uint32_t eid) {
        audioEngine_.StopEntityClip(eid);
    });
    connect(audioMixerWidget_, &AudioMixerWidget::EntityAudioChanged, this, [this](uint32_t eid, float vol, bool loop, bool spatial) {
        if (Entity* e = scene_.FindEntity(eid)) {
            e->audio.volume = vol;
            e->audio.loop = loop;
            e->audio.spatial = spatial;
            if (simState_ == SimulationState::Edit) MarkDirty(true);
            if (eid == selectedEntityId_) RefreshInspector();
        }
    });

    audioMixerDock_->setWidget(audioMixerWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, audioMixerDock_);
    if (historyDock_) tabifyDockWidget(historyDock_, audioMixerDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, audioMixerDock_);
    if (fileDock_) fileDock_->raise();
    RefreshAudioMixer();
}

void MainWindow::BuildSceneStatsDock() {
    sceneStatsDock_ = new QDockWidget("Scene Statistics", this);
    sceneStatsDock_->setObjectName("SceneStatsDock");
    sceneStatsDock_->setMinimumHeight(180);

    sceneStatsWidget_ = new SceneStatsWidget(this);
    connect(sceneStatsWidget_, &SceneStatsWidget::EntitySelected, this, [this](uint32_t eid) {
        SelectEntity(eid, true);
    });
    connect(sceneStatsWidget_, &SceneStatsWidget::RefreshRequested, this, [this]() {
        if (!sceneStatsWidget_) return;
        const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        sceneStatsWidget_->Refresh(scene_, s, physicsWorld_.BodyCount(), ProfilerWidget::QueryProcessRamMB(), true);
    });
    sceneStatsDock_->setWidget(sceneStatsWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, sceneStatsDock_);
    if (audioMixerDock_) tabifyDockWidget(audioMixerDock_, sceneStatsDock_);
    else if (profilerDock_) tabifyDockWidget(profilerDock_, sceneStatsDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, sceneStatsDock_);
    if (fileDock_) fileDock_->raise();
}

void MainWindow::RefreshSceneStats() {
    if (!sceneStatsWidget_) return;
    const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
    sceneStatsWidget_->Refresh(scene_, s, physicsWorld_.BodyCount(), ProfilerWidget::QueryProcessRamMB());
}

void MainWindow::UpdateScalabilityChecks() {
    const int lvl = std::clamp(ConsoleVars::Instance().GetInt("r.scalability", 2), 0, 4);
    for (int i = 0; i < 5; ++i) {
        if (scalabilityActions_[i]) {
            const bool blocked = scalabilityActions_[i]->blockSignals(true);
            scalabilityActions_[i]->setChecked(i == lvl);
            scalabilityActions_[i]->blockSignals(blocked);
        }
    }
    if (vpScalabilityCombo_) {
        const bool blocked = vpScalabilityCombo_->blockSignals(true);
        vpScalabilityCombo_->setCurrentIndex(lvl);
        vpScalabilityCombo_->blockSignals(blocked);
    }
}

void MainWindow::RefreshAudioMixer() {
    if (!audioMixerWidget_) return;
    audioMixerWidget_->RefreshFromScene(scene_, audioEngine_.DeviceInfo(), audioEngine_.MasterVolume(), simState_ == SimulationState::Playing);
}

void MainWindow::OnAddUiElement(UiElementType type) {
    PushUndoSnapshot("Add UI Element");
    std::string label = "UI_" + std::string(UiElementTypeName(type));
    std::replace(label.begin(), label.end(), ' ', '_');
    Entity& e = scene_.CreateEntity(label, PrimitiveType::Empty);
    e.ui.enabled = true;
    e.ui.type = type;
    e.ui.showInEdit = true;
    if (type == UiElementType::Panel) {
        e.ui.x = 0.72f; e.ui.y = 0.04f; e.ui.width = 0.24f; e.ui.height = 0.06f;
        e.ui.text = "HUD PANEL"; e.ui.fontScale = 1.0f;
    } else if (type == UiElementType::Label) {
        e.ui.x = 0.04f; e.ui.y = 0.08f; e.ui.width = 0.20f; e.ui.height = 0.04f;
        e.ui.text = "Score: 0"; e.ui.fontScale = 1.25f;
        e.ui.accentColor = {0.95f, 0.97f, 1.0f, 1.0f};
    } else if (type == UiElementType::ProgressBar) {
        e.ui.x = 0.04f; e.ui.y = 0.90f; e.ui.width = 0.24f; e.ui.height = 0.036f;
        e.ui.text = "HEALTH 100%"; e.ui.value = 0.85f; e.ui.fontScale = 0.85f;
        e.ui.accentColor = {0.16f, 0.72f, 0.45f, 0.95f};
    } else if (type == UiElementType::Crosshair) {
        e.ui.x = 0.50f; e.ui.y = 0.50f; e.ui.width = 0.018f; e.ui.height = 0.003f;
        e.ui.text = ""; e.ui.accentColor = {0.95f, 0.98f, 1.0f, 0.88f};
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnAddSpriteEntity() {
    PushUndoSnapshot("Add 2D Sprite");
    Entity& e = scene_.CreateEntity("Sprite2D", PrimitiveType::Empty);
    e.transform.position = viewportWindow_ ? viewportWindow_->GetCamera().GetTarget() : std::array<float, 3>{0, 1.5f, 0};
    e.sprite.enabled = true;
    e.sprite.width = 2.0f;
    e.sprite.height = 2.0f;
    e.sprite.billboard = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnSpriteComponentChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !spEnabledCheck_) return;
    e->sprite.enabled = spEnabledCheck_->isChecked();
    e->sprite.texturePath = spTexEdit_->text().toStdString();
    e->sprite.cols = std::max(1, spColsSpin_->value());
    e->sprite.rows = std::max(1, spRowsSpin_->value());
    e->sprite.fps = static_cast<float>(spFpsSpin_->value());
    e->sprite.frame = spFrameSpin_->value();
    e->sprite.width = static_cast<float>(spWidthSpin_->value());
    e->sprite.height = static_cast<float>(spHeightSpin_->value());
    e->sprite.billboard = spBillboardCheck_->isChecked();
    e->sprite.playing = spPlayingCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::OnAiComponentChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !aiEnabledCheck_) return;
    e->ai.enabled = aiEnabledCheck_->isChecked();
    e->ai.behaviorMode = static_cast<AiBehaviorMode>(std::clamp(aiBehaviorCombo_->currentIndex(), 0, 3));
    e->ai.sightRange = static_cast<float>(aiSightRangeSpin_->value());
    e->ai.sightHalfAngleDeg = static_cast<float>(aiSightAngleSpin_->value());
    e->ai.hearingRange = static_cast<float>(aiHearingRangeSpin_->value());
    e->ai.moveSpeed = static_cast<float>(aiMoveSpeedSpin_->value());
    e->ai.isStimulusSource = aiStimulusCheck_->isChecked();
    e->ai.patrolTargetName = aiPatrolTargetEdit_->text().toStdString();
    e->ai.teamId = aiTeamSpin_->value();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::PushAiDebugToViewport() {
    if (!viewportWindow_) return;
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    for (const Entity& e : scene_.Entities()) {
        if (!e.ai.enabled) continue;
        const uint32_t tid = aiSystem_.GetPerceivedTarget(e.id);
        if (tid != 0) pairs.emplace_back(e.id, tid);
    }
    std::vector<std::array<float, 4>> rings;
    for (const auto& n : aiSystem_.ActiveNoises()) {
        rings.push_back({n.position[0], n.position[1], n.position[2], n.radius});
    }
    viewportWindow_->SetAiDebugState(pairs, rings);
}

void MainWindow::OnUiElementChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !uiEnabledCheck_) return;
    e->ui.enabled = uiEnabledCheck_->isChecked();
    e->ui.type = static_cast<UiElementType>(std::clamp(uiTypeCombo_->currentData().toInt(), 0, 3));
    e->ui.x = static_cast<float>(uiXSpin_->value());
    e->ui.y = static_cast<float>(uiYSpin_->value());
    e->ui.width = static_cast<float>(uiWSpin_->value());
    e->ui.height = static_cast<float>(uiHSpin_->value());
    e->ui.text = uiTextEdit_->text().toStdString();
    e->ui.value = static_cast<float>(uiValueSpin_->value());
    e->ui.fontScale = static_cast<float>(uiFontScaleSpin_->value());
    e->ui.showInEdit = uiShowInEditCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::OnAddSplineEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot("Add Spline Path");
    Entity& e = scene_.CreateEntity("SplinePath", PrimitiveType::Empty);
    e.transform.position = {0.0f, 3.0f, 0.0f};
    e.spline.enabled = true;
    e.spline.closedLoop = true;
    e.spline.followInPlay = true;
    e.spline.orientToPath = true;
    e.spline.speed = 6.0f;
    e.spline.points = {{-8.0f, 3.0f, -8.0f}, {8.0f, 5.0f, -8.0f}, {8.0f, 3.0f, 8.0f}, {-8.0f, 5.0f, 8.0f}};
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnAddWaterEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot("Add Water Plane");
    Entity& e = scene_.CreateEntity("Water", PrimitiveType::Plane);
    e.transform.position = {0.0f, 0.5f, 0.0f};
    e.transform.scale = {60.0f, 1.0f, 60.0f};
    e.material.baseColor = {0.06f, 0.24f, 0.34f};
    e.material.roughness = 0.06f;
    e.material.metallic = 0.0f;
    e.material.planarReflective = true;
    e.material.reflectivity = 0.88f;
    e.material.isWater = true;
    e.material.waveSpeed = 1.35f;
    e.material.waveScale = 0.45f;
    e.material.waveStrength = 0.35f;
    scene_.Lighting().planarReflectionEnabled = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(e.id, true);
}

void MainWindow::OnBakeNavGrid() {
    NavGridConfig cfg;
    cfg.halfExtent = lastTerrainHalfExtent_;
    cfg.cellSize = 1.5f;
    cfg.maxSlope = 0.65f;
    cfg.agentRadius = 0.65f;
    cfg.heightmapPngPath = lastTerrainHeightmapPath_;
    cfg.minY = 0.0f;
    cfg.maxY = lastTerrainMaxHeight_;
    auto sceneSnap = std::make_shared<Scene>(scene_);
    auto bakedNav = std::make_shared<NavGrid>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    RunAsyncJob("Baking NavGrid",
        [sceneSnap, bakedNav, cfg, okPtr, errPtr]() {
            *okPtr = bakedNav->Bake(*sceneSnap, cfg, *errPtr);
        },
        [this, bakedNav, okPtr, errPtr]() {
            if (!*okPtr) {
                Logger::Instance().Error("NavGrid bake failed: " + *errPtr);
                QMessageBox::warning(this, "NavGrid Bake Failed", QString::fromStdString(*errPtr));
                return;
            }
            navGrid_ = std::move(*bakedNav);
            const auto& st = navGrid_.Stats();
            Logger::Instance().Info("NavGrid baked: " + std::to_string(st.width) + "x" + std::to_string(st.height) +
                " (" + std::to_string(st.walkableCells) + " walkable, " + std::to_string(st.blockedCells) + " blocked).");
        });
}

void MainWindow::BuildFilmRailDock() {
    filmRailDock_ = new QDockWidget("Film / Camera Rail", this);
    filmRailDock_->setObjectName("FilmRailDock");
    filmRailDock_->setMinimumHeight(140);

    filmRailWidget_ = new MovieMakerWidget(&scene_, viewportWindow_, this);
    if (!currentProjectDir_.empty()) {
        filmRailWidget_->SetProjectDirectory(QString::fromStdString(currentProjectDir_));
    }
    connect(filmRailWidget_, &MovieMakerWidget::entitySelectedRequested, this, [this](uint32_t eid) {
        RebuildHierarchy();
        SelectEntity(eid, true);
    });
    connect(filmRailWidget_, &MovieMakerWidget::sceneModified, this, [this]() {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(filmRailWidget_, &MovieMakerWidget::syncBusyChanged, this, [this](bool active, const QString& label) {
        if (active) {
            if (!syncBusyActive_) BeginSyncBusy(label);
            else UpdateSyncBusy(label);
        } else if (syncBusyActive_) {
            EndSyncBusy();
        }
    });

    filmRailDock_->setWidget(filmRailWidget_);
    addDockWidget(Qt::BottomDockWidgetArea, filmRailDock_);
    if (timelineDock_) tabifyDockWidget(timelineDock_, filmRailDock_);
    else if (sceneStatsDock_) tabifyDockWidget(sceneStatsDock_, filmRailDock_);
    else if (consoleDock_) tabifyDockWidget(consoleDock_, filmRailDock_);
    if (fileDock_) fileDock_->raise();
}

void MainWindow::OnOpenMovieRenderQueue() {
    if (!filmRailDock_) return;
    if (filmRailWidget_) {
        filmRailWidget_->SetProjectDirectory(QString::fromStdString(currentProjectDir_));
        filmRailWidget_->SyncFromScene();
    }
    filmRailDock_->show();
    filmRailDock_->raise();
}

void MainWindow::OnRunSelfTest() {
    auto repPtr = std::make_shared<SelfTestReport>();
    RunAsyncJob("Running Self-Test (27 suites)",
        [repPtr]() {
            *repPtr = EngineSelfTest::RunAll();
        },
        [this, repPtr]() {
            const SelfTestReport& rep = *repPtr;
            QString summary = QString("Passed: %1 / %2\n\n").arg(rep.passed).arg(rep.passed + rep.failed);
            for (const auto& c : rep.cases) {
                summary += QString("[%1] %2 — %3\n")
                    .arg(c.passed ? "PASS" : "FAIL")
                    .arg(QString::fromStdString(c.name))
                    .arg(QString::fromStdString(c.detail));
                if (c.passed) Logger::Instance().Info("SelfTest PASS: " + c.name + " (" + c.detail + ")");
                else Logger::Instance().Error("SelfTest FAIL: " + c.name + " (" + c.detail + ")");
            }
            QMessageBox::information(this, "Pi Engine Self-Test", summary);
        });
}

void MainWindow::RunAsyncJob(const QString& taskName, std::function<void()> workerFn, std::function<void()> uiCompleteFn) {
    QPointer<MainWindow> guard(this);
    const std::string taskUtf8 = taskName.toStdString();
    const auto startTp = std::chrono::steady_clock::now();
    asyncTasks_.Submit(taskUtf8, std::move(workerFn), [guard, taskName, startTp, uiCompleteFn = std::move(uiCompleteFn)]() mutable {
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTp).count();
        if (!guard) return;
        QMetaObject::invokeMethod(guard.data(), [guard, taskName, sec, uiCompleteFn = std::move(uiCompleteFn)]() mutable {
            if (!guard) return;
            if (uiCompleteFn) uiCompleteFn();
            if (sec >= 0.4) {
                Logger::Instance().Info(QString("Completed background job '%1' in %2s").arg(taskName).arg(sec, 0, 'f', 2).toStdString());
            }
            guard->OnRefreshBusyUi();
        }, Qt::QueuedConnection);
    });
    OnRefreshBusyUi();
}

void MainWindow::BeginSyncBusy(const QString& taskName) {
    syncBusyActive_ = true;
    syncBusyTask_ = taskName;
    syncBusyStart_ = std::chrono::steady_clock::now();
    OnRefreshBusyUi();
}

void MainWindow::UpdateSyncBusy(const QString& taskName) {
    syncBusyTask_ = taskName;
    OnRefreshBusyUi();
}

void MainWindow::EndSyncBusy() {
    syncBusyActive_ = false;
    syncBusyTask_.clear();
    OnRefreshBusyUi();
}

void MainWindow::OnRefreshBusyUi() {
    const auto now = std::chrono::steady_clock::now();
    if (lastMainHeartbeat_.time_since_epoch().count() > 0) {
        const double stallSec = std::chrono::duration<double>(now - lastMainHeartbeat_).count();
        if (stallSec > 0.65 && !syncBusyActive_) {
            Logger::Instance().Warn(QString("UI thread busy for %1s").arg(stallSec, 0, 'f', 2).toStdString());
        }
    }
    lastMainHeartbeat_ = now;

    if (!statusBusyWidget_ || !statusBusyLabel_) return;
    static const char* kSpinGlyphs[4]{"◐", "◓", "◑", "◒"};
    const AsyncBusySnapshot snap = asyncTasks_.Snapshot();

    uint32_t streamPending = 0, streamDone = 0, streamTotal = 0;
    if (viewportWindow_ && viewportWindow_->IsRendererInitialized()) {
        viewportWindow_->GetAssetStreamingStatus(streamPending, streamDone, streamTotal);
    }
    if (streamPending > 0) {
        if (!assetStreamBusy_) {
            assetStreamBusy_ = true;
            assetStreamBusyStart_ = now;
        }
    } else {
        assetStreamBusy_ = false;
    }

    if (syncBusyActive_) {
        const double elapsed = std::chrono::duration<double>(now - syncBusyStart_).count();
        if (statusBusyDot_) statusBusyDot_->setText(kSpinGlyphs[busySpinStep_ & 3]);
        ++busySpinStep_;
        statusBusyLabel_->setText(QString("Busy for %1s — %2").arg(elapsed, 0, 'f', 1).arg(syncBusyTask_));
        statusBusyWidget_->setVisible(true);
    } else if (snap.busy) {
        if (statusBusyDot_) statusBusyDot_->setText(kSpinGlyphs[busySpinStep_ & 3]);
        ++busySpinStep_;
        QString text = QString("Busy for %1s — %2")
            .arg(snap.elapsedSec, 0, 'f', 1)
            .arg(QString::fromStdString(snap.taskName));
        if (snap.queuedCount > 0) {
            text += QString(" (+%1 queued)").arg(snap.queuedCount);
        }
        if (streamPending > 0) {
            text += QString(" | Streaming Assets (%1/%2)").arg(streamDone).arg(streamTotal);
        }
        statusBusyLabel_->setText(text);
        statusBusyWidget_->setVisible(true);
    } else if (streamPending > 0) {
        const double elapsed = std::chrono::duration<double>(now - assetStreamBusyStart_).count();
        if (statusBusyDot_) statusBusyDot_->setText(kSpinGlyphs[busySpinStep_ & 3]);
        ++busySpinStep_;
        statusBusyLabel_->setText(QString("Busy for %1s — Streaming Assets (%2/%3)")
            .arg(elapsed, 0, 'f', 1)
            .arg(streamDone)
            .arg(streamTotal));
        statusBusyWidget_->setVisible(true);
    } else {
        statusBusyWidget_->setVisible(false);
    }
}

void MainWindow::OnOpenTerrainSculptDialog() {
    if (!terrainSculptDialog_) {
        terrainSculptDialog_ = new TerrainSculptDialog(this);
        connect(terrainSculptDialog_, &TerrainSculptDialog::sculptModeToggled, this, [this](bool active) {
            if (active && assetPlacementDialog_ && assetPlacementDialog_->IsPlacementActive()) {
                assetPlacementDialog_->SetPlacementActive(false);
            }
            if (viewportWindow_) viewportWindow_->SetSculptModeActive(active);
        });
        connect(terrainSculptDialog_, &TerrainSculptDialog::erodeRequested, this, [this](bool hydraulic) {
            const std::string hmPath = !lastTerrainHeightmapPath_.empty()
                ? lastTerrainHeightmapPath_
                : scene_.Lighting().grassHeightmapPath;
            if (hmPath.empty()) {
                if (terrainSculptDialog_) terrainSculptDialog_->SetStatusText("Erosion failed: No active terrain heightmap.");
                return;
            }
            const std::filesystem::path hmFs(hmPath);
            std::string hmBase = hmFs.stem().string();
            const std::string suffix = "_height";
            if (hmBase.size() > suffix.size() && hmBase.compare(hmBase.size() - suffix.size(), suffix.size(), suffix) == 0) {
                hmBase.erase(hmBase.size() - suffix.size());
            }
            Entity* target = nullptr;
            for (Entity& e : scene_.EntitiesMutable()) {
                if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
                    std::filesystem::path(e.meshPath).stem().string() == hmBase) { target = &e; break; }
            }
            if (!target) {
                for (Entity& e : scene_.EntitiesMutable()) {
                    if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
                        std::filesystem::path(e.meshPath).parent_path() == hmFs.parent_path()) { target = &e; break; }
                }
            }
            if (!target || target->meshPath.empty()) {
                if (terrainSculptDialog_) terrainSculptDialog_->SetStatusText("Erosion failed: No procedural terrain entity found.");
                return;
            }
            float waterLevel = 2.5f;
            for (const Entity& e : scene_.Entities()) {
                if (e.material.isWater) { waterLevel = scene_.ComputeWorldTransform(e.id).position[1]; break; }
            }
            TerrainSculptConfig cfg;
            cfg.objPath = target->meshPath;
            cfg.albedoPath = target->material.texturePath;
            cfg.heightmapPath = hmPath;
            cfg.halfExtent = std::max(4.0f, lastTerrainHalfExtent_);
            cfg.minY = scene_.Lighting().grassMinY;
            cfg.maxY = std::max(cfg.minY + 1.0f, lastTerrainMaxHeight_);
            cfg.waterLevel = waterLevel;
            cfg.meshResolution = 96;
            const std::string entName = target->name;
            auto okPtr = std::make_shared<bool>(false);
            auto errPtr = std::make_shared<std::string>();
            RunAsyncJob(hydraulic ? "Hydraulic Erosion" : "Thermal Erosion",
                [cfg, hydraulic, okPtr, errPtr]() {
                    *okPtr = hydraulic
                        ? TerrainSculptor::ApplyHydraulicErosion(cfg, 4000u, 0.35f, 4.0f, 0.3f, 0.3f, 0.02f, 1337u, *errPtr)
                        : TerrainSculptor::ApplyThermalErosion(cfg, 8u, 0.32f, 0.3f, *errPtr);
                },
                [this, cfg, hydraulic, entName, okPtr, errPtr]() {
                    if (!*okPtr) {
                        if (terrainSculptDialog_) terrainSculptDialog_->SetStatusText(QString("Erosion failed: %1").arg(QString::fromStdString(*errPtr)));
                        return;
                    }
                    ModelLoader::ClearCache();
                    if (viewportWindow_) {
                        viewportWindow_->InvalidateMesh(cfg.objPath);
                        if (!cfg.albedoPath.empty()) viewportWindow_->InvalidateTexture(cfg.albedoPath);
                        viewportWindow_->InvalidateTexture(cfg.heightmapPath);
                        viewportWindow_->SetGrassHeightmap(cfg.heightmapPath, cfg.halfExtent, cfg.minY, cfg.maxY);
                        viewportWindow_->RequestRender();
                    }
                    MarkDirty(true);
                    if (terrainSculptDialog_) {
                        terrainSculptDialog_->SetStatusText(QString("Applied %1 erosion to %2")
                            .arg(hydraulic ? "hydraulic" : "thermal", QString::fromStdString(entName)));
                    }
                });
        });
    }
    terrainSculptDialog_->show();
    terrainSculptDialog_->raise();
    terrainSculptDialog_->activateWindow();
}

void MainWindow::OnOpenAssetPlacementDialog() {
    if (!assetPlacementDialog_) {
        assetPlacementDialog_ = new AssetPlacementDialog(this);
        connect(assetPlacementDialog_, &AssetPlacementDialog::placementModeToggled, this, [this](bool active) {
            if (active && terrainSculptDialog_ && terrainSculptDialog_->IsSculptModeActive()) {
                terrainSculptDialog_->close();
            }
            if (viewportWindow_) viewportWindow_->SetPlacementModeActive(active);
        });
    }
    assetPlacementDialog_->show();
    assetPlacementDialog_->raise();
    assetPlacementDialog_->activateWindow();
}

void MainWindow::OnGenerateBuildingDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural Building");
    auto* form = new QFormLayout(&dlg);
    auto* styleCombo = new QComboBox();
    styleCombo->addItem("Alpine Cabin", static_cast<int>(BuildingStyle::AlpineCabin));
    styleCombo->addItem("Watchtower", static_cast<int>(BuildingStyle::Watchtower));
    styleCombo->addItem("Stone Arch", static_cast<int>(BuildingStyle::StoneArch));
    styleCombo->addItem("Modern Warehouse", static_cast<int>(BuildingStyle::ModernWarehouse));
    auto* nameEdit = new QLineEdit("AlpineCabin");
    auto* wSpin = MakeSpin(2.0, 40.0, 0.5, 1); wSpin->setValue(7.0);
    auto* dSpin = MakeSpin(2.0, 40.0, 0.5, 1); dSpin->setValue(6.0);
    auto* hSpin = MakeSpin(2.4, 24.0, 0.5, 1); hSpin->setValue(4.2);
    auto* okBtn = new QPushButton("Generate");
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    form->addRow("Style", styleCombo);
    form->addRow("Name", nameEdit);
    form->addRow("Width (m)", wSpin);
    form->addRow("Depth (m)", dSpin);
    form->addRow("Height (m)", hSpin);
    form->addRow("", okBtn);
    if (dlg.exec() != QDialog::Accepted) return;

    BuildingParams bp;
    bp.name = nameEdit->text().trimmed().isEmpty() ? "Building" : nameEdit->text().trimmed().toStdString();
    bp.style = static_cast<BuildingStyle>(styleCombo->currentData().toInt());
    bp.width = static_cast<float>(wSpin->value());
    bp.depth = static_cast<float>(dSpin->value());
    bp.height = static_cast<float>(hSpin->value());
    const QString outDir = !currentProjectDir_.empty()
        ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
        : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
    auto resPtr = std::make_shared<BuildingResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    RunAsyncJob(QString("Generating %1").arg(QString::fromStdString(bp.name)),
        [bp, outDirStd, resPtr, okPtr, errPtr]() {
            *okPtr = BuildingGenerator::GenerateAndSave(bp, outDirStd, *resPtr, *errPtr);
        },
        [this, bp, resPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "Building Generation Failed", QString::fromStdString(*errPtr));
                return;
            }
            PushUndoSnapshot("Generate Building");
            ModelLoader::ClearCache();
            Entity& be = scene_.CreateEntity(bp.name, PrimitiveType::CustomMesh);
            be.transform.position = viewportWindow_ ? viewportWindow_->GetCamera().GetTarget() : std::array<float, 3>{0, 0, 0};
            be.meshPath = resPtr->meshObjPath;
            be.material.baseColor = {1.0f, 1.0f, 1.0f};
            be.material.texturePath = resPtr->albedoPngPath;
            be.material.roughness = 0.85f;
            be.physics.enabled = true;
            be.physics.motionType = PhysicsMotionType::Static;
            be.physics.shapeType = PhysicsShapeType::TriangleMesh;
            if (viewportWindow_) {
                viewportWindow_->InvalidateMesh(resPtr->meshObjPath);
                viewportWindow_->InvalidateTexture(resPtr->albedoPngPath);
            }
            MarkDirty(true);
            RebuildHierarchy();
            SelectEntity(be.id, true);
        });
}

void MainWindow::OnGenerateSplineMeshDialog() {
    const Entity* sel = scene_.FindEntity(selectedEntityId_);
    if (!sel || sel->spline.points.size() < 2) {
        QMessageBox::information(this, "Spline Required", "Select an entity with a Spline Path (>= 2 points) first.");
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural Spline Mesh");
    auto* form = new QFormLayout(&dlg);
    auto* profCombo = new QComboBox();
    profCombo->addItem("Road (Asphalt + Curbs)", static_cast<int>(SplineMeshProfile::Road));
    profCombo->addItem("Bridge (Timber + Guardrails + Piers)", static_cast<int>(SplineMeshProfile::Bridge));
    profCombo->addItem("Stone Wall (Masonry)", static_cast<int>(SplineMeshProfile::StoneWall));
    profCombo->addItem("Dirt Trail", static_cast<int>(SplineMeshProfile::DirtTrail));
    auto* widthSpin = MakeSpin(0.4, 24.0, 0.5, 2); widthSpin->setValue(5.0);
    auto* thickSpin = MakeSpin(0.15, 4.0, 0.05, 2); thickSpin->setValue(0.45);
    auto* conformCheck = new QCheckBox("Conform to Terrain Heightmap"); conformCheck->setChecked(true);
    auto* okBtn = new QPushButton("Generate");
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    form->addRow("Profile", profCombo);
    form->addRow("Width (m)", widthSpin);
    form->addRow("Thickness (m)", thickSpin);
    form->addRow("", conformCheck);
    form->addRow("", okBtn);
    if (dlg.exec() != QDialog::Accepted) return;

    SplineMeshParams mp;
    mp.name = sel->name + "_Mesh";
    mp.profile = static_cast<SplineMeshProfile>(profCombo->currentData().toInt());
    mp.width = static_cast<float>(widthSpin->value());
    mp.thickness = static_cast<float>(thickSpin->value());
    mp.conformToTerrain = conformCheck->isChecked() && mp.profile != SplineMeshProfile::Bridge;
    mp.heightmapPath = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
    mp.heightmapHalfExtent = std::max(4.0f, lastTerrainHalfExtent_);
    mp.heightMinY = scene_.Lighting().grassMinY;
    mp.heightMaxY = std::max(mp.heightMinY + 1.0f, lastTerrainMaxHeight_);

    const QString outDir = !currentProjectDir_.empty()
        ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
        : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
    auto splineSnap = sel->spline;
    auto resPtr = std::make_shared<SplineMeshResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    RunAsyncJob("Generating Spline Mesh",
        [splineSnap, mp, outDirStd, resPtr, okPtr, errPtr]() {
            *okPtr = SplineMeshGenerator::GenerateAndSave(splineSnap, mp, outDirStd, *resPtr, *errPtr);
        },
        [this, mp, resPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "Spline Mesh Failed", QString::fromStdString(*errPtr));
                return;
            }
            PushUndoSnapshot("Generate Spline Mesh");
            ModelLoader::ClearCache();
            Entity& me = scene_.CreateEntity(mp.name, PrimitiveType::CustomMesh);
            me.transform.position = {0.0f, 0.0f, 0.0f};
            me.meshPath = resPtr->meshObjPath;
            me.material.baseColor = {1.0f, 1.0f, 1.0f};
            me.material.texturePath = resPtr->albedoPngPath;
            me.material.roughness = 0.85f;
            me.physics.enabled = true;
            me.physics.motionType = PhysicsMotionType::Static;
            me.physics.shapeType = PhysicsShapeType::TriangleMesh;
            if (viewportWindow_) {
                viewportWindow_->InvalidateMesh(resPtr->meshObjPath);
                viewportWindow_->InvalidateTexture(resPtr->albedoPngPath);
            }
            MarkDirty(true);
            RebuildHierarchy();
            SelectEntity(me.id, true);
        });
}

std::vector<uint32_t> MainWindow::GetSelectedEntityIds() const {
    std::vector<uint32_t> raw;
    if (hierarchyTree_) {
        for (QTreeWidgetItem* item : hierarchyTree_->selectedItems()) {
            const uint32_t id = item->data(0, Qt::UserRole).toUInt();
            if (id != 0) raw.push_back(id);
        }
    }
    if (raw.empty() && selectedEntityId_ != 0) raw.push_back(selectedEntityId_);
    // Filter out descendants whose ancestor is also selected
    std::vector<uint32_t> top;
    for (uint32_t id : raw) {
        bool hasAnc = false;
        for (uint32_t other : raw) {
            if (other != id && scene_.IsDescendantOf(id, other)) { hasAnc = true; break; }
        }
        if (!hasAnc) top.push_back(id);
    }
    return top;
}

uint32_t MainWindow::GroupEntitiesByIds(const std::vector<uint32_t>& ids, const std::string& groupName) {
    if (ids.empty()) return 0;
    std::array<float, 3> centroid{0.0f, 0.0f, 0.0f};
    size_t validCount = 0;
    for (uint32_t id : ids) {
        if (scene_.FindEntity(id)) {
            const auto wt = scene_.ComputeWorldTransform(id);
            centroid[0] += wt.position[0];
            centroid[1] += wt.position[1];
            centroid[2] += wt.position[2];
            ++validCount;
        }
    }
    if (validCount == 0) return 0;
    centroid[0] /= static_cast<float>(validCount);
    centroid[1] /= static_cast<float>(validCount);
    centroid[2] /= static_cast<float>(validCount);

    PushUndoSnapshot("Group Entities");
    Entity& grp = scene_.CreateEntity(groupName.empty() ? "Group" : groupName, PrimitiveType::Empty);
    grp.transform.position = centroid;
    const uint32_t grpId = grp.id;
    for (uint32_t id : ids) {
        if (Entity* e = scene_.FindEntity(id)) {
            const auto wt = scene_.ComputeWorldTransform(id);
            if (scene_.SetParent(id, grpId)) {
                e->transform.position = {
                    wt.position[0] - centroid[0],
                    wt.position[1] - centroid[1],
                    wt.position[2] - centroid[2]
                };
            }
        }
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(grpId, true);
    return grpId;
}

void MainWindow::OnGroupSelected() {
    if (simState_ != SimulationState::Edit) return;
    const auto ids = GetSelectedEntityIds();
    if (ids.empty()) return;
    GroupEntitiesByIds(ids, "Group");
}

bool MainWindow::SculptActiveTerrain(
    const SculptStroke& stroke,
    uint32_t optionalEntityId,
    std::string& outEntityName,
    std::string& outObjPath,
    std::string& outHmPath,
    std::string& outError) {
    const std::string hmPath = !lastTerrainHeightmapPath_.empty()
        ? lastTerrainHeightmapPath_
        : scene_.Lighting().grassHeightmapPath;
    if (hmPath.empty()) {
        outError = "No heightmap PNG associated with the active terrain.";
        return false;
    }

    const std::filesystem::path hmFs(hmPath);
    std::string hmBase = hmFs.stem().string();
    const std::string suffix = "_height";
    if (hmBase.size() > suffix.size() && hmBase.compare(hmBase.size() - suffix.size(), suffix.size(), suffix) == 0) {
        hmBase.erase(hmBase.size() - suffix.size());
    }
    const std::filesystem::path hmDir = hmFs.parent_path();

    Entity* target = nullptr;
    if (optionalEntityId != 0) {
        target = scene_.FindEntity(optionalEntityId);
    }
    if (!target && !hmBase.empty()) {
        for (Entity& e : scene_.EntitiesMutable()) {
            if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty()) {
                const std::filesystem::path mp(e.meshPath);
                if (mp.stem().string() == hmBase) {
                    target = &e;
                    break;
                }
            }
        }
    }
    if (!target) {
        Entity* sel = scene_.FindEntity(selectedEntityId_);
        if (sel && sel->primitive == PrimitiveType::CustomMesh && !sel->meshPath.empty()) {
            target = sel;
        }
    }
    if (!target) {
        for (Entity& e : scene_.EntitiesMutable()) {
            if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
                (e.name.find("Terrain") != std::string::npos || e.meshPath.find("Terrain") != std::string::npos ||
                 std::filesystem::path(e.meshPath).parent_path() == hmDir)) {
                target = &e;
                break;
            }
        }
    }
    if (!target || target->meshPath.empty()) {
        outError = "No procedural terrain entity found in the scene.";
        return false;
    }

    float waterLevel = 2.5f;
    for (const Entity& e : scene_.Entities()) {
        if (e.material.isWater) {
            waterLevel = scene_.ComputeWorldTransform(e.id).position[1];
            break;
        }
    }

    TerrainSculptConfig cfg;
    cfg.objPath = target->meshPath;
    cfg.albedoPath = target->material.texturePath;
    cfg.heightmapPath = hmPath;
    cfg.halfExtent = std::max(4.0f, lastTerrainHalfExtent_);
    cfg.minY = scene_.Lighting().grassMinY;
    cfg.maxY = std::max(cfg.minY + 1.0f, lastTerrainMaxHeight_);
    cfg.waterLevel = waterLevel;
    cfg.meshResolution = 96;

    if (!TerrainSculptor::ApplyStrokes(cfg, {stroke}, outError)) {
        return false;
    }

    ModelLoader::ClearCache();
    if (viewportWindow_) {
        viewportWindow_->InvalidateMesh(cfg.objPath);
        if (!cfg.albedoPath.empty()) viewportWindow_->InvalidateTexture(cfg.albedoPath);
        viewportWindow_->InvalidateTexture(cfg.heightmapPath);
        viewportWindow_->SetGrassHeightmap(cfg.heightmapPath, cfg.halfExtent, cfg.minY, cfg.maxY);
        viewportWindow_->RequestRender();
    }
    MarkDirty(true);
    outEntityName = target->name;
    outObjPath = cfg.objPath;
    outHmPath = cfg.heightmapPath;
    return true;
}

bool MainWindow::ErodeActiveTerrain(
    bool hydraulic,
    uint32_t iterations,
    float strength,
    std::string& outEntityName,
    std::string& outError) {
    const std::string hmPath = !lastTerrainHeightmapPath_.empty()
        ? lastTerrainHeightmapPath_
        : scene_.Lighting().grassHeightmapPath;
    if (hmPath.empty()) {
        outError = "No heightmap PNG associated with the active terrain.";
        return false;
    }
    const std::filesystem::path hmFs(hmPath);
    std::string hmBase = hmFs.stem().string();
    const std::string suffix = "_height";
    if (hmBase.size() > suffix.size() && hmBase.compare(hmBase.size() - suffix.size(), suffix.size(), suffix) == 0) {
        hmBase.erase(hmBase.size() - suffix.size());
    }
    Entity* target = nullptr;
    for (Entity& e : scene_.EntitiesMutable()) {
        if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
            std::filesystem::path(e.meshPath).stem().string() == hmBase) {
            target = &e;
            break;
        }
    }
    if (!target) {
        for (Entity& e : scene_.EntitiesMutable()) {
            if (e.primitive == PrimitiveType::CustomMesh && !e.meshPath.empty() &&
                std::filesystem::path(e.meshPath).parent_path() == hmFs.parent_path()) {
                target = &e;
                break;
            }
        }
    }
    if (!target || target->meshPath.empty()) {
        outError = "No procedural terrain entity found to erode.";
        return false;
    }
    float waterLevel = 2.5f;
    for (const Entity& e : scene_.Entities()) {
        if (e.material.isWater) {
            waterLevel = scene_.ComputeWorldTransform(e.id).position[1];
            break;
        }
    }
    TerrainSculptConfig cfg;
    cfg.objPath = target->meshPath;
    cfg.albedoPath = target->material.texturePath;
    cfg.heightmapPath = hmPath;
    cfg.halfExtent = std::max(4.0f, lastTerrainHalfExtent_);
    cfg.minY = scene_.Lighting().grassMinY;
    cfg.maxY = std::max(cfg.minY + 1.0f, lastTerrainMaxHeight_);
    cfg.waterLevel = waterLevel;
    cfg.meshResolution = 96;

    const bool ok = hydraulic
        ? TerrainSculptor::ApplyHydraulicErosion(cfg, std::max(200u, iterations), 0.35f, 4.0f,
                                                 std::clamp(strength, 0.05f, 1.0f), 0.3f, 0.02f, 1337u, outError)
        : TerrainSculptor::ApplyThermalErosion(cfg, std::clamp(iterations, 1u, 64u), 0.32f,
                                               std::clamp(strength, 0.05f, 0.5f), outError);
    if (!ok) return false;
    ModelLoader::ClearCache();
    if (viewportWindow_) {
        viewportWindow_->InvalidateMesh(cfg.objPath);
        if (!cfg.albedoPath.empty()) viewportWindow_->InvalidateTexture(cfg.albedoPath);
        viewportWindow_->InvalidateTexture(cfg.heightmapPath);
        viewportWindow_->SetGrassHeightmap(cfg.heightmapPath, cfg.halfExtent, cfg.minY, cfg.maxY);
        viewportWindow_->RequestRender();
    }
    MarkDirty(true);
    outEntityName = target->name;
    return true;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == luaReplInput_ && event && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Up && !replHistory_.isEmpty()) {
            if (replHistoryIdx_ < 0) replHistoryIdx_ = replHistory_.size() - 1;
            else if (replHistoryIdx_ > 0) --replHistoryIdx_;
            luaReplInput_->setText(replHistory_[replHistoryIdx_]);
            return true;
        }
        if (ke->key() == Qt::Key_Down && !replHistory_.isEmpty()) {
            if (replHistoryIdx_ >= 0 && replHistoryIdx_ + 1 < replHistory_.size()) {
                ++replHistoryIdx_;
                luaReplInput_->setText(replHistory_[replHistoryIdx_]);
            } else {
                replHistoryIdx_ = -1;
                luaReplInput_->clear();
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::OnRunLuaReplCommand() {
    if (!luaReplInput_) return;
    const QString raw = luaReplInput_->text().trimmed();
    if (raw.isEmpty()) return;
    if (replHistory_.isEmpty() || replHistory_.last() != raw) {
        replHistory_.push_back(raw);
        if (replHistory_.size() > 100) replHistory_.removeFirst();
    }
    replHistoryIdx_ = -1;
    luaReplInput_->clear();

    Logger::Instance().Info("> " + raw.toStdString());
    std::string consoleResp;
    if (ConsoleVars::Instance().ExecuteCommand(raw.toStdString(), consoleResp)) {
        if (!consoleResp.empty()) Logger::Instance().Info(consoleResp);
        UpdateScalabilityChecks();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return;
    }

    std::string code = raw.toStdString();
    if (!code.empty() && code[0] == '=') {
        code = "log(tostring(" + code.substr(1) + "))";
    }
    std::string err;
    if (!scriptEngine_.IsLuaReady() && !scriptEngine_.InitializeLua(err)) {
        Logger::Instance().Error("Lua VM init failed: " + err);
        return;
    }
    if (!scriptEngine_.ExecuteLuaString(code, err)) {
        Logger::Instance().Error("Lua REPL error: " + err);
    }
    RefreshLightingControls();
    RebuildHierarchy();
    if (viewportWindow_) viewportWindow_->RequestRender();
}

void MainWindow::RefreshScriptWatcher() {
    if (!scriptWatcher_) return;
    const QStringList oldFiles = scriptWatcher_->files();
    if (!oldFiles.isEmpty()) scriptWatcher_->removePaths(oldFiles);
    QStringList toWatch;
    for (const Entity& e : scene_.Entities()) {
        if (e.script.scriptPath.empty()) continue;
        const std::string resolved = scriptEngine_.ResolveScriptPath(e.script.scriptPath);
        const QString p = QFileInfo(QString::fromStdString(resolved)).absoluteFilePath();
        if (QFileInfo::exists(p) && !toWatch.contains(p)) {
            toWatch.append(p);
        }
    }
    if (!toWatch.isEmpty()) {
        scriptWatcher_->addPaths(toWatch);
    }
}

void MainWindow::OnWatchedScriptChanged(const QString& changedPath) {
    const QString absPath = QFileInfo(changedPath).absoluteFilePath();
    // Editors often replace files atomically; re-add after a brief delay.
    QTimer::singleShot(120, this, [this, absPath]() {
        if (scriptWatcher_ && QFileInfo::exists(absPath) && !scriptWatcher_->files().contains(absPath)) {
            scriptWatcher_->addPath(absPath);
        }
    });
    const QString baseName = QFileInfo(absPath).fileName();
    const std::string stdPath = absPath.toStdString();
    const ScriptLanguage lang = ScriptEngine::DetectLanguage(stdPath);
    if (simState_ == SimulationState::Playing) {
        for (const Entity& e : scene_.Entities()) {
            if (!e.script.enabled || e.script.scriptPath.empty()) continue;
            const QString ep = QFileInfo(QString::fromStdString(e.script.scriptPath)).absoluteFilePath();
            if (ep.compare(absPath, Qt::CaseInsensitive) != 0) continue;
            std::string err;
            if (lang == ScriptLanguage::Lua) {
                if (scriptEngine_.AttachAndStartEntityLua(e.id, e.name, stdPath, err)) {
                    Logger::Instance().Info("[Hot-Reload] Reloaded Lua script: " + baseName.toStdString() + " (" + e.name + ")");
                } else {
                    Logger::Instance().Error("[Hot-Reload] Lua error in " + baseName.toStdString() + ": " + err);
                }
            } else if (lang == ScriptLanguage::Blueprint) {
                BlueprintGraph bp;
                if (bp.LoadFromFileOrPak(stdPath, err)) {
                    const BlueprintCompileResult res = bp.CompileToLua();
                    if (res.ok && scriptEngine_.ExecuteLuaString(res.luaCode, err)) {
                        scriptEngine_.CallLuaOnStart();
                        Logger::Instance().Info("[Hot-Reload] Recompiled & reloaded Blueprint: " + baseName.toStdString());
                    } else {
                        Logger::Instance().Error("[Hot-Reload] Blueprint compile error in " + baseName.toStdString() + ": " + err);
                    }
                }
            }
        }
    } else {
        Logger::Instance().Info("[Hot-Reload] Detected external change: " + baseName.toStdString());
    }
}

void MainWindow::SaveCameraBookmark(int slot) {
    if (slot < 0 || slot >= 5 || !viewportWindow_) return;
    const Camera& cam = viewportWindow_->GetCamera();
    cameraBookmarks_[static_cast<size_t>(slot)] = {true, cam.GetPosition(), cam.GetTarget()};
    Logger::Instance().Info("Saved camera bookmark " + std::to_string(slot + 1) + ".");
}

void MainWindow::JumpCameraBookmark(int slot) {
    if (slot < 0 || slot >= 5 || !viewportWindow_) return;
    const auto& bm = cameraBookmarks_[static_cast<size_t>(slot)];
    if (!bm.valid) return;
    viewportWindow_->GetCameraMutable().SetDirectPose(bm.pos, bm.target);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (!event->mimeData() || !event->mimeData()->hasUrls()) return;
    for (const QUrl& url : event->mimeData()->urls()) {
        const QString path = url.toLocalFile();
        if (path.isEmpty()) continue;
        const QString ext = QFileInfo(path).suffix().toLower();
        if (ext == "zip" || ext == "obj" || ext == "glb" || ext == "gltf" || ext == "fbx" || ext == "abc" || ext == "drc" ||
            ext == "usd" || ext == "usda" || ext == "usdc" || ext == "usdz") {
            SpawnModelFromPath(path.toStdString());
        } else if (ext == "piprefab") {
            SpawnPrefabFromPath(path.toStdString());
        } else if (ext == "piscene") {
            if (ConfirmDiscardChanges()) OpenScenePath(path.toStdString());
        } else if (ext == "pimat") {
            if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
                PushUndoSnapshot("Apply Material");
                std::string err;
                MaterialAsset::ApplyToEntity(*sel, path.toStdString(), err);
                MarkDirty(true);
                RefreshInspector();
            }
        } else if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "tga" || ext == "webp") {
            if (Entity* sel = scene_.FindEntity(selectedEntityId_)) {
                PushUndoSnapshot("Apply Texture");
                sel->material.texturePath = path.toStdString();
                MarkDirty(true);
                RefreshInspector();
            }
        }
    }
    event->acceptProposedAction();
}

void MainWindow::RefreshHistoryView() {
    if (!historyWidget_) return;
    QStringList uList, rList;
    for (const auto& s : undoStack_) uList.push_back(QString::fromStdString(s.label.empty() ? "Scene Edit" : s.label));
    for (const auto& s : redoStack_) rList.push_back(QString::fromStdString(s.label.empty() ? "Scene Edit" : s.label));
    historyWidget_->SetHistoryState(uList, rList);
}

void MainWindow::ApplyAtmospherePreset(int presetIndex) {
    PushUndoSnapshot();
    LightingSettings& l = scene_.Lighting();
    float rainAmt = 0.0f;
    switch (presetIndex) {
    case 0: // Midday Clear
        l.sunAzimuthDeg = 42.0f; l.sunElevationDeg = 54.0f;
        l.sunColor = {1.0f, 0.97f, 0.92f}; l.sunIntensity = 2.8f;
        l.ambientIntensity = 0.30f; l.backgroundColor = {0.42f, 0.62f, 0.88f};
        l.cloudCoverage = 0.42f; l.cloudDensity = 0.65f; l.cloudWindSpeed = 12.0f;
        l.fogDensity = 0.0004f; l.exposure = 1.0f;
        l.colorSaturation = 1.04f; l.colorContrast = 1.02f; l.colorTemperature = 0.04f;
        l.vignetteIntensity = 0.14f; l.sunShaftIntensity = 0.14f;
        break;
    case 1: // Golden Hour
        l.sunAzimuthDeg = -32.0f; l.sunElevationDeg = 16.0f;
        l.sunColor = {1.0f, 0.72f, 0.40f}; l.sunIntensity = 3.2f;
        l.ambientIntensity = 0.24f; l.backgroundColor = {0.58f, 0.44f, 0.36f};
        l.cloudCoverage = 0.50f; l.cloudDensity = 0.74f; l.cloudWindSpeed = 14.0f;
        l.fogDensity = 0.0011f; l.exposure = 1.06f;
        l.colorSaturation = 1.12f; l.colorContrast = 1.06f; l.colorTemperature = 0.34f;
        l.vignetteIntensity = 0.22f; l.sunShaftIntensity = 0.42f;
        break;
    case 2: // Sunset
        l.sunAzimuthDeg = -60.0f; l.sunElevationDeg = 7.0f;
        l.sunColor = {1.0f, 0.46f, 0.24f}; l.sunIntensity = 2.5f;
        l.ambientIntensity = 0.18f; l.backgroundColor = {0.42f, 0.24f, 0.28f};
        l.cloudCoverage = 0.58f; l.cloudDensity = 0.80f; l.cloudWindSpeed = 16.0f;
        l.fogDensity = 0.0016f; l.exposure = 1.08f;
        l.colorSaturation = 1.16f; l.colorContrast = 1.09f; l.colorTemperature = 0.42f;
        l.vignetteIntensity = 0.28f; l.sunShaftIntensity = 0.52f;
        break;
    case 3: // Blue Hour
        l.sunAzimuthDeg = 120.0f; l.sunElevationDeg = 6.0f;
        l.sunColor = {0.56f, 0.70f, 1.0f}; l.sunIntensity = 0.9f;
        l.ambientIntensity = 0.22f; l.backgroundColor = {0.09f, 0.15f, 0.28f};
        l.cloudCoverage = 0.46f; l.cloudDensity = 0.68f; l.cloudWindSpeed = 10.0f;
        l.fogDensity = 0.0014f; l.exposure = 1.15f;
        l.colorSaturation = 1.05f; l.colorContrast = 1.08f; l.colorTemperature = -0.36f;
        l.vignetteIntensity = 0.30f; l.sunShaftIntensity = 0.10f;
        break;
    case 4: // Night Moonlit
        l.sunAzimuthDeg = 145.0f; l.sunElevationDeg = 32.0f;
        l.sunColor = {0.52f, 0.66f, 0.95f}; l.sunIntensity = 0.42f;
        l.ambientIntensity = 0.10f; l.backgroundColor = {0.02f, 0.04f, 0.09f};
        l.cloudCoverage = 0.32f; l.cloudDensity = 0.55f; l.cloudWindSpeed = 8.0f;
        l.fogDensity = 0.0018f; l.exposure = 1.25f;
        l.colorSaturation = 0.88f; l.colorContrast = 1.14f; l.colorTemperature = -0.45f;
        l.vignetteIntensity = 0.36f; l.sunShaftIntensity = 0.06f;
        break;
    case 5: // Overcast
        l.sunAzimuthDeg = 25.0f; l.sunElevationDeg = 46.0f;
        l.sunColor = {0.82f, 0.86f, 0.92f}; l.sunIntensity = 1.15f;
        l.ambientIntensity = 0.40f; l.backgroundColor = {0.34f, 0.39f, 0.46f};
        l.cloudCoverage = 0.86f; l.cloudDensity = 1.15f; l.cloudWindSpeed = 20.0f;
        l.fogDensity = 0.0022f; l.exposure = 0.96f;
        l.colorSaturation = 0.82f; l.colorContrast = 0.98f; l.colorTemperature = -0.14f;
        l.vignetteIntensity = 0.22f; l.sunShaftIntensity = 0.0f;
        break;
    case 6: // Storm
        l.sunAzimuthDeg = -18.0f; l.sunElevationDeg = 34.0f;
        l.sunColor = {0.62f, 0.70f, 0.84f}; l.sunIntensity = 0.65f;
        l.ambientIntensity = 0.26f; l.backgroundColor = {0.10f, 0.13f, 0.18f};
        l.cloudCoverage = 0.94f; l.cloudDensity = 1.45f; l.cloudWindSpeed = 38.0f;
        l.fogDensity = 0.0032f; l.exposure = 1.05f;
        l.colorSaturation = 0.78f; l.colorContrast = 1.12f; l.colorTemperature = -0.28f;
        l.vignetteIntensity = 0.38f; l.sunShaftIntensity = 0.0f;
        rainAmt = 0.75f;
        break;
    default: break;
    }

    // Sync primary Directional Light entity if present
    for (Entity& e : scene_.EntitiesMutable()) {
        if (e.light.enabled && e.light.type == LightType::Directional) {
            e.transform.rotationDeg[0] = l.sunElevationDeg;
            e.transform.rotationDeg[1] = l.sunAzimuthDeg;
            e.light.color = l.sunColor;
            e.light.intensity = l.sunIntensity;
            break;
        }
    }
    if (viewportWindow_) viewportWindow_->SetRainIntensity(rainAmt);
    RefreshLightingControls();
    RefreshEntityTransformReadout();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    Logger::Instance().Info("Applied Atmosphere Preset: " + atmospherePresetCombo_->itemText(presetIndex).toStdString());
}

void MainWindow::OpenCommandPalette() {
    std::vector<PaletteCommand> cmds;
    cmds.push_back({"Action", "Save Scene", "Ctrl+S", [this]() { OnSaveScene(); }});
    cmds.push_back({"Action", "Export Standalone Game", "Win32 + Encrypted .pak", [this]() { OnExportStandaloneGame(); }});
    cmds.push_back({"Action", "Movie Maker (MP4 / Camera Path)...", "Fly camera along spline & export H.264 MP4 or PNG sequence", [this]() { OnOpenMovieRenderQueue(); }});
    cmds.push_back({"Action", "Play / Stop Simulation", "F5", [this]() { OnPlayToggle(); }});
    cmds.push_back({"Action", "Generate Procedural Terrain...", "OBJ + Biome Albedo + Heightmap", [this]() { OnGenerateProceduralTerrain(); }});
    cmds.push_back({"Action", "Generate Procedural PBR Textures...", "Albedo + Normal + Roughness + AO + .pimat", [this]() { OnGeneratePbrTextures(); }});
    cmds.push_back({"Action", "Scatter Props on Terrain...", "Rocks, Pine Trees, Crates, Custom Mesh, Prefab", [this]() { OnScatterProps(); }});
    cmds.push_back({"Action", "Project Settings...", "Gravity, MSAA, DLSS, Audio, Startup Scene", [this]() { OnProjectSettings(); }});
    cmds.push_back({"Action", "Snap Selected to Ground", "End", [this]() { OnSnapSelectedToGround(); }});
    cmds.push_back({"Action", "New Blueprint Graph", "Visual Node Editor", [this]() { OpenBlueprintEditor({}); }});
    cmds.push_back({"Action", "Focus Selected Entity", "F", [this]() { OnFocusSelected(); }});
    cmds.push_back({"Action", "Reset Editor Camera", "", [this]() { OnResetCamera(); }});
    cmds.push_back({"View", "Toggle Physics Colliders", "", [this]() { if (toggleCollidersAction_) toggleCollidersAction_->toggle(); }});
    cmds.push_back({"View", "Toggle AI Debug Overlay (')", "Sight cones, hearing circles & noise rings", [this]() { if (toggleAiDebugAction_) toggleAiDebugAction_->toggle(); else if (viewportWindow_) viewportWindow_->SetShowAiDebug(!viewportWindow_->ShowAiDebug()); }});
    cmds.push_back({"View", "Toggle Grid", "", [this]() { if (toggleGridAction_) toggleGridAction_->toggle(); }});
    cmds.push_back({"View", "Toggle Gizmo Snap", "", [this]() { if (toggleSnapAction_) toggleSnapAction_->toggle(); }});
    cmds.push_back({"View", "Show Files Panel", "", [this]() { if (fileDock_) { fileDock_->show(); fileDock_->raise(); } }});
    cmds.push_back({"View", "Show Timeline Panel", "", [this]() { if (timelineDock_) { timelineDock_->show(); timelineDock_->raise(); } }});
    cmds.push_back({"View", "Show Profiler Panel", "", [this]() { if (profilerDock_) { profilerDock_->show(); profilerDock_->raise(); } }});
    cmds.push_back({"View", "Show History Panel", "", [this]() { if (historyDock_) { historyDock_->show(); historyDock_->raise(); } }});
    cmds.push_back({"View", "Show Audio Mixer Panel", "", [this]() { if (audioMixerDock_) { audioMixerDock_->show(); audioMixerDock_->raise(); } }});
    cmds.push_back({"View", "Show Scene Statistics Panel", "Entity table, draws, tris & resource counts", [this]() { if (sceneStatsDock_) { sceneStatsDock_->show(); sceneStatsDock_->raise(); RefreshSceneStats(); } }});
    for (int i = 0; i < 5; ++i) {
        cmds.push_back({"Scalability", QString("Preset: %1").arg(ConsoleVars::ScalabilityPresetName(i)), "Apply rendering scalability preset", [this, i]() {
            std::string msg;
            ConsoleVars::Instance().ApplyScalabilityPreset(i, &msg);
            Logger::Instance().Info(msg);
            UpdateScalabilityChecks();
            if (viewportWindow_) viewportWindow_->RequestRender();
        }});
    }
    cmds.push_back({"View", "Show Console Panel", "", [this]() { if (consoleDock_) { consoleDock_->show(); consoleDock_->raise(); } }});
    cmds.push_back({"Action", "Add Spline Path", "Catmull-Rom curve & path follower", [this]() { OnAddSplineEntity(); }});
    cmds.push_back({"UI", "Add UI Panel", "Screen-space HUD panel", [this]() { OnAddUiElement(UiElementType::Panel); }});
    cmds.push_back({"UI", "Add UI Label", "Screen-space HUD text label", [this]() { OnAddUiElement(UiElementType::Label); }});
    cmds.push_back({"UI", "Add UI Progress Bar", "Screen-space HUD bar", [this]() { OnAddUiElement(UiElementType::ProgressBar); }});
    cmds.push_back({"UI", "Add UI Crosshair", "Screen-space reticle", [this]() { OnAddUiElement(UiElementType::Crosshair); }});
    cmds.push_back({"Action", "Add Water Plane", "Animated rippled PBR water + reflection", [this]() { OnAddWaterEntity(); }});
    cmds.push_back({"Action", "Add 2D Sprite", "Paper 2D flipbook / billboard sprite", [this]() { OnAddSpriteEntity(); }});
    cmds.push_back({"Action", "Bake Navigation Grid", "A* NavGrid over terrain, water & obstacles", [this]() { OnBakeNavGrid(); }});
    cmds.push_back({"Action", "Terrain Sculpt Brush...", "Raise, lower, smooth & flatten terrain live", [this]() { OnOpenTerrainSculptDialog(); }});
    cmds.push_back({"Action", "Asset Placement Brush...", "Click-to-place props & prefabs on terrain", [this]() { OnOpenAssetPlacementDialog(); }});
    cmds.push_back({"Action", "Generate Spline Mesh...", "Sweep spline to Road/Bridge/Wall/Trail", [this]() { OnGenerateSplineMeshDialog(); }});
    cmds.push_back({"Action", "Generate Procedural Building...", "AlpineCabin/Watchtower/StoneArch/Warehouse", [this]() { OnGenerateBuildingDialog(); }});
    cmds.push_back({"Action", "Group Selected", "Ctrl+G", [this]() { OnGroupSelected(); }});
    cmds.push_back({"Action", "Run Engine Self-Test", "25-suite automated verification", [this]() { OnRunSelfTest(); }});
    cmds.push_back({"Action", "Clear Debug Nav Path", "", [this]() { if (viewportWindow_) viewportWindow_->SetDebugNavPath({}); }});
    for (int i = 0; i < 5; ++i) {
        cmds.push_back({"Camera", QString("Save Bookmark %1").arg(i + 1), "Viewport pose", [this, i]() { SaveCameraBookmark(i); }});
        cmds.push_back({"Camera", QString("Jump to Bookmark %1").arg(i + 1), "Viewport pose", [this, i]() { JumpCameraBookmark(i); }});
    }

    static const char* kPresets[7] = {"Midday Clear", "Golden Hour", "Sunset", "Blue Hour", "Night Moonlit", "Overcast", "Storm"};
    for (int i = 0; i < 7; ++i) {
        cmds.push_back({"Atmosphere", kPresets[i], "Preset", [this, i]() { ApplyAtmospherePreset(i); }});
    }

    for (const Entity& e : scene_.Entities()) {
        const uint32_t id = e.id;
        cmds.push_back({
            "Entity",
            QString::fromStdString(e.name),
            e.tag.empty() ? QString::fromLatin1(PrimitiveTypeName(e.primitive)) : QString("#%1").arg(QString::fromStdString(e.tag)),
            [this, id]() { SelectEntity(id, true); OnFocusSelected(); }
        });
    }

    CommandPaletteDialog dlg(std::move(cmds), this);
    dlg.move(geometry().center() - QPoint(dlg.width() / 2, dlg.height() / 2));
    dlg.exec();
}

void MainWindow::OnGenerateProceduralTerrain() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before generating terrain.");
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural Terrain");
    dlg.setMinimumWidth(380);
    auto* form = new QFormLayout(&dlg);
    auto* nameEdit = new QLineEdit("Terrain");
    auto* sizeSpin = MakeSpin(16.0, 512.0, 8.0, 0); sizeSpin->setValue(120.0);
    auto* resSpin = MakeSpin(16.0, 256.0, 16.0, 0); resSpin->setValue(96.0);
    auto* heightSpin = MakeSpin(2.0, 120.0, 2.0, 1); heightSpin->setValue(22.0);
    auto* freqSpin = MakeSpin(0.002, 0.2, 0.002, 4); freqSpin->setValue(0.022);
    auto* ridgeSpin = MakeSpin(0.0, 1.0, 0.05, 2); ridgeSpin->setValue(0.35);
    auto* seedSpin = MakeSpin(1.0, 999999.0, 1.0, 0); seedSpin->setValue(1337.0);
    form->addRow("Name", nameEdit);
    form->addRow("Size (m)", sizeSpin);
    form->addRow("Resolution", resSpin);
    form->addRow("Max Height (m)", heightSpin);
    form->addRow("Frequency", freqSpin);
    form->addRow("Ridge Weight", ridgeSpin);
    form->addRow("Seed", seedSpin);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("Generate");
    auto* cancelBtn = new QPushButton("Cancel");
    btns->addStretch(1); btns->addWidget(cancelBtn); btns->addWidget(okBtn);
    form->addRow(btns);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    TerrainParams tp;
    tp.name = nameEdit->text().trimmed().isEmpty() ? "Terrain" : nameEdit->text().trimmed().toStdString();
    tp.sizeX = tp.sizeZ = static_cast<float>(sizeSpin->value());
    tp.resolution = static_cast<uint32_t>(resSpin->value());
    tp.maxHeight = static_cast<float>(heightSpin->value());
    tp.frequency = static_cast<float>(freqSpin->value());
    tp.ridgeWeight = static_cast<float>(ridgeSpin->value());
    tp.seed = static_cast<uint32_t>(seedSpin->value());

    const QString outDir = currentProjectDir_.empty()
        ? QDir::currentPath() + "/Assets"
        : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Terrain");
    auto trPtr = std::make_shared<TerrainResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    RunAsyncJob(QString("Generating Terrain '%1'").arg(QString::fromStdString(tp.name)),
        [tp, outDirStd, trPtr, okPtr, errPtr]() {
            *okPtr = TerrainGenerator::GenerateAndSave(tp, outDirStd, *trPtr, *errPtr);
        },
        [this, tp, trPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "Terrain Error", QString::fromStdString(*errPtr));
                return;
            }
            const TerrainResult& tr = *trPtr;
            PushUndoSnapshot("Generate Terrain");
            ModelLoader::ClearCache();
            Entity& e = scene_.CreateEntity(tp.name, PrimitiveType::CustomMesh);
            e.transform.position = {0.0f, 0.0f, 0.0f};
            e.meshPath = tr.meshObjPath;
            e.material.baseColor = {1.0f, 1.0f, 1.0f};
            e.material.texturePath = tr.albedoPngPath;
            e.material.roughness = 0.85f;
            e.material.metallic = 0.0f;
            e.physics.enabled = true;
            e.physics.motionType = PhysicsMotionType::Static;
            e.physics.shapeType = PhysicsShapeType::TriangleMesh;
            lastTerrainHeightmapPath_ = tr.heightmapPngPath;
            lastTerrainHalfExtent_ = tp.sizeX * 0.5f;
            lastTerrainMaxHeight_ = tp.maxHeight;
            scene_.Lighting().grassEnabled = true;
            scene_.Lighting().grassHeightmapPath = tr.heightmapPngPath;
            scene_.Lighting().grassHalfExtent = tp.sizeX * 0.5f;
            scene_.Lighting().grassMinY = 0.0f;
            scene_.Lighting().grassMaxY = tp.maxHeight;
            if (viewportWindow_) {
                viewportWindow_->InvalidateTexture(tr.albedoPngPath);
                viewportWindow_->InvalidateTexture(tr.heightmapPngPath);
                viewportWindow_->SetGrassHeightmap(tr.heightmapPngPath, tp.sizeX * 0.5f, 0.0f, tp.maxHeight);
                viewportWindow_->SetGrassEnabled(true);
            }
            MarkDirty(true);
            if (filePanel_) filePanel_->Refresh();
            RebuildHierarchy();
            SelectEntity(e.id, true);
            OnFocusSelected();
            Logger::Instance().Info("Generated terrain '" + tp.name + "' (" +
                std::to_string(tr.vertexCount) + " verts, " + std::to_string(tr.triangleCount) + " tris).");
        });
}

void MainWindow::OnGeneratePbrTextures() {
    QDialog dlg(this);
    dlg.setWindowTitle("Generate Procedural PBR Texture Set");
    dlg.setMinimumWidth(380);
    auto* form = new QFormLayout(&dlg);
    auto* presetCombo = new QComboBox();
    presetCombo->addItems({"Brick", "Concrete", "Asphalt", "WoodPlanks", "Cobblestone", "SciFiPanels", "Marble", "GrassSoil"});
    auto* nameEdit = new QLineEdit("Brick");
    auto* resCombo = new QComboBox();
    resCombo->addItem("256 x 256", 256);
    resCombo->addItem("512 x 512", 512);
    auto* seedSpin = MakeSpin(1.0, 999999.0, 1.0, 0); seedSpin->setValue(42.0);
    auto* applyCheck = new QCheckBox("Apply generated .pimat to selected entity");
    applyCheck->setChecked(selectedEntityId_ != 0);
    form->addRow("Preset", presetCombo);
    form->addRow("Name", nameEdit);
    form->addRow("Resolution", resCombo);
    form->addRow("Seed", seedSpin);
    form->addRow("", applyCheck);
    connect(presetCombo, &QComboBox::currentTextChanged, nameEdit, &QLineEdit::setText);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("Generate");
    auto* cancelBtn = new QPushButton("Cancel");
    btns->addStretch(1); btns->addWidget(cancelBtn); btns->addWidget(okBtn);
    form->addRow(btns);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    const auto preset = static_cast<PbrTexturePreset>(presetCombo->currentIndex());
    const std::string baseName = nameEdit->text().trimmed().toStdString();
    const uint32_t res = static_cast<uint32_t>(resCombo->currentData().toInt());
    const uint32_t seed = static_cast<uint32_t>(seedSpin->value());
    const QString outDir = currentProjectDir_.empty()
        ? QDir::currentPath() + "/Assets/Textures"
        : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Textures");

    auto prPtr = std::make_shared<PbrTextureResult>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    const std::string outDirStd = outDir.toStdString();
    const bool applyToSel = applyCheck->isChecked() && selectedEntityId_ != 0;
    const uint32_t targetId = selectedEntityId_;
    RunAsyncJob(QString("Generating PBR '%1'").arg(QString::fromStdString(baseName)),
        [preset, baseName, outDirStd, res, seed, prPtr, okPtr, errPtr]() {
            *okPtr = PbrTextureGenerator::GenerateSet(preset, baseName, outDirStd, res, seed, *prPtr, *errPtr);
        },
        [this, prPtr, okPtr, errPtr, applyToSel, targetId]() {
            if (!*okPtr) {
                QMessageBox::warning(this, "PBR Generator Error", QString::fromStdString(*errPtr));
                return;
            }
            const PbrTextureResult& pr = *prPtr;
            if (viewportWindow_) {
                viewportWindow_->InvalidateTexture(pr.albedoPath);
                viewportWindow_->InvalidateTexture(pr.normalPath);
                viewportWindow_->InvalidateTexture(pr.roughnessPath);
                viewportWindow_->InvalidateTexture(pr.aoPath);
            }
            if (applyToSel) {
                if (Entity* sel = scene_.FindEntity(targetId)) {
                    std::string applyErr;
                    PushUndoSnapshot("Apply Generated PBR Material");
                    MaterialAsset::ApplyToEntity(*sel, pr.pimatPath, applyErr);
                    if (simState_ == SimulationState::Edit) MarkDirty(true);
                    RefreshInspector();
                }
            }
            if (filePanel_) filePanel_->Refresh();
            Logger::Instance().Info("Generated PBR texture set: " + pr.pimatPath);
        });
}

void MainWindow::OnScatterProps() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before scattering props.");
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Scatter Props on Terrain");
    dlg.setMinimumWidth(420);
    auto* form = new QFormLayout(&dlg);
    auto* presetCombo = new QComboBox();
    presetCombo->addItems({"Rocks", "Pine Trees", "Crates", "Custom Mesh", "Prefab"});
    presetCombo->setCurrentIndex(1);
    auto* groupEdit = new QLineEdit("PineForest");
    auto* countSpin = MakeSpin(1.0, 400.0, 5.0, 0); countSpin->setValue(35.0);
    auto* areaSpin = MakeSpin(5.0, 400.0, 5.0, 1); areaSpin->setValue(lastTerrainHalfExtent_ * 0.90f);
    auto* spacingSpin = MakeSpin(0.5, 50.0, 0.5, 1); spacingSpin->setValue(6.5);
    auto* maxSlopeSpin = MakeSpin(0.05, 3.0, 0.05, 2); maxSlopeSpin->setValue(0.55);
    auto* scaleMinSpin = MakeSpin(0.1, 10.0, 0.05, 2); scaleMinSpin->setValue(0.85);
    auto* scaleMaxSpin = MakeSpin(0.1, 10.0, 0.05, 2); scaleMaxSpin->setValue(1.35);
    auto* seedSpin = MakeSpin(1.0, 999999.0, 1.0, 0); seedSpin->setValue(2026.0);
    auto* hmEdit = new QLineEdit(QString::fromStdString(lastTerrainHeightmapPath_));
    auto* hmRow = new QHBoxLayout();
    auto* hmBrowse = new QPushButton("PNG...");
    hmRow->addWidget(hmEdit, 1);
    hmRow->addWidget(hmBrowse);
    connect(hmBrowse, &QPushButton::clicked, &dlg, [this, hmEdit]() {
        const QString p = QFileDialog::getOpenFileName(this, "Select Heightmap PNG", {}, "PNG Images (*.png)");
        if (!p.isEmpty()) hmEdit->setText(p);
    });
    auto* tplEdit = new QLineEdit();
    auto* tplRow = new QHBoxLayout();
    auto* tplBrowse = new QPushButton("...");
    tplRow->addWidget(tplEdit, 1);
    tplRow->addWidget(tplBrowse);
    connect(tplBrowse, &QPushButton::clicked, &dlg, [this, tplEdit]() {
        const QString p = QFileDialog::getOpenFileName(this, "Select Mesh or Prefab", {}, "Assets (*.obj *.glb *.gltf *.fbx *.piprefab)");
        if (!p.isEmpty()) tplEdit->setText(p);
    });
    auto* physCheck = new QCheckBox("Attach static PhysX colliders");
    physCheck->setChecked(true);

    form->addRow("Preset", presetCombo);
    form->addRow("Group Name", groupEdit);
    form->addRow("Count", countSpin);
    form->addRow("Area Half-Extent (m)", areaSpin);
    form->addRow("Min Spacing (m)", spacingSpin);
    form->addRow("Max Slope", maxSlopeSpin);
    form->addRow("Scale Min / Max", [&]() {
        auto* w = new QWidget();
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(scaleMinSpin);
        h->addWidget(scaleMaxSpin);
        return w;
    }());
    form->addRow("Seed", seedSpin);
    form->addRow("Heightmap PNG", hmRow);
    form->addRow("Template (Mesh/Prefab)", tplRow);
    form->addRow("", physCheck);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("Scatter");
    auto* cancelBtn = new QPushButton("Cancel");
    btns->addStretch(1); btns->addWidget(cancelBtn); btns->addWidget(okBtn);
    form->addRow(btns);
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;

    ScatterParams sp;
    sp.preset = static_cast<ScatterPreset>(presetCombo->currentIndex());
    sp.groupName = groupEdit->text().trimmed().toStdString();
    sp.count = static_cast<uint32_t>(countSpin->value());
    sp.areaHalfExtent = static_cast<float>(areaSpin->value());
    sp.minSpacing = static_cast<float>(spacingSpin->value());
    sp.maxSlope = static_cast<float>(maxSlopeSpin->value());
    sp.scaleMin = static_cast<float>(scaleMinSpin->value());
    sp.scaleMax = static_cast<float>(scaleMaxSpin->value());
    sp.seed = static_cast<uint32_t>(seedSpin->value());
    sp.heightmapPngPath = hmEdit->text().trimmed().toStdString();
    sp.heightmapHalfExtent = lastTerrainHalfExtent_;
    sp.heightMinY = 0.0f;
    sp.heightMaxY = lastTerrainMaxHeight_;
    sp.templatePath = tplEdit->text().trimmed().toStdString();
    sp.addPhysics = physCheck->isChecked();
    sp.outputDir = (currentProjectDir_.empty()
        ? QDir::currentPath() + "/Assets/Scatter"
        : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Scatter")).toStdString();

    PushUndoSnapshot("Scatter " + sp.groupName);
    ScatterResult sr;
    std::string err;
    if (!EnvironmentScatter::ScatterOnScene(scene_, sp, sr, err)) {
        QMessageBox::warning(this, "Scatter Error", QString::fromStdString(err));
        return;
    }
    MarkDirty(true);
    if (filePanel_) filePanel_->Refresh();
    RebuildHierarchy();
    SelectEntity(sr.groupEntityId, true);
    Logger::Instance().Info("Scattered " + std::to_string(sr.spawnedCount) + " instances into '" + sp.groupName + "'.");
}

void MainWindow::OnProjectSettings() {
    ProjectSettingsData cur;
    cur.displayName = currentProjectName_.empty() ? "Pi Engine Project" : currentProjectName_;
    cur.startupScene = currentScenePath_.empty() ? "" : QFileInfo(QString::fromStdString(currentScenePath_)).fileName().toStdString();
    cur.gravityY = scene_.Physics().gravity[1];
    cur.masterVolume = audioEngine_.MasterVolume();
    if (viewportWindow_) {
        cur.msaaSamples = viewportWindow_->GetMsaaSamples();
        cur.dlssMode = viewportWindow_->GetDlssMode();
    }
    ProjectSettingsDialog::LoadFromDir(currentProjectDir_, cur);

    const bool dlssOk = viewportWindow_ && viewportWindow_->IsDlssSupported();
    ProjectSettingsDialog dlg(currentProjectDir_, cur, dlssOk, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const ProjectSettingsData updated = dlg.Settings();
    std::string err;
    if (!currentProjectDir_.empty() && !ProjectSettingsDialog::SaveToDir(currentProjectDir_, updated, err)) {
        QMessageBox::warning(this, "Project Settings", QString::fromStdString(err));
    }
    if (!updated.displayName.empty()) currentProjectName_ = updated.displayName;
    scene_.Physics().gravity[1] = updated.gravityY;
    audioEngine_.SetMasterVolume(updated.masterVolume);
    if (viewportWindow_) {
        viewportWindow_->SetMsaaSamples(updated.msaaSamples);
        if (dlssOk) viewportWindow_->SetDlssMode(updated.dlssMode);
    }
    RefreshWorldControls();
    UpdateWindowTitle();
    MarkDirty(true);
    Logger::Instance().Info("Project settings applied.");
}

void MainWindow::OnCopySelected() {
    if (QWidget* fw = QApplication::focusWidget()) {
        if (qobject_cast<QLineEdit*>(fw) || qobject_cast<QPlainTextEdit*>(fw) || qobject_cast<QAbstractSpinBox*>(fw)) {
            if (auto* le = qobject_cast<QLineEdit*>(fw)) le->copy();
            else if (auto* te = qobject_cast<QPlainTextEdit*>(fw)) te->copy();
            return;
        }
    }
    if (selectedEntityId_ == 0) return;
    std::vector<uint32_t> ids;
    scene_.CollectSubtree(selectedEntityId_, ids);
    clipboardSubtree_.clear();
    for (uint32_t id : ids) {
        if (const Entity* e = scene_.FindEntity(id)) {
            clipboardSubtree_.push_back(*e);
        }
    }
    Logger::Instance().Info("Copied " + std::to_string(clipboardSubtree_.size()) + " entity(ies) to clipboard.");
}

void MainWindow::OnPasteEntity() {
    if (QWidget* fw = QApplication::focusWidget()) {
        if (qobject_cast<QLineEdit*>(fw) || qobject_cast<QPlainTextEdit*>(fw) || qobject_cast<QAbstractSpinBox*>(fw)) {
            if (auto* le = qobject_cast<QLineEdit*>(fw)) le->paste();
            else if (auto* te = qobject_cast<QPlainTextEdit*>(fw)) te->paste();
            return;
        }
    }
    if (simState_ != SimulationState::Edit || clipboardSubtree_.empty()) return;
    PushUndoSnapshot("Paste Entity");

    std::unordered_map<uint32_t, uint32_t> idMap;
    uint32_t pastedRootId = 0;
    for (size_t i = 0; i < clipboardSubtree_.size(); ++i) {
        const Entity& src = clipboardSubtree_[i];
        Entity& dst = scene_.CreateEntity(src.name + "_Copy", src.primitive);
        const uint32_t newId = dst.id;
        const std::string newName = dst.name;
        dst = src;
        dst.id = newId;
        dst.name = newName;
        dst.parentId = 0;
        if (i == 0) {
            dst.transform.position[0] += 1.5f;
            pastedRootId = newId;
        }
        idMap[src.id] = newId;
    }
    for (const Entity& src : clipboardSubtree_) {
        auto itChild = idMap.find(src.id);
        auto itParent = idMap.find(src.parentId);
        if (itChild != idMap.end() && itParent != idMap.end()) {
            scene_.SetParent(itChild->second, itParent->second);
        }
    }
    MarkDirty(true);
    RebuildHierarchy();
    if (pastedRootId != 0) SelectEntity(pastedRootId, true);
}

void MainWindow::OnSnapSelectedToGround() {
    if (simState_ != SimulationState::Edit || selectedEntityId_ == 0) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;

    float localMinY = -0.5f;
    if (e->primitive == PrimitiveType::Plane || e->primitive == PrimitiveType::Empty) {
        localMinY = 0.0f;
    } else if (e->primitive == PrimitiveType::CustomMesh && !e->meshPath.empty()) {
        std::string err;
        if (auto mesh = ModelLoader::LoadCached(e->meshPath, err)) {
            localMinY = mesh->boundsMin[1];
        }
    }

    float groundY = 0.0f;
    bool foundPlane = false;
    for (const Entity& other : scene_.Entities()) {
        if (other.id == e->id || !other.visible) continue;
        if (other.primitive == PrimitiveType::Plane && other.transform.position[1] <= e->transform.position[1] + 0.05f) {
            if (!foundPlane || other.transform.position[1] > groundY) {
                groundY = other.transform.position[1];
                foundPlane = true;
            }
        }
    }

    PushUndoSnapshot("Snap to Ground");
    e->transform.position[1] = groundY - localMinY * std::fabs(e->transform.scale[1]);
    MarkDirty(true);
    RefreshEntityTransformReadout();
}

void MainWindow::SaveSelectedAsPrefab() {
    const Entity* sel = scene_.FindEntity(selectedEntityId_);
    if (!sel) return;
    QString baseDir = !currentProjectDir_.empty()
        ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Prefabs")
        : QDir::currentPath();
    QDir().mkpath(baseDir);
    const QString defaultFile = QDir(baseDir).filePath(QString::fromStdString(sel->name) + ".piprefab");
    QString path = QFileDialog::getSaveFileName(this, "Save Prefab", defaultFile, "Pi Prefab (*.piprefab)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".piprefab", Qt::CaseInsensitive)) path += ".piprefab";
    std::string err;
    if (!SceneSerializer::SavePrefab(scene_, sel->id, path.toStdString(), err)) {
        QMessageBox::warning(this, "Save Prefab", QString::fromStdString(err));
        return;
    }
    if (filePanel_) filePanel_->Refresh();
    Logger::Instance().Info("Saved Prefab: " + path.toStdString());
}

void MainWindow::SpawnPrefabFromPath(const std::string& path) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before spawning prefabs.");
        return;
    }
    PushUndoSnapshot();
    uint32_t rootId = 0;
    std::string err;
    std::array<float, 3> spawnPos{0.0f, 1.0f, 0.0f};
    if (viewportWindow_) {
        const auto tgt = viewportWindow_->GetCamera().GetTarget();
        spawnPos = {tgt[0], std::max(0.0f, tgt[1]), tgt[2]};
    }
    if (!SceneSerializer::SpawnPrefab(scene_, path, spawnPos, rootId, err)) {
        QMessageBox::warning(this, "Spawn Prefab", QString::fromStdString(err));
        return;
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(rootId, true);
    Logger::Instance().Info("Spawned Prefab: " + path);
}

void MainWindow::SyncHierarchyParentsFromTree() {
    if (updatingUi_ || !hierarchyTree_) return;
    if (simState_ != SimulationState::Edit || (hierarchySearchEdit_ && !hierarchySearchEdit_->text().trimmed().isEmpty())) {
        RebuildHierarchy();
        return;
    }
    PushUndoSnapshot();
    QTreeWidgetItemIterator it(hierarchyTree_);
    while (*it) {
        QTreeWidgetItem* item = *it;
        const uint32_t childId = item->data(0, Qt::UserRole).toUInt();
        const uint32_t parentId = item->parent() ? item->parent()->data(0, Qt::UserRole).toUInt() : 0u;
        scene_.SetParent(childId, parentId);
        ++it;
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OpenBlueprintEditor(const std::string& path) {
    const std::string resolved = path.empty() ? path : scriptEngine_.ResolveScriptPath(path);
    if (!resolved.empty()) {
        if (auto it = openBlueprintEditors_.find(resolved); it != openBlueprintEditors_.end() && it->second) {
            if (it->second->isMinimized()) it->second->showNormal();
            it->second->raise();
            it->second->activateWindow();
            return;
        }
    }
    auto* dlg = new BlueprintEditorDialog(QString::fromStdString(resolved), nullptr);
    connect(dlg, &BlueprintEditorDialog::blueprintSaved, this, [this](const QString& savedPath) {
        if (filePanel_) filePanel_->Refresh();
        Logger::Instance().Info("Saved Blueprint: " + savedPath.toStdString());
    });
    if (!resolved.empty()) openBlueprintEditors_[resolved] = dlg;
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::CreateViewportForBackend(GraphicsBackend backend) {
    const bool hadPrev = (viewportWindow_ != nullptr);
    Camera savedCam;
    bool showGrid = true, showBounds = true, showColliders = false, showHud = true, showGizmo = true, showAi = false;
    GizmoMode gizmoMode = GizmoMode::Translate;
    float moveSpeed = 12.0f;
    uint32_t lockedId = 0;
    const uint32_t selId = selectedEntityId_;
    if (hadPrev) {
        savedCam = viewportWindow_->GetCamera();
        showGrid = viewportWindow_->ShowGrid();
        showBounds = viewportWindow_->ShowSelectionBounds();
        showColliders = viewportWindow_->ShowPhysicsColliders();
        showHud = viewportWindow_->ShowHud();
        showGizmo = viewportWindow_->ShowTransformGizmo();
        showAi = viewportWindow_->ShowAiDebug();
        gizmoMode = viewportWindow_->GetGizmoMode();
        moveSpeed = viewportWindow_->MoveSpeed();
        lockedId = viewportWindow_->LockedEntityId();
        viewportWindow_->ShutdownRenderer();
    }

    activeBackend_ = backend;
    auto* newVp = new DX12ViewportWindow(&scene_, backend);
    newVp->SetInputSystem(&inputSystem_);
    if (hadPrev) {
        newVp->GetCameraMutable() = savedCam;
        newVp->SetSelectedEntityId(selId);
        newVp->SetShowGrid(showGrid);
        newVp->SetShowSelectionBounds(showBounds);
        newVp->SetShowPhysicsColliders(showColliders);
        newVp->SetShowHud(showHud);
        newVp->SetShowTransformGizmo(showGizmo);
        newVp->SetShowAiDebug(showAi);
        newVp->SetGizmoMode(gizmoMode);
        newVp->SetMoveSpeed(moveSpeed);
        if (lockedId != 0) newVp->SetLockedEntityId(lockedId);
    }

    viewportWindow_ = newVp;
    viewportContainer_ = QWidget::createWindowContainer(viewportWindow_, this);
    viewportContainer_->setFocusPolicy(Qt::StrongFocus);
    viewportContainer_->setMinimumSize(400, 260);

    // UE5.6+ opaque embedded viewport header bar
    auto* host = new QWidget(this);
    auto* hostLay = new QVBoxLayout(host);
    hostLay->setContentsMargins(0, 0, 0, 0);
    hostLay->setSpacing(0);

    auto* vpBar = new QWidget(host);
    vpBar->setObjectName("UeViewportBar");
    vpBar->setFixedHeight(32);
    vpBar->setStyleSheet(
        "QWidget#UeViewportBar { background: #141515; border-bottom: 1px solid #26282a; }"
        "QToolButton, QPushButton { background: #1a1a1a; color: #dce0e8; border: 1px solid #26282a; border-radius: 4px; padding: 2px 8px; font-size: 11.5px; font-weight: 500; height: 22px; }"
        "QToolButton:hover, QPushButton:hover { background: #26282c; }"
        "QToolButton:checked, QPushButton:checked { background: #3975d6; border-color: #3975d6; color: #fff; }"
        "QComboBox { background: #1a1a1a; color: #dce0e8; border: 1px solid #26282a; border-radius: 4px; padding: 1px 8px; font-size: 11.5px; height: 22px; }"
        "QComboBox QAbstractItemView { background: #1a1a1a; color: #eef0f3; selection-background-color: #3975d6; }");
    auto* vbLay = new QHBoxLayout(vpBar);
    vbLay->setContentsMargins(8, 3, 8, 3);
    vbLay->setSpacing(6);

    auto* quickAddBtn = new QPushButton(MaterialIcons::Get("add", QColor("#dce0e8"), 14), " Add");
    auto* quickAddMenu = new QMenu(quickAddBtn);
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Cube"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cube); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Sphere"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Sphere); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Cylinder"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cylinder); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#60a5fa"), 15), "Capsule"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Capsule); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("layers", QColor("#93c5fd"), 15), "Plane"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Plane); });
    quickAddMenu->addSeparator();
    connect(quickAddMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), 15), "Camera"), &QAction::triggered, this, &MainWindow::OnAddCameraEntity);
    connect(quickAddMenu->addAction(MaterialIcons::Get("light_mode", QColor("#fbbf24"), 15), "Point Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Point); });
    connect(quickAddMenu->addAction(MaterialIcons::Get("insert_photo", QColor("#4ade80"), 15), "Sprite 3D"), &QAction::triggered, this, &MainWindow::OnAddSpriteEntity);
    connect(quickAddMenu->addAction(MaterialIcons::Get("volume_up", QColor("#c084fc"), 15), "Audio Source"), &QAction::triggered, this, &MainWindow::OnAddAudioSourceEntity);
    connect(quickAddMenu->addAction(MaterialIcons::Get("auto_awesome", QColor("#fb923c"), 15), "Parci Emitter"), &QAction::triggered, this, &MainWindow::OnAddParciEmitterEntity);
    quickAddBtn->setMenu(quickAddMenu);
    vbLay->addWidget(quickAddBtn);

    vpViewModeCombo_ = new QComboBox(vpBar);
    vpViewModeCombo_->addItem("Lit", static_cast<int>(ViewportViewMode::Lit));
    vpViewModeCombo_->addItem("Unlit", static_cast<int>(ViewportViewMode::Unlit));
    vpViewModeCombo_->addItem("Wireframe", static_cast<int>(ViewportViewMode::Wireframe));
    vpViewModeCombo_->addItem("Normals", static_cast<int>(ViewportViewMode::Normals));
    vpViewModeCombo_->setToolTip("Viewport Shading / View Mode");
    connect(vpViewModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (viewportWindow_) {
            viewportWindow_->SetViewMode(static_cast<ViewportViewMode>(vpViewModeCombo_->currentData().toInt()));
        }
    });
    vbLay->addWidget(vpViewModeCombo_);

    auto* camPresetCombo = new QComboBox(vpBar);
    camPresetCombo->addItems({"Perspective", "Top", "Front", "Right", "Focus"});
    camPresetCombo->setToolTip("Camera View Preset");
    connect(camPresetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, camPresetCombo](int idx) {
        if (!viewportWindow_) return;
        if (idx == 0) viewportWindow_->ResetCamera();
        else if (idx == 1) viewportWindow_->SetCameraPose({0.0f, 22.0f, 0.1f}, {0.0f, 0.0f, 0.0f});
        else if (idx == 2) viewportWindow_->SetCameraPose({0.0f, 3.0f, 18.0f}, {0.0f, 1.0f, 0.0f});
        else if (idx == 3) viewportWindow_->SetCameraPose({18.0f, 3.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
        else if (idx == 4) {
            viewportWindow_->FocusOnSelected();
            camPresetCombo->blockSignals(true);
            camPresetCombo->setCurrentIndex(0);
            camPresetCombo->blockSignals(false);
        }
    });
    vbLay->addWidget(camPresetCombo);

    auto* showBtn = new QPushButton(MaterialIcons::Get("visibility", QColor("#dce0e8"), 14), " Show");
    auto* showMenu = new QMenu(showBtn);
    auto addShowToggle = [this, showMenu](const char* label, bool init, std::function<void(bool)> fn) {
        QAction* a = showMenu->addAction(label);
        a->setCheckable(true);
        a->setChecked(init);
        connect(a, &QAction::toggled, this, std::move(fn));
    };
    addShowToggle("Grid", viewportWindow_->ShowGrid(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowGrid(v); });
    addShowToggle("Selection Bounds", viewportWindow_->ShowSelectionBounds(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowSelectionBounds(v); });
    addShowToggle("Physics Colliders", viewportWindow_->ShowPhysicsColliders(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowPhysicsColliders(v); });
    addShowToggle("HUD Overlay", viewportWindow_->ShowHud(), [this](bool v) {
        if (viewportWindow_) viewportWindow_->SetShowHud(v);
        if (toggleHudAction_) {
            const bool blocked = toggleHudAction_->blockSignals(true);
            toggleHudAction_->setChecked(v);
            toggleHudAction_->blockSignals(blocked);
        }
    });
    addShowToggle("AI Debug", viewportWindow_->ShowAiDebug(), [this](bool v) { if (viewportWindow_) viewportWindow_->SetShowAiDebug(v); });
    showBtn->setMenu(showMenu);
    vbLay->addWidget(showBtn);

    auto* snapSep = new QFrame(vpBar);
    snapSep->setFrameShape(QFrame::VLine);
    snapSep->setStyleSheet("color: #26282a; background: #26282a; max-width: 1px; margin: 2px 2px;");
    vbLay->addWidget(snapSep);

    vpRotSnapCombo_ = new QComboBox(vpBar);
    vpRotSnapCombo_->addItem("15°", 15.0);
    vpRotSnapCombo_->addItem("30°", 30.0);
    vpRotSnapCombo_->addItem("45°", 45.0);
    vpRotSnapCombo_->addItem("90°", 90.0);
    vpRotSnapCombo_->setCurrentIndex(0);
    vpRotSnapCombo_->setToolTip("Rotation Snap Angle");
    connect(vpRotSnapCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!viewportWindow_) return;
        GizmoSnapSettings s = viewportWindow_->GetGizmoSnap();
        s.rotateStepDeg = static_cast<float>(vpRotSnapCombo_->currentData().toDouble());
        viewportWindow_->SetGizmoSnap(s);
    });
    vbLay->addWidget(vpRotSnapCombo_);

    vpScaleSnapCombo_ = new QComboBox(vpBar);
    vpScaleSnapCombo_->addItem("0.1x", 0.10);
    vpScaleSnapCombo_->addItem("0.25x", 0.25);
    vpScaleSnapCombo_->addItem("0.5x", 0.50);
    vpScaleSnapCombo_->addItem("1.0x", 1.00);
    vpScaleSnapCombo_->setCurrentIndex(1);
    vpScaleSnapCombo_->setToolTip("Scale Snap Increment");
    connect(vpScaleSnapCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!viewportWindow_) return;
        GizmoSnapSettings s = viewportWindow_->GetGizmoSnap();
        s.scaleStep = static_cast<float>(vpScaleSnapCombo_->currentData().toDouble());
        viewportWindow_->SetGizmoSnap(s);
    });
    vbLay->addWidget(vpScaleSnapCombo_);

    vbLay->addStretch(1);

    vpScalabilityCombo_ = new QComboBox(vpBar);
    for (int i = 0; i < 5; ++i) {
        vpScalabilityCombo_->addItem(ConsoleVars::ScalabilityPresetName(i), i);
    }
    vpScalabilityCombo_->setCurrentIndex(std::clamp(ConsoleVars::Instance().GetInt("r.scalability", 2), 0, 4));
    vpScalabilityCombo_->setToolTip("Engine Scalability Quality Preset");
    connect(vpScalabilityCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        std::string msg;
        ConsoleVars::Instance().ApplyScalabilityPreset(idx, &msg);
        if (!msg.empty()) Logger::Instance().Info(msg);
        UpdateScalabilityChecks();
    });
    vbLay->addWidget(vpScalabilityCombo_);

    vpMaximizeBtn_ = new QPushButton(MaterialIcons::Get("open_with", QColor("#dce0e8"), 13), " Maximize");
    vpMaximizeBtn_->setCheckable(true);
    vpMaximizeBtn_->setToolTip("Maximize Viewport (Ctrl+Shift+F)");
    connect(vpMaximizeBtn_, &QPushButton::clicked, this, &MainWindow::ToggleMaximizeViewport);
    vbLay->addWidget(vpMaximizeBtn_);

    hostLay->addWidget(vpBar);
    hostLay->addWidget(viewportContainer_, 1);
    viewportHost_ = host;
    setCentralWidget(viewportHost_);
    if (filmRailWidget_) {
        filmRailWidget_->SetViewport(viewportWindow_);
    }

    connect(viewportWindow_, &DX12ViewportWindow::frameStepped, this, &MainWindow::OnFrameStepped);
    connect(viewportWindow_, &DX12ViewportWindow::entityPicked, this, &MainWindow::OnViewportEntityPicked);
    connect(viewportWindow_, &DX12ViewportWindow::contextMenuRequested, this, [this](const QPoint& globalPos) {
        ShowEntityContextMenu(globalPos, selectedEntityId_ != 0);
    });
    connect(viewportWindow_, &DX12ViewportWindow::deleteSelectedRequested, this, &MainWindow::OnDeleteSelected);
    connect(viewportWindow_, &DX12ViewportWindow::gizmoEditStarted, this, [this]() {
        PushUndoSnapshot();
    });
    connect(viewportWindow_, &DX12ViewportWindow::entityTransformChanged, this, [this](uint32_t id) {
        if (id == selectedEntityId_) RefreshEntityTransformReadout();
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointSelected, this, [this](uint32_t, int) {
        if (filmRailWidget_) filmRailWidget_->SyncFromScene();
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointMoved, this, [this](uint32_t, int) {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointAdded, this, [this](uint32_t, int) {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        if (filmRailWidget_) filmRailWidget_->SyncFromScene();
    });
    connect(viewportWindow_, &DX12ViewportWindow::splinePointDeleted, this, [this](uint32_t, int) {
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        if (filmRailWidget_) filmRailWidget_->SyncFromScene();
    });
    connect(viewportWindow_, &DX12ViewportWindow::gizmoModeChanged, this, [this](GizmoMode mode) {
        if (gizmoMoveAction_) gizmoMoveAction_->setChecked(mode == GizmoMode::Translate);
        if (gizmoRotateAction_) gizmoRotateAction_->setChecked(mode == GizmoMode::Rotate);
        if (gizmoScaleAction_) gizmoScaleAction_->setChecked(mode == GizmoMode::Scale);
    });
    connect(viewportWindow_, &DX12ViewportWindow::moveSpeedChanged, this, [this](float spd) {
        if (camSpeedSpin_) {
            camSpeedSpin_->blockSignals(true);
            camSpeedSpin_->setValue(spd);
            camSpeedSpin_->blockSignals(false);
        }
    });
    connect(viewportWindow_, &DX12ViewportWindow::cameraLockChanged, this, [this](uint32_t lockedId) {
        if (lockCamAction_) {
            lockCamAction_->setChecked(lockedId != 0);
        }
        UpdateHudOverlayText();
    });
    connect(viewportWindow_, &DX12ViewportWindow::viewportSculptClick, this, [this](float mx, float my, float vw, float vh, bool /*isDrag*/) {
        if (!terrainSculptDialog_ || !viewportWindow_) return;
        std::array<float, 3> rayO{}, rayD{}, hitPos{};
        TransformGizmo::ScreenToRay(viewportWindow_->GetCamera(), mx, my, vw, vh, rayO, rayD);
        const std::string hm = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
        if (hm.empty()) {
            terrainSculptDialog_->SetStatusText("No active terrain heightmap found in this scene.");
            return;
        }
        const float halfExt = std::max(4.0f, lastTerrainHalfExtent_);
        const float minY = scene_.Lighting().grassMinY;
        const float maxY = std::max(minY + 1.0f, lastTerrainMaxHeight_);
        if (!TerrainSculptor::RaycastHeightmap(hm, halfExt, minY, maxY, rayO, rayD, hitPos)) {
            terrainSculptDialog_->SetStatusText("Click missed terrain bounds.");
            return;
        }
        SculptStroke st;
        st.mode = terrainSculptDialog_->BrushMode();
        st.worldX = hitPos[0];
        st.worldZ = hitPos[2];
        st.radius = terrainSculptDialog_->BrushRadius();
        st.strength = terrainSculptDialog_->BrushStrength();
        std::string entName, objP, hmP, err;
        if (SculptActiveTerrain(st, 0, entName, objP, hmP, err)) {
            terrainSculptDialog_->SetStatusText(QString("Sculpted %1 at (%2, %3) y=%4")
                .arg(QString::fromStdString(entName))
                .arg(hitPos[0], 0, 'f', 1).arg(hitPos[2], 0, 'f', 1).arg(hitPos[1], 0, 'f', 1));
        } else {
            terrainSculptDialog_->SetStatusText(QString("Error: %1").arg(QString::fromStdString(err)));
        }
    });
    connect(viewportWindow_, &DX12ViewportWindow::rendererReady, this, &MainWindow::OnRendererReady);
    connect(viewportWindow_, &DX12ViewportWindow::viewportPlaceClick, this, [this](float mx, float my, float vw, float vh) {
        if (!assetPlacementDialog_ || !viewportWindow_ || simState_ != SimulationState::Edit) return;
        std::array<float, 3> rayO{}, rayD{}, hitPos{};
        TransformGizmo::ScreenToRay(viewportWindow_->GetCamera(), mx, my, vw, vh, rayO, rayD);
        bool hit = false;
        const std::string hm = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
        if (!hm.empty()) {
            const float halfExt = std::max(4.0f, lastTerrainHalfExtent_);
            const float minY = scene_.Lighting().grassMinY;
            const float maxY = std::max(minY + 1.0f, lastTerrainMaxHeight_);
            hit = TerrainSculptor::RaycastHeightmap(hm, halfExt, minY, maxY, rayO, rayD, hitPos);
        }
        if (!hit && std::fabs(rayD[1]) > 1e-4f) {
            const float t = -rayO[1] / rayD[1];
            if (t > 0.2f && t < 500.0f) {
                hitPos = {rayO[0] + rayD[0] * t, 0.0f, rayO[2] + rayD[2] * t};
                hit = true;
            }
        }
        if (!hit) {
            assetPlacementDialog_->SetStatusText("Click missed terrain and ground plane.");
            return;
        }
        const float sLo = std::min(assetPlacementDialog_->ScaleMin(), assetPlacementDialog_->ScaleMax());
        const float sHi = std::max(assetPlacementDialog_->ScaleMin(), assetPlacementDialog_->ScaleMax());
        const float rand01a = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
        const float rand01b = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
        const float sc = sLo + (sHi - sLo) * rand01a;
        const float yaw = assetPlacementDialog_->RandomYaw() ? (rand01b * 360.0f) : 0.0f;
        const auto kind = assetPlacementDialog_->AssetKind();

        PushUndoSnapshot("Place Asset");
        uint32_t placedId = 0;
        std::string placedName;
        const QString outDir = !currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
            : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
        QDir().mkpath(outDir);

        if (kind == PlacementAssetKind::PineTree || kind == PlacementAssetKind::Rock) {
            ScatterParams sp;
            sp.groupName = "TempPlacement";
            sp.preset = (kind == PlacementAssetKind::PineTree) ? ScatterPreset::PineTrees : ScatterPreset::Rocks;
            sp.outputDir = outDir.toStdString();
            sp.count = 1;
            sp.scaleMin = sc;
            sp.scaleMax = sc;
            sp.areaHalfExtent = 0.01f;
            sp.maxSlope = 99.0f;
            sp.minHeightNorm = 0.0f;
            sp.maxHeightNorm = 1.0f;
            sp.baseY = hitPos[1];
            sp.seed = static_cast<uint32_t>(std::rand());
            ScatterResult sr;
            std::string err;
            if (EnvironmentScatter::ScatterOnScene(scene_, sp, sr, err) && sr.groupEntityId != 0) {
                const auto children = scene_.GetChildren(sr.groupEntityId);
                if (!children.empty()) {
                    placedId = children.front();
                    if (Entity* pe = scene_.FindEntity(placedId)) {
                        scene_.SetParent(placedId, 0);
                        pe->transform.position = hitPos;
                        pe->transform.rotationDeg[1] = yaw;
                        pe->transform.scale = {sc, sc, sc};
                        placedName = pe->name;
                    }
                }
                scene_.DeleteEntity(sr.groupEntityId);
            }
        } else if (kind == PlacementAssetKind::CustomPath) {
            const QString cp = assetPlacementDialog_->CustomPath();
            if (!cp.isEmpty() && QFileInfo::exists(cp)) {
                std::string err;
                if (cp.endsWith(".piprefab", Qt::CaseInsensitive)) {
                    if (SceneSerializer::SpawnPrefab(scene_, cp.toStdString(), hitPos, placedId, err)) {
                        if (Entity* pe = scene_.FindEntity(placedId)) {
                            pe->transform.rotationDeg[1] = yaw;
                            pe->transform.scale = {sc, sc, sc};
                            placedName = pe->name;
                        }
                    }
                } else {
                    Entity& e = scene_.CreateEntity(QFileInfo(cp).completeBaseName().toStdString(), PrimitiveType::CustomMesh);
                    e.meshPath = cp.toStdString();
                    e.transform.position = hitPos;
                    e.transform.rotationDeg[1] = yaw;
                    e.transform.scale = {sc, sc, sc};
                    placedId = e.id;
                    placedName = e.name;
                }
            }
        } else {
            PrimitiveType pt = PrimitiveType::Cube;
            if (kind == PlacementAssetKind::Sphere) pt = PrimitiveType::Sphere;
            else if (kind == PlacementAssetKind::Cylinder) pt = PrimitiveType::Cylinder;
            Entity& e = scene_.CreateEntity(PrimitiveTypeName(pt), pt);
            e.transform.position = {hitPos[0], hitPos[1] + 0.5f * sc, hitPos[2]};
            e.transform.rotationDeg[1] = yaw;
            e.transform.scale = {sc, sc, sc};
            placedId = e.id;
            placedName = e.name;
        }
        if (placedId != 0) {
            MarkDirty(true);
            RebuildHierarchy();
            SelectEntity(placedId, false);
            assetPlacementDialog_->SetStatusText(QString("Placed %1 at (%2, %3, %4)")
                .arg(QString::fromStdString(placedName))
                .arg(hitPos[0], 0, 'f', 1).arg(hitPos[1], 0, 'f', 1).arg(hitPos[2], 0, 'f', 1));
        } else {
            assetPlacementDialog_->SetStatusText("Failed to place asset (check path or scene).");
        }
    });
}

void MainWindow::UpdateBackendMenuChecks() {
    static constexpr GraphicsBackend kOrder[5]{
        GraphicsBackend::DX12, GraphicsBackend::DX11, GraphicsBackend::Vulkan,
        GraphicsBackend::OpenGL, GraphicsBackend::Metal
    };
    for (int i = 0; i < 5; ++i) {
        if (backendActions_[i]) {
            const bool blk = backendActions_[i]->blockSignals(true);
            backendActions_[i]->setChecked(kOrder[i] == activeBackend_);
            backendActions_[i]->blockSignals(blk);
        }
    }
}

bool MainWindow::SwitchGraphicsBackend(GraphicsBackend backend, std::string& outError) {
    if (!IsGraphicsBackendAvailableOnHost(backend)) {
        outError = std::string(GraphicsBackendName(backend)) + " is not available on this OS/build.";
        UpdateBackendMenuChecks();
        return false;
    }
    if (backend == activeBackend_ && viewportWindow_ && viewportWindow_->IsRendererInitialized()) {
        return true;
    }
    const GraphicsBackend prev = activeBackend_;
    const uint32_t w = viewportWindow_ ? static_cast<uint32_t>(std::max(320, viewportWindow_->width())) : 830u;
    const uint32_t h = viewportWindow_ ? static_cast<uint32_t>(std::max(200, viewportWindow_->height())) : 492u;

    CreateViewportForBackend(backend);
    QApplication::processEvents();
    const bool ok = viewportWindow_->PreInitialize(w, h);
    if (!ok) {
        outError = std::string("Failed to initialize ") + GraphicsBackendName(backend) + ". Falling back to " + GraphicsBackendName(prev) + ".";
        Logger::Instance().Error(outError);
        CreateViewportForBackend(prev);
        QApplication::processEvents();
        viewportWindow_->PreInitialize(w, h);
        UpdateBackendMenuChecks();
        OnRefreshStatusBar();
        return false;
    }
    UpdateBackendMenuChecks();
    UpdateHudOverlayText();
    OnRefreshStatusBar();
    Logger::Instance().Info(std::string("Switched graphics backend to ") + GraphicsBackendName(backend));
    return true;
}

uint32_t MainWindow::CreateEntityFromImportedModel(
    const ImportedModelInfo& info,
    const std::shared_ptr<const MeshData>& loaded,
    const std::string& customName,
    const std::optional<std::array<float, 3>>& customPos,
    const std::optional<std::array<float, 3>>& customScale) {
    PushUndoSnapshot("Import 3D Model");
    const std::string name = !customName.empty()
        ? customName
        : (!info.displayName.empty() ? info.displayName : "Model");

    uint32_t rootId = 0;
    std::array<float, 3> spawnPos{0.0f, 1.0f, 0.0f};
    std::array<float, 3> spawnScale{1.0f, 1.0f, 1.0f};
    if (customScale) {
        spawnScale = *customScale;
    }
    if (customPos) {
        spawnPos = *customPos;
    } else if (loaded && !loaded->vertices.empty()) {
        float minY = loaded->vertices[0].position[1];
        for (const auto& v : loaded->vertices) {
            if (v.position[1] < minY) minY = v.position[1];
        }
        spawnPos = {0.0f, std::max(0.0f, -minY * spawnScale[1]), 0.0f};
    }

    if (info.subParts.size() > 1) {
        Entity& group = scene_.CreateEntity(name, PrimitiveType::Empty);
        rootId = group.id;
        group.transform.position = spawnPos;
        group.transform.scale = spawnScale;
        for (const ImportedSubPart& sp : info.subParts) {
            const std::string partName = !sp.name.empty() ? sp.name : (name + "_Part");
            Entity& child = scene_.CreateEntity(partName, PrimitiveType::CustomMesh);
            child.meshPath = sp.meshPath;
            if (!sp.albedoPath.empty())    child.material.texturePath = sp.albedoPath;
            if (!sp.normalPath.empty())    child.material.normalMapPath = sp.normalPath;
            if (!sp.roughnessPath.empty()) child.material.roughnessMapPath = sp.roughnessPath;
            if (!sp.aoPath.empty())        child.material.aoMapPath = sp.aoPath;
            if (sp.hasMaterialValues || !sp.albedoPath.empty()) {
                child.material.baseColor = sp.baseColor;
                child.material.roughness = sp.roughness;
                child.material.metallic = sp.metallic;
            }
            child.transform.position = {0.0f, 0.0f, 0.0f};
            child.transform.scale = {1.0f, 1.0f, 1.0f};
            child.physics.enabled = true;
            child.physics.motionType = PhysicsMotionType::Static;
            scene_.SetParent(child.id, rootId);
        }
    } else {
        Entity& created = scene_.CreateEntity(name, PrimitiveType::CustomMesh);
        rootId = created.id;
        created.meshPath = info.modelPath;
        if (!info.albedoPath.empty())    created.material.texturePath = info.albedoPath;
        if (!info.normalPath.empty())    created.material.normalMapPath = info.normalPath;
        if (!info.roughnessPath.empty()) created.material.roughnessMapPath = info.roughnessPath;
        if (!info.aoPath.empty())        created.material.aoMapPath = info.aoPath;
        if (info.hasMaterialValues || !info.albedoPath.empty()) {
            created.material.baseColor = info.baseColor;
            created.material.roughness = info.roughness;
            created.material.metallic = info.metallic;
        }
        created.transform.position = spawnPos;
        created.transform.scale = spawnScale;
        created.physics.enabled = true;
        created.physics.motionType = PhysicsMotionType::Dynamic;
    }

    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(rootId, true);
    if (!info.extractedDir.empty() && filePanel_) {
        filePanel_->Refresh();
    }
    if (viewportWindow_) viewportWindow_->RequestRender();

    std::string texSummary;
    if (!info.albedoPath.empty()) texSummary += " albedo";
    if (!info.normalPath.empty()) texSummary += " normal";
    if (!info.roughnessPath.empty()) texSummary += " roughness";
    if (!info.aoPath.empty()) texSummary += " ao";
    Logger::Instance().Info(
        "Imported model '" + name + "' from " + info.modelPath +
        (info.subParts.size() > 1 ? (" (" + std::to_string(info.subParts.size()) + " material parts)") : "") +
        (info.extractedFileCount > 0 ? (" (extracted " + std::to_string(info.extractedFileCount) + " files)") : "") +
        " (" + std::to_string(loaded ? loaded->vertices.size() : 0) + " verts, " +
        std::to_string(loaded ? loaded->indices.size() / 3 : 0) + " tris" +
        (texSummary.empty() ? "" : ("; textures:" + texSummary)) + ")");
    return rootId;
}

void MainWindow::SpawnModelFromPath(const std::string& stdPath) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before importing models.");
        return;
    }
    const std::string projectDir = currentProjectDir_;
    const QString fileLabel = QFileInfo(QString::fromStdString(stdPath)).fileName();
    auto infoPtr = std::make_shared<ImportedModelInfo>();
    auto loadedPtr = std::make_shared<std::shared_ptr<const MeshData>>();
    auto errPtr = std::make_shared<std::string>();

    RunAsyncJob(QString("Importing %1").arg(fileLabel),
        [stdPath, projectDir, infoPtr, loadedPtr, errPtr]() {
            if (!ModelImporter::PrepareModelImport(stdPath, projectDir, *infoPtr, *errPtr)) {
                return;
            }
            *loadedPtr = ModelLoader::LoadCached(infoPtr->modelPath, *errPtr);
        },
        [this, infoPtr, loadedPtr, errPtr]() {
            const auto& loaded = *loadedPtr;
            if (!loaded) {
                Logger::Instance().Error("Model import failed: " + *errPtr);
                QMessageBox::critical(this, "Model Import Failed", QString::fromStdString(*errPtr));
                return;
            }
            CreateEntityFromImportedModel(*infoPtr, loaded);
        });
}

void MainWindow::BuildStatusBar() {
    statusSimLabel_ = new QLabel();
    statusGpuLabel_ = new QLabel();
    statusResolutionLabel_ = new QLabel();
    statusPerfLabel_ = new QLabel();
    statusDrawsLabel_ = new QLabel();
    statusEntitiesLabel_ = new QLabel();

    statusBusyWidget_ = new QWidget(this);
    statusBusyWidget_->setObjectName("StatusBusyPill");
    statusBusyWidget_->setStyleSheet(
        "QWidget#StatusBusyPill { background: #1c2a44; border: 1px solid #3975d6; border-radius: 4px; }"
        "QLabel { color: #e2ecff; font-weight: 600; font-size: 11px; background: transparent; border: none; }");
    auto* busyLay = new QHBoxLayout(statusBusyWidget_);
    busyLay->setContentsMargins(7, 1, 8, 1);
    busyLay->setSpacing(5);
    statusBusyDot_ = new QLabel("◐", statusBusyWidget_);
    statusBusyDot_->setStyleSheet("color: #6ea8ff; font-weight: 700; font-size: 12px;");
    statusBusyLabel_ = new QLabel("", statusBusyWidget_);
    busyLay->addWidget(statusBusyDot_);
    busyLay->addWidget(statusBusyLabel_);
    statusBusyWidget_->setVisible(false);

    auto* contentDrawerBtn = new QPushButton(MaterialIcons::Get("folder", QColor("#dce0e8"), 14), " Content Drawer");
    contentDrawerBtn->setShortcut(QKeySequence("Ctrl+Space"));
    contentDrawerBtn->setToolTip("Toggle Content Drawer (Ctrl+Space)");
    contentDrawerBtn->setStyleSheet("QPushButton { background: #1a1a1a; color: #e4e7ec; border: 1px solid #26282a; border-radius: 4px; padding: 2px 10px; font-size: 11px; font-weight: 600; } QPushButton:hover { background: #26282c; }");
    connect(contentDrawerBtn, &QPushButton::clicked, this, [this]() {
        if (fileDock_) {
            const bool show = !fileDock_->isVisible();
            fileDock_->setVisible(show);
            if (show) fileDock_->raise();
        }
    });

    auto* outLogBtn = new QPushButton("Output Log");
    outLogBtn->setStyleSheet("QPushButton { background: transparent; color: #b5bcc7; border: none; padding: 2px 8px; font-size: 11px; } QPushButton:hover { color: #ffffff; }");
    connect(outLogBtn, &QPushButton::clicked, this, [this]() {
        if (consoleDock_) {
            const bool show = !consoleDock_->isVisible();
            consoleDock_->setVisible(show);
            if (show) consoleDock_->raise();
        }
    });

    auto* verLbl = new QLabel(QString("Pi Engine %1").arg(PI_ENGINE_VERSION_STRING));
    verLbl->setStyleSheet("color: #7c8698; font-size: 11px; padding-left: 8px;");

    statusBar()->addWidget(contentDrawerBtn);
    statusBar()->addWidget(outLogBtn);
    statusBar()->addWidget(statusSimLabel_);
    statusBar()->addWidget(statusGpuLabel_, 1);
    statusBar()->addPermanentWidget(statusBusyWidget_);
    statusBar()->addPermanentWidget(statusResolutionLabel_);
    statusBar()->addPermanentWidget(statusPerfLabel_);
    statusBar()->addPermanentWidget(statusDrawsLabel_);
    statusBar()->addPermanentWidget(statusEntitiesLabel_);
    statusBar()->addPermanentWidget(verLbl);
}

void MainWindow::ToggleMaximizeViewport() {
    viewportMaximized_ = !viewportMaximized_;
    if (vpMaximizeBtn_) vpMaximizeBtn_->setChecked(viewportMaximized_);
    QList<QDockWidget*> docks = findChildren<QDockWidget*>();
    if (viewportMaximized_) {
        savedDockState_ = saveState();
        for (QDockWidget* d : docks) d->hide();
    } else if (!savedDockState_.isEmpty()) {
        restoreState(savedDockState_);
    } else {
        ResetUe5Layout();
    }
}

void MainWindow::ResetUe5Layout() {
    viewportMaximized_ = false;
    if (vpMaximizeBtn_) vpMaximizeBtn_->setChecked(false);
    if (hierarchyDock_) {
        addDockWidget(Qt::RightDockWidgetArea, hierarchyDock_);
        hierarchyDock_->show();
    }
    if (inspectorDock_) {
        addDockWidget(Qt::RightDockWidgetArea, inspectorDock_);
        inspectorDock_->show();
        if (hierarchyDock_) splitDockWidget(hierarchyDock_, inspectorDock_, Qt::Vertical);
    }
    if (fileDock_) {
        addDockWidget(Qt::BottomDockWidgetArea, fileDock_);
        fileDock_->show();
        fileDock_->raise();
    }
    if (consoleDock_) {
        addDockWidget(Qt::BottomDockWidgetArea, consoleDock_);
        consoleDock_->show();
        if (fileDock_) tabifyDockWidget(fileDock_, consoleDock_);
    }
    if (hierarchyDock_ && inspectorDock_) {
        resizeDocks({inspectorDock_}, {385}, Qt::Horizontal);
        resizeDocks({hierarchyDock_, inspectorDock_}, {250, 480}, Qt::Vertical);
    }
    if (consoleDock_) {
        resizeDocks({consoleDock_}, {210}, Qt::Vertical);
    }
}

void MainWindow::UpdateSimulationUiState() {
    const bool isEdit = (simState_ == SimulationState::Edit);
    const bool isPaused = (simState_ == SimulationState::Paused);

    if (playAction_) {
        if (isEdit) {
            playAction_->setIcon(MakeMaterialPlayIcon(QColor(0x22, 0xc5, 0x5e)));
            playAction_->setText("Play");
            playAction_->setToolTip("Play Simulation (F5)");
        } else {
            playAction_->setIcon(MakeMaterialStopIcon(QColor(0xef, 0x44, 0x44)));
            playAction_->setText("Stop");
            playAction_->setToolTip("Stop Simulation (F5)");
        }
    }
    if (pauseAction_) {
        pauseAction_->setChecked(isPaused);
        pauseAction_->setEnabled(!isEdit);
    }
    if (stopAction_) {
        stopAction_->setEnabled(!isEdit);
    }

    if (worldSimStateLabel_) {
        worldSimStateLabel_->setText(SimStateLabel(simState_));
    }

    if (physImpulseBtn_) {
        const Entity* e = scene_.FindEntity(selectedEntityId_);
        const bool canImpulse = !isEdit && e && e->physics.enabled &&
            e->physics.motionType == PhysicsMotionType::Dynamic &&
            physicsWorld_.IsRunning();
        physImpulseBtn_->setEnabled(canImpulse);
    }
    if (viewportWindow_) {
        viewportWindow_->SetShowTransformGizmo(isEdit);
        viewportWindow_->SetShowAxisGizmo(isEdit);
        viewportWindow_->SetShowEditorIcons(isEdit);
        viewportWindow_->SetShowHud(isEdit && (!toggleHudAction_ || toggleHudAction_->isChecked()));
    }

    OnRefreshStatusBar();
}

void MainWindow::OnPlayToggle() {
    if (simState_ == SimulationState::Playing || simState_ == SimulationState::Paused) {
        OnStopSimulation();
        return;
    }

    // Transition Edit -> Playing: snapshot scene for clean Stop restore.
    prePlaySnapshot_ = scene_.Entities();
    prePlayNextId_ = scene_.NextId();

    std::string error;
    if (!physicsWorld_.Start(scene_, error)) {
        Logger::Instance().Error("Failed to start physics simulation: " + error);
        QMessageBox::critical(this, "Physics Start Failed", QString::fromStdString(error));
        return;
    }

    simState_ = SimulationState::Playing;
    if (timelineWidget_) timelineWidget_->StopPreview();
    audioEngine_.UpdateListener(viewportWindow_->GetCamera());
    WorldSubsystems ws{};
    ws.scene = &scene_;
    ws.physics = &physicsWorld_;
    ws.animPlayer = &animPlayer_;
    ws.splineRunner = &splineRunner_;
    ws.enhancedInput = &enhancedInput_;
    ws.aiSystem = &aiSystem_;
    ws.navGrid = &navGrid_;
    ws.netDriver = &netDriver_;
    ws.scripts = &scriptEngine_;
    ws.audio = &audioEngine_;
    ws.input = &inputSystem_;
    ws.onBeforeScripts = [this]() {
        PushAiDebugToViewport();
        if (viewportWindow_) viewportWindow_->ClearGameHud();
    };
    world_.Bind(ws);
    world_.StartPlay();
    RefreshScriptWatcher();
    RefreshAudioMixer();
    UpdateSimulationUiState();
}

void MainWindow::OnPauseToggle() {
    if (simState_ == SimulationState::Playing) {
        simState_ = SimulationState::Paused;
        Logger::Instance().Info("Simulation paused.");
    } else if (simState_ == SimulationState::Paused) {
        simState_ = SimulationState::Playing;
        Logger::Instance().Info("Simulation resumed.");
    }
    UpdateSimulationUiState();
}

void MainWindow::OnStopSimulation() {
    if (simState_ == SimulationState::Edit) {
        return;
    }
    world_.StopPlay();
    if (viewportWindow_) {
        viewportWindow_->SetPlayCameraActive(false);
        viewportWindow_->ClearParticles();
        viewportWindow_->ClearGameHud();
        viewportWindow_->SetRainIntensity(0.0f);
        viewportWindow_->SetPostEffects(0.0f, 0.0f, 0.24f);
        for (uint32_t i = 0; i < 9; ++i) viewportWindow_->SetTechniqueEnabled(i, true);
        viewportWindow_->SetGrassEnabled(!lastTerrainHeightmapPath_.empty());
        viewportWindow_->SetGrassMask("", 900.0f);
        viewportWindow_->SetMirrorView(false, {0.0f, 1.5f, 0.0f}, {0.0f, 1.2f, -10.0f}, 0.0f, 0.0f, 0.0f, 0.0f);
        viewportWindow_->ClearAllDeforms();
    }
    {
        std::string luaErr;
        scriptEngine_.InitializeLua(luaErr);
    }

    // Restore exact pre-Play scene snapshot.
    scene_.ReplaceContents(prePlaySnapshot_, prePlayNextId_, scene_.Lighting(), scene_.Physics());
    prePlaySnapshot_.clear();
    simState_ = SimulationState::Edit;

    if (!scene_.FindEntity(selectedEntityId_)) {
        selectedEntityId_ = 0;
    }
    RebuildHierarchy();
    RefreshInspector();
    UpdateSimulationUiState();
    Logger::Instance().Info("Simulation stopped; pre-play scene restored.");
}

void MainWindow::OnFrameStepped(float deltaTimeSec) {
    WorldSubsystems ws{};
    ws.scene = &scene_;
    ws.physics = &physicsWorld_;
    ws.animPlayer = &animPlayer_;
    ws.splineRunner = &splineRunner_;
    ws.enhancedInput = &enhancedInput_;
    ws.aiSystem = &aiSystem_;
    ws.navGrid = &navGrid_;
    ws.netDriver = &netDriver_;
    ws.scripts = &scriptEngine_;
    ws.audio = &audioEngine_;
    ws.input = &inputSystem_;
    ws.onBeforeScripts = [this]() {
        PushAiDebugToViewport();
        if (viewportWindow_) viewportWindow_->ClearGameHud();
    };
    world_.Bind(ws);

    Camera* camPtr = viewportWindow_ ? &viewportWindow_->GetCameraMutable() : nullptr;
    const bool playing = (simState_ == SimulationState::Playing);
    const WorldTickResult tick = world_.Tick(deltaTimeSec, playing, camPtr);

    if (viewportWindow_) {
        if (playing) {
            viewportWindow_->SetPlayCameraActive(tick.hasPlayCamera);
        } else {
            if (const Entity* sel = scene_.FindEntity(selectedEntityId_);
                sel && sel->camera.enabled && sel->camera.mode == CameraMode::LookAt && !sel->camera.targetEntityName.empty()) {
                RefreshEntityTransformReadout();
            }
            if (viewportWindow_->IsPlayCameraActive()) {
                viewportWindow_->SetPlayCameraActive(false);
            }
        }
    }
}

void MainWindow::RebuildHierarchy() {
    updatingUi_ = true;
    hierarchyTree_->setUpdatesEnabled(false);
    hierarchyTree_->clear();

    const QString filterRaw = hierarchySearchEdit_ ? hierarchySearchEdit_->text().trimmed().toLower() : QString();
    const bool filtering = !filterRaw.isEmpty();
    const bool tagOnly = filterRaw.startsWith('#');
    const QString filterNeedle = tagOnly ? filterRaw.mid(1) : filterRaw;

    auto makeItem = [&](const Entity& entity, QTreeWidgetItem* parentItem) -> QTreeWidgetItem* {
        auto* item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(hierarchyTree_);
        item->setData(0, Qt::UserRole, entity.id);
        item->setText(0, QString::fromStdString(entity.name));
        item->setIcon(0, EntityNodeIcon(entity, 16));
        QString typeLabel = PrimitiveTypeName(entity.primitive);
        if (!entity.tag.empty()) {
            typeLabel += " · #" + QString::fromStdString(entity.tag);
        }
        if (entity.script.enabled && !entity.script.scriptPath.empty()) {
            const ScriptLanguage sl = ScriptEngine::DetectLanguage(entity.script.scriptPath);
            if (sl == ScriptLanguage::Lua) typeLabel += " · lua";
            else if (sl == ScriptLanguage::Muss) typeLabel += " · muss";
            else if (sl == ScriptLanguage::Blueprint) typeLabel += " · bp";
            item->setToolTip(0, QString::fromStdString("Script: " + entity.script.scriptPath));
        }
        if (entity.animation.enabled && !entity.animation.clipPath.empty()) {
            typeLabel += " · anim";
        }
        item->setText(1, typeLabel);
        Qt::ItemFlags flags = item->flags() | Qt::ItemIsEditable | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable | Qt::ItemIsEnabled;
        if (filtering) {
            flags &= ~(Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
        } else {
            flags |= Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
        }
        item->setFlags(flags);
        item->setCheckState(0, entity.visible ? Qt::Checked : Qt::Unchecked);
        return item;
    };

    QTreeWidgetItem* selectedItem = nullptr;
    if (filtering) {
        for (const Entity& entity : scene_.Entities()) {
            const QString n = QString::fromStdString(entity.name).toLower();
            const QString t = QString::fromStdString(entity.tag).toLower();
            const bool match = tagOnly ? t.contains(filterNeedle) : (n.contains(filterNeedle) || t.contains(filterNeedle));
            if (!match) continue;
            QTreeWidgetItem* item = makeItem(entity, nullptr);
            if (entity.id == selectedEntityId_) selectedItem = item;
        }
    } else {
        std::unordered_map<uint32_t, std::vector<const Entity*>> childrenMap;
        childrenMap.reserve(scene_.Entities().size());
        std::vector<const Entity*> roots;
        for (const Entity& entity : scene_.Entities()) {
            if (entity.parentId != 0 && scene_.FindEntity(entity.parentId)) {
                childrenMap[entity.parentId].push_back(&entity);
            } else {
                roots.push_back(&entity);
            }
        }
        std::function<void(const Entity*, QTreeWidgetItem*)> addRec = [&](const Entity* e, QTreeWidgetItem* parentItem) {
            QTreeWidgetItem* item = makeItem(*e, parentItem);
            if (e->id == selectedEntityId_) selectedItem = item;
            auto it = childrenMap.find(e->id);
            if (it != childrenMap.end()) {
                for (const Entity* ch : it->second) addRec(ch, item);
            }
            item->setExpanded(true);
        };
        for (const Entity* r : roots) addRec(r, nullptr);
    }

    if (selectedItem) {
        hierarchyTree_->setCurrentItem(selectedItem);
    }
    hierarchyTree_->setUpdatesEnabled(true);
    updatingUi_ = false;
}

void MainWindow::RefreshEntityTransformReadout() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    // Avoid overwriting a spinbox while the user is actively typing in it.
    for (int i = 0; i < 3; ++i) {
        if (posSpins_[i]->hasFocus() || rotSpins_[i]->hasFocus() || scaleSpins_[i]->hasFocus()) {
            return;
        }
    }
    updatingUi_ = true;
    for (int i = 0; i < 3; ++i) {
        posSpins_[i]->setValue(entity->transform.position[i]);
        rotSpins_[i]->setValue(entity->transform.rotationDeg[i]);
        scaleSpins_[i]->setValue(entity->transform.scale[i]);
    }
    updatingUi_ = false;
}

void MainWindow::RefreshInspector() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    const bool hasEntity = (entity != nullptr);

    duplicateAction_->setEnabled(hasEntity);
    compressMeshAction_->setEnabled(hasEntity);
    deleteAction_->setEnabled(hasEntity);
    focusAction_->setEnabled(hasEntity);

    if (!hasEntity) {
        entityInspectorStack_->setCurrentIndex(0);
        UpdateSimulationUiState();
        return;
    }

    updatingUi_ = true;
    entityInspectorStack_->setCurrentIndex(1);

    entityNameEdit_->setText(QString::fromStdString(entity->name));
    if (entityTagEdit_) entityTagEdit_->setText(QString::fromStdString(entity->tag));
    if (entityParentCombo_) {
        entityParentCombo_->clear();
        entityParentCombo_->addItem(MaterialIcons::Get("folder", QColor("#9ca3af"), 14), "(Root)", 0u);
        int activeIdx = 0;
        for (const Entity& other : scene_.Entities()) {
            if (other.id == entity->id || scene_.IsDescendantOf(other.id, entity->id)) continue;
            const int row = entityParentCombo_->count();
            entityParentCombo_->addItem(EntityNodeIcon(other, 14), QString::fromStdString(other.name), other.id);
            if (other.id == entity->parentId) activeIdx = row;
        }
        entityParentCombo_->setCurrentIndex(activeIdx);
    }
    entityVisibleCheck_->setChecked(entity->visible);
    entityPrimitiveCombo_->setCurrentIndex(static_cast<int>(entity->primitive));
    const bool isCustomMesh = (entity->primitive == PrimitiveType::CustomMesh);
    entityModelPathLabel_->setVisible(isCustomMesh);
    entityModelPathEdit_->setVisible(isCustomMesh);
    entityModelPathEdit_->setText(QString::fromStdString(entity->meshPath));

    for (int i = 0; i < 3; ++i) {
        posSpins_[i]->setValue(entity->transform.position[i]);
        rotSpins_[i]->setValue(entity->transform.rotationDeg[i]);
        scaleSpins_[i]->setValue(entity->transform.scale[i]);
    }

    UpdateColorButtonStyle(baseColorBtn_, entity->material.baseColor);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (matAssetPathEdit_) matAssetPathEdit_->setText(QString::fromStdString(entity->material.materialAssetPath));
    texturePathEdit_->setText(QString::fromStdString(entity->material.texturePath));
    textureClearBtn_->setEnabled(!entity->material.texturePath.empty());
    roughnessSlider_->setValue(qRound(entity->material.roughness * 100.0f));
    roughnessSpin_->setValue(entity->material.roughness);
    metallicSlider_->setValue(qRound(entity->material.metallic * 100.0f));
    metallicSpin_->setValue(entity->material.metallic);
    normalMapEdit_->setText(QString::fromStdString(entity->material.normalMapPath));
    roughMapEdit_->setText(QString::fromStdString(entity->material.roughnessMapPath));
    aoMapEdit_->setText(QString::fromStdString(entity->material.aoMapPath));
    UpdateColorButtonStyle(emissiveColorBtn_, entity->material.emissiveColor);
    emissiveIntSpin_->setValue(entity->material.emissiveIntensity);
    noiseStrSpin_->setValue(entity->material.noiseStrength);
    noiseScaleSpin_->setValue(entity->material.noiseScale);
    UpdateColorButtonStyle(sssColorBtn_, entity->material.sssColor);
    sssStrSpin_->setValue(entity->material.sssStrength);
    planarReflCheck_->setChecked(entity->material.planarReflective);
    reflectivitySpin_->setValue(entity->material.reflectivity);
    if (isWaterCheck_) {
        isWaterCheck_->setChecked(entity->material.isWater);
        waveSpeedSpin_->setValue(entity->material.waveSpeed);
        waveScaleSpin_->setValue(entity->material.waveScale);
        waveStrengthSpin_->setValue(entity->material.waveStrength);
    }

    // Physics
    physEnabledCheck_->setChecked(entity->physics.enabled);
    physMotionCombo_->setCurrentIndex(static_cast<int>(entity->physics.motionType));
    physShapeCombo_->setCurrentIndex(static_cast<int>(entity->physics.shapeType));
    physMassSpin_->setValue(entity->physics.mass);
    physFrictionSpin_->setValue(entity->physics.friction);
    physRestitutionSpin_->setValue(entity->physics.restitution);
    physLinearDampSpin_->setValue(entity->physics.linearDamping);
    physAngularDampSpin_->setValue(entity->physics.angularDamping);
    physSensorCheck_->setChecked(entity->physics.isSensor);
    physGravityFactorSpin_->setValue(entity->physics.gravityFactor);
    physSleepCheck_->setChecked(entity->physics.allowSleeping);
    physBuoyancyCheck_->setChecked(entity->physics.buoyancyEnabled);
    physBuoyancyYSpin_->setValue(entity->physics.buoyancySurfaceY);
    physBuoyancyFactorSpin_->setValue(entity->physics.buoyancyFactor);

    const bool isDynamic = (entity->physics.motionType == PhysicsMotionType::Dynamic);
    physMotionCombo_->setEnabled(entity->physics.enabled);
    physShapeCombo_->setEnabled(entity->physics.enabled);
    physMassSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physFrictionSpin_->setEnabled(entity->physics.enabled);
    physRestitutionSpin_->setEnabled(entity->physics.enabled);
    physLinearDampSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physAngularDampSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physSensorCheck_->setEnabled(entity->physics.enabled);
    physGravityFactorSpin_->setEnabled(entity->physics.enabled && isDynamic);
    physSleepCheck_->setEnabled(entity->physics.enabled && isDynamic);
    physBuoyancyCheck_->setEnabled(entity->physics.enabled && isDynamic);
    physBuoyancyYSpin_->setEnabled(entity->physics.enabled && isDynamic && entity->physics.buoyancyEnabled);
    physBuoyancyFactorSpin_->setEnabled(entity->physics.enabled && isDynamic && entity->physics.buoyancyEnabled);

    // Vehicle
    vehEnabledCheck_->setChecked(entity->vehicle.enabled);
    veh4wdCheck_->setChecked(entity->vehicle.fourWheelDrive);
    vehDriveInputCheck_->setChecked(entity->vehicle.driveFromInput);
    vehWheelRadiusSpin_->setValue(entity->vehicle.wheelRadius);
    vehMaxSteerSpin_->setValue(entity->vehicle.maxSteerAngleDeg);
    vehTorqueSpin_->setValue(entity->vehicle.maxEngineTorque);
    vehBrakeSpin_->setValue(entity->vehicle.maxBrakeTorque);
    vehWheelFLEdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityFL));
    vehWheelFREdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityFR));
    vehWheelRLEdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityRL));
    vehWheelRREdit_->setText(QString::fromStdString(entity->vehicle.wheelEntityRR));

    // Character
    charEnabledCheck_->setChecked(entity->character.enabled);
    charDriveInputCheck_->setChecked(entity->character.driveFromInput);
    charRadiusSpin_->setValue(entity->character.radius);
    charHeightSpin_->setValue(entity->character.height);
    charSpeedSpin_->setValue(entity->character.moveSpeed);
    charJumpSpin_->setValue(entity->character.jumpSpeed);

    // Soft Body
    softEnabledCheck_->setChecked(entity->softBody.enabled);
    softWidthSpin_->setValue(entity->softBody.gridWidth);
    softHeightSpin_->setValue(entity->softBody.gridHeight);
    softSpacingSpin_->setValue(entity->softBody.cellSpacing);
    softPinCheck_->setChecked(entity->softBody.pinTopCorners);

    // Constraint
    ctEnabledCheck_->setChecked(entity->constraint.enabled);
    ctTypeCombo_->setCurrentIndex(static_cast<int>(entity->constraint.type));
    ctTargetEdit_->setText(QString::fromStdString(entity->constraint.targetEntityName));
    for (int i = 0; i < 3; ++i) {
        ctAxisSpins_[i]->setValue(entity->constraint.axis[i]);
    }
    ctLimitMinSpin_->setValue(entity->constraint.limitMin);
    ctLimitMaxSpin_->setValue(entity->constraint.limitMax);

    // Camera
    camEnabledCheck_->setChecked(entity->camera.enabled);
    camMainCheck_->setChecked(entity->camera.isMain);
    camModeCombo_->setCurrentIndex(static_cast<int>(entity->camera.mode));
    camFovSpin_->setValue(entity->camera.fovDeg);
    camTargetCombo_->clear();
    camTargetCombo_->addItem(QString());
    for (const Entity& other : scene_.Entities()) {
        if (other.id != entity->id && !other.name.empty()) {
            camTargetCombo_->addItem(QString::fromStdString(other.name));
        }
    }
    camTargetCombo_->setCurrentText(QString::fromStdString(entity->camera.targetEntityName));
    for (int i = 0; i < 3; ++i) {
        camOffsetSpins_[i]->setValue(entity->camera.followOffset[i]);
        camLookOffsetSpins_[i]->setValue(entity->camera.lookAtOffset[i]);
    }
    camSmoothSpin_->setValue(entity->camera.smoothSpeed);

    // Light
    lightEnabledCheck_->setChecked(entity->light.enabled);
    lightTypeCombo_->setCurrentIndex(static_cast<int>(entity->light.type));
    UpdateColorButtonStyle(lightColorBtn_, entity->light.color);
    lightIntensitySpin_->setValue(entity->light.intensity);
    lightRangeSpin_->setValue(entity->light.range);
    lightSpotAngleSpin_->setValue(entity->light.spotAngleDeg);
    lightCastShadowsCheck_->setChecked(entity->light.castShadows);

    // Audio
    audioEnabledCheck_->setChecked(entity->audio.enabled);
    audioClipEdit_->setText(QString::fromStdString(entity->audio.clipPath));
    audioVolumeSpin_->setValue(entity->audio.volume);
    audioPitchSpin_->setValue(entity->audio.pitch);
    audioLoopCheck_->setChecked(entity->audio.loop);
    audioPlayOnStartCheck_->setChecked(entity->audio.playOnStart);
    audioSpatialCheck_->setChecked(entity->audio.spatial);
    audioMinDistSpin_->setValue(entity->audio.minDistance);
    audioMaxDistSpin_->setValue(entity->audio.maxDistance);

    const bool audioReady = audioEngine_.IsInitialized() && !entity->audio.clipPath.empty();
    audioPlayBtn_->setEnabled(audioReady);
    audioStopBtn_->setEnabled(audioEngine_.IsInitialized());

    // Script (Muss / Lua)
    scriptEnabledCheck_->setChecked(entity->script.enabled);
    scriptPathEdit_->setText(QString::fromStdString(entity->script.scriptPath));
    scriptRunOnStartCheck_->setChecked(entity->script.runOnStart);
    const ScriptLanguage sLang = ScriptEngine::DetectLanguage(entity->script.scriptPath);
    scriptEditBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptRunBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptCheckBtn_->setEnabled(sLang == ScriptLanguage::Muss);
    scriptEmitIrBtn_->setEnabled(sLang == ScriptLanguage::Muss);

    if (parciEnabledCheck_) {
        const ParciEmitterComponent& pc = entity->parci;
        parciEnabledCheck_->setChecked(pc.enabled);
        parciEditPreviewCheck_->setChecked(pc.playInEditMode);
        parciPresetCombo_->setCurrentIndex(static_cast<int>(pc.preset));
        parciEmitShapeCombo_->setCurrentIndex(static_cast<int>(pc.emitShape));
        parciParticleShapeCombo_->setCurrentIndex(static_cast<int>(pc.particleShape));
        parciRateSpin_->setValue(pc.emitRate);
        parciRadiusSpin_->setValue(pc.shapeRadius);
        parciSpeedMinSpin_->setValue(pc.speedMin);
        parciSpeedMaxSpin_->setValue(pc.speedMax);
        parciSizeStartSpin_->setValue(pc.sizeStart);
        parciSizeEndSpin_->setValue(pc.sizeEnd);
        parciGravitySpin_->setValue(pc.gravity);
        parciTurbulenceSpin_->setValue(pc.turbulence);
        parciBounceSpin_->setValue(pc.bounce);
        parciStretchSpin_->setValue(pc.stretch);
        parciAdditiveCheck_->setChecked(pc.additive);
    }

    if (animEnabledCheck_) {
        animEnabledCheck_->setChecked(entity->animation.enabled);
        animClipPathEdit_->setText(QString::fromStdString(entity->animation.clipPath));
        animPlayOnStartCheck_->setChecked(entity->animation.playOnStart);
        animLoopCheck_->setChecked(entity->animation.loop);
        animSpeedSpin_->setValue(entity->animation.speed);
    }

    if (splineEnabledCheck_) {
        splineEnabledCheck_->setChecked(entity->spline.enabled);
        splineClosedCheck_->setChecked(entity->spline.closedLoop);
        splineFollowCheck_->setChecked(entity->spline.followInPlay);
        splineOrientCheck_->setChecked(entity->spline.orientToPath);
        splinePingPongCheck_->setChecked(entity->spline.pingPong);
        splineSpeedSpin_->setValue(entity->spline.speed);
        splinePointsLabel_->setText(QString("%1 points").arg(static_cast<int>(entity->spline.points.size())));
    }

    if (uiEnabledCheck_) {
        uiEnabledCheck_->setChecked(entity->ui.enabled);
        uiTypeCombo_->setCurrentIndex(std::clamp(static_cast<int>(entity->ui.type), 0, 3));
        uiXSpin_->setValue(entity->ui.x);
        uiYSpin_->setValue(entity->ui.y);
        uiWSpin_->setValue(entity->ui.width);
        uiHSpin_->setValue(entity->ui.height);
        uiTextEdit_->setText(QString::fromStdString(entity->ui.text));
        uiValueSpin_->setValue(entity->ui.value);
        uiFontScaleSpin_->setValue(entity->ui.fontScale);
        uiShowInEditCheck_->setChecked(entity->ui.showInEdit);
        auto styleBtn = [](QPushButton* btn, const std::array<float, 4>& c, const char* label) {
            const QColor qc = QColor::fromRgbF(c[0], c[1], c[2]);
            const QColor fg = (qc.lightnessF() > 0.55) ? QColor(15, 20, 28) : QColor(240, 244, 250);
            btn->setText(label);
            btn->setStyleSheet(QString("QPushButton { background: %1; color: %2; border-radius: 4px; padding: 3px 6px; }").arg(qc.name(), fg.name()));
        };
        styleBtn(uiBgColorBtn_, entity->ui.color, "BG");
        styleBtn(uiAccentColorBtn_, entity->ui.accentColor, "Accent");
    }
    if (aiEnabledCheck_) {
        aiEnabledCheck_->setChecked(entity->ai.enabled);
        aiBehaviorCombo_->setCurrentIndex(std::clamp(static_cast<int>(entity->ai.behaviorMode), 0, 3));
        aiSightRangeSpin_->setValue(entity->ai.sightRange);
        aiSightAngleSpin_->setValue(entity->ai.sightHalfAngleDeg);
        aiHearingRangeSpin_->setValue(entity->ai.hearingRange);
        aiMoveSpeedSpin_->setValue(entity->ai.moveSpeed);
        aiStimulusCheck_->setChecked(entity->ai.isStimulusSource);
        aiPatrolTargetEdit_->setText(QString::fromStdString(entity->ai.patrolTargetName));
        aiTeamSpin_->setValue(entity->ai.teamId);
    }
    if (spEnabledCheck_) {
        spEnabledCheck_->setChecked(entity->sprite.enabled);
        spTexEdit_->setText(QString::fromStdString(entity->sprite.texturePath));
        spColsSpin_->setValue(entity->sprite.cols);
        spRowsSpin_->setValue(entity->sprite.rows);
        spFpsSpin_->setValue(entity->sprite.fps);
        spFrameSpin_->setValue(entity->sprite.frame);
        spWidthSpin_->setValue(entity->sprite.width);
        spHeightSpin_->setValue(entity->sprite.height);
        spBillboardCheck_->setChecked(entity->sprite.billboard);
        spPlayingCheck_->setChecked(entity->sprite.playing);
    }

    updatingUi_ = false;
    UpdateSimulationUiState();
}

void MainWindow::RefreshLightingControls() {
    updatingUi_ = true;
    const LightingSettings& l = scene_.Lighting();
    sunAzimuthSpin_->setValue(l.sunAzimuthDeg);
    sunElevationSpin_->setValue(l.sunElevationDeg);
    if (timeOfDaySpin_) {
        timeOfDaySpin_->setValue(l.timeOfDayHours);
        dayCycleCheck_->setChecked(l.dayCycleEnabled);
        dayCycleSpeedSpin_->setValue(l.dayCycleSpeed);
    }
    sunIntensitySpin_->setValue(l.sunIntensity);
    ambientIntensitySpin_->setValue(l.ambientIntensity);
    UpdateColorButtonStyle(sunColorBtn_, l.sunColor);
    UpdateColorButtonStyle(bgColorBtn_, l.backgroundColor);
    shadowsEnabledCheck_->setChecked(l.shadowsEnabled);
    shadowStrengthSpin_->setValue(l.shadowStrength);
    bloomEnabledCheck_->setChecked(l.bloomEnabled);
    bloomThresholdSpin_->setValue(l.bloomThreshold);
    bloomIntensitySpin_->setValue(l.bloomIntensity);
    planarReflGlobalCheck_->setChecked(l.planarReflectionEnabled);
    acesEnabledCheck_->setChecked(l.acesEnabled);
    exposureSpin_->setValue(l.exposure);
    if (skyEnabledCheck_) skyEnabledCheck_->setChecked(l.skyEnabled);
    if (cloudsEnabledCheck_) cloudsEnabledCheck_->setChecked(l.cloudsEnabled);
    if (cloudCoverageSpin_) cloudCoverageSpin_->setValue(l.cloudCoverage);
    if (cloudDensitySpin_) cloudDensitySpin_->setValue(l.cloudDensity);
    if (cloudAltitudeSpin_) cloudAltitudeSpin_->setValue(l.cloudAltitude);
    if (cloudWindSpin_) cloudWindSpin_->setValue(l.cloudWindSpeed);
    if (ssaoEnabledCheck_) ssaoEnabledCheck_->setChecked(l.ssaoEnabled);
    if (ssaoIntensitySpin_) ssaoIntensitySpin_->setValue(l.ssaoIntensity);
    if (ssaoRadiusSpin_) ssaoRadiusSpin_->setValue(l.ssaoRadius);
    if (colorSaturationSpin_) colorSaturationSpin_->setValue(l.colorSaturation);
    if (colorContrastSpin_) colorContrastSpin_->setValue(l.colorContrast);
    if (colorTempSpin_) colorTempSpin_->setValue(l.colorTemperature);
    if (vignetteSpin_) vignetteSpin_->setValue(l.vignetteIntensity);
    if (sunShaftSpin_) sunShaftSpin_->setValue(l.sunShaftIntensity);
    updatingUi_ = false;
}

void MainWindow::RefreshWorldControls() {
    updatingUi_ = true;
    const auto& g = scene_.Physics().gravity;
    for (int i = 0; i < 3; ++i) {
        gravitySpins_[i]->setValue(g[i]);
    }
    if (audioEngine_.IsInitialized()) {
        const AudioDeviceInfo& info = audioEngine_.DeviceInfo();
        audioDeviceLabel_->setText(QString::fromStdString(info.name));
        audioFormatLabel_->setText(QString("%1 Hz | %2 ch").arg(info.sampleRate).arg(info.channels));
        masterVolumeSlider_->setValue(qRound(audioEngine_.MasterVolume() * 100.0f));
        masterVolumeSpin_->setValue(audioEngine_.MasterVolume());
        masterVolumeSlider_->setEnabled(true);
        masterVolumeSpin_->setEnabled(true);
        testToneBtn_->setEnabled(true);
        stopAllAudioBtn_->setEnabled(true);
    } else {
        audioDeviceLabel_->setText("Unavailable");
        audioFormatLabel_->setText("-");
        masterVolumeSlider_->setEnabled(false);
        masterVolumeSpin_->setEnabled(false);
        testToneBtn_->setEnabled(false);
        stopAllAudioBtn_->setEnabled(false);
    }
    if (worldPhysXExtraLabel_) {
        worldPhysXExtraLabel_->setText(QString("%1 veh | %2 char | %3 sb | %4 ct | %5 rag")
            .arg(physicsWorld_.VehicleCount())
            .arg(physicsWorld_.CharacterCount())
            .arg(physicsWorld_.SoftBodyCount())
            .arg(physicsWorld_.ConstraintCount())
            .arg(physicsWorld_.RagdollCount()));
    }
    if (inputStatusLabel_) {
        inputStatusLabel_->setText(inputSystem_.IsInitialized()
            ? QString::fromStdString(inputSystem_.BackendVersion())
            : QString("Unavailable"));
    }
    if (inputGamepadLabel_) {
        const uint32_t gpCount = inputSystem_.GamepadCount();
        if (gpCount > 0) {
            inputGamepadLabel_->setText(QString("%1 (%2)").arg(QString::fromStdString(inputSystem_.GetGamepad(0).name)).arg(gpCount));
        } else {
            inputGamepadLabel_->setText("None (KB/Mouse ready)");
        }
    }
    if (mussStatusLabel_) {
        mussStatusLabel_->setText(QString::fromStdString(scriptEngine_.MussFfiVersion()));
    }
    if (luaStatusLabel_) {
        luaStatusLabel_->setText(scriptEngine_.IsLuaReady() ? QString("Lua 5.4.7 (embedded)") : QString("Unavailable"));
    }
    updatingUi_ = false;
}

void MainWindow::UpdateColorButtonStyle(QPushButton* button, const std::array<float, 3>& rgb) {
    const QColor c = ArrayToQColor(rgb);
    const QColor textCol = (c.lightnessF() > 0.55) ? QColor(0x11, 0x13, 0x18) : QColor(0xf4, 0xf6, 0xf9);
    button->setText(c.name().toUpper());
    button->setStyleSheet(QString(
        "QPushButton { background-color: %1; color: %2; border: none; border-radius: 5px; font-weight: 600; }")
        .arg(c.name(), textCol.name()));
}

void MainWindow::SelectEntity(uint32_t id, bool syncTree) {
    selectedEntityId_ = id;
    if (viewportWindow_) {
        viewportWindow_->SetSelectedEntityId(id);
    }

    if (syncTree) {
        updatingUi_ = true;
        QTreeWidgetItem* target = nullptr;
        QTreeWidgetItemIterator it(hierarchyTree_);
        while (*it) {
            if ((*it)->data(0, Qt::UserRole).toUInt() == id) {
                target = *it;
                break;
            }
            ++it;
        }
        hierarchyTree_->setCurrentItem(target);
        updatingUi_ = false;
    }

    if (timelineWidget_) {
        timelineWidget_->SetSceneContext(&scene_, id);
    }

    RefreshInspector();
}

void MainWindow::MarkDirty(bool dirty) {
    isDirty_ = dirty;
    UpdateWindowTitle();
}

void MainWindow::UpdateWindowTitle() {
    QString name = currentScenePath_.empty()
        ? QString("Untitled")
        : QFileInfo(QString::fromStdString(currentScenePath_)).fileName();
    QString prefix = QString("Pi Engine");
    if (!currentProjectName_.empty()) {
        prefix += QString("  ·  %1").arg(QString::fromStdString(currentProjectName_));
    }
    const QString fullTitle = QString("%1 - %2%3").arg(prefix, name, isDirty_ ? "*" : "");
    setWindowTitle(fullTitle);
    if (titleBar_) {
        titleBar_->SetTitleText(QString("%1  ·  %2%3").arg(prefix, name, isDirty_ ? "*" : ""));
    }
}

void MainWindow::OpenProject(const ProjectInfo& project) {
    currentProjectDir_ = project.rootDir.toStdString();
    currentProjectName_ = project.name.toStdString();
    scriptEngine_.SetProjectRoot(currentProjectDir_);
    if (!project.rootDir.isEmpty()) {
        DX12Renderer::SetShaderCacheDir(
            QDir::cleanPath(QDir(project.rootDir).filePath("Compiled/ShaderCache")).toStdString());
    }
    if (!project.startupScene.isEmpty() && QFileInfo::exists(project.startupScene)) {
        OpenScenePath(project.startupScene.toStdString());
    } else {
        UpdateWindowTitle();
    }
    if (filePanel_ && !currentProjectDir_.empty()) {
        filePanel_->SetRootDirectory(QString::fromStdString(currentProjectDir_));
    }
    if (timelineWidget_ && !currentProjectDir_.empty()) {
        timelineWidget_->SetProjectDirectory(currentProjectDir_);
    }
    if (filmRailWidget_ && !currentProjectDir_.empty()) {
        filmRailWidget_->SetProjectDirectory(QString::fromStdString(currentProjectDir_));
        filmRailWidget_->SyncFromScene();
    }
    Logger::Instance().Info("Opened project: " + currentProjectName_ + " (" + currentProjectDir_ + ")");
}

bool MainWindow::ConfirmDiscardChanges() {
    if (!isDirty_) {
        return true;
    }
    const auto result = QMessageBox::question(
        this,
        "Unsaved Changes",
        "The current scene has unsaved changes. Save before continuing?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (result == QMessageBox::Cancel) {
        return false;
    }
    if (result == QMessageBox::Save) {
        OnSaveScene();
        return !isDirty_;
    }
    return true;
}

bool MainWindow::SaveSceneToPath(const std::string& path) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before saving the scene.");
        return false;
    }
    std::string error;
    if (!SceneSerializer::SaveToFile(scene_, path, error)) {
        Logger::Instance().Error(error);
        QMessageBox::critical(this, "Save Failed", QString::fromStdString(error));
        return false;
    }
    currentScenePath_ = path;
    MarkDirty(false);
    Logger::Instance().Info("Saved scene: " + path + " (" + std::to_string(scene_.Entities().size()) + " entities)");
    return true;
}

void MainWindow::PushUndoSnapshot(const std::string& label) {
    if (simState_ != SimulationState::Edit) {
        return;
    }
    SceneSnapshot snap;
    snap.entities = scene_.Entities();
    snap.nextId = scene_.NextId();
    snap.lighting = scene_.Lighting();
    snap.physics = scene_.Physics();
    snap.selectedEntityId = selectedEntityId_;
    snap.label = label.empty() ? "Scene Edit" : label;

    constexpr size_t kMaxUndo = 64;
    if (undoStack_.size() >= kMaxUndo) {
        undoStack_.erase(undoStack_.begin());
    }
    undoStack_.push_back(std::move(snap));
    redoStack_.clear();
    UpdateUndoRedoActions();
    RefreshHistoryView();
}

void MainWindow::ApplySnapshot(const SceneSnapshot& snap) {
    scene_.ReplaceContents(snap.entities, snap.nextId, snap.lighting, snap.physics);
    selectedEntityId_ = scene_.FindEntity(snap.selectedEntityId) ? snap.selectedEntityId : 0;
    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    SelectEntity(selectedEntityId_, true);
    MarkDirty(true);
    UpdateUndoRedoActions();
    RefreshHistoryView();
}

void MainWindow::UpdateUndoRedoActions() {
    const bool editable = (simState_ == SimulationState::Edit);
    if (undoAction_) undoAction_->setEnabled(editable && !undoStack_.empty());
    if (redoAction_) redoAction_->setEnabled(editable && !redoStack_.empty());
}

void MainWindow::OnUndo() {
    if (simState_ != SimulationState::Edit || undoStack_.empty()) {
        return;
    }
    SceneSnapshot current;
    current.entities = scene_.Entities();
    current.nextId = scene_.NextId();
    current.lighting = scene_.Lighting();
    current.physics = scene_.Physics();
    current.selectedEntityId = selectedEntityId_;
    redoStack_.push_back(std::move(current));

    SceneSnapshot prev = std::move(undoStack_.back());
    undoStack_.pop_back();
    ApplySnapshot(prev);
    Logger::Instance().Info("Undo applied.");
}

void MainWindow::OnRedo() {
    if (simState_ != SimulationState::Edit || redoStack_.empty()) {
        return;
    }
    SceneSnapshot current;
    current.entities = scene_.Entities();
    current.nextId = scene_.NextId();
    current.lighting = scene_.Lighting();
    current.physics = scene_.Physics();
    current.selectedEntityId = selectedEntityId_;
    undoStack_.push_back(std::move(current));

    SceneSnapshot next = std::move(redoStack_.back());
    redoStack_.pop_back();
    ApplySnapshot(next);
    Logger::Instance().Info("Redo applied.");
}

void MainWindow::UpdateHudOverlayText() {
    if (!viewportWindow_) return;
    const RenderStats& s = viewportWindow_->RendererStats();
    std::string aaTag;
    if (s.dlssMode != DlssMode::Off) {
        aaTag = std::string(" · DLSS ") + DlssModeName(s.dlssMode) +
            " (" + std::to_string(s.renderWidth) + "x" + std::to_string(s.renderHeight) + ")";
    } else if (s.msaaSamples > 1) {
        aaTag = " · " + std::to_string(s.msaaSamples) + "x MSAA";
    } else {
        aaTag = " · AA Off";
    }
    std::string header = "Pi Engine · DX12 " + s.featureLevel + aaTag;
    std::vector<std::string> lines;
    if (simState_ == SimulationState::Edit) {
        std::string editLine = "Mode: EDIT | Visible: " + std::to_string(s.visibleEntities) +
                               " | Culled: " + std::to_string(s.culledEntities) +
                               " | Tex: " + std::to_string(s.loadedTextures);
        if (viewportWindow_->LockedEntityId() != 0) {
            if (const Entity* locked = scene_.FindEntity(viewportWindow_->LockedEntityId())) {
                editLine += " | Cam Lock: " + locked->name;
            }
        }
        lines.push_back(std::move(editLine));
    } else {
        lines.push_back(
            std::string("Mode: ") + (simState_ == SimulationState::Playing ? "PLAY" : "PAUSE") +
            " | PhysX Bodies: " + std::to_string(physicsWorld_.ActiveBodyCount()) + "/" +
            std::to_string(physicsWorld_.BodyCount()) +
            " | SDL3 Pad: " + std::to_string(inputSystem_.GamepadCount()));
        if (physicsWorld_.VehicleCount() > 0) {
            for (const Entity& e : scene_.Entities()) {
                if (e.vehicle.enabled) {
                    const VehicleTelemetry vt = physicsWorld_.GetVehicleTelemetry(e.id);
                    if (vt.valid) {
                        char vbuf[160]{};
                        std::snprintf(vbuf, sizeof(vbuf), "Vehicle: %.1f km/h | Gear %d | %.0f RPM | Wheels %d/4",
                            vt.speedKmh, vt.gear, vt.engineRpm, vt.groundedWheels);
                        lines.push_back(vbuf);
                    }
                    break;
                }
            }
        }
    }
    viewportWindow_->SetHudOverlayInfo(header, std::move(lines));
}

void MainWindow::OnNewScene() {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    if (!ConfirmDiscardChanges()) {
        return;
    }
    const QString emptyTpl = ProjectManager::StarterTemplatePath("EmptyWorld/Scenes/Main.piscene");
    std::string tplErr;
    if (emptyTpl.isEmpty() || !SceneSerializer::LoadFromFile(scene_, emptyTpl.toStdString(), tplErr)) {
        scene_.ResetToDefault();
    }
    undoStack_.clear();
    redoStack_.clear();
    UpdateUndoRedoActions();
    if (viewportWindow_) {
        viewportWindow_->SetGrassEnabled(false);
        viewportWindow_->SetGrassMask("", 900.0f);
        viewportWindow_->SetGrassHeightmap("", 60.0f, 0.0f, 22.0f);
    }
    lastTerrainHeightmapPath_.clear();
    scene_.Lighting().grassEnabled = false;
    scene_.Lighting().grassHeightmapPath.clear();
    if (viewportWindow_) {
        viewportWindow_->SetLockedEntityId(0);
        viewportWindow_->SetDebugNavPath({});
    }
    currentScenePath_.clear();
    selectedEntityId_ = 0;
    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    for (const Entity& e : scene_.Entities()) {
        if (e.primitive == PrimitiveType::Cube) {
            SelectEntity(e.id, true);
            break;
        }
    }
    MarkDirty(false);
    Logger::Instance().Info("Created new default scene.");
}

void MainWindow::OnOpenScene() {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    if (!ConfirmDiscardChanges()) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Open Pi Scene",
        currentProjectDir_.empty() ? QString() : QString::fromStdString(currentProjectDir_),
        "Pi Scene (*.piscene);;All Files (*.*)");
    if (path.isEmpty()) {
        return;
    }

    OpenScenePath(path.toStdString());
}

bool MainWindow::OpenScenePath(const std::string& path) {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    std::string error;
    if (!SceneSerializer::LoadFromFile(scene_, path, error)) {
        Logger::Instance().Error(error);
        QMessageBox::critical(this, "Open Failed", QString::fromStdString(error));
        return false;
    }

    currentScenePath_ = path;
    undoStack_.clear();
    redoStack_.clear();
    UpdateUndoRedoActions();
    {
        const auto& l = scene_.Lighting();
        lastTerrainHeightmapPath_ = l.grassHeightmapPath;
        lastTerrainHalfExtent_ = l.grassHalfExtent;
        lastTerrainMaxHeight_ = l.grassMaxY;
        if (viewportWindow_) {
            viewportWindow_->SetLockedEntityId(0);
            viewportWindow_->SetDebugNavPath({});
            if (l.grassEnabled) {
                if (!l.grassHeightmapPath.empty()) {
                    viewportWindow_->SetGrassHeightmap(l.grassHeightmapPath, l.grassHalfExtent, l.grassMinY, l.grassMaxY);
                }
                viewportWindow_->SetGrassEnabled(true);
            } else {
                viewportWindow_->SetGrassEnabled(false);
            }
        }
    }
    selectedEntityId_ = scene_.Entities().empty() ? 0 : scene_.Entities().front().id;
    RebuildHierarchy();
    RefreshLightingControls();
    RefreshWorldControls();
    SelectEntity(selectedEntityId_, true);
    MarkDirty(false);
    if (currentProjectDir_.empty()) {
        const QFileInfo fi(QString::fromStdString(currentScenePath_));
        QDir dir = fi.dir();
        if (dir.dirName().compare("Scenes", Qt::CaseInsensitive) == 0) dir.cdUp();
        scriptEngine_.SetProjectRoot(dir.absolutePath().toStdString());
        DX12Renderer::SetShaderCacheDir(
            QDir::cleanPath(dir.filePath("Compiled/ShaderCache")).toStdString());
        if (filePanel_) {
            filePanel_->SetRootDirectory(dir.absolutePath());
        }
    } else {
        scriptEngine_.SetProjectRoot(currentProjectDir_);
    }
    RefreshScriptWatcher();
    Logger::Instance().Info("Opened scene: " + currentScenePath_ +
        " (" + std::to_string(scene_.Entities().size()) + " entities)");
    return true;
}

void MainWindow::OnSaveScene() {
    if (currentScenePath_.empty()) {
        OnSaveSceneAs();
        return;
    }
    SaveSceneToPath(currentScenePath_);
}

void MainWindow::OnSaveSceneAs() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before saving the scene.");
        return;
    }
    const QString defaultSave = !currentScenePath_.empty()
        ? QString::fromStdString(currentScenePath_)
        : (!currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Scenes/Main.piscene")
            : QString("scene.piscene"));
    const QString path = QFileDialog::getSaveFileName(
        this,
        "Save Pi Scene",
        defaultSave,
        "Pi Scene (*.piscene)");
    if (path.isEmpty()) {
        return;
    }
    SaveSceneToPath(path.toStdString());
}

void MainWindow::OnAutoSaveTimeout() {
    if (simState_ != SimulationState::Edit || !isDirty_) {
        return;
    }
    if (scene_.Entities().empty() && currentScenePath_.empty()) {
        return;
    }

    QString dirPath;
    if (!currentProjectDir_.empty()) {
        dirPath = QDir(QString::fromStdString(currentProjectDir_)).filePath("Autosaves");
    } else if (!currentScenePath_.empty()) {
        dirPath = QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Autosaves");
    } else {
        dirPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/Autosaves";
    }
    QDir().mkpath(dirPath);

    const QString stem = currentScenePath_.empty()
        ? QString("untitled")
        : QFileInfo(QString::fromStdString(currentScenePath_)).completeBaseName();
    const QString outPath = QDir(dirPath).filePath(stem + "_autosave.piscene");

    std::string err;
    if (SceneSerializer::SaveToFile(scene_, outPath.toStdString(), err)) {
        lastAutoSavePath_ = outPath.toStdString();
        QSettings("PiEngine", "Editor").setValue("autosave/lastPath", outPath);
        if (statusBar()) {
            statusBar()->showMessage(
                QString("Auto-saved at %1").arg(QDateTime::currentDateTime().toString("HH:mm:ss")),
                4000);
        }
        Logger::Instance().Info("[AutoSave] Saved recovery snapshot: " + lastAutoSavePath_);
    } else {
        Logger::Instance().Warn("[AutoSave] Failed: " + err);
    }
}

void MainWindow::OnRestoreAutoSave() {
    if (simState_ != SimulationState::Edit) {
        OnStopSimulation();
    }
    QString initialDir;
    if (!lastAutoSavePath_.empty()) {
        initialDir = QFileInfo(QString::fromStdString(lastAutoSavePath_)).absolutePath();
    } else if (!currentProjectDir_.empty()) {
        initialDir = QDir(QString::fromStdString(currentProjectDir_)).filePath("Autosaves");
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Restore Auto-Save Snapshot",
        initialDir,
        "Pi Scene (*.piscene);;All Files (*.*)");
    if (path.isEmpty()) return;
    if (OpenScenePath(path.toStdString())) {
        // Mark dirty so Save prompts the user to save back to the real scene path instead of overwriting the autosave.
        currentScenePath_.clear();
        MarkDirty(true);
        Logger::Instance().Info("[AutoSave] Restored snapshot: " + path.toStdString());
    }
}

void MainWindow::OnExportStandaloneGame() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before exporting the game.");
        return;
    }
    if (currentScenePath_.empty()) {
        OnSaveSceneAs();
        if (currentScenePath_.empty()) return;
    } else if (isDirty_) {
        SaveSceneToPath(currentScenePath_);
    }
    const QString title = currentProjectName_.empty()
        ? QFileInfo(QString::fromStdString(currentScenePath_)).completeBaseName()
        : QString::fromStdString(currentProjectName_);
    ExportGameDialog dlg(
        title,
        QString::fromStdString(currentScenePath_),
        QString::fromStdString(currentProjectDir_),
        this);
    dlg.exec();
}

void MainWindow::OnExportPackage() {
    const QString outPath = QFileDialog::getSaveFileName(
        this,
        "Export Pi Package",
        QString("game.pipak"),
        "Pi Package (*.pipak)");
    if (outPath.isEmpty()) {
        return;
    }

    QTemporaryFile tempFile;
    if (!tempFile.open()) {
        const std::string err = "Failed to create temporary scene file for packaging.";
        Logger::Instance().Error(err);
        QMessageBox::critical(this, "Export Failed", QString::fromStdString(err));
        return;
    }
    const std::string tempPath = tempFile.fileName().toStdString();
    tempFile.close();

    std::string error;
    if (!SceneSerializer::SaveToFile(scene_, tempPath, error)) {
        Logger::Instance().Error(error);
        QMessageBox::critical(this, "Export Failed", QString::fromStdString(error));
        return;
    }

    const std::string sceneEntryName = currentScenePath_.empty()
        ? "scenes/main.piscene"
        : ("scenes/" + std::filesystem::path(currentScenePath_).filename().string());

    const std::string outPathStd = outPath.toStdString();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    auto entriesPtr = std::make_shared<std::vector<PakEntryInfo>>();
    RunAsyncJob("Packing .pipak archive",
        [tempPath, sceneEntryName, outPathStd, okPtr, errPtr, entriesPtr]() {
            *okPtr = Packer::PackFiles({{tempPath, sceneEntryName}}, outPathStd, *errPtr);
            if (*okPtr) {
                std::string listErr;
                Packer::ListArchive(outPathStd, *entriesPtr, listErr);
            }
            std::error_code ec;
            std::filesystem::remove(tempPath, ec);
        },
        [this, outPathStd, okPtr, errPtr, entriesPtr]() {
            if (!*okPtr) {
                Logger::Instance().Error("Package export failed: " + *errPtr);
                QMessageBox::critical(this, "Export Failed", QString::fromStdString(*errPtr));
                return;
            }
            if (entriesPtr->empty()) {
                Logger::Instance().Info("Exported package: " + outPathStd);
                return;
            }
            const auto& e = entriesPtr->front();
            const char* method = (e.compression == PakCompression::ZlibDeflate) ? "zlib" : "raw";
            const double ratio = (e.uncompressedSize > 0)
                ? (100.0 * static_cast<double>(e.compressedSize) / static_cast<double>(e.uncompressedSize))
                : 100.0;
            char summary[320]{};
            std::snprintf(summary, sizeof(summary),
                "Exported package: %s (%llu -> %llu bytes, %.1f%% %s, CRC32 0x%08X)",
                outPathStd.c_str(),
                static_cast<unsigned long long>(e.uncompressedSize),
                static_cast<unsigned long long>(e.compressedSize),
                ratio, method, e.crc32);
            Logger::Instance().Info(summary);
        });
}

void MainWindow::OnSaveScreenshot() {
    const QString path = QFileDialog::getSaveFileName(
        this,
        "Save Viewport Screenshot (PNG)",
        QString("pi_screenshot.png"),
        "PNG Image (*.png)");
    if (path.isEmpty()) {
        return;
    }
    if (viewportWindow_) {
        viewportWindow_->RequestScreenshot(path.toStdString());
    }
}

void MainWindow::OnAddPrimitive(PrimitiveType type) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before modifying entities.");
        return;
    }
    PushUndoSnapshot();
    Entity& created = scene_.CreateEntity(PrimitiveTypeName(type), type);
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(created.id, true);
    Logger::Instance().Info("Added entity '" + created.name + "' (" + PrimitiveTypeName(type) + ").");
}

void MainWindow::OnImportModel() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before importing models.");
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Import 3D Model, Fab or Unreal Asset",
        QString(),
        "3D Models & Archives (*.zip *.uasset *.gltf *.glb *.fbx *.obj *.usd *.usda *.usdc *.usdz *.abc *.drc);;Fab / Unreal Assets (*.uasset *.zip);;ZIP Archives (*.zip);;glTF / GLB (*.gltf *.glb);;FBX (*.fbx);;OBJ (*.obj);;OpenUSD (*.usd *.usda *.usdc *.usdz);;Alembic (*.abc);;Draco (*.drc);;All Files (*.*)");
    if (path.isEmpty()) {
        return;
    }
    SpawnModelFromPath(path.toStdString());
}

void MainWindow::OnCompressSelectedMeshDraco() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }

    MeshData meshData;
    std::string error;
    if (entity->primitive == PrimitiveType::CustomMesh) {
        auto loaded = ModelLoader::LoadCached(entity->meshPath, error);
        if (!loaded) {
            QMessageBox::critical(this, "Compress Failed", QString::fromStdString(error));
            return;
        }
        meshData = *loaded;
    } else {
        meshData = MeshGenerator::CreatePrimitive(entity->primitive);
    }

    const QString outPath = QFileDialog::getSaveFileName(
        this,
        "Export Draco Compressed Mesh",
        QString::fromStdString(entity->name + ".drc"),
        "Draco Mesh (*.drc)");
    if (outPath.isEmpty()) {
        return;
    }

    const std::string entName = entity->name;
    const std::string outStd = outPath.toStdString();
    auto statsPtr = std::make_shared<DracoStats>();
    auto okPtr = std::make_shared<bool>(false);
    auto errPtr = std::make_shared<std::string>();
    RunAsyncJob(QString("Draco Compressing '%1'").arg(QString::fromStdString(entName)),
        [meshData, outStd, statsPtr, okPtr, errPtr]() {
            *okPtr = MeshCompressor::SaveDracoFile(meshData, outStd, *statsPtr, *errPtr);
        },
        [this, entName, outStd, statsPtr, okPtr, errPtr]() {
            if (!*okPtr) {
                Logger::Instance().Error("Draco export failed: " + *errPtr);
                QMessageBox::critical(this, "Draco Export Failed", QString::fromStdString(*errPtr));
                return;
            }
            const DracoStats& stats = *statsPtr;
            const double ratio = (stats.rawBytes > 0)
                ? (100.0 * static_cast<double>(stats.compressedBytes) / static_cast<double>(stats.rawBytes))
                : 100.0;
            char buf[320]{};
            std::snprintf(buf, sizeof(buf),
                "Draco compressed '%s' -> %s (%zu -> %zu bytes, %.1f%%, %u verts, %u tris)",
                entName.c_str(), outStd.c_str(),
                stats.rawBytes, stats.compressedBytes, ratio,
                stats.vertexCount, stats.triangleCount);
            Logger::Instance().Info(buf);
        });
}

void MainWindow::OnDuplicateSelected() {
    if (simState_ != SimulationState::Edit) {
        return;
    }
    const auto ids = GetSelectedEntityIds();
    if (ids.empty()) return;
    PushUndoSnapshot(ids.size() > 1 ? "Duplicate Entities" : "Duplicate Entity");
    uint32_t lastId = 0;
    for (uint32_t id : ids) {
        if (Entity* copy = scene_.DuplicateEntity(id)) {
            lastId = copy->id;
        }
    }
    if (lastId == 0) return;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(lastId, true);
}

void MainWindow::OnDeleteSelected() {
    if (simState_ != SimulationState::Edit) {
        return;
    }
    const auto ids = GetSelectedEntityIds();
    if (ids.empty()) return;
    PushUndoSnapshot(ids.size() > 1 ? "Delete Entities" : "Delete Entity");
    for (uint32_t id : ids) {
        audioEngine_.StopEntityClip(id);
        scene_.DeleteEntity(id);
    }
    MarkDirty(true);
    selectedEntityId_ = 0;
    RebuildHierarchy();
    SelectEntity(0, true);
}

void MainWindow::OnFocusSelected() {
    if (viewportWindow_) {
        viewportWindow_->FocusOnSelected();
    }
}

void MainWindow::OnResetCamera() {
    if (viewportWindow_) {
        viewportWindow_->ResetCamera();
    }
}

void MainWindow::OnHierarchySelectionChanged() {
    if (updatingUi_) {
        return;
    }
    QTreeWidgetItem* item = hierarchyTree_->currentItem();
    const uint32_t id = item ? item->data(0, Qt::UserRole).toUInt() : 0;
    SelectEntity(id, false);
}

void MainWindow::OnHierarchyItemChanged(QTreeWidgetItem* item, int column) {
    if (updatingUi_ || !item || column != 0) {
        return;
    }
    const uint32_t id = item->data(0, Qt::UserRole).toUInt();
    Entity* entity = scene_.FindEntity(id);
    if (!entity) {
        return;
    }

    const std::string newName = item->text(0).trimmed().toStdString();
    const bool newVisible = (item->checkState(0) == Qt::Checked);

    bool changed = false;
    if (!newName.empty() && newName != entity->name) {
        entity->name = newName;
        changed = true;
    }
    if (newVisible != entity->visible) {
        entity->visible = newVisible;
        changed = true;
    }
    if (changed) {
        if (simState_ == SimulationState::Edit) {
            MarkDirty(true);
        }
        if (id == selectedEntityId_) {
            RefreshInspector();
        }
    } else if (newName.empty()) {
        updatingUi_ = true;
        item->setText(0, QString::fromStdString(entity->name));
        updatingUi_ = false;
    }
}

void MainWindow::OnHierarchyContextMenu(const QPoint& pos) {
    const bool hasItem = (hierarchyTree_->itemAt(pos) != nullptr) && (selectedEntityId_ != 0);
    ShowEntityContextMenu(hierarchyTree_->viewport()->mapToGlobal(pos), hasItem);
}

void MainWindow::ShowEntityContextMenu(const QPoint& globalPos, bool includeSelectedActions) {
    QMenu menu(this);
    QMenu* addMenu = menu.addMenu(MaterialIcons::Get("add_box", QColor("#dce0e8"), 16), "Add");
    connect(addMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Cube"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cube); });
    connect(addMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Sphere"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Sphere); });
    connect(addMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Capsule"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Capsule); });
    connect(addMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Cylinder"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Cylinder); });
    connect(addMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Pyramid"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Pyramid); });
    connect(addMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Plane"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Plane); });
    addMenu->addSeparator();
    connect(addMenu->addAction(MaterialIcons::Get("wb_sunny", QColor("#facc15"), 16), "Directional Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Directional); });
    connect(addMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Point Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Point); });
    connect(addMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Spot Light"), &QAction::triggered, this, [this]() { OnAddLightEntity(LightType::Spot); });
    addMenu->addSeparator();
    connect(addMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), 16), "Camera"), &QAction::triggered, this, &MainWindow::OnAddCameraEntity);
    connect(addMenu->addAction(MaterialIcons::Get("movie", QColor("#f472b6"), 16), "Camera Rail (Film Path)"), &QAction::triggered, this, [this]() {
        if (filmRailDock_ && filmRailWidget_) {
            filmRailDock_->show();
            filmRailDock_->raise();
            filmRailWidget_->CreateNewCameraRail();
        }
    });
    connect(addMenu->addAction(MaterialIcons::Get("insert_photo", QColor("#4ade80"), 16), "Sprite 3D"), &QAction::triggered, this, &MainWindow::OnAddSpriteEntity);
    connect(addMenu->addAction(MaterialIcons::Get("folder", QColor("#9ca3af"), 16), "Empty"), &QAction::triggered, this, [this]() { OnAddPrimitive(PrimitiveType::Empty); });
    connect(addMenu->addAction(MaterialIcons::Get("check_box_outline_blank", QColor("#fde047"), 16), "Trigger Zone"), &QAction::triggered, this, &MainWindow::OnAddTriggerEntity);
    connect(addMenu->addAction(MaterialIcons::Get("volume_up", QColor("#c084fc"), 16), "Audio Source"), &QAction::triggered, this, &MainWindow::OnAddAudioSourceEntity);
    connect(addMenu->addAction(MaterialIcons::Get("auto_awesome", QColor("#fb923c"), 16), "Parci Particle Emitter"), &QAction::triggered, this, &MainWindow::OnAddParciEmitterEntity);
    addMenu->addSeparator();
    connect(addMenu->addAction(MaterialIcons::Get("upload_file", QColor("#dce0e8"), 16), "Import Model..."), &QAction::triggered, this, &MainWindow::OnImportModel);

    if (includeSelectedActions && selectedEntityId_ != 0) {
        menu.addSeparator();
        QMenu* scriptMenu = menu.addMenu("Script");
        connect(scriptMenu->addAction("Attach Script / Blueprint..."), &QAction::triggered, this, &MainWindow::OnBrowseScript);
        connect(scriptMenu->addAction("New Blueprint (.piblueprint)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Blueprint); });
        connect(scriptMenu->addAction("New Lua Script (.lua)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Lua); });
        connect(scriptMenu->addAction("New Muss Script (.muss)..."), &QAction::triggered, this, [this]() { OnCreateEntityScript(ScriptLanguage::Muss); });
        if (const Entity* sel = scene_.FindEntity(selectedEntityId_); sel && !sel->script.scriptPath.empty()) {
            scriptMenu->addSeparator();
            connect(scriptMenu->addAction("Edit Script..."), &QAction::triggered, this, &MainWindow::OnEditEntityScript);
            connect(scriptMenu->addAction("Run Script"), &QAction::triggered, this, &MainWindow::OnRunEntityScript);
            connect(scriptMenu->addAction("Detach Script"), &QAction::triggered, this, &MainWindow::OnDetachEntityScript);
        }
        menu.addSeparator();
        connect(menu.addAction("Focus"), &QAction::triggered, this, &MainWindow::OnFocusSelected);
        if (const Entity* sel = scene_.FindEntity(selectedEntityId_)) {
            const QString selQName = QString::fromStdString(sel->name);
            const bool isVpLocked = viewportWindow_ && (viewportWindow_->LockedEntityId() == sel->id);
            QAction* lockVpAct = menu.addAction(isVpLocked
                ? QString("Unlock Camera ('%1')").arg(selQName)
                : QString("Lock Camera to '%1'").arg(selQName));
            lockVpAct->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
            connect(lockVpAct, &QAction::triggered, this, [this, id = sel->id, isVpLocked]() {
                if (viewportWindow_) viewportWindow_->SetLockedEntityId(isVpLocked ? 0 : id);
            });

            Entity* mainCam = nullptr;
            for (Entity& e : scene_.EntitiesMutable()) {
                if (e.camera.enabled && e.camera.isMain) {
                    mainCam = &e;
                    break;
                }
            }
            if (mainCam && mainCam->id != sel->id) {
                const bool isMainLockedHere = (mainCam->camera.mode == CameraMode::LookAt &&
                                               mainCam->camera.targetEntityName == sel->name);
                QAction* lockMainAct = menu.addAction(isMainLockedHere
                    ? QString("Unlock Main Camera")
                    : QString("Lock Main Camera to '%1'").arg(selQName));
                connect(lockMainAct, &QAction::triggered, this, [this, mainCamId = mainCam->id, targetName = sel->name, isMainLockedHere]() {
                    Entity* cam = scene_.FindEntity(mainCamId);
                    if (!cam) return;
                    PushUndoSnapshot();
                    if (isMainLockedHere) {
                        cam->camera.mode = CameraMode::FreeOrbit;
                        cam->camera.targetEntityName.clear();
                    } else {
                        cam->camera.mode = CameraMode::LookAt;
                        cam->camera.targetEntityName = targetName;
                        Camera::SyncLookAtEntities(scene_);
                    }
                    if (simState_ == SimulationState::Edit) MarkDirty(true);
                    if (selectedEntityId_ == mainCamId) RefreshInspector();
                    if (viewportWindow_) viewportWindow_->RequestRender();
                });
            }
        }
        if (simState_ == SimulationState::Edit) {
            QMenu* addChildMenu = menu.addMenu(MaterialIcons::Get("subdirectory_arrow_right", QColor("#dce0e8"), 16), "Add Child");
            auto spawnChild = [this](const std::string& label, PrimitiveType pType, std::function<void(Entity&)> init = {}) {
                const uint32_t parentId = selectedEntityId_;
                if (parentId == 0) return;
                PushUndoSnapshot("Add Child");
                Entity& ch = scene_.CreateEntity(label, pType);
                ch.transform.position = {0.0f, 0.0f, 0.0f};
                if (init) init(ch);
                scene_.SetParent(ch.id, parentId);
                MarkDirty(true);
                RebuildHierarchy();
                SelectEntity(ch.id, true);
            };
            connect(addChildMenu->addAction(MaterialIcons::Get("folder", QColor("#9ca3af"), 16), "Empty"), &QAction::triggered, this, [spawnChild]() { spawnChild("Child", PrimitiveType::Empty); });
            connect(addChildMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Cube"), &QAction::triggered, this, [spawnChild]() { spawnChild("Cube", PrimitiveType::Cube); });
            connect(addChildMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Sphere"), &QAction::triggered, this, [spawnChild]() { spawnChild("Sphere", PrimitiveType::Sphere); });
            connect(addChildMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Capsule"), &QAction::triggered, this, [spawnChild]() { spawnChild("Capsule", PrimitiveType::Capsule); });
            connect(addChildMenu->addAction(MaterialIcons::Get("view_in_ar", QColor("#93c5fd"), 16), "Cylinder"), &QAction::triggered, this, [spawnChild]() { spawnChild("Cylinder", PrimitiveType::Cylinder); });
            addChildMenu->addSeparator();
            connect(addChildMenu->addAction(MaterialIcons::Get("photo_camera", QColor("#5bb8ff"), 16), "Camera"), &QAction::triggered, this, [spawnChild]() {
                spawnChild("Camera", PrimitiveType::Empty, [](Entity& c) {
                    c.transform.position = {0.0f, 1.8f, -4.5f};
                    c.camera.enabled = true;
                    c.camera.isMain = false;
                    c.camera.mode = CameraMode::FreeOrbit;
                });
            });
            connect(addChildMenu->addAction(MaterialIcons::Get("light_mode", QColor("#facc15"), 16), "Point Light"), &QAction::triggered, this, [spawnChild]() {
                spawnChild("Point Light", PrimitiveType::Empty, [](Entity& l) { l.light.enabled = true; l.light.type = LightType::Point; });
            });
            connect(addChildMenu->addAction(MaterialIcons::Get("insert_photo", QColor("#4ade80"), 16), "Sprite 3D"), &QAction::triggered, this, [spawnChild]() {
                spawnChild("Sprite 3D", PrimitiveType::Empty, [](Entity& s) { s.sprite.enabled = true; s.sprite.billboard = true; });
            });
            connect(addChildMenu->addAction(MaterialIcons::Get("volume_up", QColor("#c084fc"), 16), "Audio Source"), &QAction::triggered, this, [spawnChild]() {
                spawnChild("Audio Source", PrimitiveType::Empty, [](Entity& a) { a.audio.enabled = true; });
            });
            connect(addChildMenu->addAction(MaterialIcons::Get("auto_awesome", QColor("#fb923c"), 16), "Parci Particle Emitter"), &QAction::triggered, this, [spawnChild]() {
                spawnChild("Parci Emitter", PrimitiveType::Empty, [](Entity& p) { p.parci.enabled = true; });
            });

            if (const Entity* sel = scene_.FindEntity(selectedEntityId_)) {
                QMenu* parentMenu = menu.addMenu(MaterialIcons::Get("link", QColor("#dce0e8"), 16), "Set Parent");
                QAction* rootAct = parentMenu->addAction(MaterialIcons::Get("folder", QColor("#9ca3af"), 16), "(None / Root)");
                rootAct->setCheckable(true);
                rootAct->setChecked(sel->parentId == 0);
                connect(rootAct, &QAction::triggered, this, [this]() {
                    PushUndoSnapshot("Reparent Entity");
                    scene_.SetParent(selectedEntityId_, 0);
                    MarkDirty(true);
                    RebuildHierarchy();
                    RefreshInspector();
                });
                parentMenu->addSeparator();
                for (const Entity& cand : scene_.Entities()) {
                    if (cand.id == sel->id || scene_.IsDescendantOf(cand.id, sel->id)) continue;
                    QAction* act = parentMenu->addAction(EntityNodeIcon(cand, 16), QString::fromStdString(cand.name));
                    act->setCheckable(true);
                    act->setChecked(sel->parentId == cand.id);
                    const uint32_t targetParentId = cand.id;
                    connect(act, &QAction::triggered, this, [this, targetParentId]() {
                        PushUndoSnapshot("Reparent Entity");
                        if (scene_.SetParent(selectedEntityId_, targetParentId)) {
                            MarkDirty(true);
                            RebuildHierarchy();
                            RefreshInspector();
                        }
                    });
                }
            }
            if (const Entity* sel = scene_.FindEntity(selectedEntityId_); sel && sel->parentId != 0) {
                connect(menu.addAction(MaterialIcons::Get("link", QColor("#f87171"), 16), "Unparent"), &QAction::triggered, this, [this]() {
                    PushUndoSnapshot();
                    scene_.SetParent(selectedEntityId_, 0);
                    MarkDirty(true);
                    RebuildHierarchy();
                    RefreshInspector();
                });
            }
            connect(menu.addAction("Save as Prefab (.piprefab)..."), &QAction::triggered, this, [this]() {
                SaveSelectedAsPrefab();
            });
            menu.addSeparator();
            QAction* copyAct = menu.addAction("Copy");
            copyAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_C));
            connect(copyAct, &QAction::triggered, this, &MainWindow::OnCopySelected);
            QAction* pasteAct = menu.addAction("Paste");
            pasteAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_V));
            pasteAct->setEnabled(!clipboardSubtree_.empty());
            connect(pasteAct, &QAction::triggered, this, &MainWindow::OnPasteEntity);
            QAction* grpAct = menu.addAction("Group Selected");
            grpAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
            connect(grpAct, &QAction::triggered, this, &MainWindow::OnGroupSelected);
            QAction* dupAct = menu.addAction("Duplicate");
            dupAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
            connect(dupAct, &QAction::triggered, this, &MainWindow::OnDuplicateSelected);
            connect(menu.addAction("Compress Mesh (.drc)..."), &QAction::triggered, this, &MainWindow::OnCompressSelectedMeshDraco);
            QAction* delAct = menu.addAction("Delete");
            delAct->setShortcut(QKeySequence(Qt::Key_Delete));
            connect(delAct, &QAction::triggered, this, &MainWindow::OnDeleteSelected);
        }
    }
    menu.exec(globalPos);
}

void MainWindow::OnEntityNameEdited() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const std::string text = entityNameEdit_->text().trimmed().toStdString();
    if (text.empty()) {
        entityNameEdit_->setText(QString::fromStdString(entity->name));
        return;
    }
    if (text != entity->name) {
        PushUndoSnapshot();
        entity->name = text;
        if (simState_ == SimulationState::Edit) MarkDirty(true);
        RebuildHierarchy();
    }
}

void MainWindow::OnEntityVisibleToggled(bool checked) {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->visible == checked) {
        return;
    }
    entity->visible = checked;
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RebuildHierarchy();
}

void MainWindow::OnEntityPrimitiveChanged(int index) {
    if (updatingUi_ || index < 0 || index > static_cast<int>(PrimitiveType::CustomMesh)) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const auto newType = static_cast<PrimitiveType>(index);
    if (entity->primitive == newType) {
        return;
    }
    if (newType == PrimitiveType::CustomMesh && entity->meshPath.empty()) {
        RefreshInspector();
        OnImportModel();
        return;
    }
    PushUndoSnapshot();
    entity->primitive = newType;
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RebuildHierarchy();
}

void MainWindow::OnTransformChanged() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    PushUndoSnapshot();
    for (int i = 0; i < 3; ++i) {
        entity->transform.position[i] = static_cast<float>(posSpins_[i]->value());
        entity->transform.rotationDeg[i] = static_cast<float>(rotSpins_[i]->value());
        entity->transform.scale[i] = static_cast<float>(scaleSpins_[i]->value());
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMaterialColorClicked() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const QColor chosen = QColorDialog::getColor(ArrayToQColor(entity->material.baseColor), this, "Select Base Color");
    if (!chosen.isValid()) {
        return;
    }
    PushUndoSnapshot();
    entity->material.baseColor = QColorToArray(chosen);
    UpdateColorButtonStyle(baseColorBtn_, entity->material.baseColor);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnTexturePathEdited() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const std::string newPath = texturePathEdit_->text().trimmed().toStdString();
    if (newPath == entity->material.texturePath) return;
    PushUndoSnapshot();
    entity->material.texturePath = newPath;
    textureClearBtn_->setEnabled(!newPath.empty());
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnBrowseTexture() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Select PNG Texture",
        QString(),
        "PNG Images (*.png);;All Files (*.*)");
    if (path.isEmpty()) return;
    PushUndoSnapshot();
    entity->material.texturePath = path.toStdString();
    texturePathEdit_->setText(path);
    textureClearBtn_->setEnabled(true);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnClearTexture() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->material.texturePath.empty()) return;
    PushUndoSnapshot();
    entity->material.texturePath.clear();
    texturePathEdit_->clear();
    textureClearBtn_->setEnabled(false);
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnRoughnessSliderChanged(int value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.roughness = std::clamp(static_cast<float>(value) / 100.0f, 0.04f, 1.0f);
    updatingUi_ = true;
    roughnessSpin_->setValue(entity->material.roughness);
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnRoughnessSpinChanged(double value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.roughness = std::clamp(static_cast<float>(value), 0.04f, 1.0f);
    updatingUi_ = true;
    roughnessSlider_->setValue(qRound(entity->material.roughness * 100.0f));
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMetallicSliderChanged(int value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.metallic = std::clamp(static_cast<float>(value) / 100.0f, 0.0f, 1.0f);
    updatingUi_ = true;
    metallicSpin_->setValue(entity->material.metallic);
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMetallicSpinChanged(double value) {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    entity->material.metallic = std::clamp(static_cast<float>(value), 0.0f, 1.0f);
    updatingUi_ = true;
    metallicSlider_->setValue(qRound(entity->material.metallic * 100.0f));
    updatingUi_ = false;
    if (materialPreview_) materialPreview_->SetMaterial(entity->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnPhysicsChanged() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    PushUndoSnapshot();
    entity->physics.enabled = physEnabledCheck_->isChecked();
    entity->physics.motionType = static_cast<PhysicsMotionType>(
        std::clamp(physMotionCombo_->currentIndex(), 0, 2));
    entity->physics.shapeType = static_cast<PhysicsShapeType>(
        std::clamp(physShapeCombo_->currentIndex(), 0, static_cast<int>(PhysicsShapeType::Plane)));
    entity->physics.mass = static_cast<float>(physMassSpin_->value());
    entity->physics.friction = static_cast<float>(physFrictionSpin_->value());
    entity->physics.restitution = static_cast<float>(physRestitutionSpin_->value());
    entity->physics.linearDamping = static_cast<float>(physLinearDampSpin_->value());
    entity->physics.angularDamping = static_cast<float>(physAngularDampSpin_->value());
    entity->physics.isSensor = physSensorCheck_->isChecked();
    entity->physics.gravityFactor = static_cast<float>(physGravityFactorSpin_->value());
    entity->physics.allowSleeping = physSleepCheck_->isChecked();
    entity->physics.buoyancyEnabled = physBuoyancyCheck_->isChecked();
    entity->physics.buoyancySurfaceY = static_cast<float>(physBuoyancyYSpin_->value());
    entity->physics.buoyancyFactor = static_cast<float>(physBuoyancyFactorSpin_->value());

    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RefreshInspector();
}

void MainWindow::OnVehicleChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->vehicle.enabled = vehEnabledCheck_->isChecked();
    entity->vehicle.fourWheelDrive = veh4wdCheck_->isChecked();
    entity->vehicle.driveFromInput = vehDriveInputCheck_->isChecked();
    entity->vehicle.wheelRadius = static_cast<float>(vehWheelRadiusSpin_->value());
    entity->vehicle.maxSteerAngleDeg = static_cast<float>(vehMaxSteerSpin_->value());
    entity->vehicle.maxEngineTorque = static_cast<float>(vehTorqueSpin_->value());
    entity->vehicle.maxBrakeTorque = static_cast<float>(vehBrakeSpin_->value());
    entity->vehicle.wheelEntityFL = vehWheelFLEdit_->text().trimmed().toStdString();
    entity->vehicle.wheelEntityFR = vehWheelFREdit_->text().trimmed().toStdString();
    entity->vehicle.wheelEntityRL = vehWheelRLEdit_->text().trimmed().toStdString();
    entity->vehicle.wheelEntityRR = vehWheelRREdit_->text().trimmed().toStdString();
    if (entity->vehicle.enabled) {
        entity->physics.enabled = true;
        entity->physics.motionType = PhysicsMotionType::Dynamic;
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RefreshInspector();
}

void MainWindow::OnCharacterChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->character.enabled = charEnabledCheck_->isChecked();
    entity->character.driveFromInput = charDriveInputCheck_->isChecked();
    entity->character.radius = static_cast<float>(charRadiusSpin_->value());
    entity->character.height = static_cast<float>(charHeightSpin_->value());
    entity->character.moveSpeed = static_cast<float>(charSpeedSpin_->value());
    entity->character.jumpSpeed = static_cast<float>(charJumpSpin_->value());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSoftBodyChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->softBody.enabled = softEnabledCheck_->isChecked();
    entity->softBody.gridWidth = static_cast<int>(softWidthSpin_->value());
    entity->softBody.gridHeight = static_cast<int>(softHeightSpin_->value());
    entity->softBody.cellSpacing = static_cast<float>(softSpacingSpin_->value());
    entity->softBody.pinTopCorners = softPinCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnConstraintChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->constraint.enabled = ctEnabledCheck_->isChecked();
    entity->constraint.type = static_cast<ConstraintType>(
        std::clamp(ctTypeCombo_->currentIndex(), 0, static_cast<int>(ConstraintType::SixDOF)));
    entity->constraint.targetEntityName = ctTargetEdit_->text().trimmed().toStdString();
    for (int i = 0; i < 3; ++i) {
        entity->constraint.axis[i] = static_cast<float>(ctAxisSpins_[i]->value());
    }
    entity->constraint.limitMin = static_cast<float>(ctLimitMinSpin_->value());
    entity->constraint.limitMax = static_cast<float>(ctLimitMaxSpin_->value());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnCameraComponentChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->camera.enabled = camEnabledCheck_->isChecked();
    entity->camera.isMain = camMainCheck_->isChecked();
    if (entity->camera.isMain) {
        for (Entity& other : scene_.EntitiesMutable()) {
            if (other.id != entity->id) other.camera.isMain = false;
        }
    }
    entity->camera.mode = static_cast<CameraMode>(
        std::clamp(camModeCombo_->currentIndex(), 0, static_cast<int>(CameraMode::LookAt)));
    entity->camera.fovDeg = static_cast<float>(camFovSpin_->value());
    const std::string prevTarget = entity->camera.targetEntityName;
    const std::string newTarget = camTargetCombo_->currentText().trimmed().toStdString();
    entity->camera.targetEntityName = newTarget;
    if (prevTarget.empty() && !newTarget.empty() && entity->camera.mode == CameraMode::FreeOrbit) {
        entity->camera.mode = CameraMode::LookAt;
        updatingUi_ = true;
        camModeCombo_->setCurrentIndex(static_cast<int>(CameraMode::LookAt));
        updatingUi_ = false;
    }
    for (int i = 0; i < 3; ++i) {
        entity->camera.followOffset[i] = static_cast<float>(camOffsetSpins_[i]->value());
        entity->camera.lookAtOffset[i] = static_cast<float>(camLookOffsetSpins_[i]->value());
    }
    entity->camera.smoothSpeed = static_cast<float>(camSmoothSpin_->value());
    Camera::SyncLookAtEntities(scene_);
    RefreshEntityTransformReadout();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnToggleLockViewportCamera() {
    if (!viewportWindow_) return;
    if (selectedEntityId_ != 0) {
        const uint32_t next = (viewportWindow_->LockedEntityId() == selectedEntityId_) ? 0 : selectedEntityId_;
        viewportWindow_->SetLockedEntityId(next);
    } else {
        viewportWindow_->SetLockedEntityId(0);
    }
}

void MainWindow::OnAddCameraEntity() {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before modifying entities.");
        return;
    }
    PushUndoSnapshot();
    for (Entity& e : scene_.EntitiesMutable()) {
        e.camera.isMain = false;
    }
    Entity& cam = scene_.CreateEntity("Camera", PrimitiveType::Empty);
    cam.transform.position = {4.2f, 2.8f, -6.5f};
    cam.transform.rotationDeg = {16.0f, -32.0f, 0.0f};
    cam.camera.enabled = true;
    cam.camera.isMain = true;
    cam.camera.mode = CameraMode::FreeOrbit;
    cam.camera.fovDeg = 60.0f;
    cam.camera.targetEntityName.clear();
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(cam.id, true);
    Logger::Instance().Info("Added Camera entity '" + cam.name + "'.");
}

void MainWindow::OnAddLightEntity(LightType type) {
    if (simState_ != SimulationState::Edit) {
        QMessageBox::information(this, "Stop Simulation First", "Stop simulation before modifying entities.");
        return;
    }
    PushUndoSnapshot();
    const std::string base = std::string(LightTypeName(type)) + " Light";
    Entity& l = scene_.CreateEntity(base, PrimitiveType::Empty);
    l.light.enabled = true;
    l.light.type = type;
    if (type == LightType::Directional) {
        l.transform.position = {6.0f, 10.0f, -6.0f};
        l.transform.rotationDeg = {52.0f, 42.0f, 0.0f};
        l.light.color = {1.0f, 0.96f, 0.90f};
        l.light.intensity = 2.6f;
        l.light.castShadows = true;
    } else if (type == LightType::Point) {
        l.transform.position = {0.0f, 3.2f, 0.0f};
        l.light.color = {1.0f, 0.85f, 0.65f};
        l.light.intensity = 6.0f;
        l.light.range = 12.0f;
        l.light.castShadows = false;
    } else {
        l.transform.position = {0.0f, 5.0f, 0.0f};
        l.light.color = {0.95f, 0.98f, 1.0f};
        l.light.intensity = 10.0f;
        l.light.range = 16.0f;
        l.light.spotAngleDeg = 32.0f;
        l.light.castShadows = false;
    }
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(l.id, true);
    Logger::Instance().Info("Added " + base + " '" + l.name + "'.");
}

void MainWindow::OnAddTriggerEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot();
    Entity& t = scene_.CreateEntity("Trigger Zone", PrimitiveType::Empty);
    t.transform.position = {0.0f, 1.0f, 0.0f};
    t.transform.scale = {2.0f, 2.0f, 2.0f};
    t.physics.enabled = true;
    t.physics.motionType = PhysicsMotionType::Static;
    t.physics.shapeType = PhysicsShapeType::Box;
    t.physics.isSensor = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(t.id, true);
    Logger::Instance().Info("Added Trigger Zone '" + t.name + "' (PhysX sensor collider).");
}

void MainWindow::OnAddAudioSourceEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot();
    Entity& a = scene_.CreateEntity("Audio Source", PrimitiveType::Empty);
    a.transform.position = {0.0f, 1.5f, 0.0f};
    a.audio.enabled = true;
    a.audio.spatial = true;
    a.audio.playOnStart = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(a.id, true);
    Logger::Instance().Info("Added 3D Audio Source '" + a.name + "'.");
}

void MainWindow::OnAddParciEmitterEntity() {
    if (simState_ != SimulationState::Edit) return;
    PushUndoSnapshot();
    Entity& p = scene_.CreateEntity("Parci Emitter", PrimitiveType::Empty);
    p.transform.position = {0.0f, 0.4f, 0.0f};
    ParciEngine::ApplyPreset(p.parci, ParciPreset::Fire);
    p.parci.enabled = true;
    p.parci.playInEditMode = true;
    MarkDirty(true);
    RebuildHierarchy();
    SelectEntity(p.id, true);
    Logger::Instance().Info("Added Parci Particle Emitter '" + p.name + "' (Fire preset).");
}

void MainWindow::OnParciPresetChanged(int index) {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const auto preset = static_cast<ParciPreset>(std::clamp(index, 0, static_cast<int>(ParciPreset::Custom)));
    ParciEngine::ApplyPreset(e->parci, preset);
    RefreshInspector();
    if (viewportWindow_ && preset == ParciPreset::Explosion) {
        viewportWindow_->TriggerParciBurst(*e, e->parci.burstCount);
    }
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnParciChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    ParciEmitterComponent& pc = e->parci;
    pc.enabled = parciEnabledCheck_->isChecked();
    pc.playInEditMode = parciEditPreviewCheck_->isChecked();
    pc.emitShape = static_cast<ParciEmitShape>(std::clamp(parciEmitShapeCombo_->currentIndex(), 0, 4));
    pc.particleShape = static_cast<ParciParticleShape>(std::clamp(parciParticleShapeCombo_->currentIndex(), 0, 4));
    pc.emitRate = static_cast<float>(parciRateSpin_->value());
    pc.shapeRadius = static_cast<float>(parciRadiusSpin_->value());
    pc.speedMin = static_cast<float>(parciSpeedMinSpin_->value());
    pc.speedMax = static_cast<float>(parciSpeedMaxSpin_->value());
    pc.sizeStart = static_cast<float>(parciSizeStartSpin_->value());
    pc.sizeEnd = static_cast<float>(parciSizeEndSpin_->value());
    pc.gravity = static_cast<float>(parciGravitySpin_->value());
    pc.turbulence = static_cast<float>(parciTurbulenceSpin_->value());
    pc.bounce = static_cast<float>(parciBounceSpin_->value());
    pc.stretch = static_cast<float>(parciStretchSpin_->value());
    pc.additive = parciAdditiveCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnParciBurstClicked() {
    const Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e || !viewportWindow_) return;
    viewportWindow_->TriggerParciBurst(*e, e->parci.burstCount);
}

void MainWindow::OnLightComponentChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    e->light.enabled = lightEnabledCheck_->isChecked();
    e->light.type = static_cast<LightType>(std::clamp(lightTypeCombo_->currentIndex(), 0, 2));
    e->light.intensity = static_cast<float>(lightIntensitySpin_->value());
    e->light.range = static_cast<float>(lightRangeSpin_->value());
    e->light.spotAngleDeg = static_cast<float>(lightSpotAngleSpin_->value());
    e->light.castShadows = lightCastShadowsCheck_->isChecked();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnLightColorClicked() {
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const QColor c = QColorDialog::getColor(ArrayToQColor(e->light.color), this, "Light Color");
    if (!c.isValid()) return;
    e->light.color = QColorToArray(c);
    UpdateColorButtonStyle(lightColorBtn_, e->light.color);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSpawnRagdoll() {
    if (simState_ == SimulationState::Edit) {
        QMessageBox::information(this, "Start Simulation First", "Press Play (F5) to spawn a live PhysX ragdoll.");
        return;
    }
    if (physicsWorld_.SpawnRagdoll({0.0f, 4.0f, 0.0f})) {
        RefreshWorldControls();
    }
}

void MainWindow::OnApplyUpwardImpulse() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || simState_ == SimulationState::Edit) {
        return;
    }
    const float impulseY = std::max(1.0f, entity->physics.mass) * 6.5f;
    if (physicsWorld_.ApplyImpulse(entity->id, {0.0f, impulseY, 0.0f})) {
        Logger::Instance().Info("Applied upward impulse (" + std::to_string(impulseY) + " Ns) to '" + entity->name + "'.");
    }
}

void MainWindow::OnAudioChanged() {
    if (updatingUi_) {
        return;
    }
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    PushUndoSnapshot();
    entity->audio.enabled = audioEnabledCheck_->isChecked();
    entity->audio.clipPath = audioClipEdit_->text().trimmed().toStdString();
    entity->audio.volume = static_cast<float>(audioVolumeSpin_->value());
    entity->audio.pitch = static_cast<float>(audioPitchSpin_->value());
    entity->audio.loop = audioLoopCheck_->isChecked();
    entity->audio.playOnStart = audioPlayOnStartCheck_->isChecked();
    entity->audio.spatial = audioSpatialCheck_->isChecked();
    entity->audio.minDistance = static_cast<float>(audioMinDistSpin_->value());
    entity->audio.maxDistance = static_cast<float>(std::max(audioMinDistSpin_->value() + 0.1, audioMaxDistSpin_->value()));

    audioPlayBtn_->setEnabled(audioEngine_.IsInitialized() && !entity->audio.clipPath.empty());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnBrowseAudioClip() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Select Audio Clip",
        QString(),
        "Audio Files (*.wav *.mp3 *.flac);;All Files (*.*)");
    if (path.isEmpty()) {
        return;
    }
    audioClipEdit_->setText(path);
    audioEnabledCheck_->setChecked(true);
    OnAudioChanged();
}

void MainWindow::OnPlayEntityAudio() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) {
        return;
    }
    std::string error;
    if (!audioEngine_.PlayEntityClip(*entity, error)) {
        QMessageBox::warning(this, "Audio Playback Failed", QString::fromStdString(error));
    }
}

void MainWindow::OnStopEntityAudio() {
    audioEngine_.StopEntityClip(selectedEntityId_);
}

void MainWindow::OnScriptChanged() {
    if (updatingUi_) return;
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->script.enabled = scriptEnabledCheck_->isChecked();
    entity->script.scriptPath = scriptPathEdit_->text().trimmed().toStdString();
    entity->script.runOnStart = scriptRunOnStartCheck_->isChecked();
    const ScriptLanguage sLang = ScriptEngine::DetectLanguage(entity->script.scriptPath);
    scriptEditBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptRunBtn_->setEnabled(sLang != ScriptLanguage::Unknown);
    scriptCheckBtn_->setEnabled(sLang == ScriptLanguage::Muss);
    scriptEmitIrBtn_->setEnabled(sLang == ScriptLanguage::Muss);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RefreshScriptWatcher();
    RebuildHierarchy();
}

void MainWindow::OnBrowseScript() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Attach Script or Blueprint",
        currentProjectDir_.empty() ? QString() : QString::fromStdString(currentProjectDir_),
        "Scripts & Blueprints (*.piblueprint *.lua *.muss);;Blueprints (*.piblueprint);;Lua (*.lua);;Muss (*.muss);;All Files (*.*)");
    if (path.isEmpty()) return;
    scriptPathEdit_->setText(path);
    scriptEnabledCheck_->setChecked(true);
    OnScriptChanged();
    Logger::Instance().Info("Attached '" + path.toStdString() + "' to '" + entity->name + "'.");
}

void MainWindow::OnCreateEntityScript(ScriptLanguage lang) {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    const QString ext = (lang == ScriptLanguage::Blueprint) ? ".piblueprint" : ((lang == ScriptLanguage::Muss) ? ".muss" : ".lua");
    const QString filter = (lang == ScriptLanguage::Blueprint)
        ? "Pi Blueprint (*.piblueprint)"
        : ((lang == ScriptLanguage::Muss) ? "Muss Script (*.muss)" : "Lua Script (*.lua)");
    const QString defaultName = QString::fromStdString(entity->name).toLower().replace(' ', '_') + ext;
    const QString path = QFileDialog::getSaveFileName(this, "Create New Script / Blueprint", defaultName, filter);
    if (path.isEmpty()) return;

    const std::string stdPath = path.toStdString();
    if (lang == ScriptLanguage::Blueprint) {
        const QString baseName = QFileInfo(path).completeBaseName();
        BlueprintGraph bp;
        std::string err;
        const QString tplPath = ProjectManager::StarterTemplatePath("Blueprints/starter.piblueprint");
        if (!tplPath.isEmpty() && bp.LoadFromFileOrPak(tplPath.toStdString(), err)) {
            bp.name = baseName.toStdString();
        } else {
            bp = BlueprintGraph::CreateStarterGraph(baseName.toStdString());
        }
        if (!bp.SaveToFile(stdPath, err)) {
            QMessageBox::warning(this, "Blueprint Create Failed", QString::fromStdString(err));
            return;
        }
    } else {
        std::ofstream f(stdPath, std::ios::binary | std::ios::trunc);
        if (f.is_open()) {
            const QString rel = (lang == ScriptLanguage::Muss) ? QStringLiteral("Scripts/starter.muss") : QStringLiteral("Scripts/starter.lua");
            const QString body = ProjectManager::LoadScriptTemplateFile(
                ProjectManager::StarterTemplatePath(rel),
                QString::fromStdString(entity->name));
            const QByteArray utf8 = body.toUtf8();
            f.write(utf8.constData(), utf8.size());
        }
    }

    scriptPathEdit_->setText(path);
    scriptEnabledCheck_->setChecked(true);
    OnScriptChanged();
    Logger::Instance().Info("Created and attached '" + stdPath + "' to '" + entity->name + "'.");
    OnEditEntityScript();
}

void MainWindow::OnEditEntityScript() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;
    const std::string path = scriptEngine_.ResolveScriptPath(entity->script.scriptPath);
    if (ScriptEngine::DetectLanguage(path) == ScriptLanguage::Blueprint) {
        OpenBlueprintEditor(path);
        return;
    }
    if (auto it = openScriptEditors_.find(path); it != openScriptEditors_.end() && it->second) {
        if (it->second->isMinimized()) it->second->showNormal();
        it->second->raise();
        it->second->activateWindow();
        return;
    }
    auto* editor = new ScriptEditorDialog(&scriptEngine_, entity->id, entity->name, path, nullptr);
    openScriptEditors_[path] = editor;
    editor->showMaximized();
}

void MainWindow::OnDetachEntityScript() {
    Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity) return;
    PushUndoSnapshot();
    entity->script.enabled = false;
    entity->script.scriptPath.clear();
    if (simState_ == SimulationState::Edit) MarkDirty(true);
    RebuildHierarchy();
    RefreshInspector();
    Logger::Instance().Info("Detached script from '" + entity->name + "'.");
}

void MainWindow::OnRunEntityScript() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;
    std::string err;
    if (!scriptEngine_.RunScriptFile(entity->script.scriptPath, err, entity->id, entity->name)) {
        QMessageBox::warning(this, "Script Execution Failed", QString::fromStdString(err));
    }
}

void MainWindow::OnCheckEntityScript() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;
    std::string out, err;
    if (!scriptEngine_.CheckMussFile(entity->script.scriptPath, out, err)) {
        QMessageBox::warning(this, "Muss FFI Check Failed", QString::fromStdString(err));
    }
}

void MainWindow::OnEmitMussIr() {
    const Entity* entity = scene_.FindEntity(selectedEntityId_);
    if (!entity || entity->script.scriptPath.empty()) return;

    std::string ir, err;
    if (!scriptEngine_.EmitMussIrFile(entity->script.scriptPath, 3 /* Overboost */, ir, err)) {
        QMessageBox::warning(this, "Muss FFI Emit IR Failed", QString::fromStdString(err));
        return;
    }

    const QString savePath = QFileDialog::getSaveFileName(
        this,
        "Save LLVM IR (.ll)",
        QString::fromStdString(std::filesystem::path(entity->script.scriptPath).stem().string() + ".ll"),
        "LLVM IR (*.ll);;All Files (*.*)");
    if (savePath.isEmpty()) {
        Logger::Instance().Info(
            "[Muss FFI] Generated LLVM IR (" + std::to_string(ir.size()) + " bytes, Overboost).");
        return;
    }

    QFile f(savePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        Logger::Instance().Error("[Muss FFI] Failed to write IR file: " + savePath.toStdString());
        return;
    }
    f.write(ir.data(), static_cast<qint64>(ir.size()));
    f.close();
    Logger::Instance().Info(
        "[Muss FFI] Saved LLVM IR: " + savePath.toStdString() +
        " (" + std::to_string(ir.size()) + " bytes).");
}

void MainWindow::OnLightingChanged() {
    if (updatingUi_) return;
    LightingSettings& l = scene_.Lighting();
    l.sunAzimuthDeg = static_cast<float>(sunAzimuthSpin_->value());
    l.sunElevationDeg = static_cast<float>(sunElevationSpin_->value());
    l.sunIntensity = static_cast<float>(sunIntensitySpin_->value());
    l.ambientIntensity = static_cast<float>(ambientIntensitySpin_->value());
    l.shadowsEnabled = shadowsEnabledCheck_->isChecked();
    l.shadowStrength = static_cast<float>(shadowStrengthSpin_->value());
    l.bloomEnabled = bloomEnabledCheck_->isChecked();
    l.bloomThreshold = static_cast<float>(bloomThresholdSpin_->value());
    l.bloomIntensity = static_cast<float>(bloomIntensitySpin_->value());
    l.planarReflectionEnabled = planarReflGlobalCheck_->isChecked();
    l.acesEnabled = acesEnabledCheck_->isChecked();
    l.exposure = static_cast<float>(exposureSpin_->value());
    if (skyEnabledCheck_) l.skyEnabled = skyEnabledCheck_->isChecked();
    if (cloudsEnabledCheck_) l.cloudsEnabled = cloudsEnabledCheck_->isChecked();
    if (cloudCoverageSpin_) l.cloudCoverage = static_cast<float>(cloudCoverageSpin_->value());
    if (cloudDensitySpin_) l.cloudDensity = static_cast<float>(cloudDensitySpin_->value());
    if (cloudAltitudeSpin_) l.cloudAltitude = static_cast<float>(cloudAltitudeSpin_->value());
    if (cloudWindSpin_) l.cloudWindSpeed = static_cast<float>(cloudWindSpin_->value());
    if (ssaoEnabledCheck_) l.ssaoEnabled = ssaoEnabledCheck_->isChecked();
    if (ssaoIntensitySpin_) l.ssaoIntensity = static_cast<float>(ssaoIntensitySpin_->value());
    if (ssaoRadiusSpin_) l.ssaoRadius = static_cast<float>(ssaoRadiusSpin_->value());
    if (colorSaturationSpin_) l.colorSaturation = static_cast<float>(colorSaturationSpin_->value());
    if (colorContrastSpin_) l.colorContrast = static_cast<float>(colorContrastSpin_->value());
    if (colorTempSpin_) l.colorTemperature = static_cast<float>(colorTempSpin_->value());
    if (vignetteSpin_) l.vignetteIntensity = static_cast<float>(vignetteSpin_->value());
    if (sunShaftSpin_) l.sunShaftIntensity = static_cast<float>(sunShaftSpin_->value());
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMaterialExtendedChanged() {
    if (updatingUi_) return;
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    e->material.normalMapPath = normalMapEdit_->text().trimmed().toStdString();
    e->material.roughnessMapPath = roughMapEdit_->text().trimmed().toStdString();
    e->material.aoMapPath = aoMapEdit_->text().trimmed().toStdString();
    e->material.emissiveIntensity = static_cast<float>(emissiveIntSpin_->value());
    e->material.noiseStrength = static_cast<float>(noiseStrSpin_->value());
    e->material.noiseScale = static_cast<float>(noiseScaleSpin_->value());
    e->material.sssStrength = static_cast<float>(sssStrSpin_->value());
    e->material.planarReflective = planarReflCheck_->isChecked();
    e->material.reflectivity = static_cast<float>(reflectivitySpin_->value());
    if (isWaterCheck_) {
        e->material.isWater = isWaterCheck_->isChecked();
        e->material.waveSpeed = static_cast<float>(waveSpeedSpin_->value());
        e->material.waveScale = static_cast<float>(waveScaleSpin_->value());
        e->material.waveStrength = static_cast<float>(waveStrengthSpin_->value());
    }
    if (materialPreview_) materialPreview_->SetMaterial(e->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnEmissiveColorClicked() {
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const QColor c = QColorDialog::getColor(ArrayToQColor(e->material.emissiveColor), this, "Emissive Color");
    if (!c.isValid()) return;
    e->material.emissiveColor = QColorToArray(c);
    UpdateColorButtonStyle(emissiveColorBtn_, e->material.emissiveColor);
    if (materialPreview_) materialPreview_->SetMaterial(e->material, QString::fromStdString(currentProjectDir_));
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSssColorClicked() {
    Entity* e = scene_.FindEntity(selectedEntityId_);
    if (!e) return;
    const QColor c = QColorDialog::getColor(ArrayToQColor(e->material.sssColor), this, "Subsurface Scattering Color");
    if (!c.isValid()) return;
    e->material.sssColor = QColorToArray(c);
    UpdateColorButtonStyle(sssColorBtn_, e->material.sssColor);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnSunColorClicked() {
    LightingSettings& l = scene_.Lighting();
    const QColor chosen = QColorDialog::getColor(ArrayToQColor(l.sunColor), this, "Select Sun Color");
    if (!chosen.isValid()) return;
    l.sunColor = QColorToArray(chosen);
    UpdateColorButtonStyle(sunColorBtn_, l.sunColor);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnBackgroundColorClicked() {
    LightingSettings& l = scene_.Lighting();
    const QColor chosen = QColorDialog::getColor(ArrayToQColor(l.backgroundColor), this, "Select Background Color");
    if (!chosen.isValid()) return;
    l.backgroundColor = QColorToArray(chosen);
    UpdateColorButtonStyle(bgColorBtn_, l.backgroundColor);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnGravityChanged() {
    if (updatingUi_) return;
    std::array<float, 3> g{
        static_cast<float>(gravitySpins_[0]->value()),
        static_cast<float>(gravitySpins_[1]->value()),
        static_cast<float>(gravitySpins_[2]->value())
    };
    scene_.Physics().gravity = g;
    physicsWorld_.SetGravity(g);
    if (simState_ == SimulationState::Edit) MarkDirty(true);
}

void MainWindow::OnMasterVolumeSliderChanged(int value) {
    if (updatingUi_) return;
    const float v = std::clamp(static_cast<float>(value) / 100.0f, 0.0f, 2.0f);
    audioEngine_.SetMasterVolume(v);
    updatingUi_ = true;
    masterVolumeSpin_->setValue(v);
    updatingUi_ = false;
}

void MainWindow::OnMasterVolumeSpinChanged(double value) {
    if (updatingUi_) return;
    const float v = std::clamp(static_cast<float>(value), 0.0f, 2.0f);
    audioEngine_.SetMasterVolume(v);
    updatingUi_ = true;
    masterVolumeSlider_->setValue(qRound(v * 100.0f));
    updatingUi_ = false;
}

void MainWindow::OnPlayTestTone() {
    if (!audioEngine_.PlayTestTone(440.0f, 350)) {
        QMessageBox::warning(this, "Audio Error", "Failed to play test tone through miniaudio.");
    }
}

void MainWindow::OnStopAllAudio() {
    audioEngine_.StopAll();
    Logger::Instance().Info("Stopped all playing audio.");
}

void MainWindow::OnViewportEntityPicked(uint32_t entityId) {
    SelectEntity(entityId, true);
}

void MainWindow::OnRendererReady(bool success, const QString& errorMessage) {
    OnRefreshStatusBar();
    if (!success) {
        QMessageBox::critical(this, "DirectX 12 Initialization Failed", errorMessage);
    }
}

void MainWindow::OnRefreshStatusBar() {
    if (simState_ == SimulationState::Playing) {
        RefreshEntityTransformReadout();
    }
    UpdateHudOverlayText();
    UpdateUndoRedoActions();

    const QString simText = (simState_ == SimulationState::Edit)
        ? QString("EDIT")
        : QString("%1 (Bodies: %2/%3)")
            .arg(simState_ == SimulationState::Playing ? "PLAY" : "PAUSE")
            .arg(physicsWorld_.ActiveBodyCount())
            .arg(physicsWorld_.BodyCount());
    statusSimLabel_->setText(simText);
    if (worldBodiesLabel_) {
        worldBodiesLabel_->setText(QString("%1 active / %2 total")
            .arg(physicsWorld_.ActiveBodyCount())
            .arg(physicsWorld_.BodyCount()));
    }

    const RenderStats& s = viewportWindow_->RendererStats();
    if (viewportWindow_->IsRendererInitialized()) {
        const QString btag = QString::fromUtf8(GraphicsBackendShortTag(activeBackend_));
        statusGpuLabel_->setText(QString("%1 %2 | %3 (%4 MB)")
            .arg(btag)
            .arg(QString::fromStdString(s.featureLevel))
            .arg(QString::fromStdString(s.adapterName))
            .arg(s.dedicatedVramMB));
        statusResolutionLabel_->setText(QString("%1x%2").arg(s.viewportWidth).arg(s.viewportHeight));
        statusPerfLabel_->setText(QString("%1 FPS (%2 ms)")
            .arg(s.fps, 0, 'f', 1)
            .arg(s.frameTimeMs, 0, 'f', 2));
        statusDrawsLabel_->setText(QString("Draws: %1 | Tris: %2")
            .arg(s.drawCalls)
            .arg(s.triangles));
        if (profilerWidget_) {
            ProfilerSample ps;
            ps.fps = s.fps;
            ps.frameMs = s.frameTimeMs;
            ps.draws = s.drawCalls;
            ps.tris = s.triangles;
            ps.visibleEntities = s.visibleEntities;
            ps.culledEntities = s.culledEntities;
            ps.physicsBodies = physicsWorld_.ActiveBodyCount();
            ps.particles = viewportWindow_->ParciActiveCount();
            ps.ramMB = ProfilerWidget::QueryProcessRamMB();
            profilerWidget_->PushSample(ps);
        }
        const bool statsOnScreen = (sceneStatsWidget_ && sceneStatsDock_ &&
                                    sceneStatsDock_->isVisible() && !sceneStatsWidget_->visibleRegion().isEmpty());
        if (statsOnScreen && (!wasSceneStatsVisible_ || (++sceneStatsTick_ % 4u == 0u))) {
            sceneStatsWidget_->Refresh(scene_, s, physicsWorld_.BodyCount(), ProfilerWidget::QueryProcessRamMB(),
                                       !wasSceneStatsVisible_);
        }
        wasSceneStatsVisible_ = statsOnScreen;
    } else {
        statusGpuLabel_->setText("DX12: Not initialized");
        statusResolutionLabel_->setText(QString("%1x%2")
            .arg(viewportWindow_->width())
            .arg(viewportWindow_->height()));
        statusPerfLabel_->setText("FPS: -");
        statusDrawsLabel_->setText("Draws: 0 | Tris: 0");
    }
    statusEntitiesLabel_->setText(QString("Entities: %1").arg(scene_.Entities().size()));
}

void MainWindow::AppendLogEntry(const LogEntry& entry) {
    if (entry.level == LogLevel::Info && !filterInfo_->isChecked()) return;
    if (entry.level == LogLevel::Warn && !filterWarn_->isChecked()) return;
    if (entry.level == LogLevel::Error && !filterError_->isChecked()) return;

    const char* levelText = "INFO";
    const char* color = "#a8d1a0";
    if (entry.level == LogLevel::Warn) {
        levelText = "WARN";
        color = "#e6c06e";
    } else if (entry.level == LogLevel::Error) {
        levelText = "ERROR";
        color = "#e67373";
    }

    const QString escaped = QString::fromStdString(entry.message).toHtmlEscaped();
    const QString line = QString("<span style='color:#778091'>[%1]</span> <span style='color:%2;font-weight:600'>%3</span> <span style='color:#dde1e8'>%4</span>")
        .arg(QString::fromStdString(entry.timestamp), color, levelText, escaped);
    consoleOutput_->appendHtml(line);
}

void MainWindow::OnRebuildConsoleView() {
    consoleOutput_->clear();
    const auto history = Logger::Instance().GetHistory();
    for (const LogEntry& entry : history) {
        AppendLogEntry(entry);
    }
}

void MainWindow::OnClearConsole() {
    Logger::Instance().ClearHistory();
    consoleOutput_->clear();
}

QJsonObject MainWindow::DispatchMcpTool(const std::string& name, const QJsonObject& args) {
    auto ok = [](QJsonObject o = {}) { o["ok"] = true; return o; };
    auto fail = [](const QString& msg) { return QJsonObject{{"isError", true}, {"error", msg}}; };

    auto readVec3 = [](const QJsonObject& obj, const char* key, std::array<float, 3>& out) {
        if (!obj.contains(key) || !obj.value(key).isArray()) return false;
        const QJsonArray a = obj.value(key).toArray();
        if (a.size() < 3) return false;
        out = {static_cast<float>(a[0].toDouble()), static_cast<float>(a[1].toDouble()), static_cast<float>(a[2].toDouble())};
        return true;
    };
    auto vec3Json = [](const std::array<float, 3>& v) {
        return QJsonArray{v[0], v[1], v[2]};
    };
    auto findTarget = [&](const QString& t) -> Entity* {
        bool isNum = false;
        const uint32_t id = t.toUInt(&isNum);
        if (isNum) {
            if (Entity* e = scene_.FindEntity(id)) return e;
        }
        const std::string s = t.toStdString();
        for (Entity& e : scene_.EntitiesMutable()) {
            if (e.name == s) return &e;
        }
        return nullptr;
    };
    auto refreshUi = [&]() {
        RebuildHierarchy();
        RefreshInspector();
        RefreshLightingControls();
        RefreshWorldControls();
        UpdateHudOverlayText();
        MarkDirty(true);
    };

    if (name == "pi_batch") {
        const QJsonArray calls = args.value("calls").toArray();
        int succeeded = 0, failed = 0;
        QJsonArray errors;
        for (const QJsonValue& v : calls) {
            const QJsonObject c = v.toObject();
            const std::string cn = c.value("name").toString().toStdString();
            if (cn == "pi_batch") continue;
            const QJsonObject r = DispatchMcpTool(cn, c.value("arguments").toObject());
            if (r.value("isError").toBool(false)) {
                ++failed;
                errors.append(r.value("error"));
            } else {
                ++succeeded;
            }
        }
        refreshUi();
        return ok(QJsonObject{{"succeeded", succeeded}, {"failed", failed}, {"errors", errors}});
    }

    if (name == "pi_scene_info") {
        const RenderStats st = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        const char* sim = (simState_ == SimulationState::Playing) ? "Playing"
                        : (simState_ == SimulationState::Paused) ? "Paused" : "Edit";
        return ok(QJsonObject{
            {"simulationState", sim},
            {"entityCount", static_cast<int>(scene_.Entities().size())},
            {"scenePath", QString::fromStdString(currentScenePath_)},
            {"fps", st.fps},
            {"frameTimeMs", st.frameTimeMs},
            {"drawCalls", static_cast<int>(st.drawCalls)},
            {"triangles", static_cast<int>(st.triangles)},
            {"visibleEntities", static_cast<int>(st.visibleEntities)},
            {"culledEntities", static_cast<int>(st.culledEntities)},
            {"fogDensity", scene_.Lighting().fogDensity},
            {"shadowOrthoSize", scene_.Lighting().shadowOrthoSize}
        });
    }

    if (name == "pi_list_entities") {
        QJsonArray list;
        for (const Entity& e : scene_.Entities()) {
            list.append(QJsonObject{
                {"id", static_cast<int>(e.id)},
                {"name", QString::fromStdString(e.name)},
                {"type", PrimitiveTypeName(e.primitive)},
                {"visible", e.visible},
                {"position", vec3Json(e.transform.position)},
                {"rotation", vec3Json(e.transform.rotationDeg)},
                {"scale", vec3Json(e.transform.scale)},
                {"meshPath", QString::fromStdString(e.meshPath)},
                {"scriptPath", QString::fromStdString(e.script.scriptPath)},
                {"vehicleEnabled", e.vehicle.enabled},
                {"lightEnabled", e.light.enabled},
                {"cameraEnabled", e.camera.enabled}
            });
        }
        return ok(QJsonObject{{"entities", list}});
    }

    if (name == "pi_clear_scene") {
        if (simState_ != SimulationState::Edit) OnStopSimulation();
        scene_.Clear();
        selectedEntityId_ = 0;
        lastTerrainHeightmapPath_.clear();
        scene_.Lighting().grassEnabled = false;
        scene_.Lighting().grassHeightmapPath.clear();
        if (viewportWindow_) {
            viewportWindow_->SetLockedEntityId(0);
            viewportWindow_->SetDebugNavPath({});
            viewportWindow_->SetGrassEnabled(false);
            viewportWindow_->SetGrassMask("", 900.0f);
            viewportWindow_->SetGrassHeightmap("", 60.0f, 0.0f, 22.0f);
        }
        refreshUi();
        return ok();
    }

    if (name == "pi_create_entity") {
        const std::string entName = args.value("name").toString("Entity").toStdString();
        const QString typeStr = (args.contains("type") ? args.value("type") : args.value("primitive")).toString("Cube").toLower();
        PrimitiveType pType = PrimitiveType::Cube;
        bool makeLight = false; LightType lType = LightType::Point;
        bool makeCam = false;
        if (typeStr == "sphere") pType = PrimitiveType::Sphere;
        else if (typeStr == "capsule") pType = PrimitiveType::Capsule;
        else if (typeStr == "cylinder") pType = PrimitiveType::Cylinder;
        else if (typeStr == "pyramid") pType = PrimitiveType::Pyramid;
        else if (typeStr == "plane") pType = PrimitiveType::Plane;
        else if (typeStr == "custommesh" || typeStr == "mesh") pType = PrimitiveType::CustomMesh;
        else if (typeStr == "empty") pType = PrimitiveType::Empty;
        else if (typeStr == "directionallight") { pType = PrimitiveType::Empty; makeLight = true; lType = LightType::Directional; }
        else if (typeStr == "pointlight") { pType = PrimitiveType::Empty; makeLight = true; lType = LightType::Point; }
        else if (typeStr == "spotlight") { pType = PrimitiveType::Empty; makeLight = true; lType = LightType::Spot; }
        else if (typeStr == "camera") { pType = PrimitiveType::Empty; makeCam = true; }

        Entity& e = scene_.CreateEntity(entName, pType);
        if (args.contains("meshPath")) e.meshPath = args.value("meshPath").toString().toStdString();
        if (args.contains("visible")) e.visible = args.value("visible").toBool(true);
        readVec3(args, "position", e.transform.position);
        readVec3(args, "rotation", e.transform.rotationDeg);
        readVec3(args, "scale", e.transform.scale);
        if (makeLight) { e.light.enabled = true; e.light.type = lType; }
        if (makeCam) { e.camera.enabled = true; e.camera.isMain = true; }
        return ok(QJsonObject{{"id", static_cast<int>(e.id)}, {"name", QString::fromStdString(e.name)}});
    }

    if (name == "pi_set_transform") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        readVec3(args, "position", e->transform.position);
        readVec3(args, "rotation", e->transform.rotationDeg);
        readVec3(args, "scale", e->transform.scale);
        return ok(QJsonObject{{"id", static_cast<int>(e->id)}});
    }

    if (name == "pi_set_material") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& m = e->material;
        readVec3(args, "baseColor", m.baseColor);
        if (args.contains("roughness")) m.roughness = static_cast<float>(args.value("roughness").toDouble());
        if (args.contains("metallic")) m.metallic = static_cast<float>(args.value("metallic").toDouble());
        if (args.contains("texturePath")) m.texturePath = args.value("texturePath").toString().toStdString();
        if (args.contains("normalMapPath")) m.normalMapPath = args.value("normalMapPath").toString().toStdString();
        if (args.contains("roughnessMapPath")) m.roughnessMapPath = args.value("roughnessMapPath").toString().toStdString();
        if (args.contains("aoMapPath")) m.aoMapPath = args.value("aoMapPath").toString().toStdString();
        readVec3(args, "emissiveColor", m.emissiveColor);
        if (args.contains("emissiveIntensity")) m.emissiveIntensity = static_cast<float>(args.value("emissiveIntensity").toDouble());
        if (args.contains("noiseStrength")) m.noiseStrength = static_cast<float>(args.value("noiseStrength").toDouble());
        if (args.contains("noiseScale")) m.noiseScale = static_cast<float>(args.value("noiseScale").toDouble());
        readVec3(args, "sssColor", m.sssColor);
        if (args.contains("sssStrength")) m.sssStrength = static_cast<float>(args.value("sssStrength").toDouble());
        if (args.contains("planarReflective")) m.planarReflective = args.value("planarReflective").toBool();
        if (args.contains("reflectivity")) m.reflectivity = static_cast<float>(args.value("reflectivity").toDouble());
        if (args.contains("isWater")) m.isWater = args.value("isWater").toBool();
        if (args.contains("waveSpeed")) m.waveSpeed = static_cast<float>(args.value("waveSpeed").toDouble());
        if (args.contains("waveScale")) m.waveScale = static_cast<float>(args.value("waveScale").toDouble());
        if (args.contains("waveStrength")) m.waveStrength = static_cast<float>(args.value("waveStrength").toDouble());
        return ok();
    }

    if (name == "pi_set_physics") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& p = e->physics;
        if (args.contains("enabled")) p.enabled = args.value("enabled").toBool();
        if (args.contains("motionType")) {
            const QString m = args.value("motionType").toString().toLower();
            if (m == "static") p.motionType = PhysicsMotionType::Static;
            else if (m == "kinematic") p.motionType = PhysicsMotionType::Kinematic;
            else p.motionType = PhysicsMotionType::Dynamic;
        }
        if (args.contains("shapeType")) {
            const QString s = args.value("shapeType").toString().toLower();
            if (s == "box") p.shapeType = PhysicsShapeType::Box;
            else if (s == "sphere") p.shapeType = PhysicsShapeType::Sphere;
            else if (s == "capsule") p.shapeType = PhysicsShapeType::Capsule;
            else if (s == "cylinder") p.shapeType = PhysicsShapeType::Cylinder;
            else if (s == "convexhull") p.shapeType = PhysicsShapeType::ConvexHull;
            else if (s == "trianglemesh") p.shapeType = PhysicsShapeType::TriangleMesh;
            else if (s == "plane") p.shapeType = PhysicsShapeType::Plane;
            else p.shapeType = PhysicsShapeType::Auto;
        }
        if (args.contains("mass")) p.mass = static_cast<float>(args.value("mass").toDouble());
        if (args.contains("friction")) p.friction = static_cast<float>(args.value("friction").toDouble());
        if (args.contains("restitution")) p.restitution = static_cast<float>(args.value("restitution").toDouble());
        if (args.contains("linearDamping")) p.linearDamping = static_cast<float>(args.value("linearDamping").toDouble());
        if (args.contains("angularDamping")) p.angularDamping = static_cast<float>(args.value("angularDamping").toDouble());
        if (args.contains("isSensor")) p.isSensor = args.value("isSensor").toBool();
        return ok();
    }

    if (name == "pi_set_vehicle") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& v = e->vehicle;
        if (args.contains("enabled")) v.enabled = args.value("enabled").toBool();
        if (args.contains("wheelRadius")) v.wheelRadius = static_cast<float>(args.value("wheelRadius").toDouble());
        if (args.contains("wheelWidth")) v.wheelWidth = static_cast<float>(args.value("wheelWidth").toDouble());
        if (args.contains("suspensionMin")) v.suspensionMin = static_cast<float>(args.value("suspensionMin").toDouble());
        if (args.contains("suspensionMax")) v.suspensionMax = static_cast<float>(args.value("suspensionMax").toDouble());
        if (args.contains("suspensionFrequency")) v.suspensionFrequency = static_cast<float>(args.value("suspensionFrequency").toDouble());
        if (args.contains("suspensionDamping")) v.suspensionDamping = static_cast<float>(args.value("suspensionDamping").toDouble());
        if (args.contains("maxSteerAngleDeg")) v.maxSteerAngleDeg = static_cast<float>(args.value("maxSteerAngleDeg").toDouble());
        if (args.contains("maxEngineTorque")) v.maxEngineTorque = static_cast<float>(args.value("maxEngineTorque").toDouble());
        if (args.contains("maxBrakeTorque")) v.maxBrakeTorque = static_cast<float>(args.value("maxBrakeTorque").toDouble());
        if (args.contains("maxHandBrakeTorque")) v.maxHandBrakeTorque = static_cast<float>(args.value("maxHandBrakeTorque").toDouble());
        if (args.contains("fourWheelDrive")) v.fourWheelDrive = args.value("fourWheelDrive").toBool();
        if (args.contains("driveFromInput")) v.driveFromInput = args.value("driveFromInput").toBool();
        if (args.contains("wheelEntityFL")) v.wheelEntityFL = args.value("wheelEntityFL").toString().toStdString();
        if (args.contains("wheelEntityFR")) v.wheelEntityFR = args.value("wheelEntityFR").toString().toStdString();
        if (args.contains("wheelEntityRL")) v.wheelEntityRL = args.value("wheelEntityRL").toString().toStdString();
        if (args.contains("wheelEntityRR")) v.wheelEntityRR = args.value("wheelEntityRR").toString().toStdString();
        return ok();
    }

    if (name == "pi_set_light") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& l = e->light;
        if (args.contains("enabled")) l.enabled = args.value("enabled").toBool();
        if (args.contains("type")) {
            const QString t = args.value("type").toString().toLower();
            if (t == "directional") l.type = LightType::Directional;
            else if (t == "spot") l.type = LightType::Spot;
            else l.type = LightType::Point;
        }
        readVec3(args, "color", l.color);
        if (args.contains("intensity")) l.intensity = static_cast<float>(args.value("intensity").toDouble());
        if (args.contains("range")) l.range = static_cast<float>(args.value("range").toDouble());
        if (args.contains("spotAngleDeg")) l.spotAngleDeg = static_cast<float>(args.value("spotAngleDeg").toDouble());
        if (args.contains("castShadows")) l.castShadows = args.value("castShadows").toBool();
        return ok();
    }

    if (name == "pi_set_camera") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        auto& c = e->camera;
        if (args.contains("enabled")) c.enabled = args.value("enabled").toBool();
        if (args.contains("isMain")) c.isMain = args.value("isMain").toBool();
        if (args.contains("mode")) {
            const QString m = args.value("mode").toString().toLower();
            if (m == "followchase") c.mode = CameraMode::FollowChase;
            else if (m == "firstperson") c.mode = CameraMode::FirstPerson;
            else if (m == "lookat") c.mode = CameraMode::LookAt;
            else c.mode = CameraMode::FreeOrbit;
        }
        if (args.contains("targetEntityName")) c.targetEntityName = args.value("targetEntityName").toString().toStdString();
        readVec3(args, "followOffset", c.followOffset);
        readVec3(args, "lookAtOffset", c.lookAtOffset);
        if (args.contains("smoothSpeed")) c.smoothSpeed = static_cast<float>(args.value("smoothSpeed").toDouble());
        if (args.contains("fovDeg")) c.fovDeg = static_cast<float>(args.value("fovDeg").toDouble());
        if (args.contains("nearPlane")) c.nearPlane = static_cast<float>(args.value("nearPlane").toDouble());
        if (args.contains("farPlane")) c.farPlane = static_cast<float>(args.value("farPlane").toDouble());
        return ok();
    }

    if (name == "pi_set_script") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        if (args.contains("enabled")) e->script.enabled = args.value("enabled").toBool();
        if (args.contains("scriptPath")) e->script.scriptPath = args.value("scriptPath").toString().toStdString();
        if (args.contains("runOnStart")) e->script.runOnStart = args.value("runOnStart").toBool();
        return ok();
    }

    if (name == "pi_set_parci") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        if (args.contains("preset")) {
            const QString p = args.value("preset").toString();
            ParciPreset preset = ParciPreset::Fire;
            if (p == "Smoke") preset = ParciPreset::Smoke;
            else if (p == "Sparks") preset = ParciPreset::Sparks;
            else if (p == "Snow") preset = ParciPreset::Snow;
            else if (p == "MagicVortex" || p == "Magic Vortex") preset = ParciPreset::MagicVortex;
            else if (p == "Explosion") preset = ParciPreset::Explosion;
            else if (p == "Fountain") preset = ParciPreset::Fountain;
            else if (p == "Custom") preset = ParciPreset::Custom;
            ParciEngine::ApplyPreset(e->parci, preset);
        }
        if (args.contains("enabled")) e->parci.enabled = args.value("enabled").toBool();
        if (args.contains("playInEditMode")) e->parci.playInEditMode = args.value("playInEditMode").toBool();
        if (args.contains("emitRate")) e->parci.emitRate = static_cast<float>(args.value("emitRate").toDouble());
        if (args.contains("shapeRadius")) e->parci.shapeRadius = static_cast<float>(args.value("shapeRadius").toDouble());
        if (args.contains("burstCount")) e->parci.burstCount = static_cast<uint32_t>(std::max(1, args.value("burstCount").toInt()));
        if (args.contains("turbulence")) e->parci.turbulence = static_cast<float>(args.value("turbulence").toDouble());
        if (args.contains("gravity")) e->parci.gravity = static_cast<float>(args.value("gravity").toDouble());
        if (args.contains("bounce")) e->parci.bounce = static_cast<float>(args.value("bounce").toDouble());
        if (args.contains("stretch")) e->parci.stretch = static_cast<float>(args.value("stretch").toDouble());
        if (args.contains("additive")) e->parci.additive = args.value("additive").toBool();
        RefreshInspector();
        return ok();
    }

    if (name == "pi_parci_burst") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e || !viewportWindow_) return fail("Entity not found.");
        const uint32_t cnt = static_cast<uint32_t>(std::max(1, args.value("count").toInt(static_cast<int>(e->parci.burstCount))));
        viewportWindow_->TriggerParciBurst(*e, cnt);
        QJsonObject res = ok();
        res["activeParticles"] = static_cast<int>(viewportWindow_->ParciActiveCount());
        return res;
    }

    if (name == "pi_set_lighting") {
        auto& l = scene_.Lighting();
        readVec3(args, "backgroundColor", l.backgroundColor);
        if (args.contains("ambientIntensity")) l.ambientIntensity = static_cast<float>(args.value("ambientIntensity").toDouble());
        if (args.contains("shadowsEnabled")) l.shadowsEnabled = args.value("shadowsEnabled").toBool();
        if (args.contains("shadowStrength")) l.shadowStrength = static_cast<float>(args.value("shadowStrength").toDouble());
        if (args.contains("shadowOrthoSize")) l.shadowOrthoSize = static_cast<float>(args.value("shadowOrthoSize").toDouble());
        if (args.contains("fogDensity")) l.fogDensity = static_cast<float>(args.value("fogDensity").toDouble());
        if (args.contains("bloomEnabled")) l.bloomEnabled = args.value("bloomEnabled").toBool();
        if (args.contains("bloomThreshold")) l.bloomThreshold = static_cast<float>(args.value("bloomThreshold").toDouble());
        if (args.contains("bloomIntensity")) l.bloomIntensity = static_cast<float>(args.value("bloomIntensity").toDouble());
        if (args.contains("planarReflectionEnabled")) l.planarReflectionEnabled = args.value("planarReflectionEnabled").toBool();
        if (args.contains("acesEnabled")) l.acesEnabled = args.value("acesEnabled").toBool();
        if (args.contains("exposure")) l.exposure = static_cast<float>(args.value("exposure").toDouble());
        if (args.contains("sunAzimuthDeg")) l.sunAzimuthDeg = static_cast<float>(args.value("sunAzimuthDeg").toDouble());
        if (args.contains("sunElevationDeg")) l.sunElevationDeg = static_cast<float>(args.value("sunElevationDeg").toDouble());
        if (args.contains("sunIntensity")) l.sunIntensity = static_cast<float>(args.value("sunIntensity").toDouble());
        if (args.contains("skyEnabled")) l.skyEnabled = args.value("skyEnabled").toBool();
        if (args.contains("cloudsEnabled")) l.cloudsEnabled = args.value("cloudsEnabled").toBool();
        if (args.contains("cloudCoverage")) l.cloudCoverage = static_cast<float>(args.value("cloudCoverage").toDouble());
        if (args.contains("cloudDensity")) l.cloudDensity = static_cast<float>(args.value("cloudDensity").toDouble());
        if (args.contains("cloudAltitude")) l.cloudAltitude = static_cast<float>(args.value("cloudAltitude").toDouble());
        if (args.contains("cloudWindSpeed")) l.cloudWindSpeed = static_cast<float>(args.value("cloudWindSpeed").toDouble());
        if (args.contains("dayCycleEnabled")) l.dayCycleEnabled = args.value("dayCycleEnabled").toBool();
        if (args.contains("dayCycleSpeed")) l.dayCycleSpeed = static_cast<float>(args.value("dayCycleSpeed").toDouble());
        if (args.contains("timeOfDayHours")) {
            l.timeOfDayHours = static_cast<float>(args.value("timeOfDayHours").toDouble());
            TimeOfDay::ApplyToLighting(l, &scene_);
        }
        RefreshLightingControls();
        return ok();
    }

    if (name == "pi_delete_entity") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        scene_.DeleteEntity(e->id);
        refreshUi();
        return ok();
    }

    if (name == "pi_select_entity") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        SelectEntity(e->id, true);
        if (args.value("focus").toBool(false) && viewportWindow_) viewportWindow_->FocusOnSelected();
        return ok();
    }

    if (name == "pi_set_editor_camera") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        std::array<float, 3> pos{}, tgt{};
        if (!readVec3(args, "position", pos) || !readVec3(args, "target", tgt)) {
            return fail("position and target vec3 arrays required.");
        }
        auto& cam = viewportWindow_->GetCameraMutable();
        if (args.contains("farPlane")) cam.SetClipPlanes(cam.GetNearPlane(), static_cast<float>(args.value("farPlane").toDouble()));
        cam.SetDirectPose(pos, tgt);
        return ok();
    }

    if (name == "pi_save_scene") {
        const std::string path = args.value("path").toString().toStdString();
        if (path.empty()) return fail("path required.");
        std::string err;
        if (!SceneSerializer::SaveToFile(scene_, path, err)) return fail(QString::fromStdString(err));
        currentScenePath_ = path;
        MarkDirty(false);
        return ok(QJsonObject{{"path", QString::fromStdString(path)}, {"entities", static_cast<int>(scene_.Entities().size())}});
    }

    if (name == "pi_open_scene") {
        const std::string path = args.value("path").toString().toStdString();
        if (!OpenScenePath(path)) return fail("Failed to open scene.");
        return ok(QJsonObject{{"path", QString::fromStdString(path)}, {"entities", static_cast<int>(scene_.Entities().size())}});
    }

    if (name == "pi_play") {
        if (simState_ == SimulationState::Edit) OnPlayToggle();
        else if (simState_ == SimulationState::Paused) OnPauseToggle();
        return ok(QJsonObject{{"simulationState", simState_ == SimulationState::Playing ? "Playing" : "Edit"}});
    }
    if (name == "pi_pause") { OnPauseToggle(); return ok(); }
    if (name == "pi_stop") { OnStopSimulation(); return ok(); }

    if (name == "pi_set_input") {
        const KeyCode k = InputSystem::KeyFromName(args.value("key").toString().toStdString());
        if (k == KeyCode::Unknown) return fail("Unknown key name.");
        inputSystem_.FeedKey(k, args.value("down").toBool(false));
        return ok();
    }

    if (name == "pi_get_vehicle_telemetry") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Entity not found.");
        const VehicleTelemetry tel = physicsWorld_.GetVehicleTelemetry(e->id);
        return ok(QJsonObject{
            {"valid", tel.valid},
            {"speedKmh", tel.speedKmh},
            {"engineRpm", tel.engineRpm},
            {"gear", tel.gear},
            {"groundedWheels", tel.groundedWheels},
            {"position", vec3Json(e->transform.position)},
            {"rotation", vec3Json(e->transform.rotationDeg)}
        });
    }

    if (name == "pi_generate_terrain") {
        TerrainParams tp;
        tp.name = args.value("name").toString("ProceduralTerrain").toStdString();
        const float sz = static_cast<float>(args.value("size").toDouble(120.0));
        tp.sizeX = tp.sizeZ = sz;
        tp.resolution = static_cast<uint32_t>(args.value("resolution").toInt(96));
        tp.maxHeight = static_cast<float>(args.value("maxHeight").toDouble(22.0));
        tp.frequency = static_cast<float>(args.value("frequency").toDouble(0.022));
        tp.ridgeWeight = static_cast<float>(args.value("ridgeWeight").toDouble(0.35));
        tp.seed = static_cast<uint32_t>(args.value("seed").toInt(1337));
        const std::string outDir = args.value("outputDir").toString(
            currentProjectDir_.empty() ? QDir::currentPath() + "/Assets" : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Terrain")
        ).toStdString();
        TerrainResult tr;
        std::string err;
        if (!TerrainGenerator::GenerateAndSave(tp, outDir, tr, err)) return fail(QString::fromStdString(err));
        ModelLoader::ClearCache();
        Entity& e = scene_.CreateEntity(tp.name, PrimitiveType::CustomMesh);
        e.transform.position = {0.0f, 0.0f, 0.0f};
        e.meshPath = tr.meshObjPath;
        e.material.baseColor = {1.0f, 1.0f, 1.0f};
        e.material.texturePath = tr.albedoPngPath;
        e.material.roughness = 0.85f;
        e.material.metallic = 0.0f;
        e.physics.enabled = true;
        e.physics.motionType = PhysicsMotionType::Static;
        e.physics.shapeType = PhysicsShapeType::TriangleMesh;
        lastTerrainHeightmapPath_ = tr.heightmapPngPath;
        lastTerrainHalfExtent_ = sz * 0.5f;
        lastTerrainMaxHeight_ = tp.maxHeight;
        if (viewportWindow_) {
            viewportWindow_->InvalidateTexture(tr.albedoPngPath);
            viewportWindow_->InvalidateTexture(tr.heightmapPngPath);
        }
        if (args.value("enableGrass").toBool(false) && viewportWindow_) {
            scene_.Lighting().grassEnabled = true;
            scene_.Lighting().grassHeightmapPath = tr.heightmapPngPath;
            scene_.Lighting().grassHalfExtent = sz * 0.5f;
            scene_.Lighting().grassMinY = 0.0f;
            scene_.Lighting().grassMaxY = tp.maxHeight;
            viewportWindow_->SetGrassHeightmap(tr.heightmapPngPath, sz * 0.5f, 0.0f, tp.maxHeight);
            viewportWindow_->SetGrassEnabled(true);
        }
        RebuildHierarchy();
        return ok(QJsonObject{
            {"entityId", static_cast<int>(e.id)},
            {"name", QString::fromStdString(e.name)},
            {"obj", QString::fromStdString(tr.meshObjPath)},
            {"albedo", QString::fromStdString(tr.albedoPngPath)},
            {"heightmap", QString::fromStdString(tr.heightmapPngPath)},
            {"verts", static_cast<int>(tr.vertexCount)},
            {"tris", static_cast<int>(tr.triangleCount)}
        });
    }

    if (name == "pi_generate_pbr_textures") {
        const QString pStr = args.value("preset").toString("Brick").toLower();
        PbrTexturePreset preset = PbrTexturePreset::Brick;
        if (pStr == "concrete") preset = PbrTexturePreset::Concrete;
        else if (pStr == "asphalt") preset = PbrTexturePreset::Asphalt;
        else if (pStr == "woodplanks" || pStr == "wood") preset = PbrTexturePreset::WoodPlanks;
        else if (pStr == "cobblestone") preset = PbrTexturePreset::Cobblestone;
        else if (pStr == "scifipanels" || pStr == "scifi") preset = PbrTexturePreset::SciFiPanels;
        else if (pStr == "marble") preset = PbrTexturePreset::Marble;
        else if (pStr == "grasssoil" || pStr == "grass") preset = PbrTexturePreset::GrassSoil;
        const std::string baseName = args.value("name").toString(PbrTexturePresetName(preset)).toStdString();
        const uint32_t res = static_cast<uint32_t>(args.value("resolution").toInt(256));
        const uint32_t seed = static_cast<uint32_t>(args.value("seed").toInt(42));
        const std::string outDir = args.value("outputDir").toString(
            currentProjectDir_.empty() ? QDir::currentPath() + "/Assets/Textures" : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Textures")
        ).toStdString();
        PbrTextureResult pr;
        std::string err;
        if (!PbrTextureGenerator::GenerateSet(preset, baseName, outDir, res, seed, pr, err)) return fail(QString::fromStdString(err));
        if (viewportWindow_) {
            viewportWindow_->InvalidateTexture(pr.albedoPath);
            viewportWindow_->InvalidateTexture(pr.normalPath);
            viewportWindow_->InvalidateTexture(pr.roughnessPath);
            viewportWindow_->InvalidateTexture(pr.aoPath);
        }
        const QString applyName = args.value("applyToTarget").toString();
        if (!applyName.isEmpty()) {
            if (Entity* target = findTarget(applyName)) {
                MaterialAsset::ApplyToEntity(*target, pr.pimatPath, err);
                if (target->id == selectedEntityId_) RefreshInspector();
            }
        }
        return ok(QJsonObject{
            {"albedo", QString::fromStdString(pr.albedoPath)},
            {"normal", QString::fromStdString(pr.normalPath)},
            {"roughness", QString::fromStdString(pr.roughnessPath)},
            {"ao", QString::fromStdString(pr.aoPath)},
            {"pimat", QString::fromStdString(pr.pimatPath)}
        });
    }

    if (name == "pi_scatter_props") {
        ScatterParams sp;
        sp.groupName = args.value("groupName").toString("ScatteredProps").toStdString();
        const QString pStr = args.value("preset").toString("PineTrees").toLower();
        if (pStr == "rocks" || pStr == "rock") sp.preset = ScatterPreset::Rocks;
        else if (pStr == "pinetrees" || pStr == "pine" || pStr == "trees") sp.preset = ScatterPreset::PineTrees;
        else if (pStr == "crates" || pStr == "crate") sp.preset = ScatterPreset::Crates;
        else if (pStr == "custommesh" || pStr == "custom") sp.preset = ScatterPreset::CustomMesh;
        else if (pStr == "prefab") sp.preset = ScatterPreset::Prefab;
        sp.templatePath = args.value("templatePath").toString().toStdString();
        sp.outputDir = args.value("outputDir").toString(
            currentProjectDir_.empty() ? QDir::currentPath() + "/Assets/Scatter" : QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/Scatter")
        ).toStdString();
        sp.heightmapPngPath = args.value("heightmapPath").toString(QString::fromStdString(lastTerrainHeightmapPath_)).toStdString();
        sp.heightmapHalfExtent = static_cast<float>(args.value("heightmapHalfExtent").toDouble(lastTerrainHalfExtent_));
        sp.heightMinY = static_cast<float>(args.value("minY").toDouble(0.0));
        sp.heightMaxY = static_cast<float>(args.value("maxY").toDouble(lastTerrainMaxHeight_));
        sp.areaHalfExtent = static_cast<float>(args.value("areaHalfExtent").toDouble(sp.heightmapHalfExtent * 0.9));
        sp.baseY = static_cast<float>(args.value("baseY").toDouble(0.0));
        sp.count = static_cast<uint32_t>(std::max(1, args.value("count").toInt(30)));
        sp.minSpacing = static_cast<float>(args.value("minSpacing").toDouble(6.0));
        sp.maxSlope = static_cast<float>(args.value("maxSlope").toDouble(0.60));
        sp.minHeightNorm = static_cast<float>(args.value("minHeightNorm").toDouble(0.0));
        sp.maxHeightNorm = static_cast<float>(args.value("maxHeightNorm").toDouble(0.72));
        sp.scaleMin = static_cast<float>(args.value("scaleMin").toDouble(0.85));
        sp.scaleMax = static_cast<float>(args.value("scaleMax").toDouble(1.35));
        sp.seed = static_cast<uint32_t>(args.value("seed").toInt(2026));
        sp.addPhysics = args.value("addPhysics").toBool(true);
        sp.tag = args.value("tag").toString().toStdString();

        ScatterResult sr;
        std::string err;
        if (!EnvironmentScatter::ScatterOnScene(scene_, sp, sr, err)) return fail(QString::fromStdString(err));
        RebuildHierarchy();
        return ok(QJsonObject{
            {"groupEntityId", static_cast<int>(sr.groupEntityId)},
            {"groupName", QString::fromStdString(sp.groupName)},
            {"spawnedCount", static_cast<int>(sr.spawnedCount)},
            {"generatedAsset", QString::fromStdString(sr.generatedAssetPath)}
        });
    }

    if (name == "pi_set_spline") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Target entity not found.");
        if (args.contains("enabled")) e->spline.enabled = args.value("enabled").toBool();
        if (args.contains("closedLoop")) e->spline.closedLoop = args.value("closedLoop").toBool();
        if (args.contains("followInPlay")) e->spline.followInPlay = args.value("followInPlay").toBool();
        if (args.contains("orientToPath")) e->spline.orientToPath = args.value("orientToPath").toBool();
        if (args.contains("pingPong")) e->spline.pingPong = args.value("pingPong").toBool();
        if (args.contains("speed")) e->spline.speed = static_cast<float>(args.value("speed").toDouble(e->spline.speed));
        if (args.contains("points") && args.value("points").isArray()) {
            const QJsonArray arr = args.value("points").toArray();
            e->spline.points.clear();
            for (const auto& v : arr) {
                if (v.isArray()) {
                    const QJsonArray pt = v.toArray();
                    if (pt.size() >= 3) {
                        e->spline.points.push_back({
                            static_cast<float>(pt[0].toDouble()),
                            static_cast<float>(pt[1].toDouble()),
                            static_cast<float>(pt[2].toDouble())
                        });
                    }
                }
            }
        }
        if (e->id == selectedEntityId_) RefreshInspector();
        return ok(QJsonObject{
            {"entityId", static_cast<int>(e->id)},
            {"pointCount", static_cast<int>(e->spline.points.size())},
            {"length", static_cast<double>(SplineEvaluator::ApproximateLength(e->spline, 10))}
        });
    }

    if (name == "pi_nav_bake") {
        NavGridConfig cfg;
        cfg.halfExtent = static_cast<float>(args.value("halfExtent").toDouble(lastTerrainHalfExtent_));
        cfg.cellSize = static_cast<float>(args.value("cellSize").toDouble(1.5));
        cfg.maxSlope = static_cast<float>(args.value("maxSlope").toDouble(0.65));
        cfg.agentRadius = static_cast<float>(args.value("agentRadius").toDouble(0.65));
        cfg.heightmapPngPath = args.value("heightmapPath").toString(QString::fromStdString(lastTerrainHeightmapPath_)).toStdString();
        cfg.minY = static_cast<float>(args.value("minY").toDouble(0.0));
        cfg.maxY = static_cast<float>(args.value("maxY").toDouble(lastTerrainMaxHeight_));
        std::string err;
        if (!navGrid_.Bake(scene_, cfg, err)) return fail(QString::fromStdString(err));
        const auto& st = navGrid_.Stats();
        return ok(QJsonObject{
            {"width", static_cast<int>(st.width)},
            {"height", static_cast<int>(st.height)},
            {"walkableCells", static_cast<int>(st.walkableCells)},
            {"blockedCells", static_cast<int>(st.blockedCells)}
        });
    }

    if (name == "pi_nav_find_path") {
        std::array<float, 3> start{}, goal{};
        if (!readVec3(args, "start", start) || !readVec3(args, "goal", goal)) {
            return fail("start and goal vec3 arrays required.");
        }
        std::vector<std::array<float, 3>> path;
        const bool found = navGrid_.FindPath(start, goal, path);
        if (args.value("visualize").toBool(false) && viewportWindow_) {
            viewportWindow_->SetDebugNavPath(path);
        }
        QJsonArray arr;
        for (const auto& pt : path) {
            arr.append(vec3Json(pt));
        }
        return ok(QJsonObject{
            {"found", found},
            {"waypointCount", static_cast<int>(path.size())},
            {"waypoints", arr}
        });
    }

    if (name == "pi_sculpt_terrain") {
        const std::string modeStr = args.value("mode").toString("raise").toLower().toStdString();
        SculptStroke st;
        if (modeStr == "lower") st.mode = SculptBrushMode::Lower;
        else if (modeStr == "smooth") st.mode = SculptBrushMode::Smooth;
        else if (modeStr == "flatten") st.mode = SculptBrushMode::Flatten;
        else st.mode = SculptBrushMode::Raise;
        st.worldX = static_cast<float>(args.value("x").toDouble(0.0));
        st.worldZ = static_cast<float>(args.value("z").toDouble(0.0));
        st.radius = static_cast<float>(args.value("radius").toDouble(10.0));
        st.strength = static_cast<float>(args.value("strength").toDouble(4.0));
        if (args.contains("targetHeight")) {
            st.useCenterHeightForFlatten = false;
            st.targetHeight = static_cast<float>(args.value("targetHeight").toDouble(0.0));
        }
        uint32_t targetId = static_cast<uint32_t>(args.value("entityId").toInt(0));
        if (targetId == 0 && args.contains("entityName")) {
            if (const Entity* e = scene_.FindEntityByName(args.value("entityName").toString().toStdString())) {
                targetId = e->id;
            }
        }
        std::string entName, objP, hmP, err;
        if (!SculptActiveTerrain(st, targetId, entName, objP, hmP, err)) {
            return fail(QString::fromStdString(err));
        }
        return ok(QJsonObject{
            {"entity", QString::fromStdString(entName)},
            {"objPath", QString::fromStdString(objP)},
            {"heightmapPath", QString::fromStdString(hmP)},
            {"mode", QString::fromStdString(modeStr)},
            {"x", st.worldX},
            {"z", st.worldZ},
            {"radius", st.radius},
            {"strength", st.strength}
        });
    }

    if (name == "pi_set_ui") {
        Entity* e = findTarget(args.value("target").toString());
        if (!e) return fail("Target entity not found.");
        if (args.contains("enabled")) e->ui.enabled = args.value("enabled").toBool();
        if (args.contains("type")) {
            const QString t = args.value("type").toString().toLower();
            if (t == "label") e->ui.type = UiElementType::Label;
            else if (t == "progressbar" || t == "progress") e->ui.type = UiElementType::ProgressBar;
            else if (t == "crosshair") e->ui.type = UiElementType::Crosshair;
            else e->ui.type = UiElementType::Panel;
        }
        if (args.contains("x")) e->ui.x = static_cast<float>(args.value("x").toDouble());
        if (args.contains("y")) e->ui.y = static_cast<float>(args.value("y").toDouble());
        if (args.contains("width")) e->ui.width = static_cast<float>(args.value("width").toDouble());
        if (args.contains("height")) e->ui.height = static_cast<float>(args.value("height").toDouble());
        if (args.contains("text")) e->ui.text = args.value("text").toString().toStdString();
        if (args.contains("value")) e->ui.value = std::clamp(static_cast<float>(args.value("value").toDouble()), 0.0f, 1.0f);
        if (args.contains("fontScale")) e->ui.fontScale = std::clamp(static_cast<float>(args.value("fontScale").toDouble()), 0.25f, 6.0f);
        if (args.contains("showInEdit")) e->ui.showInEdit = args.value("showInEdit").toBool();
        auto readRgba = [](const QJsonValue& v, std::array<float, 4>& dst) {
            if (!v.isArray()) return;
            const QJsonArray a = v.toArray();
            for (int i = 0; i < 4 && i < a.size(); ++i) dst[static_cast<size_t>(i)] = static_cast<float>(a[i].toDouble());
        };
        readRgba(args.value("color"), e->ui.color);
        readRgba(args.value("accentColor"), e->ui.accentColor);
        MarkDirty(true);
        if (e->id == selectedEntityId_) RefreshInspector();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"entity", QString::fromStdString(e->name)}, {"type", QString::fromLatin1(UiElementTypeName(e->ui.type))}});
    }

    if (name == "pi_export_game") {
        ExportConfig cfg;
        cfg.gameTitle = args.value("title").toString("PiGame");
        cfg.targetPlatform = ParseExportPlatform(args.value("platform").toString("windows"));
        cfg.androidPackageId = args.value("androidPackageId").toString("com.piengine.game");
        cfg.androidBuildApk = args.value("buildApk").toBool(false);
        cfg.outputDir = args.value("outputDir").toString();
        cfg.startupScenePath = args.value("scenePath").toString(QString::fromStdString(currentScenePath_));
        cfg.projectRootDir = args.value("projectRootDir").toString(QString::fromStdString(currentProjectDir_));
        cfg.width = static_cast<uint32_t>(std::max(320, args.value("width").toInt(1280)));
        cfg.height = static_cast<uint32_t>(std::max(240, args.value("height").toInt(720)));
        cfg.msaaSamples = static_cast<uint32_t>(args.value("msaaSamples").toInt(4));
        cfg.fullscreen = args.value("fullscreen").toBool(false);
        if (cfg.outputDir.isEmpty() || cfg.startupScenePath.isEmpty()) {
            return fail("outputDir and scenePath are required.");
        }
        QString outExe, outErr;
        if (!ExportStandaloneGame(cfg, outExe, outErr)) {
            return fail(outErr);
        }
        return ok(QJsonObject{
            {"platform", QString::fromUtf8(ExportPlatformName(cfg.targetPlatform))},
            {"exePath", outExe},
            {"outputPath", outExe},
            {"outputDir", cfg.outputDir}
        });
    }

    if (name == "pi_generate_building") {
        const QString stStr = args.value("style").toString("cabin").toLower();
        BuildingParams bp;
        if (stStr == "watchtower" || stStr == "tower") bp.style = BuildingStyle::Watchtower;
        else if (stStr == "arch" || stStr == "stonearch") bp.style = BuildingStyle::StoneArch;
        else if (stStr == "warehouse" || stStr == "modernwarehouse") bp.style = BuildingStyle::ModernWarehouse;
        else bp.style = BuildingStyle::AlpineCabin;
        bp.name = args.value("name").toString(stStr == "watchtower" ? "Watchtower" : (stStr == "arch" ? "StoneArch" : "AlpineCabin")).toStdString();
        bp.width = static_cast<float>(args.value("width").toDouble(bp.width));
        bp.depth = static_cast<float>(args.value("depth").toDouble(bp.depth));
        bp.height = static_cast<float>(args.value("height").toDouble(bp.height));
        QString outDir = args.value("outputDir").toString();
        if (outDir.isEmpty()) {
            outDir = !currentProjectDir_.empty()
                ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
                : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
        }
        BuildingResult res;
        std::string err;
        if (!BuildingGenerator::GenerateAndSave(bp, outDir.toStdString(), res, err)) {
            return fail(QString::fromStdString(err));
        }
        ModelLoader::ClearCache();
        Entity& be = scene_.CreateEntity(bp.name, PrimitiveType::CustomMesh);
        be.transform.position = {0.0f, 0.0f, 0.0f};
        readVec3(args, "position", be.transform.position);
        if (args.contains("rotationY")) be.transform.rotationDeg[1] = static_cast<float>(args.value("rotationY").toDouble());
        be.meshPath = res.meshObjPath;
        be.material.baseColor = {1.0f, 1.0f, 1.0f};
        be.material.texturePath = res.albedoPngPath;
        be.material.roughness = 0.85f;
        be.physics.enabled = true;
        be.physics.motionType = PhysicsMotionType::Static;
        be.physics.shapeType = PhysicsShapeType::TriangleMesh;
        if (viewportWindow_) {
            viewportWindow_->InvalidateMesh(res.meshObjPath);
            viewportWindow_->InvalidateTexture(res.albedoPngPath);
            viewportWindow_->RequestRender();
        }
        MarkDirty(true);
        RebuildHierarchy();
        return ok(QJsonObject{
            {"entity", QString::fromStdString(be.name)},
            {"id", static_cast<int>(be.id)},
            {"meshObjPath", QString::fromStdString(res.meshObjPath)},
            {"albedoPngPath", QString::fromStdString(res.albedoPngPath)},
            {"vertices", static_cast<int>(res.vertexCount)},
            {"triangles", static_cast<int>(res.triangleCount)}
        });
    }

    if (name == "pi_generate_spline_mesh") {
        Entity* spEnt = findTarget(args.value("target").toString());
        if (!spEnt || spEnt->spline.points.size() < 2) {
            return fail("Target entity with >= 2 spline points not found.");
        }
        const QString profStr = args.value("profile").toString("road").toLower();
        SplineMeshParams mp;
        if (profStr == "bridge") mp.profile = SplineMeshProfile::Bridge;
        else if (profStr == "wall" || profStr == "stonewall") mp.profile = SplineMeshProfile::StoneWall;
        else if (profStr == "trail" || profStr == "dirttrail") mp.profile = SplineMeshProfile::DirtTrail;
        else mp.profile = SplineMeshProfile::Road;
        mp.name = args.value("meshName").toString(QString::fromStdString(spEnt->name + "_Mesh")).toStdString();
        mp.width = static_cast<float>(args.value("width").toDouble(5.0));
        mp.thickness = static_cast<float>(args.value("thickness").toDouble(0.45));
        mp.samplesPerSegment = args.value("samplesPerSegment").toInt(14);
        mp.conformToTerrain = args.value("conformToTerrain").toBool(mp.profile != SplineMeshProfile::Bridge);
        mp.heightOffset = static_cast<float>(args.value("heightOffset").toDouble(0.08));
        mp.heightmapPath = !lastTerrainHeightmapPath_.empty() ? lastTerrainHeightmapPath_ : scene_.Lighting().grassHeightmapPath;
        mp.heightmapHalfExtent = std::max(4.0f, lastTerrainHalfExtent_);
        mp.heightMinY = scene_.Lighting().grassMinY;
        mp.heightMaxY = std::max(mp.heightMinY + 1.0f, lastTerrainMaxHeight_);

        QString outDir = args.value("outputDir").toString();
        if (outDir.isEmpty()) {
            outDir = !currentProjectDir_.empty()
                ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets")
                : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets") : QDir::tempPath());
        }
        SplineMeshResult res;
        std::string err;
        if (!SplineMeshGenerator::GenerateAndSave(spEnt->spline, mp, outDir.toStdString(), res, err)) {
            return fail(QString::fromStdString(err));
        }
        ModelLoader::ClearCache();
        Entity& me = scene_.CreateEntity(mp.name, PrimitiveType::CustomMesh);
        me.transform.position = {0.0f, 0.0f, 0.0f};
        me.meshPath = res.meshObjPath;
        me.material.baseColor = {1.0f, 1.0f, 1.0f};
        me.material.texturePath = res.albedoPngPath;
        me.material.roughness = 0.85f;
        me.physics.enabled = true;
        me.physics.motionType = PhysicsMotionType::Static;
        me.physics.shapeType = PhysicsShapeType::TriangleMesh;
        if (viewportWindow_) {
            viewportWindow_->InvalidateMesh(res.meshObjPath);
            viewportWindow_->InvalidateTexture(res.albedoPngPath);
            viewportWindow_->RequestRender();
        }
        MarkDirty(true);
        RebuildHierarchy();
        return ok(QJsonObject{
            {"entity", QString::fromStdString(me.name)},
            {"id", static_cast<int>(me.id)},
            {"meshObjPath", QString::fromStdString(res.meshObjPath)},
            {"albedoPngPath", QString::fromStdString(res.albedoPngPath)},
            {"vertices", static_cast<int>(res.vertexCount)},
            {"triangles", static_cast<int>(res.triangleCount)},
            {"length", res.pathLength}
        });
    }

    if (name == "pi_group_entities") {
        std::vector<uint32_t> ids;
        const QJsonArray arr = args.value("names").toArray();
        for (const QJsonValue& v : arr) {
            if (const Entity* e = scene_.FindEntityByName(v.toString().toStdString())) {
                ids.push_back(e->id);
            }
        }
        const std::string gName = args.value("groupName").toString("Group").toStdString();
        const uint32_t grpId = GroupEntitiesByIds(ids, gName);
        if (grpId == 0) return fail("No valid entities found to group.");
        return ok(QJsonObject{{"groupId", static_cast<int>(grpId)}, {"groupName", QString::fromStdString(gName)}, {"count", static_cast<int>(ids.size())}});
    }

    if (name == "pi_import_model") {
        if (simState_ != SimulationState::Edit) return fail("Stop simulation before importing models.");
        const std::string modelOrZipPath = args.value("path").toString().toStdString();
        if (modelOrZipPath.empty()) return fail("path is required.");
        ImportedModelInfo info;
        std::string err;
        if (!ModelImporter::PrepareModelImport(modelOrZipPath, currentProjectDir_, info, err)) {
            return fail(QString::fromStdString(err));
        }
        auto loaded = ModelLoader::LoadCached(info.modelPath, err);
        if (!loaded) {
            return fail(QString::fromStdString(err));
        }
        std::optional<std::array<float, 3>> posOpt;
        if (args.contains("position") && args.value("position").isArray()) {
            const auto a = args.value("position").toArray();
            if (a.size() >= 3) {
                posOpt = std::array<float, 3>{
                    static_cast<float>(a[0].toDouble()),
                    static_cast<float>(a[1].toDouble()),
                    static_cast<float>(a[2].toDouble())
                };
            }
        }
        std::optional<std::array<float, 3>> scaleOpt;
        if (args.contains("scale") && args.value("scale").isArray()) {
            const auto a = args.value("scale").toArray();
            if (a.size() >= 3) {
                scaleOpt = std::array<float, 3>{
                    static_cast<float>(a[0].toDouble(1.0)),
                    static_cast<float>(a[1].toDouble(1.0)),
                    static_cast<float>(a[2].toDouble(1.0))
                };
            }
        }
        const std::string customName = args.value("name").toString().toStdString();
        const uint32_t entityId = CreateEntityFromImportedModel(info, loaded, customName, posOpt, scaleOpt);
        const Entity* created = scene_.FindEntity(entityId);
        return ok(QJsonObject{
            {"entityId", static_cast<int>(entityId)},
            {"name", QString::fromStdString(created ? created->name : info.displayName)},
            {"meshPath", QString::fromStdString(info.modelPath)},
            {"extractedDir", QString::fromStdString(info.extractedDir)},
            {"extractedFiles", static_cast<int>(info.extractedFileCount)},
            {"vertices", static_cast<int>(loaded->vertices.size())},
            {"triangles", static_cast<int>(loaded->indices.size() / 3)},
            {"albedoPath", QString::fromStdString(info.albedoPath)},
            {"normalPath", QString::fromStdString(info.normalPath)},
            {"roughnessPath", QString::fromStdString(info.roughnessPath)},
            {"aoPath", QString::fromStdString(info.aoPath)}
        });
    }

    if (name == "pi_import_usd") {
        const std::string usdPath = args.value("path").toString().toStdString();
        const QString mode = args.value("mode").toString("stage").toLower();
        if (usdPath.empty()) return fail("path is required.");
        if (mode == "mesh") {
            SpawnModelFromPath(usdPath);
            return ok(QJsonObject{{"mode", "mesh"}, {"path", QString::fromStdString(usdPath)}});
        }
        const QString expDir = !currentProjectDir_.empty()
            ? QDir(QString::fromStdString(currentProjectDir_)).filePath("Assets/USD")
            : (!currentScenePath_.empty() ? QFileInfo(QString::fromStdString(currentScenePath_)).dir().filePath("Assets/USD") : QDir::tempPath());
        uint32_t created = 0;
        std::string err;
        if (!UsdLoader::ImportStageIntoScene(usdPath, scene_, expDir.toStdString(), created, err)) {
            return fail(QString::fromStdString(err));
        }
        MarkDirty(true);
        RebuildHierarchy();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"mode", "stage"}, {"created", static_cast<int>(created)}, {"path", QString::fromStdString(usdPath)}});
    }

    if (name == "pi_export_usd") {
        const std::string usdPath = args.value("path").toString().toStdString();
        if (usdPath.empty()) return fail("path is required.");
        std::string err;
        if (!UsdLoader::ExportSceneToUsd(scene_, usdPath, err)) {
            return fail(QString::fromStdString(err));
        }
        return ok(QJsonObject{{"path", QString::fromStdString(usdPath)}, {"sdk", QString::fromStdString(UsdLoader::GetSdkVersion())}});
    }

    if (name == "pi_console_cmd") {
        const std::string cmdLine = args.value("command").toString().toStdString();
        if (cmdLine.empty()) return fail("command is required.");
        std::string resp;
        const bool handled = ConsoleVars::Instance().ExecuteCommand(cmdLine, resp);
        if (!handled) {
            return fail("Not a recognized console command/CVar: " + QString::fromStdString(cmdLine));
        }
        UpdateScalabilityChecks();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"response", QString::fromStdString(resp)}});
    }

    if (name == "pi_erode_terrain") {
        const bool hydraulic = args.value("mode").toString("hydraulic").toLower() != "thermal";
        const uint32_t iters = static_cast<uint32_t>(std::max(1, args.value("iterations").toInt(hydraulic ? 4000 : 8)));
        const float strength = static_cast<float>(args.value("strength").toDouble(0.3));
        std::string entName, err;
        if (!ErodeActiveTerrain(hydraulic, iters, strength, entName, err)) {
            return fail(QString::fromStdString(err));
        }
        return ok(QJsonObject{{"entity", QString::fromStdString(entName)}, {"mode", hydraulic ? "hydraulic" : "thermal"}, {"iterations", static_cast<int>(iters)}});
    }

    if (name == "pi_set_sprite") {
        const std::string target = args.value("target").toString().toStdString();
        Entity* e = scene_.FindEntityByName(target);
        if (!e) {
            bool isNum = false;
            const uint32_t id = args.value("target").toString().toUInt(&isNum);
            if (isNum) e = scene_.FindEntity(id);
        }
        if (!e) return fail("Target entity not found: " + QString::fromStdString(target));
        if (args.contains("enabled")) e->sprite.enabled = args.value("enabled").toBool();
        if (args.contains("texturePath")) e->sprite.texturePath = args.value("texturePath").toString().toStdString();
        if (args.contains("cols")) e->sprite.cols = std::max(1, args.value("cols").toInt());
        if (args.contains("rows")) e->sprite.rows = std::max(1, args.value("rows").toInt());
        if (args.contains("fps")) e->sprite.fps = static_cast<float>(args.value("fps").toDouble());
        if (args.contains("frame")) e->sprite.frame = std::max(0, args.value("frame").toInt());
        if (args.contains("billboard")) e->sprite.billboard = args.value("billboard").toBool();
        if (args.contains("width")) e->sprite.width = static_cast<float>(args.value("width").toDouble());
        if (args.contains("height")) e->sprite.height = static_cast<float>(args.value("height").toDouble());
        if (args.contains("playing")) e->sprite.playing = args.value("playing").toBool();
        if (args.contains("tint") && args.value("tint").isArray()) {
            const auto arr = args.value("tint").toArray();
            if (arr.size() >= 3) {
                e->sprite.tint[0] = static_cast<float>(arr[0].toDouble(1.0));
                e->sprite.tint[1] = static_cast<float>(arr[1].toDouble(1.0));
                e->sprite.tint[2] = static_cast<float>(arr[2].toDouble(1.0));
                e->sprite.tint[3] = (arr.size() >= 4) ? static_cast<float>(arr[3].toDouble(1.0)) : 1.0f;
            }
        }
        if (e->id == selectedEntityId_) RefreshInspector();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{{"entity", QString::fromStdString(e->name)}, {"enabled", e->sprite.enabled}});
    }

    if (name == "pi_render_movie_queue") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        const std::string outDir = args.value("outputDir").toString().toStdString();
        if (outDir.empty()) return fail("outputDir is required.");
        MovieRenderConfig cfg;
        cfg.outputDir = outDir;
        cfg.filenamePrefix = args.value("prefix").toString("frame_").toStdString();
        cfg.fps = static_cast<float>(args.value("fps").toDouble(24.0));
        cfg.durationSec = static_cast<float>(args.value("durationSec").toDouble(0.25));
        cfg.startTimeSec = static_cast<float>(args.value("startTimeSec").toDouble(0.0));
        Scene backup = scene_;
        MovieRenderResult res;
        std::string err;
        const bool okMrq = MovieRenderQueue::Run(scene_, cfg,
            [&](const std::string& pngPath, uint32_t, float, std::string& capErr) {
                if (!viewportWindow_->RenderNowAndCapture(pngPath)) {
                    capErr = "RenderNowAndCapture failed for " + pngPath;
                    return false;
                }
                return true;
            }, res, err);
        scene_ = std::move(backup);
        if (!okMrq) return fail(QString::fromStdString(err));
        QJsonArray files;
        for (const auto& f : res.outputFiles) files.append(QString::fromStdString(f));
        return ok(QJsonObject{{"framesRendered", static_cast<int>(res.framesRendered)}, {"files", files}});
    }

    if (name == "pi_render_movie_mp4") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        const std::string outPath = args.value("outputPath").toString().toStdString();
        if (outPath.empty()) return fail("outputPath is required.");

        CameraPath cp;
        cp.closedLoop = args.value("closedLoop").toBool(false);
        cp.easeInOut = args.value("easeInOut").toBool(true);
        cp.lookMode = static_cast<CameraLookMode>(std::clamp(args.value("lookMode").toInt(0), 0, 2));
        cp.trackEntityName = args.value("trackEntityName").toString().toStdString();
        cp.durationSec = static_cast<float>(std::max(0.2, args.value("durationSec").toDouble(2.0)));

        const std::string splineName = args.value("splineEntityName").toString().toStdString();
        if (!splineName.empty()) {
            if (const Entity* se = scene_.FindEntityByName(splineName); se && se->spline.enabled && se->spline.points.size() >= 2) {
                cp.closedLoop = se->spline.closedLoop;
                cp.keyframes.clear();
                for (const auto& pt : se->spline.points) {
                    CameraKeyframe kf;
                    kf.position = pt;
                    kf.target = {pt[0], pt[1], pt[2] + 5.0f};
                    kf.fovDeg = se->camera.enabled ? se->camera.fovDeg : 52.0f;
                    cp.keyframes.push_back(kf);
                }
                if (!args.contains("lookMode")) cp.lookMode = CameraLookMode::PathTangent;
            }
        }
        const QJsonArray kfs = args.value("keyframes").toArray();
        for (const QJsonValue& kv : kfs) {
            const QJsonObject ko = kv.toObject();
            const QJsonArray pa = ko.value("position").toArray();
            const QJsonArray ta = ko.value("target").toArray();
            if (pa.size() < 3) continue;
            CameraKeyframe kf;
            kf.position = {static_cast<float>(pa[0].toDouble()), static_cast<float>(pa[1].toDouble()), static_cast<float>(pa[2].toDouble())};
            if (ta.size() >= 3) {
                kf.target = {static_cast<float>(ta[0].toDouble()), static_cast<float>(ta[1].toDouble()), static_cast<float>(ta[2].toDouble())};
            }
            kf.fovDeg = static_cast<float>(std::clamp(ko.value("fovDeg").toDouble(52.0), 20.0, 110.0));
            cp.keyframes.push_back(kf);
        }
        if (cp.keyframes.empty()) {
            const Camera& c = viewportWindow_->GetCamera();
            cp.keyframes.push_back({c.GetPosition(), c.GetTarget(), c.GetFovDeg()});
        }

        const uint32_t fps = static_cast<uint32_t>(std::clamp(args.value("fps").toInt(24), 1, 120));
        const uint32_t totalFrames = std::clamp(static_cast<uint32_t>(std::ceil(cp.durationSec * fps)), 1u, 3600u);
        const float dt = 1.0f / static_cast<float>(fps);
        const bool hideUi = args.value("hideEditorUi").toBool(true);
        const bool advanceTod = args.value("advanceTimeOfDay").toBool(true);

        Camera& cam = viewportWindow_->GetCameraMutable();
        const auto savedPos = cam.GetPosition();
        const auto savedTgt = cam.GetTarget();
        const float savedFov = cam.GetFovDeg();
        const bool savedDirect = cam.IsUsingDirectPose();
        Scene backup = scene_;

        RenderOptions opts;
        opts.showGrid = !hideUi && viewportWindow_->ShowGrid();
        opts.showSelectionBounds = !hideUi && viewportWindow_->ShowSelectionBounds();
        opts.showHud = !hideUi && viewportWindow_->ShowHud();
        opts.showAxisGizmo = !hideUi;
        opts.showEditorIcons = !hideUi;
        opts.showTransformGizmo = !hideUi && viewportWindow_->ShowTransformGizmo();
        opts.showPhysicsColliders = !hideUi && viewportWindow_->ShowPhysicsColliders();
        opts.frustumCulling = viewportWindow_->FrustumCulling();

        viewportWindow_->SetRenderTimerPaused(true);
        AnimationPlayer animPlayer;
        SplineRunner splineRunner;
        animPlayer.Start(scene_);
        splineRunner.Reset();

        VideoEncoder enc;
        bool encOpen = false;
        std::string err;
        bool okEnc = true;
        uint32_t encW = 0, encH = 0;

        for (uint32_t i = 0; i < totalFrames; ++i) {
            const float t01 = (totalFrames > 1) ? (static_cast<float>(i) / static_cast<float>(totalFrames - 1)) : 0.0f;
            std::array<float, 3> pos{}, tgt{};
            float fov = 52.0f;
            if (cp.Evaluate(t01, &scene_, pos, tgt, fov)) {
                cam.SetDirectPose(pos, tgt);
                cam.SetFovDeg(fov);
            }
            ImageRGBA frame;
            if (!viewportWindow_->RenderNowToRgba(frame, &opts)) {
                okEnc = false; err = "RenderNowToRgba failed at frame " + std::to_string(i); break;
            }
            if (!encOpen) {
                VideoEncodeConfig vc;
                vc.outputPath = outPath;
                vc.width = frame.width;
                vc.height = frame.height;
                vc.fps = fps;
                vc.bitrateBps = static_cast<uint32_t>(std::clamp(args.value("bitrateMbps").toInt(16), 1, 80)) * 1000000u;
                if (!enc.Begin(vc, err)) { okEnc = false; break; }
                encOpen = true;
                encW = enc.EncodedWidth();
                encH = enc.EncodedHeight();
            }
            if (!enc.WriteFrameRgba(frame.pixels.data(), frame.width, frame.height, err)) {
                okEnc = false; break;
            }
            animPlayer.Step(scene_, dt);
            splineRunner.Step(scene_, dt);
            if (advanceTod) TimeOfDay::Step(scene_, dt);
        }
        animPlayer.Stop();
        if (encOpen) {
            if (okEnc) okEnc = enc.Finish(err);
            else enc.Abort();
        }
        scene_ = std::move(backup);
        cam.SetFovDeg(savedFov);
        if (savedDirect) cam.SetDirectPose(savedPos, savedTgt);
        else { cam.ClearDirectPose(); cam.FocusOn(savedTgt, std::max(0.5f, cam.GetDistance())); }
        viewportWindow_->SetRenderTimerPaused(false);

        if (!okEnc) return fail(QString::fromStdString(err));
        return ok(QJsonObject{
            {"outputPath", QString::fromStdString(outPath)},
            {"framesRendered", static_cast<int>(totalFrames)},
            {"fps", static_cast<int>(fps)},
            {"width", static_cast<int>(encW)},
            {"height", static_cast<int>(encH)}
        });
    }

    if (name == "pi_set_graphics_backend") {
        const std::string reqStr = args.value("backend").toString().toStdString();
        const GraphicsBackend req = ParseGraphicsBackend(reqStr, static_cast<GraphicsBackend>(255));
        if (static_cast<uint8_t>(req) > static_cast<uint8_t>(GraphicsBackend::Metal)) {
            return fail("Invalid backend. Expected: dx12 | dx11 | vulkan | opengl | metal");
        }
        std::string err;
        const bool switched = SwitchGraphicsBackend(req, err);
        QJsonArray avail;
        for (GraphicsBackend b : {GraphicsBackend::DX12, GraphicsBackend::DX11, GraphicsBackend::Vulkan, GraphicsBackend::OpenGL, GraphicsBackend::Metal}) {
            if (IsGraphicsBackendAvailableOnHost(b)) avail.append(QString::fromUtf8(GraphicsBackendShortTag(b)));
        }
        if (!switched) {
            return fail(QString::fromStdString(err));
        }
        const RenderStats& s = viewportWindow_ ? viewportWindow_->RendererStats() : RenderStats{};
        return ok(QJsonObject{
            {"backend", QString::fromUtf8(GraphicsBackendName(activeBackend_))},
            {"tag", QString::fromUtf8(GraphicsBackendShortTag(activeBackend_))},
            {"adapter", QString::fromStdString(s.adapterName)},
            {"featureLevel", QString::fromStdString(s.featureLevel)},
            {"vramMB", static_cast<int>(s.dedicatedVramMB)},
            {"availableBackends", avail}
        });
    }

    if (name == "pi_set_msaa") {
        if (!viewportWindow_) return fail("Viewport unavailable.");
        const uint32_t req = static_cast<uint32_t>(std::max(1, args.value("samples").toInt(4)));
        const bool okMsaa = viewportWindow_->SetMsaaSamples(req);
        const uint32_t active = viewportWindow_->GetMsaaSamples();
        const uint32_t maxSup = viewportWindow_->GetMaxSupportedMsaaSamples();
        static constexpr uint32_t kVals[5]{1u, 2u, 4u, 8u, 16u};
        for (int k = 0; k < 5; ++k) {
            if (msaaActions_[k]) {
                const bool blk = msaaActions_[k]->blockSignals(true);
                msaaActions_[k]->setChecked(kVals[k] == active);
                msaaActions_[k]->blockSignals(blk);
            }
        }
        UpdateHudOverlayText();
        return ok(QJsonObject{
            {"switched", okMsaa},
            {"requested", static_cast<int>(req)},
            {"active", static_cast<int>(active)},
            {"maxSupported", static_cast<int>(maxSup)}
        });
    }

    if (name == "pi_get_busy_state") {
        const AsyncBusySnapshot snap = asyncTasks_.Snapshot();
        return ok(QJsonObject{
            {"busy", syncBusyActive_ || snap.busy},
            {"task", syncBusyActive_ ? syncBusyTask_ : QString::fromStdString(snap.taskName)},
            {"elapsedSec", syncBusyActive_
                ? std::chrono::duration<double>(std::chrono::steady_clock::now() - syncBusyStart_).count()
                : snap.elapsedSec},
            {"queued", static_cast<int>(snap.queuedCount)}
        });
    }

    if (name == "pi_trigger_async_job") {
        const QString job = args.value("job").toString().toLower();
        if (job == "demo_wait") {
            const int ms = std::clamp(args.value("durationMs").toInt(1500), 100, 10000);
            RunAsyncJob("Compiling Assets (Demo)", [ms]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            });
            return ok(QJsonObject{{"queued", "demo_wait"}, {"durationMs", ms}});
        }
        if (job == "self_test") {
            RunAsyncJob("Running Self-Test (25 suites)", []() {
                EngineSelfTest::RunAll();
            });
            return ok(QJsonObject{{"queued", "self_test"}});
        }
        return fail("Unknown job: " + job);
    }

    if (name == "pi_run_self_test") {
        const SelfTestReport rep = EngineSelfTest::RunAll();
        QJsonArray cases;
        for (const auto& c : rep.cases) {
            cases.append(QJsonObject{
                {"name", QString::fromStdString(c.name)},
                {"passed", c.passed},
                {"detail", QString::fromStdString(c.detail)}
            });
        }
        return ok(QJsonObject{
            {"passed", static_cast<int>(rep.passed)},
            {"failed", static_cast<int>(rep.failed)},
            {"cases", cases}
        });
    }

    if (name == "pi_set_ai") {
        const std::string target = args.value("target").toString().toStdString();
        Entity* e = scene_.FindEntityByName(target);
        if (!e) {
            bool isNum = false;
            const uint32_t id = args.value("target").toString().toUInt(&isNum);
            if (isNum) e = scene_.FindEntity(id);
        }
        if (!e) return fail("Target entity not found: " + QString::fromStdString(target));
        if (args.contains("enabled")) e->ai.enabled = args.value("enabled").toBool();
        if (args.contains("sightRange")) e->ai.sightRange = static_cast<float>(args.value("sightRange").toDouble());
        if (args.contains("sightHalfAngleDeg")) e->ai.sightHalfAngleDeg = static_cast<float>(args.value("sightHalfAngleDeg").toDouble());
        if (args.contains("hearingRange")) e->ai.hearingRange = static_cast<float>(args.value("hearingRange").toDouble());
        if (args.contains("moveSpeed")) e->ai.moveSpeed = static_cast<float>(args.value("moveSpeed").toDouble());
        if (args.contains("isStimulusSource")) e->ai.isStimulusSource = args.value("isStimulusSource").toBool();
        if (args.contains("patrolTargetName")) e->ai.patrolTargetName = args.value("patrolTargetName").toString().toStdString();
        if (args.contains("teamId")) e->ai.teamId = args.value("teamId").toInt();
        if (args.contains("behaviorMode")) {
            const QString m = args.value("behaviorMode").toString().toLower();
            if (m == "idle") e->ai.behaviorMode = AiBehaviorMode::Idle;
            else if (m == "patrol") e->ai.behaviorMode = AiBehaviorMode::Patrol;
            else if (m == "chaseperceived" || m == "chase") e->ai.behaviorMode = AiBehaviorMode::ChasePerceived;
            else if (m == "behaviortree" || m == "bt") e->ai.behaviorMode = AiBehaviorMode::BehaviorTree;
        }
        aiSystem_.Step(scene_, navGrid_.IsBaked() ? &navGrid_ : nullptr, 0.0f);
        PushAiDebugToViewport();
        if (e->id == selectedEntityId_) RefreshInspector();
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{
            {"entity", QString::fromStdString(e->name)},
            {"enabled", e->ai.enabled},
            {"perceivedTarget", static_cast<int>(aiSystem_.GetPerceivedTarget(e->id))}
        });
    }

    if (name == "pi_set_debug_view") {
        if (args.contains("showPhysicsColliders") && toggleCollidersAction_) {
            toggleCollidersAction_->setChecked(args.value("showPhysicsColliders").toBool());
        } else if (args.contains("showPhysicsColliders") && viewportWindow_) {
            viewportWindow_->SetShowPhysicsColliders(args.value("showPhysicsColliders").toBool());
        }
        if (args.contains("showAiDebug")) {
            const bool show = args.value("showAiDebug").toBool();
            if (toggleAiDebugAction_) toggleAiDebugAction_->setChecked(show);
            else if (viewportWindow_) viewportWindow_->SetShowAiDebug(show);
            aiSystem_.Step(scene_, navGrid_.IsBaked() ? &navGrid_ : nullptr, 0.0f);
            PushAiDebugToViewport();
        }
        if (args.contains("atmospherePreset")) {
            ApplyAtmospherePreset(args.value("atmospherePreset").toInt());
        }
        return ok();
    }

    if (name == "pi_lock_camera") {
        const QString scope = args.value("scope").toString("both").toLower();
        const bool unlock = args.value("unlock").toBool(false);
        Entity* targetEntity = unlock ? nullptr : findTarget(args.value("target").toString());
        if (!unlock && !targetEntity) {
            return fail("Target entity not found for pi_lock_camera.");
        }

        if (viewportWindow_ && (scope == "viewport" || scope == "both")) {
            viewportWindow_->SetLockedEntityId(unlock ? 0 : targetEntity->id);
        }

        QString mainCamTarget;
        if (scope == "main" || scope == "both") {
            for (Entity& e : scene_.EntitiesMutable()) {
                if (e.camera.enabled && e.camera.isMain) {
                    if (unlock) {
                        e.camera.mode = CameraMode::FreeOrbit;
                        e.camera.targetEntityName.clear();
                    } else if (e.id != targetEntity->id) {
                        e.camera.mode = CameraMode::LookAt;
                        e.camera.targetEntityName = targetEntity->name;
                        mainCamTarget = QString::fromStdString(targetEntity->name);
                    }
                    break;
                }
            }
            Camera::SyncLookAtEntities(scene_);
            RefreshInspector();
        }
        if (viewportWindow_) viewportWindow_->RequestRender();
        return ok(QJsonObject{
            {"lockedViewportEntityId", static_cast<int>(viewportWindow_ ? viewportWindow_->LockedEntityId() : 0u)},
            {"mainCameraTarget", mainCamTarget}
        });
    }

    if (name == "pi_screenshot") {
        const std::string path = args.value("path").toString().toStdString();
        if (path.empty() || !viewportWindow_) return fail("Invalid screenshot path or viewport.");
        viewportWindow_->RequestScreenshot(path);
        return ok(QJsonObject{{"queued", QString::fromStdString(path)}});
    }

    return fail("Unknown MCP tool: " + QString::fromStdString(name));
}

} // namespace Pi
