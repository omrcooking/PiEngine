#include "Editor/BlueprintEditorDialog.hpp"
#include "Editor/ProjectManager.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGraphicsItem>
#include <QGraphicsObject>
#include <QGraphicsPathItem>
#include <QGraphicsProxyWidget>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace Pi {

namespace {

QColor PinColor(BlueprintPinType t) {
    switch (t) {
    case BlueprintPinType::Exec:   return QColor("#F0F4FA");
    case BlueprintPinType::Bool:   return QColor("#E04F5F");
    case BlueprintPinType::Float:  return QColor("#4BC87E");
    case BlueprintPinType::String: return QColor("#E06CE8");
    case BlueprintPinType::Vec3:   return QColor("#E8BA46");
    default:                       return QColor("#9AA4B8");
    }
}

QColor RgbColor(uint32_t rgb) {
    return QColor((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

QPainterPath MakeBezierWire(const QPointF& a, const QPointF& b) {
    const qreal dx = std::max<qreal>(48.0, std::fabs(b.x() - a.x()) * 0.52);
    QPainterPath path(a);
    path.cubicTo(QPointF(a.x() + dx, a.y()), QPointF(b.x() - dx, b.y()), b);
    return path;
}

} // namespace

class BlueprintNodeItem;
class BlueprintLinkItem;

class BlueprintPinItem : public QGraphicsItem {
public:
    BlueprintPinItem(BlueprintNodeItem* parentNode, const BlueprintPinDef& def, int rowY);

    BlueprintNodeItem* ownerNode() const { return owner_; }
    const BlueprintPinDef& pinDef() const { return def_; }
    QPointF anchorScenePos() const { return mapToScene(QPointF(0, 0)); }

    void setHighlighted(bool h) { highlighted_ = h; update(); }
    void setConnected(bool c);
    QRectF boundingRect() const override { return QRectF(-10, -10, 20, 20); }
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override;

    QGraphicsProxyWidget* inlineEditor = nullptr;

private:
    BlueprintNodeItem* owner_ = nullptr;
    BlueprintPinDef def_;
    bool highlighted_ = false;
    bool connected_ = false;
};

class BlueprintLinkItem : public QGraphicsPathItem {
public:
    BlueprintLinkItem(uint32_t linkId, BlueprintPinItem* fromPin, BlueprintPinItem* toPin)
        : linkId_(linkId), from_(fromPin), to_(toPin) {
        setFlag(QGraphicsItem::ItemIsSelectable, true);
        setZValue(-1.0);
        setAcceptHoverEvents(true);
        UpdateGeometry();
    }

    uint32_t linkId() const { return linkId_; }
    BlueprintPinItem* fromPin() const { return from_; }
    BlueprintPinItem* toPin() const { return to_; }

    void UpdateGeometry() {
        if (!from_ || !to_) return;
        setPath(MakeBezierWire(from_->anchorScenePos(), to_->anchorScenePos()));
    }

    QPainterPath shape() const override {
        QPainterPathStroker s;
        s.setWidth(12.0);
        return s.createStroke(path());
    }

    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override {
        if (!from_) return;
        const bool sel = isSelected();
        QColor col = PinColor(from_->pinDef().type);
        if (sel) {
            QPen glow(col.lighter(135), 6.0, Qt::SolidLine, Qt::RoundCap);
            glow.setColor(QColor(col.red(), col.green(), col.blue(), 110));
            p->setPen(glow);
            p->drawPath(path());
        } else if (hovered_) {
            col = col.lighter(120);
        }
        const qreal w = (from_->pinDef().type == BlueprintPinType::Exec) ? (sel ? 3.8 : 2.8) : (sel ? 3.4 : 2.4);
        p->setPen(QPen(col, w, Qt::SolidLine, Qt::RoundCap));
        p->setBrush(Qt::NoBrush);
        p->drawPath(path());
    }

protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent*) override { hovered_ = true; update(); }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent*) override { hovered_ = false; update(); }

private:
    uint32_t linkId_ = 0;
    BlueprintPinItem* from_ = nullptr;
    BlueprintPinItem* to_ = nullptr;
    bool hovered_ = false;
};

class BlueprintNodeItem : public QGraphicsObject {
public:
    BlueprintNodeItem(BlueprintEditorDialog* editor, const BlueprintNode& nodeData, const BlueprintNodeDef& def,
                      const std::vector<BlueprintPinDef>& pins)
        : editor_(editor), nodeId_(nodeData.id), def_(def), pins_(pins) {
        setFlag(QGraphicsItem::ItemIsMovable, true);
        setFlag(QGraphicsItem::ItemIsSelectable, true);
        setFlag(QGraphicsItem::ItemSendsGeometryChanges, true);
        setPos(nodeData.x, nodeData.y);

        displayTitle_ = QString::fromStdString(def.title);
        if ((nodeData.typeId == "Var.Get" || nodeData.typeId == "Var.Set") && !nodeData.variableName.empty()) {
            displayTitle_ = (nodeData.typeId == "Var.Get" ? "Get " : "Set ") + QString::fromStdString(nodeData.variableName);
        }

        int inCount = 0, outCount = 0;
        for (const auto& p : pins_) {
            if (p.dir == BlueprintPinDir::Input) ++inCount;
            else ++outCount;
        }
        rows_ = std::max({1, inCount, outCount});
        width_ = 228.0;
        if (def.typeId.rfind("Const.", 0) == 0 || def.typeId == "Var.Get") width_ = 188.0;
        height_ = kHeaderH + 10.0 + rows_ * kRowH + 10.0;

        int inRow = 0, outRow = 0;
        for (const auto& pd : pins_) {
            const int r = (pd.dir == BlueprintPinDir::Input) ? inRow++ : outRow++;
            const qreal y = kHeaderH + 10.0 + r * kRowH + kRowH * 0.5;
            auto* pin = new BlueprintPinItem(this, pd, r);
            if (pd.dir == BlueprintPinDir::Input) {
                pin->setPos(0.0, y);
                // Inline editable default value widget for unconnected data input pins
                if (pd.type != BlueprintPinType::Exec) {
                    const std::string valStr = nodeData.pinDefaults.count(pd.name)
                        ? nodeData.pinDefaults.at(pd.name) : pd.defaultValue;
                    QWidget* w = nullptr;
                    if (pd.type == BlueprintPinType::Bool) {
                        auto* chk = new QCheckBox();
                        chk->setChecked(valStr == "true" || valStr == "1" || valStr == "True");
                        chk->setStyleSheet("QCheckBox { background: transparent; spacing: 0px; }");
                        QObject::connect(chk, &QCheckBox::toggled, [this, pinName = pd.name](bool checked) {
                            if (BlueprintNode* bn = editor_->graph_.FindNode(nodeId_)) {
                                bn->pinDefaults[pinName] = checked ? "true" : "false";
                                editor_->MarkModified();
                            }
                        });
                        w = chk;
                    } else {
                        auto* le = new QLineEdit(QString::fromStdString(valStr));
                        le->setFixedHeight(19);
                        le->setFixedWidth(pd.type == BlueprintPinType::Vec3 ? 98 : 88);
                        le->setStyleSheet(
                            "QLineEdit { background:#0F131C; color:#E4E9F4; border:1px solid #2C364B;"
                            " border-radius:3px; padding:0 4px; font-size:10px; }");
                        QObject::connect(le, &QLineEdit::editingFinished, [this, le, pinName = pd.name]() {
                            if (BlueprintNode* bn = editor_->graph_.FindNode(nodeId_)) {
                                bn->pinDefaults[pinName] = le->text().toStdString();
                                editor_->MarkModified();
                            }
                        });
                        w = le;
                    }
                    auto* proxy = new QGraphicsProxyWidget(this);
                    proxy->setWidget(w);
                    proxy->setPos(86.0, y - 10.0);
                    proxy->setZValue(2.0);
                    pin->inlineEditor = proxy;
                }
            } else {
                pin->setPos(width_, y);
            }
            pinItems_.push_back(pin);
        }
    }

