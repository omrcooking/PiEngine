#pragma once

#include "Core/Animator.hpp"
#include "Core/AsyncTaskQueue.hpp"
#include "Core/AiSystem.hpp"
#include "Core/AudioEngine.hpp"
#include "Core/EnhancedInput.hpp"
#include "Core/IRenderer.hpp"
#include "Core/InputSystem.hpp"
#include "Core/Logger.hpp"
#include "Core/NavGrid.hpp"
#include "Core/RecastNavMesh.hpp"
#include "Core/NetDriver.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/SaveGame.hpp"
#include "Core/Scene.hpp"
#include "Core/ScriptEngine.hpp"
#include "Core/Spline.hpp"
#include "Core/TerrainSculptor.hpp"
#include "Core/TimeOfDay.hpp"
#include "Core/World.hpp"

#include <QMainWindow>
#include <QJsonObject>
#include <QPointer>
#include <QTimer>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFileSystemWatcher;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace Pi {

class BlueprintEditorDialog;
class AudioMixerWidget;
class CustomTitleBar;
class DX12ViewportWindow;
class EditorMcpServer;
class FilePanelWidget;
class HistoryWidget;
class MaterialPreviewWidget;
class MovieMakerWidget;
class ProfilerWidget;
class SceneStatsWidget;
struct ProjectInfo;
class ScriptEditorDialog;
class SplashScreen;
class TerrainSculptDialog;
class AssetPlacementDialog;
class TimelineWidget;
struct ImportedModelInfo;
struct MeshData;

struct SceneSnapshot {
    std::vector<Entity> entities;
    uint32_t nextId = 1;
    LightingSettings lighting;
    PhysicsSettings physics;
    uint32_t selectedEntityId = 0;
    std::string label = "Scene Edit";
};

enum class SimulationState : uint8_t {
    Edit,
    Playing,
    Paused
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(SplashScreen* splash = nullptr, QWidget* parent = nullptr, GraphicsBackend initialBackend = GraphicsBackend::DX12);
    ~MainWindow() override;

    bool OpenScenePath(const std::string& path);
    void OpenProject(const ProjectInfo& project);
    bool WantsReturnToLauncher() const { return returnToLauncher_; }

private:
    QJsonObject DispatchMcpTool(const std::string& name, const QJsonObject& args);

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private slots:
    void OnNewScene();
    void OnOpenScene();
    void OnSaveScene();
    void OnSaveSceneAs();
    void OnAutoSaveTimeout();
    void OnRestoreAutoSave();
    void OnExportPackage();
    void OnExportStandaloneGame();
    void OnSaveScreenshot();

    void OnUndo();
    void OnRedo();

    void OnPlayToggle();
    void OnPauseToggle();
    void OnStopSimulation();
    void OnFrameStepped(float deltaTimeSec);

    void OnAddPrimitive(PrimitiveType type);
    void OnAddLightEntity(LightType type);
    void OnAddTriggerEntity();
    void OnAddAudioSourceEntity();
    void OnAddParciEmitterEntity();
    void OnParciPresetChanged(int index);
    void OnParciChanged();
    void OnParciBurstClicked();
    void OnLightComponentChanged();
    void OnLightColorClicked();
    void OnImportModel();
    void OnCompressSelectedMeshDraco();
    void OnDuplicateSelected();
    void OnDeleteSelected();
    void OnFocusSelected();
    void OnToggleLockViewportCamera();
    void OnResetCamera();

    void OnHierarchySelectionChanged();
    void OnHierarchyItemChanged(QTreeWidgetItem* item, int column);
    void OnHierarchyContextMenu(const QPoint& pos);
    void ShowEntityContextMenu(const QPoint& globalPos, bool includeSelectedActions);

    void OnEntityNameEdited();
    void OnEntityVisibleToggled(bool checked);
    void OnEntityPrimitiveChanged(int index);
    void OnTransformChanged();
    void OnMaterialColorClicked();
    void OnTexturePathEdited();
    void OnBrowseTexture();
    void OnClearTexture();
    void OnRoughnessSliderChanged(int value);
    void OnRoughnessSpinChanged(double value);
    void OnMetallicSliderChanged(int value);
    void OnMetallicSpinChanged(double value);

