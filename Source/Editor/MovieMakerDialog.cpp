#include "Editor/MovieMakerDialog.hpp"
#include "Editor/DX12ViewportWindow.hpp"

#include "Core/Animator.hpp"
#include "Core/ImageIO.hpp"
#include "Core/Logger.hpp"
#include "Core/Scene.hpp"
#include "Core/Spline.hpp"
#include "Core/TimeOfDay.hpp"
#include "Core/VideoEncoder.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Pi {

namespace {

constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

std::array<float, 3> DirToPitchYawDeg(const std::array<float, 3>& dir) {
    const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len < 1e-5f) return {0.0f, 0.0f, 0.0f};
    const float nx = dir[0] / len, ny = dir[1] / len, nz = dir[2] / len;
    const float yaw = std::atan2(nx, nz) * kRadToDeg;
    const float pitch = -std::asin(std::clamp(ny, -0.999f, 0.999f)) * kRadToDeg;
    return {pitch, yaw, 0.0f};
}

} // namespace

MovieMakerWidget::MovieMakerWidget(
    Scene* scene,
    DX12ViewportWindow* viewport,
    QWidget* parent)
    : QWidget(parent),
      scene_(scene),
      viewport_(viewport) {
    ApplyTheme();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);

    // Row 1: Camera Rail & 3D Line controls
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(6);
    row1->addWidget(new QLabel("Rail:"));
    railCombo_ = new QComboBox();
    railCombo_->setMinimumWidth(140);
    row1->addWidget(railCombo_);

    auto* newRailBtn = new QPushButton("+ New Camera Rail");
    newRailBtn->setObjectName("AccentBtn");
    auto* addPtBtn = new QPushButton("+ Point at Camera");
    auto* delPtBtn = new QPushButton("Delete Point");
    closedLoopCheck_ = new QCheckBox("Loop");
    easeCheck_ = new QCheckBox("Ease");
    easeCheck_->setChecked(true);
    row1->addWidget(newRailBtn);
    row1->addWidget(addPtBtn);
    row1->addWidget(delPtBtn);
    row1->addWidget(closedLoopCheck_);
    row1->addWidget(easeCheck_);

    auto* hint = new QLabel("3D: Click diamond + drag XYZ | Shift+Click = extend line | Del = remove point");
    hint->setStyleSheet("color:#7f93b2; font-size:11px;");
    row1->addSpacing(8);
    row1->addWidget(hint, 1);
    root->addLayout(row1);

    // Row 2: Scrub, Preview & Look-At
    auto* row2 = new QHBoxLayout();
    row2->setSpacing(6);
    previewBtn_ = new QPushButton("Preview");
    previewBtn_->setFixedWidth(78);
    scrubSlider_ = new QSlider(Qt::Horizontal);
    scrubSlider_->setRange(0, 1000);
    timeLabel_ = new QLabel("0.00 / 5.00s");
    timeLabel_->setMinimumWidth(86);
    timeLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    pilotCheck_ = new QCheckBox("Pilot Camera");
    pilotCheck_->setChecked(true);

    lookModeCombo_ = new QComboBox();
    lookModeCombo_->addItems({"Follow Line", "Track Entity", "Rail Forward"});
    trackEntityCombo_ = new QComboBox();
    trackEntityCombo_->setMinimumWidth(115);
    trackEntityCombo_->setEnabled(false);
    fovSpin_ = new QDoubleSpinBox();
    fovSpin_->setRange(20.0, 110.0);
    fovSpin_->setValue(52.0);
    fovSpin_->setFixedWidth(62);
    fovSpin_->setSuffix("°");

    row2->addWidget(previewBtn_);
    row2->addWidget(scrubSlider_, 1);
    row2->addWidget(timeLabel_);
    row2->addWidget(pilotCheck_);
    row2->addSpacing(6);
    row2->addWidget(new QLabel("Look:"));
    row2->addWidget(lookModeCombo_);
    row2->addWidget(trackEntityCombo_);
    row2->addWidget(new QLabel("FOV:"));
    row2->addWidget(fovSpin_);
    root->addLayout(row2);

    // Row 3: Direct MP4 Export
    auto* row3 = new QHBoxLayout();
    row3->setSpacing(6);
    row3->addWidget(new QLabel("MP4:"));
    outputEdit_ = new QLineEdit(QDir::toNativeSeparators(QDir::temp().filePath("PiMovies/movie.mp4")));
    auto* browseBtn = new QPushButton("Browse...");
    durationSpin_ = new QDoubleSpinBox();
    durationSpin_->setRange(0.2, 300.0);
    durationSpin_->setValue(5.0);
    durationSpin_->setSingleStep(0.5);
    durationSpin_->setFixedWidth(64);
    durationSpin_->setSuffix("s");
    fpsSpin_ = new QSpinBox();
    fpsSpin_->setRange(1, 120);
    fpsSpin_->setValue(30);
    fpsSpin_->setFixedWidth(56);
    hideUiCheck_ = new QCheckBox("Clean Render");
    hideUiCheck_->setChecked(true);
    exportBtn_ = new QPushButton("Export MP4");
    exportBtn_->setObjectName("AccentBtn");
    cancelBtn_ = new QPushButton("Cancel");
    cancelBtn_->setEnabled(false);
    openBtn_ = new QPushButton("Open Video");
    openBtn_->setEnabled(false);

    row3->addWidget(outputEdit_, 1);
    row3->addWidget(browseBtn);
    row3->addWidget(new QLabel("Len:"));
    row3->addWidget(durationSpin_);
    row3->addWidget(new QLabel("FPS:"));
    row3->addWidget(fpsSpin_);
    row3->addWidget(hideUiCheck_);
    row3->addWidget(exportBtn_);
    row3->addWidget(cancelBtn_);
    row3->addWidget(openBtn_);
    root->addLayout(row3);

    auto* row4 = new QHBoxLayout();
    row4->setSpacing(8);
    progressBar_ = new QProgressBar();
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setFixedWidth(180);
    statusLabel_ = new QLabel("Click '+ New Camera Rail' to spawn a draggable 3D camera path line inside the editor.");
    statusLabel_->setStyleSheet("color:#93a1b8; font-size:11px;");
    row4->addWidget(progressBar_);
    row4->addWidget(statusLabel_, 1);
    root->addLayout(row4);

    previewTimer_.setInterval(16);
    connect(&previewTimer_, &QTimer::timeout, this, &MovieMakerWidget::OnPreviewTick);

    connect(newRailBtn, &QPushButton::clicked, this, &MovieMakerWidget::OnNewCameraRail);
    connect(railCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MovieMakerWidget::OnRailSelected);
    connect(addPtBtn, &QPushButton::clicked, this, &MovieMakerWidget::OnAddPointAtCamera);
    connect(delPtBtn, &QPushButton::clicked, this, &MovieMakerWidget::OnDeleteSelectedPoint);
    connect(closedLoopCheck_, &QCheckBox::toggled, this, &MovieMakerWidget::OnOptionsChanged);
    connect(easeCheck_, &QCheckBox::toggled, this, &MovieMakerWidget::OnOptionsChanged);
    connect(lookModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MovieMakerWidget::OnOptionsChanged);
    connect(durationSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        const float t01 = scrubSlider_->value() / 1000.0f;
        timeLabel_->setText(QString("%1 / %2s").arg(t01 * v, 0, 'f', 2).arg(v, 0, 'f', 2));
    });
    connect(scrubSlider_, &QSlider::valueChanged, this, &MovieMakerWidget::OnScrubChanged);
    connect(previewBtn_, &QPushButton::clicked, this, &MovieMakerWidget::OnTogglePreview);
    connect(browseBtn, &QPushButton::clicked, this, &MovieMakerWidget::OnBrowseOutput);
    connect(exportBtn_, &QPushButton::clicked, this, &MovieMakerWidget::OnExportMp4);
    connect(cancelBtn_, &QPushButton::clicked, this, &MovieMakerWidget::OnCancelExport);
    connect(openBtn_, &QPushButton::clicked, this, &MovieMakerWidget::OnOpenVideo);

    SyncFromScene();
}