    uint32_t nodeId() const { return nodeId_; }
    const BlueprintNodeDef& def() const { return def_; }
    const std::vector<BlueprintPinItem*>& pins() const { return pinItems_; }

    BlueprintPinItem* FindPin(const std::string& name, BlueprintPinDir dir) const {
        for (auto* pi : pinItems_) {
            if (pi->pinDef().name == name && pi->pinDef().dir == dir) return pi;
        }
        return nullptr;
    }

    void AddLinkRef(BlueprintLinkItem* li) { linkRefs_.push_back(li); }
    void RemoveLinkRef(BlueprintLinkItem* li) {
        linkRefs_.erase(std::remove(linkRefs_.begin(), linkRefs_.end(), li), linkRefs_.end());
    }

    QRectF boundingRect() const override {
        return QRectF(-12, -4, width_ + 24, height_ + 8);
    }

    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override {
        p->setRenderHint(QPainter::Antialiasing, true);

        // Soft drop shadow
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(0, 0, 0, 95));
        p->drawRoundedRect(QRectF(3, 5, width_, height_), 8, 8);

        // Card body
        const QRectF body(0, 0, width_, height_);
        p->setBrush(QColor("#171C28"));
        p->setPen(QPen(isSelected() ? QColor("#3975D6") : QColor("#293246"), isSelected() ? 2.2 : 1.1));
        p->drawRoundedRect(body, 8, 8);

        // Category-colored header
        QPainterPath hdrPath;
        hdrPath.addRoundedRect(QRectF(0.5, 0.5, width_ - 1.0, kHeaderH), 7.5, 7.5);
        QPainterPath clipHdr;
        clipHdr.addRect(QRectF(0, 0, width_, kHeaderH));
        p->save();
        p->setClipPath(hdrPath.united(QPainterPath()));
        QLinearGradient grad(0, 0, 0, kHeaderH);
        const QColor hc = RgbColor(def_.headerColorRgb);
        grad.setColorAt(0.0, hc.lighter(115));
        grad.setColorAt(1.0, hc.darker(118));
        p->fillRect(QRectF(0.5, 0.5, width_ - 1.0, kHeaderH), grad);
        p->restore();

        // Title text
        QFont tf = p->font();
        tf.setPixelSize(12);
        tf.setWeight(QFont::DemiBold);
        p->setFont(tf);
        p->setPen(QColor("#F4F7FC"));
        p->drawText(QRectF(11, 0, width_ - 22, kHeaderH), Qt::AlignVCenter | Qt::AlignLeft, displayTitle_);

        // Pin labels
        QFont pf = p->font();
        pf.setPixelSize(11);
        pf.setWeight(QFont::Normal);
        p->setFont(pf);
        p->setPen(QColor("#C8D2E5"));
        for (const auto* pi : pinItems_) {
            const auto& pd = pi->pinDef();
            const qreal y = pi->pos().y();
            const QString lbl = (pd.type == BlueprintPinType::Exec && (pd.name == "Exec")) ? QString() : QString::fromStdString(pd.name);
            if (lbl.isEmpty()) continue;
            if (pd.dir == BlueprintPinDir::Input) {
                const qreal labelW = (pi->inlineEditor && pi->inlineEditor->isVisible()) ? 70.0 : (width_ * 0.55);
                p->drawText(QRectF(14, y - 11, labelW, 22), Qt::AlignVCenter | Qt::AlignLeft, lbl);
            } else {
                p->drawText(QRectF(width_ * 0.42, y - 11, width_ * 0.58 - 14, 22), Qt::AlignVCenter | Qt::AlignRight, lbl);
            }
        }
    }

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override {
        if (change == ItemPositionHasChanged) {
            for (auto* li : linkRefs_) li->UpdateGeometry();
            if (editor_) {
                if (BlueprintNode* bn = editor_->graph_.FindNode(nodeId_)) {
                    bn->x = static_cast<float>(pos().x());
                    bn->y = static_cast<float>(pos().y());
                    editor_->dirty_ = true;
                }
            }
        }
        return QGraphicsObject::itemChange(change, value);
    }

private:
    static constexpr qreal kHeaderH = 29.0;
    static constexpr qreal kRowH = 26.0;

