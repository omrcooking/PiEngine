#include "Editor/SceneStatsWidget.hpp"

#include <QAbstractItemView>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

namespace Pi {

namespace {

QLabel* MakeStatCard(const char* title, const char* initialVal, QWidget* parent, QWidget** outCard) {
    auto* card = new QWidget(parent);
    card->setObjectName("StatCard");
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(10, 6, 10, 6);
    lay->setSpacing(1);
    auto* titleLbl = new QLabel(title, card);
    titleLbl->setObjectName("StatCardTitle");
    auto* valLbl = new QLabel(initialVal, card);
    valLbl->setObjectName("StatCardVal");
    lay->addWidget(titleLbl);
    lay->addWidget(valLbl);
    if (outCard) *outCard = card;
    return valLbl;
}

class NumericSortItem : public QTableWidgetItem {
public:
    explicit NumericSortItem(const QString& text, double sortKey)
        : QTableWidgetItem(text), key_(sortKey) {}
    bool operator<(const QTableWidgetItem& other) const override {
        if (const auto* o = dynamic_cast<const NumericSortItem*>(&other)) {
            return key_ < o->key_;
        }
        return QTableWidgetItem::operator<(other);
    }
private:
    double key_ = 0.0;
};

const char* PrimitiveLabel(PrimitiveType t) {
    switch (t) {
    case PrimitiveType::Cube:       return "Cube";
    case PrimitiveType::Sphere:     return "Sphere";
    case PrimitiveType::Plane:      return "Plane";
    case PrimitiveType::Capsule:    return "Capsule";
    case PrimitiveType::Cylinder:   return "Cylinder";
    case PrimitiveType::CustomMesh: return "Mesh";
    case PrimitiveType::Empty:      return "Empty";
    default:                        return "Unknown";
    }
}

} // namespace

SceneStatsWidget::SceneStatsWidget(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(6);

    auto* cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(6);
    QWidget* c1 = nullptr, *c2 = nullptr, *c3 = nullptr, *c4 = nullptr, *c5 = nullptr, *c6 = nullptr;
    entitiesCard_  = MakeStatCard("Entities", "0", this, &c1);
    visCullCard_   = MakeStatCard("Visible / Culled", "0 / 0", this, &c2);
    drawsTrisCard_ = MakeStatCard("Draws / Tris", "0 / 0", this, &c3);
    lightsCard_    = MakeStatCard("Lights / Bodies", "0 / 0", this, &c4);
    resourcesCard_ = MakeStatCard("Meshes / Textures", "0 / 0", this, &c5);
    perfCard_      = MakeStatCard("Perf / RAM", "- FPS / 0 MB", this, &c6);
    for (QWidget* c : {c1, c2, c3, c4, c5, c6}) {
        cardsRow->addWidget(c, 1);
    }
    root->addLayout(cardsRow);

    auto* bar = new QHBoxLayout();
    bar->setSpacing(6);
    filterEdit_ = new QLineEdit(this);
    filterEdit_->setPlaceholderText("Filter entities by name, type, or asset...");
    connect(filterEdit_, &QLineEdit::textChanged, this, [this]() { ApplyFilter(); });
    refreshBtn_ = new QPushButton("Refresh", this);
    connect(refreshBtn_, &QPushButton::clicked, this, [this]() {
        emit RefreshRequested();
    });
    bar->addWidget(filterEdit_, 1);
    bar->addWidget(refreshBtn_);
    root->addLayout(bar);

    table_ = new QTableWidget(0, 8, this);
    table_->setHorizontalHeaderLabels({"ID", "Name", "Type", "Asset / Mesh", "Physics", "Light", "Script / UI", "Visible"});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSortingEnabled(true);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(22);
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(7, QHeaderView::Interactive);
    table_->setColumnWidth(0, 54);
    table_->setColumnWidth(1, 165);
    table_->setColumnWidth(2, 72);
    table_->setColumnWidth(4, 74);
    table_->setColumnWidth(5, 82);
    table_->setColumnWidth(6, 96);
    table_->setColumnWidth(7, 56);

    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (updating_) return;
        if (auto* idItem = table_->item(row, 0)) {
            const uint32_t eid = idItem->data(Qt::UserRole).toUInt();
            if (eid != 0) emit EntitySelected(eid);
        }
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (updating_) return;
        if (auto* idItem = table_->item(row, 0)) {
            const uint32_t eid = idItem->data(Qt::UserRole).toUInt();
            if (eid != 0) emit EntitySelected(eid);
        }
    });

    root->addWidget(table_, 1);
    ApplyTheme();
}