MovieMakerWidget::~MovieMakerWidget() {
    StopPreview();
}

void MovieMakerWidget::ApplyTheme() {
    setStyleSheet(
        "QWidget { background:#12161f; color:#dce4f2; font-family:'Inter','Segoe UI'; font-size:12px; }"
        "QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background:#171c28; color:#e8eef8; border:1px solid #283248; border-radius:4px; padding:2px 6px; }"
        "QPushButton { background:#1e2636; color:#dce4f2; border:none; border-radius:4px; padding:4px 9px; font-weight:600; }"
        "QPushButton:hover { background:#2b364c; }"
        "QPushButton:disabled { background:#181d28; color:#5c677d; }"
        "QPushButton#AccentBtn { background:#3975d6; color:#ffffff; }"
        "QPushButton#AccentBtn:hover { background:#4b87e8; }"
        "QProgressBar { background:#171c28; border:1px solid #263044; border-radius:4px; text-align:center; color:#ffffff; height:15px; font-size:10px; }"
        "QProgressBar::chunk { background:#3975d6; border-radius:3px; }");
}

void MovieMakerWidget::SetProjectDirectory(const QString& projectDir) {
    projectDir_ = projectDir;
    if (!projectDir_.isEmpty()) {
        outputEdit_->setText(QDir::toNativeSeparators(QDir(projectDir_).filePath("Exports/movie.mp4")));
    }
}