    void OnPhysicsChanged();
    void OnApplyUpwardImpulse();
    void OnVehicleChanged();
    void OnCharacterChanged();
    void OnSoftBodyChanged();
    void OnConstraintChanged();
    void OnCameraComponentChanged();
    void OnAddCameraEntity();
    void OnSpawnRagdoll();

    void OnAudioChanged();
    void OnBrowseAudioClip();
    void OnPlayEntityAudio();
    void OnStopEntityAudio();

    void OnScriptChanged();
    void OnBrowseScript();
    void OnCreateEntityScript(ScriptLanguage lang);
    void OnEditEntityScript();
    void OnDetachEntityScript();
    void OnRunEntityScript();
    void OnCheckEntityScript();
    void OnEmitMussIr();

    void OnLightingChanged();
    void OnMaterialExtendedChanged();
    void OnSunColorClicked();
    void OnBackgroundColorClicked();
    void OnEmissiveColorClicked();
    void OnSssColorClicked();

    void OnGravityChanged();
    void OnMasterVolumeSliderChanged(int value);
    void OnMasterVolumeSpinChanged(double value);
    void OnPlayTestTone();
    void OnStopAllAudio();

    void OnViewportEntityPicked(uint32_t entityId);
    void OnRendererReady(bool success, const QString& errorMessage);

    void OnRefreshStatusBar();
    void OnRebuildConsoleView();
    void OnClearConsole();

private:
    void ApplyDarkTheme();
    void BuildActionsAndMenus();
    void BuildToolsMenu(QMenuBar* mb);
    void BuildToolBar();
    void BuildHierarchyDock();
    void BuildInspectorDock();
    void BuildConsoleDock();
    void BuildFilePanelDock();
    void BuildTimelineDock();
    void BuildProfilerDock();
    void BuildHistoryDock();
    void RefreshHistoryView();
    void BuildAudioMixerDock();
    void RefreshAudioMixer();
    void BuildSceneStatsDock();
    void BuildFilmRailDock();
    void RefreshSceneStats();
    void UpdateScalabilityChecks();
    void OnAddSplineEntity();
    void OnAddWaterEntity();
    void OnAddUiElement(UiElementType type);
    void OnUiElementChanged();
    void OnAiComponentChanged();
    void OnAddSpriteEntity();
    void OnSpriteComponentChanged();
    void PushAiDebugToViewport();
    void OnBakeNavGrid();
    void OnOpenMovieRenderQueue();
    void OnRunSelfTest();
    void RunAsyncJob(const QString& taskName, std::function<void()> workerFn, std::function<void()> uiCompleteFn = {});
    void BeginSyncBusy(const QString& taskName);
    void UpdateSyncBusy(const QString& taskName);
    void EndSyncBusy();
    void OnRefreshBusyUi();
    void SaveCameraBookmark(int slot);
    void JumpCameraBookmark(int slot);
    void ApplyAtmospherePreset(int presetIndex);
    void OpenCommandPalette();
    void OnGenerateProceduralTerrain();
    void OnOpenTerrainSculptDialog();
    void OnOpenAssetPlacementDialog();
    void OnGenerateSplineMeshDialog();
    void OnGenerateBuildingDialog();
    std::vector<uint32_t> GetSelectedEntityIds() const;
    void OnGroupSelected();
    uint32_t GroupEntitiesByIds(const std::vector<uint32_t>& ids, const std::string& groupName);
    bool SculptActiveTerrain(const SculptStroke& stroke, uint32_t optionalEntityId, std::string& outEntityName, std::string& outObjPath, std::string& outHmPath, std::string& outError);
    bool ErodeActiveTerrain(bool hydraulic, uint32_t iterations, float strength, std::string& outEntityName, std::string& outError);
    void OnRunLuaReplCommand();
    void RefreshScriptWatcher();
    void OnWatchedScriptChanged(const QString& changedPath);
    void OnGeneratePbrTextures();
    void OnScatterProps();
    void OnProjectSettings();
    void OnCopySelected();
    void OnPasteEntity();
    void OnSnapSelectedToGround();
    void BuildStatusBar();
    void OpenBlueprintEditor(const std::string& path);
    void SaveSelectedAsPrefab();
    void SpawnPrefabFromPath(const std::string& path);
    void SyncHierarchyParentsFromTree();
    void CreateViewportForBackend(GraphicsBackend backend);
    bool SwitchGraphicsBackend(GraphicsBackend backend, std::string& outError);
    void UpdateBackendMenuChecks();
    void SpawnModelFromPath(const std::string& path);
    uint32_t CreateEntityFromImportedModel(
        const ImportedModelInfo& info,
        const std::shared_ptr<const MeshData>& loaded,
        const std::string& customName = "",
        const std::optional<std::array<float, 3>>& customPos = std::nullopt,
        const std::optional<std::array<float, 3>>& customScale = std::nullopt);

