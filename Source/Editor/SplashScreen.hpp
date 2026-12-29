#pragma once

#include <QWidget>
#include <QString>

class QLabel;
class QProgressBar;

namespace Pi {

class SplashScreen : public QWidget {
    Q_OBJECT

public:
    explicit SplashScreen(QWidget* parent = nullptr);

    void SetProgress(int percent, const QString& statusText);
    void SetDetail(const QString& detailText);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* statusLabel_ = nullptr;
    QLabel* detailLabel_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
};

} // namespace Pi