    BlueprintEditorDialog* editor_ = nullptr;
    uint32_t nodeId_ = 0;
    BlueprintNodeDef def_;
    std::vector<BlueprintPinDef> pins_;
    QString displayTitle_;
    int rows_ = 1;
    qreal width_ = 228.0;
    qreal height_ = 80.0;
    std::vector<BlueprintPinItem*> pinItems_;
    std::vector<BlueprintLinkItem*> linkRefs_;
};

BlueprintPinItem::BlueprintPinItem(BlueprintNodeItem* parentNode, const BlueprintPinDef& def, int)
    : QGraphicsItem(parentNode), owner_(parentNode), def_(def) {
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setZValue(3.0);
    setCursor(Qt::CrossCursor);
}

void BlueprintPinItem::setConnected(bool c) {
    connected_ = c;
    if (inlineEditor) {
        inlineEditor->setVisible(!c);
    }
    update();
}

void BlueprintPinItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) {
    p->setRenderHint(QPainter::Antialiasing, true);
    const QColor col = PinColor(def_.type);
    const QColor drawCol = highlighted_ ? col.lighter(140) : col;

    if (def_.type == BlueprintPinType::Exec) {
        QPolygonF tri;
        tri << QPointF(-5, -6) << QPointF(6, 0) << QPointF(-5, 6);
        p->setPen(QPen(drawCol, 1.5));
        p->setBrush((connected_ || highlighted_) ? drawCol : QColor("#171C28"));
        p->drawPolygon(tri);
    } else {
        p->setPen(QPen(drawCol, 1.8));
        p->setBrush((connected_ || highlighted_) ? drawCol : QColor("#171C28"));
        p->drawEllipse(QPointF(0, 0), highlighted_ ? 6.0 : 5.2, highlighted_ ? 6.0 : 5.2);
    }
}

// -----------------------------------------------------------------------------
// BlueprintGraphicsView — Infinite dark grid, Pan, Zoom, Live Wire Dragging
// -----------------------------------------------------------------------------
class BlueprintGraphicsView : public QGraphicsView {
public:
    BlueprintGraphicsView(BlueprintEditorDialog* editor, QGraphicsScene* scene)
        : QGraphicsView(scene), editor_(editor) {
        setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        setDragMode(QGraphicsView::RubberBandDrag);
        setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
        setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setBackgroundBrush(QColor("#11151E"));
    }

    void ResetZoom() {
        resetTransform();
        zoom_ = 1.0;
    }

    void FrameAll() {
        const QRectF b = scene()->itemsBoundingRect().adjusted(-60, -60, 60, 60);
        if (!b.isEmpty()) {
            fitInView(b, Qt::KeepAspectRatio);
            const qreal s = transform().m11();
            if (s > 1.25) {
                resetTransform();
                scale(1.0, 1.0);
                centerOn(b.center());
                zoom_ = 1.0;
            } else {
                zoom_ = std::clamp(s, 0.25, 2.0);
            }
        }
    }

protected:
    void drawBackground(QPainter* p, const QRectF& rect) override {
        p->fillRect(rect, QColor("#11151E"));

        const int minor = 24;
        const int major = minor * 4;
        const qreal left = std::floor(rect.left() / minor) * minor;
        const qreal top = std::floor(rect.top() / minor) * minor;

        p->setPen(QPen(QColor("#181E2C"), 1.0));
        for (qreal x = left; x < rect.right(); x += minor) p->drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
        for (qreal y = top; y < rect.bottom(); y += minor) p->drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));

        const qreal leftM = std::floor(rect.left() / major) * major;
        const qreal topM = std::floor(rect.top() / major) * major;
        p->setPen(QPen(QColor("#222A3D"), 1.2));
        for (qreal x = leftM; x < rect.right(); x += major) p->drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
        for (qreal y = topM; y < rect.bottom(); y += major) p->drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
    }

    void wheelEvent(QWheelEvent* e) override {
        const qreal factor = (e->angleDelta().y() > 0) ? 1.12 : (1.0 / 1.12);
        const qreal next = std::clamp(zoom_ * factor, 0.25, 2.0);
        const qreal actual = next / zoom_;
        zoom_ = next;
        scale(actual, actual);
    }

