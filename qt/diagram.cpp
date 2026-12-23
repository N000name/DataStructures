#include "diagram.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

#include <cmath>
#include <cstring>

namespace {

int parseClock(const char *text)
{
    if (text == nullptr || strlen(text) < 5 || text[2] != ':') {
        return -1;
    }
    int hour = (text[0] - '0') * 10 + (text[1] - '0');
    int minute = (text[3] - '0') * 10 + (text[4] - '0');

    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return -1;
    }
    return hour * 60 + minute;
}

QColor colorForTrain(const char *id)
{
    if (id == nullptr || id[0] == '\0') {
        return QColor("#64748b");
    }
    switch (id[0]) {
    case 'G':
        return QColor("#1565c0");
    case 'D':
        return QColor("#0d9488");
    case 'C':
        return QColor("#d97706");
    case 'K':
        return QColor("#7c3aed");
    default:
        return QColor("#64748b");
    }
}

} // namespace

TrainDiagramWidget::TrainDiagramWidget(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumHeight(260);
}

void TrainDiagramWidget::setState(const RailsysState *newState)
{
    state = newState;
    rebuild();
}

void TrainDiagramWidget::setLineIndex(int newLineIndex)
{
    lineIndex = newLineIndex;
    hoverTrainId.clear();
    rebuild();
}

void TrainDiagramWidget::setSource(const RailsysState *newState,
                                   int newLineIndex)
{
    state = newState;
    lineIndex = newLineIndex;
    hoverTrainId.clear();
    rebuild();
}

void TrainDiagramWidget::setOnTrainClicked(
    std::function<void(const Train *)> callback)
{
    onTrainClicked = std::move(callback);
}

int TrainDiagramWidget::visualizedTrainCount() const
{
    return trajectories.size();
}

QSize TrainDiagramWidget::minimumSizeHint() const
{
    int height = topMargin + bottomMargin +
                 (stationCount > 1 ? (stationCount - 1) * rowSpacing : 120);
    int width = leftMargin + rightMargin + (int)(hourWidth * 30) + 20;

    return QSize(width, height < 320 ? 320 : height);
}

QSize TrainDiagramWidget::sizeHint() const
{
    return minimumSizeHint();
}

int TrainDiagramWidget::plotWidth() const
{
    return (int)(hourWidth * 30);
}

int TrainDiagramWidget::stationY(int seq) const
{
    return topMargin + seq * rowSpacing;
}

int TrainDiagramWidget::timeX(int absMinute) const
{
    if (absMinute < 0) {
        absMinute = 0;
    }
    if (absMinute > xMaxMinutes) {
        absMinute = xMaxMinutes;
    }
    return leftMargin + (int)(absMinute * (plotWidth() /
                                           (double)xMaxMinutes));
}

QString TrainDiagramWidget::formatClock(int absMinute) const
{
    int base = absMinute % (24 * 60);

    return QStringLiteral("%1:%2")
        .arg(base / 60, 2, 10, QLatin1Char('0'))
        .arg(base % 60, 2, 10, QLatin1Char('0'));
}