Entity* MovieMakerWidget::ActiveRailEntity() {
    if (!scene_ || activeRailId_ == 0) return nullptr;
    Entity* e = scene_->FindEntity(activeRailId_);
    return (e && e->spline.enabled) ? e : nullptr;
}

const Entity* MovieMakerWidget::ActiveRailEntity() const {
    if (!scene_ || activeRailId_ == 0) return nullptr;
    const Entity* e = scene_->FindEntity(activeRailId_);
    return (e && e->spline.enabled) ? e : nullptr;
}

void MovieMakerWidget::SyncFromScene() {
    if (!scene_ || syncingUi_) return;
    syncingUi_ = true;

    railCombo_->clear();
    trackEntityCombo_->clear();
    int foundRailIdx = -1;
    int rIdx = 0;
    for (const Entity& e : scene_->Entities()) {
        trackEntityCombo_->addItem(QString::fromStdString(e.name));
        if (e.spline.enabled) {
            railCombo_->addItem(QString::fromStdString(e.name), e.id);
            if (e.id == activeRailId_) foundRailIdx = rIdx;
            ++rIdx;
        }
    }
    if (foundRailIdx >= 0) {
        railCombo_->setCurrentIndex(foundRailIdx);
    } else if (railCombo_->count() > 0) {
        railCombo_->setCurrentIndex(0);
        activeRailId_ = railCombo_->itemData(0).toUInt();
    } else {
        activeRailId_ = 0;
    }

    if (const Entity* rail = ActiveRailEntity()) {
        closedLoopCheck_->setChecked(rail->spline.closedLoop);
        if (rail->camera.enabled) fovSpin_->setValue(rail->camera.fovDeg);
        statusLabel_->setText(QString("Active rail '%1' (%2 points). Drag XYZ gizmo on any diamond point in viewport.")
            .arg(QString::fromStdString(rail->name)).arg(rail->spline.points.size()));
    }
    syncingUi_ = false;
}