public:
    void CancelWireDrag() {
        dragPin_ = nullptr;
        hoverPin_ = nullptr;
        tempWire_ = nullptr;
    }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        const QPointF sp = mapToScene(e->pos());
        if (e->button() == Qt::MiddleButton || (e->button() == Qt::RightButton && !itemAt(e->pos()))) {
            panning_ = true;
            panStart_ = e->pos();
            setCursor(Qt::ClosedHandCursor);
            e->accept();
            return;
        }
        if (auto* pin = dynamic_cast<BlueprintPinItem*>(itemAt(e->pos()))) {
            if (e->button() == Qt::RightButton) {
                QMenu m;
                connect(m.addAction("Break All Links on Pin"), &QAction::triggered, [this, pin]() {
                    editor_->PushUndoSnapshot();
                    editor_->graph_.BreakPinLinks(pin->ownerNode()->nodeId(), pin->pinDef().name);
                    editor_->MarkModified();
                    editor_->RebuildScene();
                });
                m.exec(e->globalPosition().toPoint());
                return;
            }
            if (e->button() == Qt::LeftButton) {
                dragPin_ = pin;
                tempWire_ = new QGraphicsPathItem();
                tempWire_->setPen(QPen(PinColor(pin->pinDef().type), 2.6, Qt::DashLine));
                tempWire_->setZValue(10.0);
                scene()->addItem(tempWire_);
                tempWire_->setPath(MakeBezierWire(pin->anchorScenePos(), sp));
                e->accept();
                return;
            }
        }
        if (e->button() == Qt::RightButton && !itemAt(e->pos())) {
            editor_->ShowAddNodeMenu(e->globalPosition().toPoint(), sp);
            return;
        }
        QGraphicsView::mousePressEvent(e);
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (panning_) {
            const QPoint d = e->pos() - panStart_;
            panStart_ = e->pos();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - d.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - d.y());
            e->accept();
            return;
        }
        if (dragPin_ && tempWire_) {
            const QPointF sp = mapToScene(e->pos());
            const QPointF start = dragPin_->anchorScenePos();
            if (dragPin_->pinDef().dir == BlueprintPinDir::Output) {
                tempWire_->setPath(MakeBezierWire(start, sp));
            } else {
                tempWire_->setPath(MakeBezierWire(sp, start));
            }
            if (hoverPin_) {
                hoverPin_->setHighlighted(false);
                hoverPin_ = nullptr;
            }
            if (auto* target = dynamic_cast<BlueprintPinItem*>(itemAt(e->pos()))) {
                if (target != dragPin_ && target->ownerNode() != dragPin_->ownerNode() &&
                    target->pinDef().dir != dragPin_->pinDef().dir) {
                    const auto& outT = (dragPin_->pinDef().dir == BlueprintPinDir::Output) ? dragPin_->pinDef().type : target->pinDef().type;
                    const auto& inT = (dragPin_->pinDef().dir == BlueprintPinDir::Input) ? dragPin_->pinDef().type : target->pinDef().type;
                    if (BlueprintGraph::ArePinTypesCompatible(outT, inT)) {
                        hoverPin_ = target;
                        hoverPin_->setHighlighted(true);
                    }
                }
            }
            e->accept();
            return;
        }
        QGraphicsView::mouseMoveEvent(e);
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (panning_ && (e->button() == Qt::MiddleButton || e->button() == Qt::RightButton)) {
            panning_ = false;
            setCursor(Qt::ArrowCursor);
            const QPoint moved = e->pos() - panStart_;
            if (e->button() == Qt::RightButton && moved.manhattanLength() < 4 && !itemAt(e->pos())) {
                editor_->ShowAddNodeMenu(e->globalPosition().toPoint(), mapToScene(e->pos()));
            }
            e->accept();
            return;
        }
        if (dragPin_ && tempWire_) {
            BlueprintPinItem* src = dragPin_;
            BlueprintPinItem* dst = dynamic_cast<BlueprintPinItem*>(itemAt(e->pos()));
            if (hoverPin_) { hoverPin_->setHighlighted(false); hoverPin_ = nullptr; }
            scene()->removeItem(tempWire_);
            delete tempWire_;
            tempWire_ = nullptr;
            dragPin_ = nullptr;

            if (dst && dst != src && dst->ownerNode() != src->ownerNode() && dst->pinDef().dir != src->pinDef().dir) {
                BlueprintPinItem* outPin = (src->pinDef().dir == BlueprintPinDir::Output) ? src : dst;
                BlueprintPinItem* inPin = (src->pinDef().dir == BlueprintPinDir::Input) ? src : dst;
                editor_->PushUndoSnapshot();
                if (editor_->graph_.AddLink(outPin->ownerNode()->nodeId(), outPin->pinDef().name,
                                            inPin->ownerNode()->nodeId(), inPin->pinDef().name)) {
                    editor_->MarkModified();
                    editor_->RebuildScene();
                }
            }
            e->accept();
            return;
        }
        QGraphicsView::mouseReleaseEvent(e);
    }

private:
    BlueprintEditorDialog* editor_ = nullptr;
    qreal zoom_ = 1.0;
    bool panning_ = false;
    QPoint panStart_;
    BlueprintPinItem* dragPin_ = nullptr;
    BlueprintPinItem* hoverPin_ = nullptr;
    QGraphicsPathItem* tempWire_ = nullptr;
};

// -----------------------------------------------------------------------------
// BlueprintEditorDialog
// -----------------------------------------------------------------------------
BlueprintEditorDialog::BlueprintEditorDialog(const QString& filePath, QWidget* parent)
    : QDialog(parent, Qt::Window) {
    setAttribute(Qt::WA_DeleteOnClose, true);
    setMinimumSize(960, 620);
    resize(1280, 780);
    ApplyDarkTheme();
    BuildUi();

    if (!filePath.isEmpty() && QFileInfo::exists(filePath)) {
        LoadFile(filePath);
    } else {
        filePath_ = filePath;
        const QString base = filePath.isEmpty() ? "NewBlueprint" : QFileInfo(filePath).completeBaseName();
        const QString tplPath = ProjectManager::StarterTemplatePath("Blueprints/starter.piblueprint");
        std::string loadErr;
        if (!tplPath.isEmpty() && graph_.LoadFromFileOrPak(tplPath.toStdString(), loadErr)) {
            graph_.name = base.toStdString();
        } else {
            graph_ = BlueprintGraph::CreateStarterGraph(base.toStdString());
        }
        RefreshVariableList();
        RebuildScene();
        OnCompileClicked();
        UpdateTitle();
        FrameAllNodes();
    }
}