void TrainDiagramWidget::rebuild()
{
    trajectories.clear();
    stationCount = 0;
    if (state == nullptr || lineIndex < 0 ||
        lineIndex >= state->rail_lines.length) {
        setMinimumSize(minimumSizeHint());
        update();
        return;
    }
    const RailLine *line = &state->rail_lines.data[lineIndex];

    stationCount = line->stop_count;
    for (int t = 0; t < state->trains.length; ++t) {
        const Train *train = &state->trains.data[t];
        QVector<int> lineSeq;
        QVector<int> absMinutes;
        int dep0 = parseClock(train->depart);
        int prev = dep0 >= 0 ? dep0 : 0;
        int lastSeq = -1;
        int direction = 0;
        bool monotonic = true;

        if (train->stop_count < 2) {
            continue;
        }
        for (int k = 0; k < train->stop_count; ++k) {
            int a = parseClock(train->stop_arrive[k]);
            int d = parseClock(train->stop_depart[k]);
            int seq = -1;

            if (a < 0) {
                a = k == 0 ? (dep0 >= 0 ? dep0 : 0) : prev;
            }
            if (d < 0) {
                d = a;
            }
            if (k == 0) {
                a = dep0 >= 0 ? dep0 : 0;
                d = a;
            } else {
                while (a < prev) {
                    a += 24 * 60;
                }
                while (d < a) {
                    d += 24 * 60;
                }
            }
            prev = d;
            for (int s = 0; s < line->stop_count; ++s) {
                if (strcmp(line->stops[s].station,
                           train->stop_station[k]) == 0) {
                    seq = s;
                    break;
                }
            }
            if (seq < 0) {
                continue;
            }
            if (lastSeq >= 0) {
                int delta = seq - lastSeq;

                if (delta == 0) {
                    continue;
                }
                if (direction == 0) {
                    direction = delta > 0 ? 1 : -1;
                } else if ((delta > 0 && direction < 0) ||
                           (delta < 0 && direction > 0)) {
                    monotonic = false;
                    break;
                }
            }
            lineSeq.push_back(seq);
            absMinutes.push_back(a);
            lastSeq = seq;
        }
        if (!monotonic || lineSeq.size() < 2) {
            continue;
        }
        Trajectory traj;

        traj.train = train;
        traj.color = colorForTrain(train->id);
        for (int k = 0; k < lineSeq.size(); ++k) {
            traj.points.push_back(
                QPointF(timeX(absMinutes[k]), stationY(lineSeq[k])));
        }
        trajectories.push_back(traj);
    }
    setMinimumSize(minimumSizeHint());
    updateGeometry();
    update();
}

void TrainDiagramWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);

    painter.setRenderHint(QPainter::Antialiasing, true);
    const int w = width();
    const int h = height();

    painter.fillRect(rect(), QColor("#ffffff"));

    if (state == nullptr || lineIndex < 0 ||
        lineIndex >= state->rail_lines.length) {
        painter.setPen(QColor("#94a3b8"));
        painter.drawText(rect(), Qt::AlignCenter,
                         QStringLiteral("暂无可显示的线路运行图"));
        return;
    }
    const RailLine *line = &state->rail_lines.data[lineIndex];
    const int plotLeft = leftMargin;
    const int plotRight = leftMargin + plotWidth();
    const int plotTop = topMargin;
    const int plotBottom = topMargin +
                           (stationCount > 1
                                ? (stationCount - 1) * rowSpacing
                                : rowSpacing);

    /* 绘图区背景 */
    painter.fillRect(QRect(plotLeft, plotTop, plotRight - plotLeft,
                           plotBottom - plotTop),
                     QColor("#fbfdff"));

    /* 垂直时间网格：每 2 小时一条，24:00 加粗 */
    QFont axisFont = font();
    axisFont.setPointSize(8);

    painter.setFont(axisFont);
    for (int minute = 0; minute <= xMaxMinutes; minute += 120) {
        int x = timeX(minute);
        bool nextDayMarker = minute == 24 * 60;

        painter.setPen(QPen(nextDayMarker ? QColor("#94a3b8")
                                          : QColor("#e8eef6"),
                            nextDayMarker ? 1.4 : 1.0));
        painter.drawLine(x, plotTop, x, plotBottom);
        QString label = formatClock(minute);

        if (minute >= 24 * 60 && minute > 24 * 60) {
            label = QStringLiteral("次日 ") + label;
        } else if (nextDayMarker) {
            label = QStringLiteral("24:00");
        }
        painter.setPen(QColor("#64748b"));
        painter.drawText(QRect(x - 44, plotBottom + 6, 88, 18),
                         Qt::AlignHCenter | Qt::AlignTop, label);
    }

    /* 水平站线与站名 */
    QFont stationFont = font();
    stationFont.setPointSize(9);

    for (int s = 0; s < line->stop_count; ++s) {
        int y = stationY(s);
        QString grade = stationGrade(state, line->stops[s].station);
        bool isTop = grade.contains(QStringLiteral("特等"));
        bool isFirst = grade.contains(QStringLiteral("一等"));

        painter.setPen(QPen(isTop ? QColor("#f1d7b7")
                                  : QColor("#edf2f8"),
                            1.0));
        painter.drawLine(plotLeft, y, plotRight, y);
        painter.setFont(stationFont);
        if (isTop) {
            painter.setPen(QColor("#b45309"));
            QFont f = stationFont;
            f.setBold(true);
            painter.setFont(f);
        } else if (isFirst) {
            painter.setPen(QColor("#1d4ed8"));
            QFont f = stationFont;
            f.setBold(true);
            painter.setFont(f);
        } else {
            painter.setPen(QColor("#475569"));
        }
        painter.drawText(QRect(8, y - 10, plotLeft - 22, 20),
                         Qt::AlignRight | Qt::AlignVCenter,
                         qs(line->stops[s].station));
        painter.setPen(QColor("#cbd5e1"));
        painter.drawEllipse(QPointF(plotLeft, y), 2.2, 2.2);
    }

    /* 当前时刻线（仅当天） */
    if (strcmp(state->current_date, state->today) == 0) {
        time_t now = time(nullptr);
        struct tm tmValue;

        if (localtime_r(&now, &tmValue) != nullptr) {
            int nowMin =
                tmValue.tm_hour * 60 + tmValue.tm_min;
            int x = timeX(nowMin);
            QPen nowPen(QColor("#dc2626"), 1.6, Qt::DashLine);

            painter.setPen(nowPen);
            painter.drawLine(x, plotTop, x, plotBottom);
            painter.setPen(QColor("#dc2626"));
            painter.setFont(axisFont);
            painter.drawText(QRect(x + 4, plotTop - 18, 128, 16),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             QStringLiteral("当前 %1")
                                 .arg(formatClock(nowMin)));
        }
    }

    /* 运行线 */
    for (const Trajectory &traj : trajectories) {
        if (traj.points.size() < 2) {
            continue;
        }
        bool hovered = !hoverTrainId.isEmpty() && traj.train != nullptr &&
                       hoverTrainId == qs(traj.train->id);
        QPen pen(traj.color, hovered ? 3.6 : 1.9);
        QPointF last = traj.points.first();

        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        for (int k = 1; k < traj.points.size(); ++k) {
            const QPointF &p = traj.points[k];

            painter.drawLine(last, p);
            /* 停站小圆点 */
            painter.setBrush(traj.color);
            painter.drawEllipse(p, hovered ? 3.2 : 2.1,
                                hovered ? 3.2 : 2.1);
            last = p;
        }
        painter.setBrush(traj.color);
        painter.drawEllipse(traj.points.first(), 2.8, 2.8);
    }

    /* 车次标签：悬停时高亮显示，其他以稀疏方式显示 */
    QFont labelFont = font();
    labelFont.setPointSize(7);
    painter.setFont(labelFont);
    for (const Trajectory &traj : trajectories) {
        if (traj.train == nullptr || traj.points.isEmpty()) {
            continue;
        }
        bool hovered = !hoverTrainId.isEmpty() &&
                       hoverTrainId == qs(traj.train->id);

        if (!hovered && trajectories.size() > 14) {
            continue;
        }
        painter.setPen(hovered ? QColor("#b91c1c") : traj.color);
        QPointF p = traj.points.first();
        painter.drawText(QPointF(p.x() + 4, p.y() - 4),
                         qs(traj.train->id));
    }

    /* 图例 */
    painter.setFont(stationFont);
    int lx = plotLeft + 4;
    int ly = 18;
    struct LegendItem {
        const char *label;
        QColor color;
        bool dashed;
    } legendItems[] = {
        {"G 高铁", QColor("#1565c0"), false},
        {"D 动车", QColor("#0d9488"), false},
        {"C 城际", QColor("#d97706"), false},
        {"K 普速", QColor("#7c3aed"), false},
        {"当前时刻", QColor("#dc2626"), true},
    };
    for (const LegendItem &item : legendItems) {
        QPen pen(item.color, 2.2,
                 item.dashed ? Qt::DashLine : Qt::SolidLine);

        painter.setPen(pen);
        painter.drawLine(lx, ly, lx + 26, ly);
        painter.setPen(QColor("#475569"));
        painter.drawText(lx + 32, ly + 4, qs(item.label));
        lx += 100;
    }

    /* 区段标题 */
    QFont titleFont = font();
    titleFont.setPointSize(10);
    titleFont.setBold(true);
    painter.setFont(titleFont);
    painter.setPen(QColor("#0f3d7a"));
    painter.drawText(QRect(12, 12, 300, 20), Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("%1  %2")
                         .arg(qs(line->id), qs(line->name)));
    painter.setFont(axisFont);
    painter.setPen(QColor("#94a3b8"));
    painter.drawText(QRect(plotRight - 360, 8, 350, 18),
                     Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("0:00 — 24:00 — 次日 6:00 / 共 %1 趟")
                         .arg(trajectories.size()));
    QFont footerFont = font();
    footerFont.setPointSize(8);
    painter.setFont(footerFont);
    painter.setPen(QColor("#94a3b8"));
    painter.drawText(QRect(plotLeft, h - 20, plotRight - plotLeft, 16),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("横轴：时间   纵轴：%1 站序   悬停查看车次，点击打开路线详情")
                         .arg(qs(line->name)));
    Q_UNUSED(w);
}

