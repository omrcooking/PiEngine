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
#include "Core/DataFormatToolkit.hpp"
#include "Core/UiCacheToolkit.hpp"
#include "Core/NetAudioToolkit.hpp"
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

// ApplyDarkTheme() extracted to Source/Editor/MainWindowTheme.cpp

// BuildActionsAndMenus() and BuildToolBar() extracted to Source/Editor/MainWindowMenus.cpp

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

// BuildInspectorDock() extracted to Source/Editor/MainWindowInspector.cpp

// Dock builders & helpers extracted to Source/Editor/MainWindowDocks.cpp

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

// Terrain/Building/Spline dialog launchers extracted to Source/Editor/MainWindowGenerators.cpp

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

// Procedural Terrain / PBR / Scatter / ProjectSettings extracted to Source/Editor/MainWindowGenerators.cpp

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

// CreateViewportForBackend(), UpdateBackendMenuChecks(), SwitchGraphicsBackend() extracted to Source/Editor/MainWindowViewport.cpp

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

// RefreshInspector/Lighting/World/ColorButton extracted to Source/Editor/MainWindowInspectorSlots.cpp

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

// OpenProject(), ConfirmDiscardChanges(), SaveSceneToPath(), Undo/Redo, New/Open/Save/AutoSave/Export/Screenshot extracted to Source/Editor/MainWindowSceneIO.cpp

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

// OnHierarchyContextMenu() and ShowEntityContextMenu() moved to Source/Editor/MainWindowDocks.cpp


// Inspector/entity property slots extracted to Source/Editor/MainWindowInspectorSlots.cpp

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

// DispatchMcpTool() extracted to Source/Editor/MainWindowMcp.cpp


} // namespace Pi