uint32_t MovieMakerWidget::CreateNewCameraRail() {
    if (!scene_ || !viewport_) return 0;
    StopPreview();

    Entity& rail = scene_->CreateEntity("Camera Rail", PrimitiveType::Empty);
    const Camera& cam = viewport_->GetCamera();
    const auto p = cam.GetPosition();
    const auto fwd = cam.GetForward();
    const auto right = cam.GetRight();

    auto makePt = [&](float f, float r, float u) {
        return std::array<float, 3>{
            p[0] + fwd[0] * f + right[0] * r,
            std::max(1.2f, p[1] + fwd[1] * f + right[1] * r + u),
            p[2] + fwd[2] * f + right[2] * r
        };
    };

    rail.spline.enabled = true;
    rail.spline.closedLoop = false;
    rail.spline.followInPlay = false;
    rail.spline.orientToPath = true;
    rail.spline.points = {
        makePt( 0.0f,  0.0f, 0.0f),
        makePt( 8.0f,  6.0f, 1.5f),
        makePt(18.0f,  2.0f, 2.5f),
        makePt(26.0f, -6.0f, 1.0f)
    };
    rail.transform.position = rail.spline.points.front();
    rail.camera.enabled = true;
    rail.camera.isMain = false;
    rail.camera.fovDeg = cam.GetFovDeg();

    activeRailId_ = rail.id;
    SyncFromScene();
    viewport_->SetSelectedEntityId(rail.id);
    viewport_->SetSelectedSplinePoint(0);
    emit entitySelectedRequested(rail.id);
    emit sceneModified();
    viewport_->RequestRender();
    statusLabel_->setText("Camera Rail created! Click points & drag XYZ gizmo in viewport, or Shift+Click to extend.");
    return rail.id;
}

void MovieMakerWidget::OnNewCameraRail() {
    CreateNewCameraRail();
}

void MovieMakerWidget::OnRailSelected(int idx) {
    if (syncingUi_) return;
    if (idx < 0 || idx >= railCombo_->count()) {
        activeRailId_ = 0;
        return;
    }
    activeRailId_ = railCombo_->itemData(idx).toUInt();
    if (viewport_ && activeRailId_ != 0) {
        viewport_->SetSelectedEntityId(activeRailId_);
        if (const Entity* r = ActiveRailEntity(); r && !r->spline.points.empty()) {
            closedLoopCheck_->blockSignals(true);
            closedLoopCheck_->setChecked(r->spline.closedLoop);
            closedLoopCheck_->blockSignals(false);
            viewport_->SetSelectedSplinePoint(0);
        }
        emit entitySelectedRequested(activeRailId_);
    }
}

void MovieMakerWidget::OnAddPointAtCamera() {
    Entity* rail = ActiveRailEntity();
    if (!rail || !viewport_) {
        CreateNewCameraRail();
        return;
    }
    rail->spline.points.push_back(viewport_->GetCamera().GetPosition());
    const int idx = static_cast<int>(rail->spline.points.size()) - 1;
    viewport_->SetSelectedEntityId(rail->id);
    viewport_->SetSelectedSplinePoint(idx);
    emit sceneModified();
    SyncFromScene();
    viewport_->RequestRender();
}

void MovieMakerWidget::OnDeleteSelectedPoint() {
    Entity* rail = ActiveRailEntity();
    if (!rail || !viewport_ || rail->spline.points.size() <= 2) return;
    const int idx = viewport_->SelectedSplinePoint();
    if (idx < 0 || static_cast<size_t>(idx) >= rail->spline.points.size()) return;
    rail->spline.points.erase(rail->spline.points.begin() + idx);
    viewport_->SetSelectedSplinePoint(std::min(idx, static_cast<int>(rail->spline.points.size()) - 1));
    emit sceneModified();
    SyncFromScene();
    viewport_->RequestRender();
}

void MovieMakerWidget::OnOptionsChanged() {
    trackEntityCombo_->setEnabled(lookModeCombo_->currentIndex() == 1);
    if (Entity* rail = ActiveRailEntity()) {
        rail->spline.closedLoop = closedLoopCheck_->isChecked();
        emit sceneModified();
        if (viewport_) viewport_->RequestRender();
    }
}

