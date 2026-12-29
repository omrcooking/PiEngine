#pragma once

#include "Core/DX12Renderer.hpp"
#include "Core/Scene.hpp"

#include <QWidget>

#include <cstdint>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace Pi {

class SceneStatsWidget : public QWidget {
    Q_OBJECT

public:
    explicit SceneStatsWidget(QWidget* parent = nullptr);

    void Refresh(const Scene& scene, const RenderStats& stats, uint32_t physicsBodies, double ramMB,
                 bool forceTableRebuild = false);

signals:
    void EntitySelected(uint32_t entityId);
    void RefreshRequested();

private:
    void ApplyFilter();
    void ApplyTheme();

    QLabel* entitiesCard_ = nullptr;
    QLabel* visCullCard_ = nullptr;
    QLabel* drawsTrisCard_ = nullptr;
    QLabel* lightsCard_ = nullptr;
    QLabel* resourcesCard_ = nullptr;
    QLabel* perfCard_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QTableWidget* table_ = nullptr;
    bool updating_ = false;
    uint64_t lastSignature_ = 0;
    size_t lastEntityCount_ = 0;
    bool hasTableData_ = false;
};

} // namespace Pi