    void PushUndoSnapshot(const std::string& label = "Scene Edit");
    void ApplySnapshot(const SceneSnapshot& snap);
    void UpdateUndoRedoActions();
    void UpdateHudOverlayText();

    void RebuildHierarchy();
    void RefreshInspector();
    void RefreshEntityTransformReadout();
    void RefreshLightingControls();
    void RefreshWorldControls();
    void UpdateSimulationUiState();
    void SelectEntity(uint32_t id, bool syncTree = true);

    bool SaveSceneToPath(const std::string& path);
    bool ConfirmDiscardChanges();
    void MarkDirty(bool dirty);
    void UpdateWindowTitle();
    void AppendLogEntry(const LogEntry& entry);
    void UpdateColorButtonStyle(QPushButton* button, const std::array<float, 3>& rgb);

    Scene scene_;
    std::vector<SceneSnapshot> undoStack_;
    std::vector<SceneSnapshot> redoStack_;
    std::vector<Entity> prePlaySnapshot_;
    std::vector<Entity> clipboardSubtree_;
    uint32_t prePlayNextId_ = 1;
    SimulationState simState_ = SimulationState::Edit;
    std::string lastTerrainHeightmapPath_;
    float lastTerrainHalfExtent_ = 60.0f;
    float lastTerrainMaxHeight_ = 24.0f;

    PhysicsWorld physicsWorld_;
    AnimationPlayer animPlayer_;
    SplineRunner splineRunner_;
    World world_;
    NavGrid navGrid_;
    RecastNavMesh navMesh3D_;
    AiSystem aiSystem_;
    EnhancedInputManager enhancedInput_;
    SaveGame saveGame_;
    NetDriver netDriver_;
    AudioEngine audioEngine_;
    InputSystem inputSystem_;
    ScriptEngine scriptEngine_;

    std::string currentScenePath_;
    std::string currentProjectDir_;
    std::string currentProjectName_;
    bool returnToLauncher_ = false;
    bool isDirty_ = false;
    uint32_t selectedEntityId_ = 0;
    bool updatingUi_ = false;

    CustomTitleBar* titleBar_ = nullptr;
    DX12ViewportWindow* viewportWindow_ = nullptr;
    QWidget* viewportHost_ = nullptr;
    QWidget* viewportContainer_ = nullptr;
    QComboBox* vpViewModeCombo_ = nullptr;
    QComboBox* vpRotSnapCombo_ = nullptr;
    QComboBox* vpScaleSnapCombo_ = nullptr;
    QComboBox* vpScalabilityCombo_ = nullptr;
    QPushButton* vpMaximizeBtn_ = nullptr;
    bool viewportMaximized_ = false;
    QByteArray savedDockState_;
    void ToggleMaximizeViewport();
    void ResetUe5Layout();