bool MovieMakerWidget::EvaluateRailAt(
    float t01,
    std::array<float, 3>& outPos,
    std::array<float, 3>& outTgt,
    std::array<float, 3>& outRotDeg) const {
    const Entity* rail = ActiveRailEntity();
    if (!rail || rail->spline.points.empty()) return false;

    float u = std::clamp(t01, 0.0f, 1.0f);
    if (easeCheck_->isChecked()) {
        u = u * u * (3.0f - 2.0f * u);
    }

    outPos = SplineEvaluator::EvaluatePoint(rail->spline, u);
    const int lookMode = lookModeCombo_->currentIndex();
    if (lookMode == 1) {
        const std::string tName = trackEntityCombo_->currentText().toStdString();
        if (const Entity* te = scene_->FindEntityByName(tName)) {
            outTgt = scene_->ComputeWorldTransform(te->id).position;
            const std::array<float, 3> d{outTgt[0] - outPos[0], outTgt[1] - outPos[1], outTgt[2] - outPos[2]};
            outRotDeg = DirToPitchYawDeg(d);
            return true;
        }
    }
    const auto tan = SplineEvaluator::EvaluateTangent(rail->spline, u);
    if (lookMode == 2) {
        outRotDeg = rail->transform.rotationDeg;
        outTgt = {outPos[0] + tan[0] * 10.0f, outPos[1] + tan[1] * 10.0f, outPos[2] + tan[2] * 10.0f};
        return true;
    }
    outTgt = {outPos[0] + tan[0] * 10.0f, outPos[1] + tan[1] * 10.0f, outPos[2] + tan[2] * 10.0f};
    outRotDeg = DirToPitchYawDeg(tan);
    return true;
}

void MovieMakerWidget::SaveOriginalCamera() {
    if (!viewport_) return;
    const Camera& cam = viewport_->GetCamera();
    savedCamPos_ = cam.GetPosition();
    savedCamTgt_ = cam.GetTarget();
    savedCamFov_ = cam.GetFovDeg();
    savedDirectPose_ = cam.IsUsingDirectPose();
    savedCamValid_ = true;
}

void MovieMakerWidget::RestoreOriginalCamera() {
    if (!viewport_ || !savedCamValid_) return;
    Camera& cam = viewport_->GetCameraMutable();
    cam.SetFovDeg(savedCamFov_);
    if (savedDirectPose_) cam.SetDirectPose(savedCamPos_, savedCamTgt_);
    else {
        cam.ClearDirectPose();
        cam.FocusOn(savedCamTgt_, std::max(0.5f, cam.GetDistance()));
    }
}

void MovieMakerWidget::ApplyRailPoseAt(float t01, bool moveViewportCamera) {
    Entity* rail = ActiveRailEntity();
    if (!rail || !viewport_) return;
    std::array<float, 3> pos{}, tgt{}, rot{};
    if (!EvaluateRailAt(t01, pos, tgt, rot)) return;

    // Move the real 3D Camera Rail entity directly along the spline line!
    rail->transform.position = pos;
    rail->transform.rotationDeg = rot;
    rail->camera.fovDeg = static_cast<float>(fovSpin_->value());

    if (moveViewportCamera) {
        Camera& cam = viewport_->GetCameraMutable();
        cam.SetDirectPose(pos, tgt);
        cam.SetFovDeg(static_cast<float>(fovSpin_->value()));
    }
    viewport_->RequestRender();
}

void MovieMakerWidget::OnScrubChanged(int value) {
    const float dur = static_cast<float>(std::max(0.2, durationSpin_->value()));
    const float t01 = static_cast<float>(value) / 1000.0f;
    timeLabel_->setText(QString("%1 / %2s").arg(t01 * dur, 0, 'f', 2).arg(dur, 0, 'f', 2));
    if (!ActiveRailEntity()) return;
    if (pilotCheck_->isChecked() && !savedCamValid_) SaveOriginalCamera();
    ApplyRailPoseAt(t01, pilotCheck_->isChecked());
}