void SceneStatsWidget::ApplyTheme() {
    setStyleSheet(
        "QWidget { background: #14171c; color: #dbe2ee; font-family: 'Inter', 'Segoe UI', sans-serif; font-size: 11px; }"
        "QWidget#StatCard { background: #1b2028; border: 1px solid #262d38; border-radius: 5px; }"
        "QLabel#StatCardTitle { color: #7f8ca3; font-size: 10px; font-weight: 600; background: transparent; }"
        "QLabel#StatCardVal { color: #e8edf7; font-size: 12px; font-weight: 700; background: transparent; }"
        "QLineEdit { background: #1b2028; color: #e6ecf5; border: 1px solid #2c3544; border-radius: 4px; padding: 3px 6px; }"
        "QPushButton { background: #222934; color: #dce4f0; border: none; border-radius: 4px; padding: 4px 10px; }"
        "QPushButton:hover { background: #3975d6; color: #ffffff; }"
        "QTableWidget { background: #12151a; alternate-background-color: #171b22; gridline-color: #202630; border: 1px solid #252c36; color: #d8dfec; }"
        "QTableWidget::item:selected { background: #2a4f8f; color: #ffffff; }"
        "QHeaderView::section { background: #1d222b; color: #9aa7bc; border: none; border-right: 1px solid #262e3a; border-bottom: 1px solid #262e3a; padding: 4px 6px; font-weight: 600; }"
    );
}