void BlueprintEditorDialog::ApplyDarkTheme() {
    setStyleSheet(
        "QDialog { background:#0F1219; color:#E8ECF4; }"
        "QWidget { color:#DCE2EE; font-family:'Inter','Segoe UI'; font-size:12px; }"
        "QPushButton { background:#1D2433; color:#E4E9F4; border:none; border-radius:6px; padding:6px 12px; font-weight:600; }"
        "QPushButton:hover { background:#293348; }"
        "QPushButton#PrimaryBtn { background:#3975D6; color:#FFFFFF; }"
        "QPushButton#PrimaryBtn:hover { background:#4884E6; }"
        "QLineEdit, QPlainTextEdit, QTreeWidget, QListWidget, QComboBox {"
        "  background:#151A25; color:#E4E9F4; border:1px solid #232C3F; border-radius:6px; }"
        "QTreeWidget::item:hover, QListWidget::item:hover { background:#20283A; }"
        "QTreeWidget::item:selected, QListWidget::item:selected { background:#284575; color:#FFFFFF; }"
        "QTabWidget::pane { border:1px solid #232C3F; background:#151A25; border-radius:6px; }"
        "QTabBar::tab { background:#161C28; color:#9BA5B8; padding:6px 14px; border:none; margin-right:2px; border-top-left-radius:5px; border-top-right-radius:5px; }"
        "QTabBar::tab:selected { background:#242E42; color:#FFFFFF; }"
        "QSplitter::handle { background:#1C2230; }"
        "QScrollBar:vertical { background:transparent; width:7px; }"
        "QScrollBar::handle:vertical { background:#2F3A52; border-radius:3px; min-height:24px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }");
}

void BlueprintEditorDialog::BuildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Top Toolbar
    auto* bar = new QWidget();
    bar->setStyleSheet("background:#131722; border-bottom:1px solid #1F2636;");
    auto* barL = new QHBoxLayout(bar);
    barL->setContentsMargins(12, 8, 12, 8);
    barL->setSpacing(8);

    auto* saveBtn = new QPushButton("Save");
    saveBtn->setObjectName("PrimaryBtn");
    auto* saveAsBtn = new QPushButton("Save As...");
    auto* compileBtn = new QPushButton("Compile");
    auto* addNodeBtn = new QPushButton("Add Node");
    auto* viewLuaBtn = new QPushButton("View Lua");
    auto* frameBtn = new QPushButton("Frame All");
    auto* zoomBtn = new QPushButton("Reset Zoom");

    compileStatusLabel_ = new QLabel("Ready");
    compileStatusLabel_->setStyleSheet("background:#1A2D24; color:#5FE098; border-radius:5px; padding:4px 10px; font-weight:600;");

    barL->addWidget(saveBtn);
    barL->addWidget(saveAsBtn);
    barL->addWidget(compileBtn);
    barL->addWidget(addNodeBtn);
    barL->addWidget(viewLuaBtn);
    barL->addWidget(frameBtn);
    barL->addWidget(zoomBtn);
    barL->addStretch(1);
    barL->addWidget(compileStatusLabel_);
    root->addWidget(bar);

    connect(saveBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnSaveClicked);
    connect(saveAsBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnSaveAsClicked);
    connect(compileBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnCompileClicked);
    connect(addNodeBtn, &QPushButton::clicked, this, [this]() {
        ShowAddNodeMenu(QCursor::pos(), view_->mapToScene(view_->viewport()->rect().center()));
    });
    connect(viewLuaBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnToggleDrawerClicked);
    connect(frameBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::FrameAllNodes);
    connect(zoomBtn, &QPushButton::clicked, this, [this]() { view_->ResetZoom(); });

    // Main horizontal split (Left Sidebar | Canvas + Bottom Drawer)
    auto* hSplit = new QSplitter(Qt::Horizontal);

    // Left Sidebar
    auto* sidebar = new QWidget();
    sidebar->setMinimumWidth(240);
    sidebar->setMaximumWidth(340);
    sidebar->setStyleSheet("background:#121620;");
    auto* sideL = new QVBoxLayout(sidebar);
    sideL->setContentsMargins(10, 10, 10, 10);
    sideL->setSpacing(8);

    auto* palLbl = new QLabel("Node Palette");
    palLbl->setStyleSheet("font-weight:700; color:#C9D3E6;");
    sideL->addWidget(palLbl);

    paletteSearch_ = new QLineEdit();
    paletteSearch_->setPlaceholderText("Search nodes...");
    paletteSearch_->setFixedHeight(30);
    sideL->addWidget(paletteSearch_);

    paletteTree_ = new QTreeWidget();
    paletteTree_->setHeaderHidden(true);
    paletteTree_->setIndentation(14);
    sideL->addWidget(paletteTree_, 3);

    auto* varHdr = new QHBoxLayout();
    auto* varLbl = new QLabel("Variables");
    varLbl->setStyleSheet("font-weight:700; color:#C9D3E6;");
    auto* addVarBtn = new QPushButton("+");
    addVarBtn->setFixedSize(26, 24);
    addVarBtn->setStyleSheet("background:#23304A; padding:0;");
    auto* delVarBtn = new QPushButton("-");
    delVarBtn->setFixedSize(26, 24);
    delVarBtn->setStyleSheet("background:#23304A; padding:0;");
    varHdr->addWidget(varLbl);
    varHdr->addStretch(1);
    varHdr->addWidget(addVarBtn);
    varHdr->addWidget(delVarBtn);
    sideL->addLayout(varHdr);

    varList_ = new QListWidget();
    varList_->setMinimumHeight(100);
    sideL->addWidget(varList_, 1);

    auto* varBtnRow = new QHBoxLayout();
    auto* spawnGetBtn = new QPushButton("Get");
    auto* spawnSetBtn = new QPushButton("Set");
    varBtnRow->addWidget(spawnGetBtn);
    varBtnRow->addWidget(spawnSetBtn);
    sideL->addLayout(varBtnRow);

    connect(paletteSearch_, &QLineEdit::textChanged, this, &BlueprintEditorDialog::OnPaletteSearchChanged);
    connect(paletteTree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        const QString typeId = item->data(0, Qt::UserRole).toString();
        if (!typeId.isEmpty()) {
            SpawnNodeAt(typeId.toStdString(), view_->mapToScene(view_->viewport()->rect().center()));
        }
    });
    connect(addVarBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnAddVariableClicked);
    connect(delVarBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnRemoveVariableClicked);
    connect(spawnGetBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnSpawnVarGet);
    connect(spawnSetBtn, &QPushButton::clicked, this, &BlueprintEditorDialog::OnSpawnVarSet);

    hSplit->addWidget(sidebar);

    // Right vertical split (Graph Canvas | Bottom Drawer)
    auto* vSplit = new QSplitter(Qt::Vertical);
    scene_ = new QGraphicsScene(this);
    scene_->setSceneRect(-4000, -4000, 8000, 8000);
    view_ = new BlueprintGraphicsView(this, scene_);
    vSplit->addWidget(view_);

    drawerTabs_ = new QTabWidget();
    drawerTabs_->setMinimumHeight(120);
    compileLogEdit_ = new QPlainTextEdit();
    compileLogEdit_->setReadOnly(true);
    compileLogEdit_->setFont(QFont("Consolas", 10));
    generatedLuaEdit_ = new QPlainTextEdit();
    generatedLuaEdit_->setReadOnly(true);
    generatedLuaEdit_->setFont(QFont("Consolas", 10));
    drawerTabs_->addTab(compileLogEdit_, "Compile Log");
    drawerTabs_->addTab(generatedLuaEdit_, "Generated Lua");
    vSplit->addWidget(drawerTabs_);
    vSplit->setStretchFactor(0, 4);
    vSplit->setStretchFactor(1, 1);
    vSplit->setSizes({580, 150});

    hSplit->addWidget(vSplit);
    hSplit->setStretchFactor(0, 0);
    hSplit->setStretchFactor(1, 1);
    hSplit->setSizes({260, 1020});
    root->addWidget(hSplit, 1);

    // Shortcuts
    connect(new QShortcut(QKeySequence::Save, this), &QShortcut::activated, this, &BlueprintEditorDialog::OnSaveClicked);
    connect(new QShortcut(QKeySequence::Undo, this), &QShortcut::activated, this, &BlueprintEditorDialog::OnUndo);
    connect(new QShortcut(QKeySequence::Redo, this), &QShortcut::activated, this, &BlueprintEditorDialog::OnRedo);
    connect(new QShortcut(QKeySequence(Qt::Key_Delete), this), &QShortcut::activated, this, &BlueprintEditorDialog::OnDeleteSelected);
    connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_D), this), &QShortcut::activated, this, &BlueprintEditorDialog::OnDuplicateSelected);
    connect(new QShortcut(QKeySequence(Qt::Key_F), this), &QShortcut::activated, this, &BlueprintEditorDialog::FrameAllNodes);

    PopulatePalette();
}