void MovieMakerWidget::OnTogglePreview() {
    if (previewPlaying_) {
        StopPreview();
        return;
    }
    if (!ActiveRailEntity() || ActiveRailEntity()->spline.points.size() < 2) {
        statusLabel_->setText("Create a Camera Rail with at least 2 points first.");
        return;
    }
    SaveOriginalCamera();
    previewT_ = 0.0f;
    previewPlaying_ = true;
    previewBtn_->setText("Stop");
    previewTimer_.start();
}

void MovieMakerWidget::StopPreview() {
    if (!previewPlaying_) return;
    previewPlaying_ = false;
    previewTimer_.stop();
    previewBtn_->setText("Preview");
    if (pilotCheck_->isChecked()) {
        RestoreOriginalCamera();
        if (viewport_) viewport_->RequestRender();
    }
}

void MovieMakerWidget::OnPreviewTick() {
    const Entity* rail = ActiveRailEntity();
    if (!previewPlaying_ || !rail || rail->spline.points.size() < 2) {
        StopPreview();
        return;
    }
    const float dur = static_cast<float>(std::max(0.2, durationSpin_->value()));
    previewT_ += 0.016f / dur;
    if (previewT_ >= 1.0f) {
        if (rail->spline.closedLoop) previewT_ -= 1.0f;
        else {
            scrubSlider_->setValue(1000);
            StopPreview();
            return;
        }
    }
    scrubSlider_->blockSignals(true);
    scrubSlider_->setValue(static_cast<int>(previewT_ * 1000.0f));
    scrubSlider_->blockSignals(false);
    timeLabel_->setText(QString("%1 / %2s").arg(previewT_ * dur, 0, 'f', 2).arg(dur, 0, 'f', 2));
    ApplyRailPoseAt(previewT_, pilotCheck_->isChecked());
}

void MovieMakerWidget::OnBrowseOutput() {
    const QString p = QFileDialog::getSaveFileName(this, "Export MP4 Video", outputEdit_->text(), "MP4 Video (*.mp4)");
    if (!p.isEmpty()) outputEdit_->setText(QDir::toNativeSeparators(p));
}

void MovieMakerWidget::OnCancelExport() {
    cancelRequested_ = true;
}

void MovieMakerWidget::OnOpenVideo() {
    if (!lastOutputPath_.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(lastOutputPath_));
}

void MovieMakerWidget::SetViewport(DX12ViewportWindow* viewport) {
    if (viewport_ == viewport) return;
    if (previewPlaying_) StopPreview();
    viewport_ = viewport;
}