    // Docks
    QDockWidget* hierarchyDock_ = nullptr;
    QDockWidget* inspectorDock_ = nullptr;
    QDockWidget* consoleDock_ = nullptr;
    QDockWidget* fileDock_ = nullptr;
    FilePanelWidget* filePanel_ = nullptr;
    QDockWidget* timelineDock_ = nullptr;
    TimelineWidget* timelineWidget_ = nullptr;
    QDockWidget* profilerDock_ = nullptr;
    ProfilerWidget* profilerWidget_ = nullptr;
    QDockWidget* historyDock_ = nullptr;
    HistoryWidget* historyWidget_ = nullptr;
    QDockWidget* audioMixerDock_ = nullptr;
    AudioMixerWidget* audioMixerWidget_ = nullptr;
    QDockWidget* sceneStatsDock_ = nullptr;
    SceneStatsWidget* sceneStatsWidget_ = nullptr;
    QDockWidget* filmRailDock_ = nullptr;
    MovieMakerWidget* filmRailWidget_ = nullptr;
    std::array<QAction*, 5> scalabilityActions_{};
    std::array<QAction*, 5> backendActions_{};
    GraphicsBackend activeBackend_ = GraphicsBackend::DX12;
    uint32_t sceneStatsTick_ = 0;
    bool wasSceneStatsVisible_ = false;

    // Hierarchy widgets
    QLineEdit* hierarchySearchEdit_ = nullptr;
    QTreeWidget* hierarchyTree_ = nullptr;

    // Entity inspector widgets
    QStackedWidget* entityInspectorStack_ = nullptr;
    QLineEdit* entityNameEdit_ = nullptr;
    QLineEdit* entityTagEdit_ = nullptr;
    QComboBox* entityParentCombo_ = nullptr;
    QCheckBox* entityVisibleCheck_ = nullptr;
    QComboBox* entityPrimitiveCombo_ = nullptr;
    QLabel* entityModelPathLabel_ = nullptr;
    QLineEdit* entityModelPathEdit_ = nullptr;
    std::array<QDoubleSpinBox*, 3> posSpins_{};
    std::array<QDoubleSpinBox*, 3> rotSpins_{};
    std::array<QDoubleSpinBox*, 3> scaleSpins_{};
    MaterialPreviewWidget* materialPreview_ = nullptr;
    QPushButton* baseColorBtn_ = nullptr;
    QLineEdit* matAssetPathEdit_ = nullptr;
    QPushButton* matAssetLoadBtn_ = nullptr;
    QPushButton* matAssetSaveBtn_ = nullptr;
    QLineEdit* texturePathEdit_ = nullptr;
    QPushButton* textureBrowseBtn_ = nullptr;
    QPushButton* textureClearBtn_ = nullptr;
    QSlider* roughnessSlider_ = nullptr;
    QDoubleSpinBox* roughnessSpin_ = nullptr;
    QSlider* metallicSlider_ = nullptr;
    QDoubleSpinBox* metallicSpin_ = nullptr;
    QLineEdit* normalMapEdit_ = nullptr;
    QLineEdit* roughMapEdit_ = nullptr;
    QLineEdit* aoMapEdit_ = nullptr;
    QPushButton* emissiveColorBtn_ = nullptr;
    QDoubleSpinBox* emissiveIntSpin_ = nullptr;
    QDoubleSpinBox* noiseStrSpin_ = nullptr;
    QDoubleSpinBox* noiseScaleSpin_ = nullptr;
    QPushButton* sssColorBtn_ = nullptr;
    QDoubleSpinBox* sssStrSpin_ = nullptr;
    QCheckBox* planarReflCheck_ = nullptr;
    QDoubleSpinBox* reflectivitySpin_ = nullptr;
    QCheckBox* isWaterCheck_ = nullptr;
    QDoubleSpinBox* waveSpeedSpin_ = nullptr;
    QDoubleSpinBox* waveScaleSpin_ = nullptr;
    QDoubleSpinBox* waveStrengthSpin_ = nullptr;

    // Physics component widgets
    QCheckBox* physEnabledCheck_ = nullptr;
    QComboBox* physMotionCombo_ = nullptr;
    QComboBox* physShapeCombo_ = nullptr;
    QDoubleSpinBox* physMassSpin_ = nullptr;
    QDoubleSpinBox* physFrictionSpin_ = nullptr;
    QDoubleSpinBox* physRestitutionSpin_ = nullptr;
    QDoubleSpinBox* physLinearDampSpin_ = nullptr;
    QDoubleSpinBox* physAngularDampSpin_ = nullptr;
    QCheckBox* physSensorCheck_ = nullptr;
    QDoubleSpinBox* physGravityFactorSpin_ = nullptr;
    QCheckBox* physSleepCheck_ = nullptr;
    QCheckBox* physBuoyancyCheck_ = nullptr;
    QDoubleSpinBox* physBuoyancyYSpin_ = nullptr;
    QDoubleSpinBox* physBuoyancyFactorSpin_ = nullptr;
    QPushButton* physImpulseBtn_ = nullptr;