void SceneStatsWidget::Refresh(const Scene& scene, const RenderStats& stats, uint32_t physicsBodies, double ramMB,
                               bool forceTableRebuild) {
    const auto& ents = scene.Entities();
    uint32_t lightCount = 0;
    uint64_t sig = 14695981039346656037ULL;
    auto mix = [&](uint64_t v) {
        sig ^= v;
        sig *= 1099511628211ULL;
    };
    mix(ents.size());
    for (const Entity& e : ents) {
        if (e.light.enabled) ++lightCount;
        mix(e.id);
        mix(e.name.size());
        mix(static_cast<uint64_t>(e.primitive));
        mix(e.visible ? 1ULL : 0ULL);
        mix(e.parentId);
        mix(e.meshPath.size());
        mix(e.material.texturePath.size());
        mix((e.physics.enabled ? 1ULL : 0ULL) | (e.vehicle.enabled ? 2ULL : 0ULL) |
            (e.character.enabled ? 4ULL : 0ULL) | (e.softBody.enabled ? 8ULL : 0ULL) |
            (e.light.enabled ? 16ULL : 0ULL) | (e.ui.enabled ? 32ULL : 0ULL) |
            (e.audio.enabled ? 64ULL : 0ULL) | (e.parci.enabled ? 128ULL : 0ULL));
        mix(e.script.scriptPath.size());
    }

    entitiesCard_->setText(QString::number(ents.size()));
    visCullCard_->setText(QString("%1 / %2").arg(stats.visibleEntities).arg(stats.culledEntities));
    drawsTrisCard_->setText(QString("%1 / %2").arg(stats.drawCalls).arg(stats.triangles));
    lightsCard_->setText(QString("%1 / %2").arg(lightCount).arg(physicsBodies));
    resourcesCard_->setText(QString("%1 / %2").arg(stats.loadedCustomMeshes).arg(stats.loadedTextures));
    const QString dxrTag = stats.dxrActive
        ? QString(" | DXR %1/%2").arg(stats.dxrBlasCount).arg(stats.dxrTlasInstances)
        : (stats.dxrSupported ? QString(" | DXR off (1x MSAA)") : QString());
    perfCard_->setText(QString("%1 FPS | %2 MB%3")
        .arg(stats.fps, 0, 'f', 1)
        .arg(ramMB, 0, 'f', 0)
        .arg(dxrTag));
    perfCard_->setToolTip(stats.dxrActive
        ? QString("DXR 1.1 active: %1 BLAS, %2 TLAS instances (Shadows + AO + Reflections).")
            .arg(stats.dxrBlasCount).arg(stats.dxrTlasInstances)
        : (stats.dxrSupported
            ? QString("GPU supports DXR 1.1. Switch Anti-Aliasing to Off (1x) or enable DLSS and set r.raytracing 1.")
            : QString("GPU does not report DXR 1.1 support.")));

    if (!forceTableRebuild && hasTableData_ && sig == lastSignature_ && ents.size() == lastEntityCount_) {
        return;
    }
    lastSignature_ = sig;
    lastEntityCount_ = ents.size();
    hasTableData_ = true;

    updating_ = true;
    const bool wasSorting = table_->isSortingEnabled();
    table_->setUpdatesEnabled(false);
    table_->setSortingEnabled(false);
    table_->setRowCount(static_cast<int>(ents.size()));

    for (int i = 0; i < static_cast<int>(ents.size()); ++i) {
        const Entity& e = ents[i];
        auto* idItem = new NumericSortItem(QString::number(e.id), static_cast<double>(e.id));
        idItem->setData(Qt::UserRole, e.id);
        idItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        table_->setItem(i, 0, idItem);

        table_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(e.name)));
        table_->setItem(i, 2, new QTableWidgetItem(PrimitiveLabel(e.primitive)));

        QString assetText;
        if (!e.meshPath.empty()) assetText = QFileInfo(QString::fromStdString(e.meshPath)).fileName();
        else if (!e.material.texturePath.empty()) assetText = QFileInfo(QString::fromStdString(e.material.texturePath)).fileName();
        else if (e.spline.enabled) assetText = QString("Spline (%1 pts)").arg(e.spline.points.size());
        table_->setItem(i, 3, new QTableWidgetItem(assetText));

        QString physText;
        if (e.vehicle.enabled) physText = "Vehicle";
        else if (e.character.enabled) physText = "Character";
        else if (e.softBody.enabled) physText = "SoftBody";
        else if (e.physics.enabled) {
            physText = (e.physics.motionType == PhysicsMotionType::Static) ? "Static"
                     : (e.physics.motionType == PhysicsMotionType::Kinematic) ? "Kinematic" : "Dynamic";
        }
        table_->setItem(i, 4, new QTableWidgetItem(physText));

        QString lightText;
        if (e.light.enabled) {
            lightText = (e.light.type == LightType::Directional) ? "Dir"
                      : (e.light.type == LightType::Spot) ? "Spot" : "Point";
            lightText += QString(" (%1)").arg(e.light.intensity, 0, 'f', 1);
        }
        table_->setItem(i, 5, new QTableWidgetItem(lightText));

        QString extraText;
        if (!e.script.scriptPath.empty()) extraText += "Script";
        if (e.ui.enabled) {
            if (!extraText.isEmpty()) extraText += " + ";
            extraText += "UI";
        }
        if (e.audio.enabled) {
            if (!extraText.isEmpty()) extraText += " + ";
            extraText += "Audio";
        }
        if (e.parci.enabled) {
            if (!extraText.isEmpty()) extraText += " + ";
            extraText += "Parci";
        }
        table_->setItem(i, 6, new QTableWidgetItem(extraText));

        const bool vis = scene.IsWorldVisible(e.id);
        table_->setItem(i, 7, new QTableWidgetItem(vis ? "Yes" : "No"));
    }

    table_->setSortingEnabled(wasSorting);
    table_->setUpdatesEnabled(true);
    updating_ = false;
    ApplyFilter();
}

void SceneStatsWidget::ApplyFilter() {
    if (!table_ || !filterEdit_) return;
    const QString needle = filterEdit_->text().trimmed().toLower();
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (needle.isEmpty()) {
            table_->setRowHidden(r, false);
            continue;
        }
        bool match = false;
        for (int c = 1; c <= 6; ++c) {
            if (auto* it = table_->item(r, c)) {
                if (it->text().toLower().contains(needle)) {
                    match = true;
                    break;
                }
            }
        }
        table_->setRowHidden(r, !match);
    }
}

} // namespace Pi