double TrainDiagramWidget::distanceToSegment(const QPointF &p,
                                             const QPointF &a,
                                             const QPointF &b) const
{
    double dx = b.x() - a.x();
    double dy = b.y() - a.y();
    double lengthSq = dx * dx + dy * dy;

    if (lengthSq < 1e-9) {
        return std::sqrt((p.x() - a.x()) * (p.x() - a.x()) +
                         (p.y() - a.y()) * (p.y() - a.y()));
    }
    double t = ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / lengthSq;

    if (t < 0.0) {
        t = 0.0;
    }
    if (t > 1.0) {
        t = 1.0;
    }
    double projX = a.x() + t * dx;
    double projY = a.y() + t * dy;

    return std::sqrt((p.x() - projX) * (p.x() - projX) +
                     (p.y() - projY) * (p.y() - projY));
}

QString TrainDiagramWidget::hitTest(const QPointF &pos) const
{
    double best = 9.0;
    QString bestId;

    if (pos.x() < leftMargin - 10 || pos.y() < topMargin - 10) {
        return bestId;
    }
    for (const Trajectory &traj : trajectories) {
        if (traj.train == nullptr) {
            continue;
        }
        for (int k = 1; k < traj.points.size(); ++k) {
            double d = distanceToSegment(pos, traj.points[k - 1],
                                         traj.points[k]);

            if (d < best) {
                best = d;
                bestId = qs(traj.train->id);
            }
        }
    }
    return bestId;
}

QString TrainDiagramWidget::buildTooltip(const QString &trainId) const
{
    if (state == nullptr) {
        return QString();
    }
    const Train *train = seqlist_find_by_id(
        (SeqList *)&state->trains, trainId.toUtf8().constData());

    if (train == nullptr) {
        return QString();
    }
    char liveStation[32];
    int code = service_train_live_status(state, train, liveStation);
    QString status = code == 2 ? QStringLiteral("已到达")
                               : code == 1 ? QStringLiteral("运行中")
                                           : QStringLiteral("未发车");

    return QStringLiteral("%1  %2 → %3\n发车 %4  到达 %5\n经停 %6 站  状态：%7  当前站：%8\n点击打开路线详情")
        .arg(qs(train->id), qs(train->from), qs(train->to),
             qs(train->depart), qs(train->arrive))
        .arg(train->stop_count)
        .arg(status, qs(liveStation));
}

void TrainDiagramWidget::mouseMoveEvent(QMouseEvent *event)
{
    QString hit = hitTest(event->pos());

    if (hit != hoverTrainId) {
        hoverTrainId = hit;
        if (hit.isEmpty()) {
            setToolTip(QString());
        }
        update();
    }
    if (!hit.isEmpty()) {
        setToolTip(buildTooltip(hit));
    }
    QWidget::mouseMoveEvent(event);
}

void TrainDiagramWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    QString hit = hitTest(event->pos());

    if (!hit.isEmpty() && state != nullptr && onTrainClicked) {
        const Train *train = seqlist_find_by_id(
            (SeqList *)&state->trains, hit.toUtf8().constData());

        if (train != nullptr) {
            onTrainClicked(train);
        }
    }
    QWidget::mousePressEvent(event);
}

void TrainDiagramWidget::leaveEvent(QEvent *event)
{
    if (!hoverTrainId.isEmpty()) {
        hoverTrainId.clear();
        update();
    }
    QWidget::leaveEvent(event);
}