    // Vehicle (NVIDIA PhysX 5) widgets
    QCheckBox* vehEnabledCheck_ = nullptr;
    QCheckBox* veh4wdCheck_ = nullptr;
    QCheckBox* vehDriveInputCheck_ = nullptr;
    QDoubleSpinBox* vehWheelRadiusSpin_ = nullptr;
    QDoubleSpinBox* vehMaxSteerSpin_ = nullptr;
    QDoubleSpinBox* vehTorqueSpin_ = nullptr;
    QDoubleSpinBox* vehBrakeSpin_ = nullptr;
    QLineEdit* vehWheelFLEdit_ = nullptr;
    QLineEdit* vehWheelFREdit_ = nullptr;
    QLineEdit* vehWheelRLEdit_ = nullptr;
    QLineEdit* vehWheelRREdit_ = nullptr;

    // Character (NVIDIA PhysX 5) widgets
    QCheckBox* charEnabledCheck_ = nullptr;
    QCheckBox* charDriveInputCheck_ = nullptr;
    QDoubleSpinBox* charRadiusSpin_ = nullptr;
    QDoubleSpinBox* charHeightSpin_ = nullptr;
    QDoubleSpinBox* charSpeedSpin_ = nullptr;
    QDoubleSpinBox* charJumpSpin_ = nullptr;

    // Soft Body (PhysX Cloth) widgets
    QCheckBox* softEnabledCheck_ = nullptr;
    QDoubleSpinBox* softWidthSpin_ = nullptr;
    QDoubleSpinBox* softHeightSpin_ = nullptr;
    QDoubleSpinBox* softSpacingSpin_ = nullptr;
    QCheckBox* softPinCheck_ = nullptr;

    // Constraint (NVIDIA PhysX 5) widgets
    QCheckBox* ctEnabledCheck_ = nullptr;
    QComboBox* ctTypeCombo_ = nullptr;
    QLineEdit* ctTargetEdit_ = nullptr;
    std::array<QDoubleSpinBox*, 3> ctAxisSpins_{};
    QDoubleSpinBox* ctLimitMinSpin_ = nullptr;
    QDoubleSpinBox* ctLimitMaxSpin_ = nullptr;

    // Camera component widgets
    QCheckBox* camEnabledCheck_ = nullptr;
    QCheckBox* camMainCheck_ = nullptr;
    QComboBox* camModeCombo_ = nullptr;
    QDoubleSpinBox* camFovSpin_ = nullptr;
    QComboBox* camTargetCombo_ = nullptr;
    std::array<QDoubleSpinBox*, 3> camOffsetSpins_{};
    std::array<QDoubleSpinBox*, 3> camLookOffsetSpins_{};
    QDoubleSpinBox* camSmoothSpin_ = nullptr;

    // Light component widgets
    QCheckBox* lightEnabledCheck_ = nullptr;
    QComboBox* lightTypeCombo_ = nullptr;
    QPushButton* lightColorBtn_ = nullptr;
    QDoubleSpinBox* lightIntensitySpin_ = nullptr;
    QDoubleSpinBox* lightRangeSpin_ = nullptr;
    QDoubleSpinBox* lightSpotAngleSpin_ = nullptr;
    QCheckBox* lightCastShadowsCheck_ = nullptr;

    // Audio component widgets
    QCheckBox* audioEnabledCheck_ = nullptr;
    QLineEdit* audioClipEdit_ = nullptr;
    QPushButton* audioBrowseBtn_ = nullptr;
    QDoubleSpinBox* audioVolumeSpin_ = nullptr;
    QDoubleSpinBox* audioPitchSpin_ = nullptr;
    QCheckBox* audioLoopCheck_ = nullptr;
    QCheckBox* audioPlayOnStartCheck_ = nullptr;
    QCheckBox* audioSpatialCheck_ = nullptr;
    QDoubleSpinBox* audioMinDistSpin_ = nullptr;
    QDoubleSpinBox* audioMaxDistSpin_ = nullptr;
    QPushButton* audioPlayBtn_ = nullptr;
    QPushButton* audioStopBtn_ = nullptr;

