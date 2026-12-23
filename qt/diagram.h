#ifndef RAILSYS_QT_DIAGRAM_H
#define RAILSYS_QT_DIAGRAM_H

#include "common.h"

#include <QColor>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

// 图形化列车运行图：横轴为时间（0:00–30:00），纵轴为所选线路站序，
// 斜线表示列车在区段内的运行轨迹；悬停显示信息，点击打开路线详情。
class TrainDiagramWidget : public QWidget
{
public:
    explicit TrainDiagramWidget(QWidget *parent = nullptr);

    void setState(const RailsysState *state);
    void setLineIndex(int lineIndex);
    void setSource(const RailsysState *state, int lineIndex);
    void setOnTrainClicked(std::function<void(const Train *)> callback);
    int visualizedTrainCount() const;

    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct Trajectory {
        const Train *train = nullptr;
        QColor color;
        QVector<QPointF> points;
    };

    const RailsysState *state = nullptr;
    int lineIndex = -1;
    int stationCount = 0;
    int xMaxMinutes = 30 * 60;
    int leftMargin = 132;
    int rightMargin = 26;
    int topMargin = 62;
    int bottomMargin = 46;
    int rowSpacing = 30;
    double hourWidth = 48.0;
    QVector<Trajectory> trajectories;
    std::function<void(const Train *)> onTrainClicked;
    QString hoverTrainId;

    void rebuild();
    int plotWidth() const;
    int stationY(int seq) const;
    int timeX(int absMinute) const;
    QString formatClock(int absMinute) const;
    QString hitTest(const QPointF &pos) const;
    double distanceToSegment(const QPointF &p, const QPointF &a,
                             const QPointF &b) const;
    QString buildTooltip(const QString &trainId) const;
};

#endif