void BlueprintEditorDialog::PopulatePalette(const QString& filterText) {
    paletteTree_->clear();
    const QString needle = filterText.trimmed().toLower();
    std::map<std::string, QTreeWidgetItem*> catItems;

    for (const auto& def : BlueprintGraph::NodeRegistry()) {
        if (def.typeId == "Var.Get" || def.typeId == "Var.Set") continue;
        const QString title = QString::fromStdString(def.title);
        const QString cat = QString::fromStdString(def.category);
        if (!needle.isEmpty() && !title.toLower().contains(needle) && !cat.toLower().contains(needle)) {
            continue;
        }
        auto*& parent = catItems[def.category];
        if (!parent) {
            parent = new QTreeWidgetItem(paletteTree_, QStringList{cat});
            QFont f = parent->font(0);
            f.setBold(true);
            parent->setFont(0, f);
            parent->setExpanded(true);
        }
        auto* item = new QTreeWidgetItem(parent, QStringList{title});
        item->setData(0, Qt::UserRole, QString::fromStdString(def.typeId));
        item->setForeground(0, RgbColor(def.headerColorRgb).lighter(145));
    }
}

void BlueprintEditorDialog::RefreshVariableList() {
    varList_->clear();
    for (const auto& v : graph_.variables) {
        const QString label = QString("%1  (%2 = %3)")
            .arg(QString::fromStdString(v.name),
                 BlueprintPinTypeName(v.type),
                 QString::fromStdString(v.defaultValue));
        auto* it = new QListWidgetItem(label, varList_);
        it->setData(Qt::UserRole, QString::fromStdString(v.name));
        it->setForeground(PinColor(v.type));
    }
}

void BlueprintEditorDialog::RebuildScene() {
    if (view_) view_->CancelWireDrag();
    scene_->clear();
    std::unordered_map<uint32_t, BlueprintNodeItem*> nodeItems;

    for (const auto& n : graph_.nodes) {
        const BlueprintNodeDef* def = BlueprintGraph::FindNodeDef(n.typeId);
        if (!def) continue;
        auto* item = new BlueprintNodeItem(this, n, *def, graph_.ResolvePins(n));
        scene_->addItem(item);
        nodeItems[n.id] = item;
    }

    for (const auto& l : graph_.links) {
        auto itA = nodeItems.find(l.fromNode);
        auto itB = nodeItems.find(l.toNode);
        if (itA == nodeItems.end() || itB == nodeItems.end()) continue;
        BlueprintPinItem* pinA = itA->second->FindPin(l.fromPin, BlueprintPinDir::Output);
        BlueprintPinItem* pinB = itB->second->FindPin(l.toPin, BlueprintPinDir::Input);
        if (!pinA || !pinB) continue;

        auto* wire = new BlueprintLinkItem(l.id, pinA, pinB);
        scene_->addItem(wire);
        itA->second->AddLinkRef(wire);
        itB->second->AddLinkRef(wire);
        pinA->setConnected(true);
        pinB->setConnected(true);
    }
}