    // Script component widgets (Muss / Lua)
    QCheckBox* scriptEnabledCheck_ = nullptr;
    QLineEdit* scriptPathEdit_ = nullptr;
    QPushButton* scriptBrowseBtn_ = nullptr;
    QPushButton* scriptNewBtn_ = nullptr;
    QPushButton* scriptEditBtn_ = nullptr;
    QCheckBox* scriptRunOnStartCheck_ = nullptr;
    QPushButton* scriptRunBtn_ = nullptr;
    QPushButton* scriptCheckBtn_ = nullptr;
    QPushButton* scriptEmitIrBtn_ = nullptr;

    // Parci Particle Engine widgets
    QCheckBox* parciEnabledCheck_ = nullptr;
    QCheckBox* parciEditPreviewCheck_ = nullptr;
    QComboBox* parciPresetCombo_ = nullptr;
    QComboBox* parciEmitShapeCombo_ = nullptr;
    QComboBox* parciParticleShapeCombo_ = nullptr;
    QDoubleSpinBox* parciRateSpin_ = nullptr;
    QDoubleSpinBox* parciRadiusSpin_ = nullptr;
    QDoubleSpinBox* parciSpeedMinSpin_ = nullptr;
    QDoubleSpinBox* parciSpeedMaxSpin_ = nullptr;
    QDoubleSpinBox* parciSizeStartSpin_ = nullptr;
    QDoubleSpinBox* parciSizeEndSpin_ = nullptr;
    QDoubleSpinBox* parciGravitySpin_ = nullptr;
    QDoubleSpinBox* parciTurbulenceSpin_ = nullptr;
    QDoubleSpinBox* parciBounceSpin_ = nullptr;
    QDoubleSpinBox* parciStretchSpin_ = nullptr;
    QCheckBox* parciAdditiveCheck_ = nullptr;
    QPushButton* parciStartColorBtn_ = nullptr;
    QPushButton* parciEndColorBtn_ = nullptr;
    QPushButton* parciBurstBtn_ = nullptr;

    // Animation component widgets (.pianim)
    QCheckBox* animEnabledCheck_ = nullptr;
    QLineEdit* animClipPathEdit_ = nullptr;
    QPushButton* animBrowseBtn_ = nullptr;
    QPushButton* animOpenTimelineBtn_ = nullptr;
    QCheckBox* animPlayOnStartCheck_ = nullptr;
    QCheckBox* animLoopCheck_ = nullptr;
    QDoubleSpinBox* animSpeedSpin_ = nullptr;

    // Spline Path widgets
    QCheckBox* splineEnabledCheck_ = nullptr;
    QCheckBox* splineClosedCheck_ = nullptr;
    QCheckBox* splineFollowCheck_ = nullptr;
    QCheckBox* splineOrientCheck_ = nullptr;
    QCheckBox* splinePingPongCheck_ = nullptr;
    QDoubleSpinBox* splineSpeedSpin_ = nullptr;
    QLabel* splinePointsLabel_ = nullptr;

    // Engine-native Game UI Canvas widgets (Scene v16)
    QCheckBox* uiEnabledCheck_ = nullptr;
    QComboBox* uiTypeCombo_ = nullptr;
    QDoubleSpinBox* uiXSpin_ = nullptr;
    QDoubleSpinBox* uiYSpin_ = nullptr;
    QDoubleSpinBox* uiWSpin_ = nullptr;
    QDoubleSpinBox* uiHSpin_ = nullptr;
    QLineEdit* uiTextEdit_ = nullptr;
    QDoubleSpinBox* uiValueSpin_ = nullptr;
    QDoubleSpinBox* uiFontScaleSpin_ = nullptr;
    QCheckBox* uiShowInEditCheck_ = nullptr;
    QPushButton* uiBgColorBtn_ = nullptr;
    QPushButton* uiAccentColorBtn_ = nullptr;