void MovieMakerWidget::OnExportMp4() {
    if (exporting_ || !scene_ || !viewport_) return;
    StopPreview();
    if (!ActiveRailEntity() || ActiveRailEntity()->spline.points.size() < 2) {
        statusLabel_->setText("Select or create a Camera Rail with 2+ points before exporting.");
        return;
    }
    const QString outPath = outputEdit_->text().trimmed();
    if (outPath.isEmpty()) return;

    const uint32_t fps = static_cast<uint32_t>(std::max(1, fpsSpin_->value()));
    const float dur = static_cast<float>(std::max(0.2, durationSpin_->value()));
    const uint32_t totalFrames = std::clamp(static_cast<uint32_t>(std::ceil(dur * fps)), 1u, 18000u);
    const float dt = 1.0f / static_cast<float>(fps);
    const bool hideUi = hideUiCheck_->isChecked();

    SaveOriginalCamera();
    Scene sceneBackup = *scene_;

    RenderOptions opts;
    opts.showGrid = !hideUi && viewport_->ShowGrid();
    opts.showSelectionBounds = !hideUi && viewport_->ShowSelectionBounds();
    opts.showHud = !hideUi && viewport_->ShowHud();
    opts.showAxisGizmo = !hideUi;
    opts.showEditorIcons = !hideUi;
    opts.showTransformGizmo = !hideUi && viewport_->ShowTransformGizmo();
    opts.showPhysicsColliders = !hideUi && viewport_->ShowPhysicsColliders();
    opts.frustumCulling = viewport_->FrustumCulling();

    exporting_ = true;
    cancelRequested_ = false;
    exportBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    progressBar_->setValue(0);
    viewport_->SetRenderTimerPaused(true);
    emit syncBusyChanged(true, QString("Exporting MP4 (0/%1)").arg(totalFrames));

    AnimationPlayer animPlayer;
    SplineRunner splineRunner;
    animPlayer.Start(*scene_);
    splineRunner.Reset();

    VideoEncoder enc;
    bool encOpen = false;
    std::string err;
    bool ok = true;

    QPointer<MovieMakerWidget> self(this);
    QPointer<DX12ViewportWindow> vp(viewport_);

    for (uint32_t i = 0; i < totalFrames; ++i) {
        if (!self || !vp) {
            animPlayer.Stop();
            if (encOpen) enc.Abort();
            return;
        }
        if (cancelRequested_) { ok = false; err = "Export cancelled."; break; }
        const float t01 = (totalFrames > 1) ? (static_cast<float>(i) / static_cast<float>(totalFrames - 1)) : 0.0f;
        std::array<float, 3> pos{}, tgt{}, rot{};
        if (EvaluateRailAt(t01, pos, tgt, rot)) {
            Camera& cam = vp->GetCameraMutable();
            cam.SetDirectPose(pos, tgt);
            cam.SetFovDeg(static_cast<float>(fovSpin_->value()));
        }

        ImageRGBA frame;
        if (!vp->RenderNowToRgba(frame, &opts)) {
            ok = false; err = "DX12 frame capture failed at frame " + std::to_string(i); break;
        }
        if (!encOpen) {
            VideoEncodeConfig vc;
            vc.outputPath = outPath.toStdString();
            vc.width = frame.width;
            vc.height = frame.height;
            vc.fps = fps;
            vc.bitrateBps = 16000000u;
            if (!enc.Begin(vc, err)) { ok = false; break; }
            encOpen = true;
        }
        if (!enc.WriteFrameRgba(frame.pixels.data(), frame.width, frame.height, err)) { ok = false; break; }

        animPlayer.Step(*scene_, dt);
        splineRunner.Step(*scene_, dt);
        TimeOfDay::Step(*scene_, dt);

        const int pct = static_cast<int>(((i + 1) * 100u) / totalFrames);
        progressBar_->setValue(pct);
        const QString msg = QString("Exporting MP4 %1/%2 (%3%)").arg(i + 1).arg(totalFrames).arg(pct);
        statusLabel_->setText(msg);
        emit syncBusyChanged(true, msg);
        QCoreApplication::processEvents();
        if (!self || !vp) {
            animPlayer.Stop();
            if (encOpen) enc.Abort();
            return;
        }
    }

    animPlayer.Stop();
    if (encOpen) {
        if (ok) ok = enc.Finish(err);
        else enc.Abort();
    }

    if (!self) return;
    *scene_ = std::move(sceneBackup);
    RestoreOriginalCamera();
    if (vp) {
        vp->SetRenderTimerPaused(false);
        vp->RequestRender();
    }

    exporting_ = false;
    exportBtn_->setEnabled(true);
    cancelBtn_->setEnabled(false);
    emit syncBusyChanged(false, QString());

    if (ok) {
        lastOutputPath_ = outPath;
        openBtn_->setEnabled(true);
        statusLabel_->setText(QString("Done: %1 frames -> %2").arg(totalFrames).arg(outPath));
        Logger::Instance().Info("Film MP4 exported: " + outPath.toStdString() +
            " (" + std::to_string(totalFrames) + " frames @ " + std::to_string(fps) + " fps)");
    } else {
        statusLabel_->setText("Error: " + QString::fromStdString(err));
        Logger::Instance().Error("Film MP4 export failed: " + err);
    }
}

} // namespace Pi