void BlueprintEditorDialog::PushUndoSnapshot() {
    undoStack_.push_back(graph_.SaveToJson());
    if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

void BlueprintEditorDialog::ApplySnapshotJson(const std::string& json) {
    std::string err;
    if (graph_.LoadFromJson(json, err)) {
        RefreshVariableList();
        RebuildScene();
        OnCompileClicked();
    }
}

void BlueprintEditorDialog::MarkModified() {
    dirty_ = true;
    UpdateTitle();
}

void BlueprintEditorDialog::UpdateTitle() {
    const QString fn = filePath_.isEmpty() ? QString::fromStdString(graph_.name) : QFileInfo(filePath_).fileName();
    setWindowTitle(QString("Blueprint Editor — %1%2").arg(fn, dirty_ ? " *" : ""));
}

void BlueprintEditorDialog::ShowAddNodeMenu(const QPoint& globalPos, const QPointF& scenePos) {
    QMenu menu(this);
    menu.setStyleSheet(
        "QMenu { background:#181E2B; color:#E4E9F4; border:1px solid #2A344B; padding:4px; }"
        "QMenu::item { padding:5px 18px; border-radius:4px; }"
        "QMenu::item:selected { background:#3975D6; color:#FFFFFF; }");

    std::map<std::string, QMenu*> cats;
    for (const auto& def : BlueprintGraph::NodeRegistry()) {
        if (def.typeId == "Var.Get" || def.typeId == "Var.Set") continue;
        auto*& sub = cats[def.category];
        if (!sub) sub = menu.addMenu(QString::fromStdString(def.category));
        connect(sub->addAction(QString::fromStdString(def.title)), &QAction::triggered, this, [this, tid = def.typeId, scenePos]() {
            SpawnNodeAt(tid, scenePos);
        });
    }
    if (!graph_.variables.empty()) {
        QMenu* varMenu = menu.addMenu("Variables");
        for (const auto& v : graph_.variables) {
            connect(varMenu->addAction("Get " + QString::fromStdString(v.name)), &QAction::triggered, this, [this, vn = v.name, scenePos]() {
                SpawnNodeAt("Var.Get", scenePos, vn);
            });
            connect(varMenu->addAction("Set " + QString::fromStdString(v.name)), &QAction::triggered, this, [this, vn = v.name, scenePos]() {
                SpawnNodeAt("Var.Set", scenePos, vn);
            });
        }
    }
    menu.exec(globalPos);
}

void BlueprintEditorDialog::SpawnNodeAt(const std::string& typeId, const QPointF& scenePos, const std::string& varName) {
    PushUndoSnapshot();
    graph_.AddNode(typeId, static_cast<float>(scenePos.x()), static_cast<float>(scenePos.y()), varName);
    MarkModified();
    RebuildScene();
}

bool BlueprintEditorDialog::LoadFile(const QString& filePath) {
    std::string err;
    BlueprintGraph loaded;
    if (!loaded.LoadFromFileOrPak(filePath.toStdString(), err)) {
        QMessageBox::warning(this, "Blueprint Load Failed", QString::fromStdString(err));
        return false;
    }
    filePath_ = filePath;
    graph_ = std::move(loaded);
    dirty_ = false;
    undoStack_.clear();
    redoStack_.clear();
    RefreshVariableList();
    RebuildScene();
    OnCompileClicked();
    UpdateTitle();
    FrameAllNodes();
    return true;
}

bool BlueprintEditorDialog::SaveFile() {
    if (filePath_.isEmpty()) {
        OnSaveAsClicked();
        return !filePath_.isEmpty();
    }
    std::string err;
    if (!graph_.SaveToFile(filePath_.toStdString(), err)) {
        QMessageBox::warning(this, "Blueprint Save Failed", QString::fromStdString(err));
        return false;
    }
    dirty_ = false;
    UpdateTitle();
    OnCompileClicked();
    emit blueprintSaved(filePath_);
    return true;
}

void BlueprintEditorDialog::SelectDrawerTab(int index) {
    if (drawerTabs_ && index >= 0 && index < drawerTabs_->count()) {
        drawerTabs_->setCurrentIndex(index);
    }
}

void BlueprintEditorDialog::FrameAllNodes() {
    if (view_) view_->FrameAll();
}

void BlueprintEditorDialog::OnSaveClicked() {
    SaveFile();
}

void BlueprintEditorDialog::OnSaveAsClicked() {
    const QString path = QFileDialog::getSaveFileName(
        this, "Save Blueprint", filePath_.isEmpty() ? "NewBlueprint.piblueprint" : filePath_,
        "Pi Blueprint (*.piblueprint)");
    if (path.isEmpty()) return;
    filePath_ = path.endsWith(".piblueprint", Qt::CaseInsensitive) ? path : (path + ".piblueprint");
    graph_.name = QFileInfo(filePath_).completeBaseName().toStdString();
    SaveFile();
}

void BlueprintEditorDialog::OnCompileClicked() {
    const BlueprintCompileResult res = graph_.CompileToLua();
    generatedLuaEdit_->setPlainText(QString::fromStdString(res.luaCode));

    QString log;
    if (res.ok) {
        log += QString("[OK] Compiled %1 nodes, %2 links, %3 variables -> %4 lines of Lua.\n")
            .arg(graph_.nodes.size()).arg(graph_.links.size()).arg(graph_.variables.size())
            .arg(generatedLuaEdit_->document()->blockCount());
        compileStatusLabel_->setText("Compiled OK");
        compileStatusLabel_->setStyleSheet("background:#1A2D24; color:#5FE098; border-radius:5px; padding:4px 10px; font-weight:600;");
    } else {
        compileStatusLabel_->setText(QString("%1 Error(s)").arg(res.errors.size()));
        compileStatusLabel_->setStyleSheet("background:#381A20; color:#FF7C8A; border-radius:5px; padding:4px 10px; font-weight:600;");
        for (const auto& e : res.errors) log += "[ERROR] " + QString::fromStdString(e) + "\n";
    }
    for (const auto& w : res.warnings) log += "[WARN] " + QString::fromStdString(w) + "\n";
    compileLogEdit_->setPlainText(log.trimmed());
}

void BlueprintEditorDialog::OnToggleDrawerClicked() {
    drawerTabs_->setVisible(!drawerTabs_->isVisible());
    if (drawerTabs_->isVisible()) drawerTabs_->setCurrentIndex(1);
}

void BlueprintEditorDialog::OnAddVariableClicked() {
    QDialog dlg(this);
    dlg.setWindowTitle("New Variable");
    auto* form = new QFormLayout(&dlg);
    auto* nameEdit = new QLineEdit("Speed");
    auto* typeCombo = new QComboBox();
    typeCombo->addItems({"Float", "Bool", "String", "Vec3"});
    auto* defEdit = new QLineEdit("0");
    form->addRow("Name", nameEdit);
    form->addRow("Type", typeCombo);
    form->addRow("Default", defEdit);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(bb);
    if (dlg.exec() != QDialog::Accepted) return;

    const std::string vn = nameEdit->text().trimmed().toStdString();
    if (vn.empty()) return;
    BlueprintPinType vt = BlueprintPinType::Float;
    const QString ts = typeCombo->currentText();
    if (ts == "Bool") vt = BlueprintPinType::Bool;
    else if (ts == "String") vt = BlueprintPinType::String;
    else if (ts == "Vec3") vt = BlueprintPinType::Vec3;

    PushUndoSnapshot();
    graph_.variables.push_back({vn, vt, defEdit->text().toStdString()});
    MarkModified();
    RefreshVariableList();
    OnCompileClicked();
}

void BlueprintEditorDialog::OnRemoveVariableClicked() {
    auto* item = varList_->currentItem();
    if (!item) return;
    const std::string vn = item->data(Qt::UserRole).toString().toStdString();
    PushUndoSnapshot();
    graph_.variables.erase(std::remove_if(graph_.variables.begin(), graph_.variables.end(), [&](const BlueprintVariable& v) {
        return v.name == vn;
    }), graph_.variables.end());
    MarkModified();
    RefreshVariableList();
    RebuildScene();
    OnCompileClicked();
}

void BlueprintEditorDialog::OnSpawnVarGet() {
    auto* item = varList_->currentItem();
    if (!item) return;
    SpawnNodeAt("Var.Get", view_->mapToScene(view_->viewport()->rect().center()),
                item->data(Qt::UserRole).toString().toStdString());
}

void BlueprintEditorDialog::OnSpawnVarSet() {
    auto* item = varList_->currentItem();
    if (!item) return;
    SpawnNodeAt("Var.Set", view_->mapToScene(view_->viewport()->rect().center()),
                item->data(Qt::UserRole).toString().toStdString());
}

void BlueprintEditorDialog::OnPaletteSearchChanged(const QString& text) {
    PopulatePalette(text);
}

void BlueprintEditorDialog::OnUndo() {
    if (undoStack_.empty()) return;
    redoStack_.push_back(graph_.SaveToJson());
    const std::string snap = undoStack_.back();
    undoStack_.pop_back();
    ApplySnapshotJson(snap);
}

void BlueprintEditorDialog::OnRedo() {
    if (redoStack_.empty()) return;
    undoStack_.push_back(graph_.SaveToJson());
    const std::string snap = redoStack_.back();
    redoStack_.pop_back();
    ApplySnapshotJson(snap);
}

void BlueprintEditorDialog::OnDeleteSelected() {
    if (focusWidget() && (qobject_cast<QLineEdit*>(focusWidget()) || qobject_cast<QPlainTextEdit*>(focusWidget()))) {
        return;
    }
    const auto selected = scene_->selectedItems();
    if (selected.empty()) return;
    PushUndoSnapshot();
    for (QGraphicsItem* it : selected) {
        if (auto* link = dynamic_cast<BlueprintLinkItem*>(it)) {
            graph_.RemoveLink(link->linkId());
        } else if (auto* node = dynamic_cast<BlueprintNodeItem*>(it)) {
            graph_.RemoveNode(node->nodeId());
        }
    }
    MarkModified();
    RebuildScene();
}

void BlueprintEditorDialog::OnDuplicateSelected() {
    const auto selected = scene_->selectedItems();
    std::vector<BlueprintNodeItem*> nodes;
    for (QGraphicsItem* it : selected) {
        if (auto* n = dynamic_cast<BlueprintNodeItem*>(it)) nodes.push_back(n);
    }
    if (nodes.empty()) return;
    PushUndoSnapshot();
    for (auto* ni : nodes) {
        if (const BlueprintNode* orig = graph_.FindNode(ni->nodeId())) {
            const BlueprintNode origCopy = *orig;
            const uint32_t newId = graph_.AddNode(origCopy.typeId, origCopy.x + 36.0f, origCopy.y + 36.0f, origCopy.variableName);
            if (BlueprintNode* copy = graph_.FindNode(newId)) {
                copy->pinDefaults = origCopy.pinDefaults;
            }
        }
    }
    MarkModified();
    RebuildScene();
}

} // namespace Pi