    // AI & Perception widgets
    QCheckBox* aiEnabledCheck_ = nullptr;
    QComboBox* aiBehaviorCombo_ = nullptr;
    QDoubleSpinBox* aiSightRangeSpin_ = nullptr;
    QDoubleSpinBox* aiSightAngleSpin_ = nullptr;
    QDoubleSpinBox* aiHearingRangeSpin_ = nullptr;
    QDoubleSpinBox* aiMoveSpeedSpin_ = nullptr;
    QCheckBox* aiStimulusCheck_ = nullptr;
    QLineEdit* aiPatrolTargetEdit_ = nullptr;
    QSpinBox* aiTeamSpin_ = nullptr;

    // Paper 2D Sprite widgets
    QCheckBox* spEnabledCheck_ = nullptr;
    QLineEdit* spTexEdit_ = nullptr;
    QSpinBox* spColsSpin_ = nullptr;
    QSpinBox* spRowsSpin_ = nullptr;
    QDoubleSpinBox* spFpsSpin_ = nullptr;
    QSpinBox* spFrameSpin_ = nullptr;
    QCheckBox* spBillboardCheck_ = nullptr;
    QCheckBox* spPlayingCheck_ = nullptr;
    QDoubleSpinBox* spWidthSpin_ = nullptr;
    QDoubleSpinBox* spHeightSpin_ = nullptr;

    struct CameraBookmark {
        bool valid = false;
        std::array<float, 3> pos{0.0f, 3.0f, -8.0f};
        std::array<float, 3> target{0.0f, 0.5f, 0.0f};
    };
    std::array<CameraBookmark, 5> cameraBookmarks_{};

    // Lighting widgets
    QComboBox* atmospherePresetCombo_ = nullptr;
    QDoubleSpinBox* timeOfDaySpin_ = nullptr;
    QCheckBox* dayCycleCheck_ = nullptr;
    QDoubleSpinBox* dayCycleSpeedSpin_ = nullptr;
    QDoubleSpinBox* sunAzimuthSpin_ = nullptr;
    QDoubleSpinBox* sunElevationSpin_ = nullptr;
    QPushButton* sunColorBtn_ = nullptr;
    QDoubleSpinBox* sunIntensitySpin_ = nullptr;
    QDoubleSpinBox* ambientIntensitySpin_ = nullptr;
    QPushButton* bgColorBtn_ = nullptr;
    QCheckBox* shadowsEnabledCheck_ = nullptr;
    QDoubleSpinBox* shadowStrengthSpin_ = nullptr;
    QCheckBox* bloomEnabledCheck_ = nullptr;
    QDoubleSpinBox* bloomThresholdSpin_ = nullptr;
    QDoubleSpinBox* bloomIntensitySpin_ = nullptr;
    QCheckBox* planarReflGlobalCheck_ = nullptr;
    QCheckBox* acesEnabledCheck_ = nullptr;
    QDoubleSpinBox* exposureSpin_ = nullptr;
    QCheckBox* skyEnabledCheck_ = nullptr;
    QCheckBox* cloudsEnabledCheck_ = nullptr;
    QDoubleSpinBox* cloudCoverageSpin_ = nullptr;
    QDoubleSpinBox* cloudDensitySpin_ = nullptr;
    QDoubleSpinBox* cloudAltitudeSpin_ = nullptr;
    QDoubleSpinBox* cloudWindSpin_ = nullptr;
    QCheckBox* ssaoEnabledCheck_ = nullptr;
    QDoubleSpinBox* ssaoIntensitySpin_ = nullptr;
    QDoubleSpinBox* ssaoRadiusSpin_ = nullptr;
    QDoubleSpinBox* colorSaturationSpin_ = nullptr;
    QDoubleSpinBox* colorContrastSpin_ = nullptr;
    QDoubleSpinBox* colorTempSpin_ = nullptr;
    QDoubleSpinBox* vignetteSpin_ = nullptr;
    QDoubleSpinBox* sunShaftSpin_ = nullptr;

    // World (Physics + Audio + Input) widgets
    QLabel* worldSimStateLabel_ = nullptr;
    QLabel* worldBodiesLabel_ = nullptr;
    QLabel* worldPhysXExtraLabel_ = nullptr;
    QPushButton* spawnRagdollBtn_ = nullptr;
    std::array<QDoubleSpinBox*, 3> gravitySpins_{};
    QLabel* inputStatusLabel_ = nullptr;
    QLabel* inputGamepadLabel_ = nullptr;
    QLabel* audioDeviceLabel_ = nullptr;
    QLabel* audioFormatLabel_ = nullptr;
    QSlider* masterVolumeSlider_ = nullptr;
    QDoubleSpinBox* masterVolumeSpin_ = nullptr;
    QPushButton* testToneBtn_ = nullptr;
    QPushButton* stopAllAudioBtn_ = nullptr;
    QLabel* mussStatusLabel_ = nullptr;
    QLabel* luaStatusLabel_ = nullptr;

    // Console widgets
    QPlainTextEdit* consoleOutput_ = nullptr;
    QLineEdit* luaReplInput_ = nullptr;
    QStringList replHistory_;
    int replHistoryIdx_ = -1;
    QCheckBox* filterInfo_ = nullptr;
    QCheckBox* filterWarn_ = nullptr;
    QCheckBox* filterError_ = nullptr;
    uint32_t loggerListenerId_ = 0;

    // Hot-reload & terrain sculpting
    QFileSystemWatcher* scriptWatcher_ = nullptr;
    QPointer<TerrainSculptDialog> terrainSculptDialog_;
    QPointer<AssetPlacementDialog> assetPlacementDialog_;

    // Status bar telemetry
    QLabel* statusSimLabel_ = nullptr;
    QLabel* statusGpuLabel_ = nullptr;
    QLabel* statusResolutionLabel_ = nullptr;
    QLabel* statusPerfLabel_ = nullptr;
    QLabel* statusDrawsLabel_ = nullptr;
    QLabel* statusEntitiesLabel_ = nullptr;
    QWidget* statusBusyWidget_ = nullptr;
    QLabel* statusBusyDot_ = nullptr;
    QLabel* statusBusyLabel_ = nullptr;
    QTimer statusTimer_;
    QTimer busyUiTimer_;
    QTimer autoSaveTimer_;
    int autoSaveIntervalSec_ = 120;
    std::string lastAutoSavePath_;
    std::array<QAction*, 5> autoSaveActions_{};
    AsyncTaskQueue asyncTasks_;
    int busySpinStep_ = 0;
    bool syncBusyActive_ = false;
    QString syncBusyTask_;
    std::chrono::steady_clock::time_point syncBusyStart_{};
    bool assetStreamBusy_ = false;
    std::chrono::steady_clock::time_point assetStreamBusyStart_{};
    std::chrono::steady_clock::time_point lastMainHeartbeat_{};
    std::array<QAction*, 5> msaaActions_{};
    EditorMcpServer* mcpServer_ = nullptr;
    std::unordered_map<std::string, QPointer<ScriptEditorDialog>> openScriptEditors_;
    std::unordered_map<std::string, QPointer<BlueprintEditorDialog>> openBlueprintEditors_;

    // Shared actions
    QDoubleSpinBox* camSpeedSpin_ = nullptr;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QAction* playAction_ = nullptr;
    QAction* pauseAction_ = nullptr;
    QAction* stopAction_ = nullptr;
    QAction* toggleGridAction_ = nullptr;
    QAction* toggleBoundsAction_ = nullptr;
    QAction* toggleCollidersAction_ = nullptr;
    QAction* toggleAiDebugAction_ = nullptr;
    QAction* toggleSnapAction_ = nullptr;
    QComboBox* snapStepCombo_ = nullptr;
    QAction* toggleHudAction_ = nullptr;
    QAction* screenshotAction_ = nullptr;
    QAction* gizmoMoveAction_ = nullptr;
    QAction* gizmoRotateAction_ = nullptr;
    QAction* gizmoScaleAction_ = nullptr;
    QAction* duplicateAction_ = nullptr;
    QAction* compressMeshAction_ = nullptr;
    QAction* deleteAction_ = nullptr;
    QAction* focusAction_ = nullptr;
    QAction* lockCamAction_ = nullptr;
};

} // namespace Pi
